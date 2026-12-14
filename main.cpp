#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <ArduinoJson.h>   // ArduinoJson v7
#include <time.h>
#include <sys/time.h>
#include "esp_sntp.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <strings.h>
#include <vector>

#define LGFX_USE_V1
#include <LovyanGFX.hpp>

#include "bg.h"
#include "banner.h"
#include "red_banner.h"
#include "sunshine_clouds.h"
#include "dots1.h"
#include "dots2.h"

// ---------------------------------------------------------------------------
// Config
// ---------------------------------------------------------------------------
static const char*    WIFI_SSID = "";
static const char*    WIFI_PASS = "";
static const uint16_t UDP_PORT  = 4210;   // the port you type into main.py

// POSIX timezone string (US Central). The clock comes from NTP.
static const char*    TZ_INFO = "CST6CDT,M3.2.0,M11.1.0";

static const uint32_t SCREEN_SWITCH_MS = 10000;  // schedule <-> weather
static const uint32_t ADVICE_PAGE_MS   = 3000;   // long advice scrolls 2 lines at a time
static const uint32_t BATCH_GAP_MS     = 1500;   // quiet time that marks a new batch of events
static const uint32_t SETTLE_MS        = 300;    // don't redraw while packets are still arriving
static const size_t   MAX_EVENTS       = 12;
static const size_t   MAX_CLASSES      = 20;

// ---------------------------------------------------------------------------
// Display setup (unchanged)
// ---------------------------------------------------------------------------
class LGFX : public lgfx::LGFX_Device {
    lgfx::Panel_ST7789 _panel;
    lgfx::Bus_SPI      _bus;
    lgfx::Light_PWM    _light;

public:
    LGFX() {
        {
            auto cfg = _bus.config();
            cfg.spi_host   = SPI2_HOST;
            cfg.spi_mode   = 0;
            cfg.freq_write = 40000000;
            cfg.pin_sclk   = 7;   // D8
            cfg.pin_mosi   = 9;   // D10
            cfg.pin_miso   = -1;  // unused
            cfg.pin_dc     = 2;   // D1
            _bus.config(cfg);
            _panel.setBus(&_bus);
        }
        {
            auto cfg = _panel.config();
            cfg.pin_cs       = 3;  // D2
            cfg.pin_rst      = 1;  // D0
            cfg.panel_width  = 240;
            cfg.panel_height = 280;
            cfg.invert       = true;
            cfg.offset_y     = 20; // get rid of pixel rows of noise at the bottom
            _panel.config(cfg);
        }
        {
            auto cfg = _light.config();
            cfg.pin_bl      = 4;   // D3
            cfg.invert      = false;
            cfg.freq        = 44100;
            cfg.pwm_channel = 7;
            _light.config(cfg);
            _panel.setLight(&_light);
        }
        setPanel(&_panel);
    }
};

#define LCD_MODULE_CMD_1
#define SCREEN_WIDTH_PX  240
#define SCREEN_HEIGHT_PX 280

LGFX tft;
LGFX_Sprite screen(&tft);

LGFX_Sprite bg_sprite(&tft);
LGFX_Sprite banner_sprite(&tft);
LGFX_Sprite red_banner_sprite(&tft);
LGFX_Sprite sunshine_clouds_sprite(&tft);
LGFX_Sprite dots1_sprite(&tft);
LGFX_Sprite dots2_sprite(&tft);

// BEGIN LOGIC (no hardware dependencies)
// ---------------------------------------------------------------------------
// Data received from the host computer
//
// main.py / network.py send three kinds of UDP packets, none of them framed:
//   1. one packet per Google Calendar event:  {"summary":..,"start":..,"end":..}
//   2. the weather dictionary from weather.py: {"temperature_f":..,"message":..}
//   3. the contents of schedule.json (a JSON array of classes)
//   4. the host's clock: a bare Unix timestamp, used if NTP is unavailable
// ---------------------------------------------------------------------------
struct GEvent {            // a Google Calendar event, as received
    char title[40];
    char sdate[11];        // "YYYY-MM-DD"
    char edate[11];
    bool allday;
    int  start_min;        // minutes since midnight (-1 for all-day)
    int  end_min;
};

struct ClassEntry {        // one entry of schedule.json
    char    name[40];
    uint8_t days;          // bit 0 = Mon ... bit 6 = Sun
    int     start_min;
    int     end_min;
};

struct Event {             // what is actually drawn today
    char title[40];
    int  start_min;        // -1 = all-day
    int  end_min;
};

struct Forecast {
    bool valid = false;
    int  temp_f = 0;
    int  high_f = 0;
    int  low_f = 0;
    int  rain_pct = 0;
    char msg[200] = "";
};

static const char* DAY_NAMES[7] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};

static std::vector<GEvent>     gevents;
static std::vector<ClassEntry> classes;
static Forecast wx;
static bool     have_events = false;     // any events/schedule received yet?
static bool     dirty = true;            // data changed, redraw
static uint32_t last_event_ms = 0;
static long     host_epoch = 0;          // clock sent by the host computer (Unix seconds)

static void format_12h(int h, int m, char* out, size_t n) {
    int h12 = h % 12;
    if (h12 == 0) h12 = 12;
    snprintf(out, n, "%d:%02d %s", h12, m, h < 12 ? "AM" : "PM");
}

static void event_time_str(const Event& e, char* out, size_t n) {
    if (e.start_min < 0) strlcpy(out, "All day", n);
    else format_12h((e.start_min / 60) % 24, e.start_min % 60, out, n);
}

// The display font is ASCII only: keep printable ASCII, drop everything else.
static void sanitize_copy(char* dst, const char* src, size_t n, const char* fallback = "(no title)") {
    size_t j = 0;
    for (size_t i = 0; src[i] && j + 1 < n; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c >= 32 && c < 127) dst[j++] = (char)c;
    }
    dst[j] = '\0';
    if (j == 0) strlcpy(dst, fallback, n);
}

static int hhmm(const char* s) {            // "16:30" -> 990
    const char* colon = strchr(s, ':');
    return atoi(s) * 60 + (colon ? atoi(colon + 1) : 0);
}

static bool is_timed(const char* iso) {     // "2026-12-13T16:30:00-06:00" vs "2026-12-13"
    return strlen(iso) >= 16 && iso[10] == 'T';
}

static void handle_packet(const char* json) {
    JsonDocument doc;
    if (deserializeJson(doc, json)) {
        Serial.println("Bad JSON packet");
        return;
    }

    // 4. the host computer's clock (a bare number such as 1765654321)
    if (doc.is<long>()) {
        host_epoch = doc.as<long>();
        return;
    }

    // 3. schedule.json: a JSON array of classes
    if (doc.is<JsonArray>()) {
        classes.clear();
        for (JsonObject c : doc.as<JsonArray>()) {
            if (classes.size() >= MAX_CLASSES) break;
            ClassEntry ce;
            memset(&ce, 0, sizeof(ce));
            sanitize_copy(ce.name, c["name"] | "(class)", sizeof(ce.name));
            for (JsonVariant d : c["days"].as<JsonArray>()) {
                const char* name = d.as<const char*>();
                if (!name) continue;
                for (int i = 0; i < 7; i++) {
                    if (strcmp(name, DAY_NAMES[i]) == 0) ce.days |= (uint8_t)(1 << i);
                }
            }
            ce.start_min = hhmm(c["start"] | "0:00");
            ce.end_min   = hhmm(c["end"]   | "0:00");
            classes.push_back(ce);
        }
        have_events = true;
        dirty = true;
        Serial.printf("Received %u classes\n", (unsigned)classes.size());
        return;
    }

    // 2. weather dictionary from weather.py
    if (!doc["temperature_f"].isNull()) {
        wx.temp_f   = (int)lroundf(doc["temperature_f"].as<float>());
        wx.high_f   = (int)lroundf(doc["high_f"].as<float>());
        wx.low_f    = (int)lroundf(doc["low_f"].as<float>());
        wx.rain_pct = (int)lroundf(doc["rain_chance_percent"].as<float>());
        sanitize_copy(wx.msg, doc["message"] | "", sizeof(wx.msg), "");
        wx.valid = true;
        dirty = true;
        Serial.printf("Weather: %dF, %s\n", wx.temp_f, wx.msg);
        return;
    }

    // 1. a single Google Calendar event
    if (doc["start"].is<const char*>()) {
        uint32_t now = millis();
        if (now - last_event_ms > BATCH_GAP_MS) gevents.clear();   // start of a new batch
        last_event_ms = now;
        if (gevents.size() >= MAX_EVENTS) return;

        const char* st = doc["start"] | "";
        const char* en = doc["end"]   | "";
        if (strlen(st) < 10) return;

        GEvent g;
        memset(&g, 0, sizeof(g));
        sanitize_copy(g.title, doc["summary"] | "(no title)", sizeof(g.title));
        memcpy(g.sdate, st, 10);
        memcpy(g.edate, strlen(en) >= 10 ? en : st, 10);
        g.allday    = !is_timed(st);
        g.start_min = g.allday ? -1 : atoi(st + 11) * 60 + atoi(st + 14);
        g.end_min   = is_timed(en) ? atoi(en + 11) * 60 + atoi(en + 14) : -1;
        gevents.push_back(g);

        have_events = true;
        dirty = true;
        Serial.printf("Event: %s (%s)\n", g.title, st);
    }
}

// Today's events: calendar events that fall on today plus today's classes.
static std::vector<Event> todays_events(bool time_ok, const struct tm& tm) {
    std::vector<Event> out;

    char today[32] = "";
    int wd = 0;
    if (time_ok) {
        snprintf(today, sizeof(today), "%04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
        wd = (tm.tm_wday + 6) % 7;   // tm_wday: Sunday = 0  ->  Monday = 0
    }

    auto add = [&](const char* title, int s, int e) {
        for (const Event& x : out) {            // skip duplicates (class also on the calendar)
            if (x.start_min == s && strcasecmp(x.title, title) == 0) return;
        }
        Event ev;
        strlcpy(ev.title, title, sizeof(ev.title));
        ev.start_min = s;
        ev.end_min = e;
        out.push_back(ev);
    };

    for (const GEvent& g : gevents) {
        int s = g.start_min, e = g.end_min;
        if (time_ok) {
            if (strcmp(g.sdate, today) > 0) continue;                       // starts later
            if (g.allday) {
                if (strcmp(today, g.edate) >= 0) continue;                  // all-day end is exclusive
            } else {
                if (strcmp(today, g.edate) > 0) continue;                   // already over
                if (strcmp(g.sdate, today) < 0) s = 0;                      // started yesterday
                if (strcmp(g.edate, today) > 0) e = 24 * 60;                // runs past midnight
            }
        }
        add(g.title, s, e);
    }

    if (time_ok) {
        for (const ClassEntry& c : classes) {
            if (c.days & (1 << wd)) add(c.name, c.start_min, c.end_min);
        }
    }

    std::sort(out.begin(), out.end(),
              [](const Event& a, const Event& b) { return a.start_min < b.start_min; });
    return out;
}

// Events that haven't finished yet (all-day events always count).
static std::vector<Event> upcoming_events(const std::vector<Event>& all, bool time_ok, int now_min) {
    std::vector<Event> out;
    for (const Event& e : all) {
        if (!time_ok || e.end_min < 0 || e.end_min > now_min) out.push_back(e);
    }
    return out;
}
// END LOGIC

static bool show_weather = false;
static WiFiUDP udp;

// NTP bookkeeping. If NTP never succeeds (some networks block it) the clock is
// set from the host computer's time instead.
static volatile bool ntp_synced = false;
static void on_ntp_sync(struct timeval*) { ntp_synced = true; }
static char ntp_gateway[16] = "";    // SNTP keeps a pointer to this, so it must stay alive
static uint32_t last_rx_ms = 0;

static void poll_udp() {
    static char buf[2048];
    while (udp.parsePacket() > 0) {
        int len = udp.read(buf, sizeof(buf) - 1);
        if (len <= 0) continue;
        buf[len] = '\0';
        last_rx_ms = millis();
        handle_packet(buf);
    }
}

// ---------------------------------------------------------------------------
// Drawing: everything goes into the off-screen sprite, then is pushed once
// ---------------------------------------------------------------------------
static void draw_sprite(LGFX_Sprite& sprite, int px, int py) {
    const unsigned short pink = 0b1111100000011111;
    sprite.pushSprite(&screen, px, py, pink);
}

static void draw_text(const char* s, int x, int y, uint32_t color, int size) {
    screen.setFont(&fonts::Font2);
    screen.setTextSize(size);
    screen.setTextColor(color);
    screen.drawString(s, x, y);
}

// Draw text, shortening it with ".." if it is wider than max_w pixels.
static void draw_text_fit(const char* s, int x, int y, uint32_t color, int size, int max_w) {
    char buf[48];
    strlcpy(buf, s, sizeof(buf));

    screen.setFont(&fonts::Font2);
    screen.setTextSize(size);

    if (screen.textWidth(buf) > max_w) {
        size_t len = strlen(buf);
        while (len > 2) {
            len--;
            buf[len] = '\0';
            char tmp[48];
            snprintf(tmp, sizeof(tmp), "%s..", buf);
            if (screen.textWidth(tmp) <= max_w) {
                strlcpy(buf, tmp, sizeof(buf));
                break;
            }
        }
    }
    draw_text(buf, x, y, color, size);
}

// Split text into lines no wider than max_w pixels (Font2, size 1).
static std::vector<std::string> wrap_text(const char* text, int max_w) {
    screen.setFont(&fonts::Font2);
    screen.setTextSize(1);

    std::vector<std::string> lines;
    std::string line;
    const char* p = text;
    while (*p) {
        while (*p == ' ') p++;
        const char* q = p;
        while (*q && *q != ' ') q++;
        if (q == p) break;

        std::string token(p, q - p);
        std::string candidate = line.empty() ? token : line + " " + token;
        if (!line.empty() && screen.textWidth(candidate.c_str()) > max_w) {
            lines.push_back(line);
            line = token;
        } else {
            line = candidate;
        }
        p = q;
    }
    if (!line.empty()) lines.push_back(line);
    return lines;
}

static void init_sprites() {
    screen.createSprite(280, 240);

    bg_sprite.createSprite(280, 240);
    bg_sprite.pushImage(0, 0, 280, 240, bg);

    banner_sprite.createSprite(252, 53);
    banner_sprite.pushImage(0, 0, 252, 53, banner);

    red_banner_sprite.createSprite(290, 66);
    red_banner_sprite.pushImage(0, 0, 290, 66, red_banner);

    sunshine_clouds_sprite.createSprite(30, 28);
    sunshine_clouds_sprite.pushImage(0, 0, 30, 28, sunshine_clouds);

    dots1_sprite.createSprite(70, 24);
    dots1_sprite.pushImage(0, 0, 70, 24, dots1);

    dots2_sprite.createSprite(69, 27);
    dots2_sprite.pushImage(0, 0, 69, 27, dots2);
}

static void draw_weather() {
    struct tm tm;
    bool time_ok = getLocalTime(&tm, 0);
    int now_min = time_ok ? tm.tm_hour * 60 + tm.tm_min : 0;

    char date_str[32] = "Syncing time...";
    char clock_str[12] = "--:--";
    if (time_ok) {
        strftime(date_str, sizeof(date_str), "%A, %B", &tm);
        size_t l = strlen(date_str);
        snprintf(date_str + l, sizeof(date_str) - l, " %d", tm.tm_mday);
        format_12h(tm.tm_hour, tm.tm_min, clock_str, sizeof(clock_str));
    }

    // Next event + how many others are left today
    std::vector<Event> list = upcoming_events(todays_events(time_ok, tm), time_ok, now_min);
    const Event* next = nullptr;
    if (time_ok) {
        for (const Event& e : list) {
            if (e.start_min >= now_min) { next = &e; break; }
        }
    }
    int others = (int)list.size() - (next ? 1 : 0);

    // Background and sprites first
    screen.fillSprite(0x1064);
    draw_sprite(banner_sprite, 7, 120);
    draw_sprite(sunshine_clouds_sprite, 16, 83);
    draw_sprite(dots1_sprite, 105, 210);

    // Header
    draw_text(date_str, 21, 20, TFT_GREY, 1);
    draw_text(clock_str, 20, 40, TFT_WHITE, 2);

    // Weather
    char temp_str[12] = "--F";
    if (wx.valid) {
        snprintf(temp_str, sizeof(temp_str), "%dF", wx.temp_f);

        char hl[24];
        snprintf(hl, sizeof(hl), "H%d L%d  %d%%", wx.high_f, wx.low_f, wx.rain_pct);
        draw_text(hl, 165, 48, TFT_GREY, 1);

        // Advice can be long: wrap it, show 2 lines, and page through the rest.
        std::vector<std::string> lines = wrap_text(wx.msg, 172);
        int pages = ((int)lines.size() + 1) / 2;
        int page = pages > 1 ? (int)((millis() / ADVICE_PAGE_MS) % pages) : 0;
        for (int i = 0; i < 2; i++) {
            size_t idx = (size_t)page * 2 + i;
            if (idx < lines.size()) draw_text(lines[idx].c_str(), 100, 82 + i * 16, TFT_ORANGE, 1);
        }

        // Open-Meteo asks for attribution
        draw_text("Open-Meteo", 190, 222, TFT_GREY, 1);
    }
    draw_text(temp_str, 50, 80, TFT_ORANGE, 2);

    // Next event
    if (!have_events) {
        draw_text("Waiting for PC...", 20, 130, TFT_AQUAMARINE, 1);
    } else if (next) {
        char tstr[12], line[40];
        event_time_str(*next, tstr, sizeof(tstr));
        snprintf(line, sizeof(line), "Next Event: %s", tstr);
        draw_text(line, 20, 130, TFT_AQUAMARINE, 1);
        draw_text_fit(next->title, 20, 144, TFT_WHITE, 1, 220);
    } else {
        draw_text("No more events today", 20, 130, TFT_AQUAMARINE, 1);
    }

    if (have_events && others > 0) {
        char line[32];
        snprintf(line, sizeof(line), "%d other event%s today", others, others == 1 ? "" : "s");
        draw_text(line, 16, 186, TFT_RED, 1);
    }

    screen.pushSprite(0, 0);
}

static void draw_schedule() {
    struct tm tm;
    bool time_ok = getLocalTime(&tm, 0);
    int now_min = time_ok ? tm.tm_hour * 60 + tm.tm_min : 0;

    std::vector<Event> list = upcoming_events(todays_events(time_ok, tm), time_ok, now_min);
    int shown = std::min<int>((int)list.size(), 3);

    screen.fillSprite(0x1064);
    for (int i = 0; i < shown; i++) {
        draw_sprite(banner_sprite, 10, 36 + 54 * i);
    }
    draw_sprite(dots2_sprite, 105, 213);

    draw_text("Today's Schedule", 20, 20, TFT_GREY, 1);

    if (!have_events) {
        draw_text("Waiting for PC...", 20, 100, TFT_WHITE, 2);
    } else if (list.empty()) {
        draw_text("No events today", 20, 100, TFT_WHITE, 2);
    }

    if ((int)list.size() > shown) {
        char more[16];
        snprintf(more, sizeof(more), "+%d more", (int)list.size() - shown);
        draw_text(more, 200, 20, TFT_GREY, 1);
    }

    for (int i = 0; i < shown; i++) {
        int by = 36 + 54 * i;
        char tstr[12];
        event_time_str(list[i], tstr, sizeof(tstr));
        draw_text(tstr, 30, by + 17, TFT_AQUAMARINE, 1);
        draw_text_fit(list[i].title, 100, by + 7, TFT_WHITE, 2, 165);
    }

    screen.pushSprite(0, 0);
}

// ---------------------------------------------------------------------------
// WiFi
// ---------------------------------------------------------------------------
static void show_status(const char* line1, const char* line2 = nullptr) {
    tft.fillScreen(TFT_BLACK);
    tft.setFont(&fonts::Font2);
    tft.setTextSize(1);
    tft.setTextColor(TFT_WHITE);
    tft.drawString(line1, 20, 100);
    if (line2) tft.drawString(line2, 20, 120);
}

static const char* wifi_status_name(wl_status_t s) {
    switch (s) {
        case WL_NO_SSID_AVAIL:   return "SSID not found";
        case WL_CONNECT_FAILED:  return "Rejected (password?)";
        case WL_CONNECTION_LOST: return "Connection lost";
        case WL_DISCONNECTED:    return "Disconnected";
        case WL_IDLE_STATUS:     return "Idle";
        default:                 return "Unknown";
    }
}

static const char* auth_name(wifi_auth_mode_t a) {
    switch (a) {
        case WIFI_AUTH_OPEN:          return "open";
        case WIFI_AUTH_WPA2_PSK:      return "WPA2";
        case WIFI_AUTH_WPA_WPA2_PSK:  return "WPA/WPA2";
        case WIFI_AUTH_WPA3_PSK:      return "WPA3 only";
        case WIFI_AUTH_WPA2_WPA3_PSK: return "WPA2/WPA3";
        default:                      return "other/enterprise";
    }
}

// List what the ESP32 can actually see, and say whether our network is in it.
static void scan_for_ssid() {
    int n = WiFi.scanNetworks();
    Serial.printf("Scan found %d networks:\n", n);

    int found = -1;
    for (int i = 0; i < n; i++) {
        Serial.printf("  %-32s ch%-2d %4ddBm  %s\n", WiFi.SSID(i).c_str(), (int)WiFi.channel(i),
                      (int)WiFi.RSSI(i), auth_name(WiFi.encryptionType(i)));
        if (WiFi.SSID(i) == WIFI_SSID) found = i;
    }

    if (found < 0) {
        Serial.printf("'%s' is NOT visible (2.4 GHz only, check the name)\n", WIFI_SSID);
        show_status("Network not visible!", "2.4 GHz only - check name");
    } else {
        char info[48];
        snprintf(info, sizeof(info), "ch%d  %ddBm  %s", (int)WiFi.channel(found),
                 (int)WiFi.RSSI(found), auth_name(WiFi.encryptionType(found)));
        Serial.printf("Found '%s': %s\n", WIFI_SSID, info);
        show_status("Network found:", info);
    }
    WiFi.scanDelete();
    delay(3000);
}

static void connect_wifi() {
    show_status("Scanning for WiFi...");
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.disconnect(true);
    delay(100);

    scan_for_ssid();

    for (int attempt = 1; ; attempt++) {
        char title[40];
        snprintf(title, sizeof(title), "Connecting (try %d)...", attempt);

        WiFi.mode(WIFI_STA);
        WiFi.setSleep(false);   // modem sleep can drop UDP packets
        // Some boards can't join at full power; alternate between full and reduced.
        WiFi.setTxPower(attempt % 2 == 0 ? WIFI_POWER_8_5dBm : WIFI_POWER_19_5dBm);
        WiFi.begin(WIFI_SSID, WIFI_PASS);

        uint32_t start = millis();
        while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) {
            wl_status_t st = WiFi.status();
            show_status(title, wifi_status_name(st));
            Serial.printf("%s: status %d (%s)\n", title, (int)st, wifi_status_name(st));
            delay(1000);
        }
        if (WiFi.status() == WL_CONNECTED) break;

        WiFi.disconnect(true);
        delay(200);
    }

    String ip = WiFi.localIP().toString();
    Serial.print("IP address: ");
    Serial.println(ip);

    char line2[40];
    snprintf(line2, sizeof(line2), "%s  port %u", ip.c_str(), UDP_PORT);
    show_status("Connected! Enter in main.py:", line2);
    delay(4000);
}

// ---------------------------------------------------------------------------
// Arduino entry points
// ---------------------------------------------------------------------------
void setup() {
    Serial.begin(115200);
    Serial.println("Hello now xiao esp32s3 seeed");

    tft.init();
    tft.setRotation(0);
    tft.setBrightness(255);
    tft.setRotation(1);

    init_sprites();
    connect_wifi();

    strlcpy(ntp_gateway, WiFi.gatewayIP().toString().c_str(), sizeof(ntp_gateway));
    sntp_set_time_sync_notification_cb(on_ntp_sync);
    configTzTime(TZ_INFO, "pool.ntp.org", "time.google.com", ntp_gateway);
    udp.begin(UDP_PORT);
    Serial.printf("Listening on UDP port %u\n", UDP_PORT);
}

void loop() {
    static uint32_t last_switch = 0;
    static uint32_t last_wifi_check = 0;
    static int      last_minute = -1;
    static uint32_t last_advice_tick = 0;

    // 1. Receive data from the host computer
    poll_udp();

    if (host_epoch > 0) {
        if (!ntp_synced) {
            struct timeval tv = { (time_t)host_epoch, 0 };
            settimeofday(&tv, nullptr);
            Serial.printf("NTP not available: clock set from host (%ld)\n", host_epoch);
        }
        host_epoch = 0;
    }

    // 2. Keep WiFi alive
    if (millis() - last_wifi_check > 10000) {
        last_wifi_check = millis();
        if (WiFi.status() != WL_CONNECTED) WiFi.reconnect();
    }

    // 3. Redraw, but only once packets have stopped arriving (drawing blocks
    //    for ~50 ms, long enough for the UDP receive queue to overflow).
    if (millis() - last_rx_ms >= SETTLE_MS) {
        bool redraw = dirty;

        if (millis() - last_switch >= SCREEN_SWITCH_MS) {
            last_switch = millis();
            show_weather = !show_weather;
            redraw = true;
        }

        struct tm tm;
        if (getLocalTime(&tm, 0) && tm.tm_min != last_minute) {
            last_minute = tm.tm_min;    // clock changed (also catches midnight rollover)
            redraw = true;
        }

        if (show_weather) {             // flip to the next page of long advice
            uint32_t tick = millis() / ADVICE_PAGE_MS;
            if (tick != last_advice_tick) {
                last_advice_tick = tick;
                redraw = true;
            }
        }

        if (redraw) {
            dirty = false;
            if (show_weather) draw_weather();
            else              draw_schedule();
        }
    }

    delay(1);
}
