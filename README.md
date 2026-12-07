# Morning Update Screen

## Project Overview

The Morning Update Screen is an EECS 581 final project intended to show weather,
calendar events, and class schedule information on an LCD. A Python application
retrieves and prepares the information on a host computer; embedded C++ graphics
code drives the display.

## Architecture

| Component | Responsibility and current state |
| --- | --- |
| `main.py` | Entry point: requests weather, initializes Google Calendar access, runs a sample weekly-event creation, and prints upcoming events. |
| `weather.py` | Calls Open-Meteo, extracts current conditions and today's forecast, and generates short clothing/activity advice. |
| `google_api.py` | Handles OAuth, reads the primary calendar, and provides single-event and weekly-event creation methods. |
| `schedule.py` | Standalone Tkinter editor with class entry, overlap warnings, and a weekly preview; reads and writes `schedule.json`. |
| `network.py` | Creates an IPv4 UDP socket. On this branch, `run()` is a placeholder; serialization and sending are not implemented. |
| `image_test.cpp` | LovyanGFX graphics prototype for a 240 × 280 ST7789 LCD over SPI, with PWM backlight control. Displays a test sprite rather than API data. The referenced `test` image asset is not defined in this file. |
| `test_weather.py` | Mocked tests for forecast fields, advice thresholds, and invalid-data/network errors. |

### Whole-project flow

Solid arrows show existing calls or data paths. Dashed arrows show the intended
integration needed to deliver the full morning update to the LCD.

```mermaid
flowchart TD
    Main["main.py: start morning update"] --> Weather["weather.py"]
    Meteo["Open-Meteo API"] -->|"HTTPS response: current + daily weather"| Weather
    Weather -->|"Forecast dictionary + advice"| Console["Console output"]
    Main --> Calendar["google_api.py: GoogleAPI"]
    Auth["credentials.json + token.json / browser login"] --> Calendar
    Calendar -->|"Calendar requests; sample event creation"| Google["Google Calendar API"]
    Google -->|"Event objects"| Calendar
    Calendar -->|"Upcoming event start + title"| Console
    User["User enters classes"] --> Editor["schedule.py: Tkinter editor"]
    Editor -->|"Save"| File["schedule.json"]
    File -->|"Load"| Editor
    Weather -.-> Update["Planned: assemble morning update"]
    Calendar -.-> Update
    File -.-> Update
    Update -.-> Network["network.py: UDP transport scaffold"]
    Network -.-> Receiver["Planned: device receiver + data parser"]
    Receiver -.-> Layout["Planned: weather / events / schedule layout"]
    Layout -.-> LCD["240 x 280 ST7789 LCD"]
    Test["image_test.cpp: LovyanGFX test sprite"] -->|"SPI graphics prototype"| LCD
```

The intended runtime is: retrieve weather and calendar data, select the day's
classes, format a combined update, send it to the display device, and draw the
information on the LCD.

## Data Sources and Storage

| Data | Source / representation | Lifetime or destination |
| --- | --- | --- |
| Weather | Open-Meteo JSON response, normalized to a Python dictionary by `get_today_forecast()` | In memory; currently printed by `main.py`, with no local cache. |
| Calendar | Google Calendar v3 event objects from the user's primary calendar | In memory; currently printed. Event-creation methods write to Google Calendar. |
| Classes | Local JSON array containing `name`, `days`, `start`, and `end` | Persisted in `schedule.json` by the schedule editor. No automatic calendar synchronization is implemented. |
| OAuth client configuration | `credentials.json` supplied for the Google login flow | Local file read by `GoogleAPI`. |
| OAuth authorization | `token.json`, loaded/refreshed or generated after browser authorization | Local file written by `GoogleAPI` for later sessions. |
| Display data | Test image referenced as `test` in the C++ prototype | Intended API-driven display payload is not implemented yet. |

Weather retrieval uses `https://api.open-meteo.com/v1/forecast`, requires no API
key, and has a 10-second request timeout. The default coordinates are Lawrence,
Kansas (`38.9717`, `-95.2353`); the request asks for Fahrenheit, one forecast day,
and the location's automatic time zone. The field contract is documented below.

### Calendar data

`get_events(max_results=10)` requests upcoming events from the current UTC time,
expands recurring events, and orders results by start time.
`get_events_for_day(day=None, timezone="America/Chicago")` instead requests the
local midnight-to-midnight window for a day, defaulting to today. It is available
for the morning view but is not called by this branch's `main.py`. Neither method
currently follows pagination tokens.

| Field | Representation / use |
| --- | --- |
| `summary` | Event title; console printing substitutes `(no title)` if absent. |
| `description` | Optional event description accepted by the creation helper. |
| `start.dateTime`, `end.dateTime` | Timed-event timestamps. Creation also supplies `timeZone`, defaulting to `America/Chicago`. |
| `start.date`, `end.date` | Date fields for all-day events; the print helper falls back to `start.date`. |
| `recurrence` | Recurrence-rule list; `create_weekly_event()` supplies `RRULE:FREQ=WEEKLY`. |

Google authentication uses the Calendar scope configured in `google_api.py`,
which supports both reading and creating events. Run commands from the repository
directory so the relative credential and schedule paths resolve correctly.
Keep OAuth credentials and tokens out of version control; the current `.gitignore`
does not explicitly exclude `credentials.json` or `token.json`.

### Class schedule data

Run `python3 schedule.py` to open the editor. It stores a JSON array like this:

```json
[
  {
    "name": "EECS 581",
    "days": ["Tue", "Thu"],
    "start": "16:00",
    "end": "18:00"
  }
]
```

Days use `Mon` through `Sun`; saved times use 24-hour `HH:MM`. The editor requires
a name, at least one day, and an end time after the start time. Schedule entries
have no date or time-zone field, so the eventual morning-view integration must
interpret them in a chosen local time zone and select the matching weekday.

### Current execution and error handling

`main.py` fetches weather once and prints `Weather unavailable` if retrieval
raises `RuntimeError`, then attempts the calendar flow. Calendar exceptions are
caught and printed. There is no automatic refresh loop or fallback cache.
The weather time zone follows the requested location, while calendar helpers
default to `America/Chicago`; these must be aligned when displaying another
location's morning update.

**Running `main.py` currently attempts to create a sample weekly calendar event.**
For a weather-only check without calendar side effects, use `python3 weather.py`.
The intended LCD view still needs data formatting, text wrapping, empty-calendar
and unavailable-data states, and a live clock if desired.


## Weather Data Breakdown

Install dependencies with `python3 -m pip install -r requirements.txt`.
Use the existing function; `main.py` already calls it:

```python
from weather import get_today_forecast

weather = get_today_forecast()  # Defaults to Lawrence, KS; accepts lat, lon.
temperature_label = f"{weather['temperature_f']:.0f} °F"
date_label = weather["date"]
time_label = weather["time"]
advice_label = weather["message"]
```

| Field | Meaning |
| --- | --- |
| `temperature_f` | Current modeled temperature as a number in Fahrenheit |
| `date` | Weather reading's local date, `YYYY-MM-DD` |
| `time` | Weather reading's local time, `HH:MM` in 24-hour format |
| `timezone` | Location's time zone, e.g. `America/Chicago` |
| `message` | Text to display, e.g. `Rain expected. Take an umbrella.` |
| `high_f`, `low_f` | Today's forecast high and low in Fahrenheit |
| `rain_chance_percent` | Today's maximum precipitation probability (includes snow) |
| `weather_code`, `current_weather_code` | Daily and current WMO condition codes |
| `uv_index_max` | Today's forecast maximum UV index |

Date/time describe the API reading, which can lag the clock; the graphics code
should maintain its own live clock if needed. Messages use current temperature
and today's weather/UV forecast. Tips can be combined, so allow text wrapping.
Display rules: UV at least 6 adds sunscreen advice; precipitation probability
at least 50% adds a waterproof-layer tip when no specific precipitation is
forecast. Temperature tips apply at 32 F or below, below 50 F, and 90 F or above.
Other messages cover storms, freezing rain, snow, rain, and fog.

The function raises `RuntimeError` for connection or incomplete-data errors and
`ValueError` for invalid coordinates. The graphics code can show an unavailable
state when an error occurs. Run `python3 weather.py` to inspect the returned JSON
without starting the calendar integration. Run tests with
`python3 -m unittest test_weather.py`.

Data and API documentation: [Open-Meteo](https://open-meteo.com/en/docs).
Include [Open-Meteo](https://open-meteo.com/) attribution in the final display.


## Person Hours: Estimate vs. Actual
How it is measured: estimate how long a task would take in person hours based on estimated workload and then whoever had said task would record how many actual hours the task took.

### John Rader: 
- Estimation: 15 hours 
- Actual: 13 hours

### Peter Barybin: 
- Estimation: 15 hours 
- Actual: 10 hours

### Cooper Wright:
- Estimation: 7 hours
- Actual: 6 hours

### Andrew Huang:
- Estimation: 7 hours
- Actual: 7.5 hours

### Emily Farley:
- Estimation: 12 hours
- Actual: 8.5 hours

### Evan Noeth:
- Estimation: 7 hours
- Actual: 6 hours

### Sina Asheghalishahi:
- Estimation: 7 hours
- Actual: 6 hours


