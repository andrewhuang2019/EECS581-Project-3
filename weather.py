"""Retrieve today's forecast from Open-Meteo (no API key required)."""

import argparse
import json
from datetime import datetime

import requests


API_URL = "https://api.open-meteo.com/v1/forecast"


def get_weather_message(weather_code, temperature_f, uv_index_max, rain_chance_percent):
    """Build short advice from today's forecast and current temperature.

    UV >= 6 and precipitation probability >= 50 are display rules.
    Multiple tips can appear together so rain does not hide UV advice.
    """
    tips = []
    if weather_code in (95, 96, 99):
        tips.append("Thunderstorms expected. Plan indoor activities.")
    elif weather_code in (56, 57, 66, 67):
        tips.append("Freezing rain expected. Watch for ice.")
    elif weather_code in (71, 73, 75, 77, 85, 86):
        tips.append("Snow expected. Wear warm layers and watch your step.")
    elif weather_code in (51, 53, 55, 61, 63, 65, 80, 81, 82):
        tips.append("Rain expected. Take an umbrella.")
    elif rain_chance_percent >= 50:
        tips.append("Precipitation is possible. Bring a waterproof layer.")
    elif weather_code in (45, 48):
        tips.append("Fog expected. Allow extra travel time.")

    if uv_index_max >= 6:
        tips.append("High UV today. Wear sunscreen.")
    if temperature_f <= 32:
        tips.append("It is freezing outside. Bundle up.")
    elif temperature_f < 50:
        tips.append("It is chilly outside. Take a jacket.")
    elif temperature_f >= 90:
        tips.append("It is hot outside. Bring water and stay cool.")
    return " ".join(tips) or "Have a great day!"


def get_today_forecast(latitude=38.9717, longitude=-95.2353):
    """Return today's forecast for a location, defaulting to Lawrence, KS.

    'Today' uses the location's time zone, not the computer's time zone.
    Temperatures are Fahrenheit; precipitation probability is a percentage.
    temperature_f is the current temperature. date (YYYY-MM-DD) and time
    (HH:MM, 24-hour) identify the API reading in the returned timezone, not a
    live clock. message contains display-ready advice for today.
    weather_code is Open-Meteo's WMO condition code (see README).
    Raises ValueError for invalid coordinates and RuntimeError if the request
    fails or the API returns incomplete data. No request occurs on import.
    """
    if not -90 <= latitude <= 90 or not -180 <= longitude <= 180:
        raise ValueError("Latitude must be -90 to 90; longitude must be -180 to 180.")

    try:
        response = requests.get(
            API_URL,
            params={
                "latitude": latitude,
                "longitude": longitude,
                "current": "temperature_2m,weather_code",
                "daily": (
                    "weather_code,temperature_2m_max,temperature_2m_min,"
                    "precipitation_probability_max,uv_index_max"
                ),
                "temperature_unit": "fahrenheit",
                "timezone": "auto",
                "forecast_days": 1,
            },
            timeout=10,
        )
        response.raise_for_status()
    except requests.RequestException as exc:
        raise RuntimeError("Could not connect to the weather API: " + str(exc)) from exc

    try:
        data = response.json()
        daily = data["daily"]
        current = data["current"]
        reading_time = datetime.fromisoformat(current["time"])
        forecast = {
            "date": reading_time.date().isoformat(),
            "time": reading_time.strftime("%H:%M"),
            "temperature_f": current["temperature_2m"],
            "current_weather_code": current["weather_code"],
            "timezone": data["timezone"],
            "high_f": daily["temperature_2m_max"][0],
            "low_f": daily["temperature_2m_min"][0],
            "rain_chance_percent": daily["precipitation_probability_max"][0],
            "weather_code": daily["weather_code"][0],
            "uv_index_max": daily["uv_index_max"][0],
        }
        if any(value is None for value in forecast.values()):
            raise ValueError("Missing forecast value")
        # Prioritize storms, ice, then snow when current and daily codes differ.
        # WMO codes are categories, not a numeric severity scale.
        codes = (forecast["weather_code"], forecast["current_weather_code"])
        advice_code = codes[0]
        for group in ((95, 96, 99), (56, 57, 66, 67), (71, 73, 75, 77, 85, 86),
                      (51, 53, 55, 61, 63, 65, 80, 81, 82), (45, 48)):
            matching_codes = [code for code in codes if code in group]
            if matching_codes:
                advice_code = matching_codes[0]
                break
        forecast["message"] = get_weather_message(
            advice_code, forecast["temperature_f"], forecast["uv_index_max"],
            forecast["rain_chance_percent"],
        )
        return forecast
    except (ValueError, KeyError, IndexError, TypeError) as exc:
        raise RuntimeError("The weather API returned an invalid or incomplete forecast.") from exc


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--latitude", type=float, default=38.9717)
    parser.add_argument("--longitude", type=float, default=-95.2353)
    args = parser.parse_args()
    try:
        forecast = get_today_forecast(args.latitude, args.longitude)
    except (ValueError, RuntimeError) as exc:
        parser.exit(1, f"Weather error: {exc}\n")
    print(json.dumps(forecast, indent=2))


if __name__ == "__main__":
    main()
