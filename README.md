# Morning Update Screen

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
