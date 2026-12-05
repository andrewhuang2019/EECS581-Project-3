import unittest
from unittest.mock import Mock, patch

import requests

from weather import get_today_forecast, get_weather_message


class WeatherTests(unittest.TestCase):
    def test_display_fields_use_api_local_time_and_current_temperature(self):
        payload = {
            "timezone": "Asia/Tokyo",
            "current": {"time": "2026-12-06T00:15", "temperature_2m": 72.5,
                        "weather_code": 61},
            "daily": {"time": ["2026-12-06"], "temperature_2m_max": [80],
                      "temperature_2m_min": [60], "weather_code": [95],
                      "precipitation_probability_max": [90], "uv_index_max": [7]},
        }
        response = Mock()
        response.json.return_value = payload
        with patch("weather.requests.get", return_value=response) as request:
            result = get_today_forecast(35.7, 139.7)
        self.assertEqual(result["temperature_f"], 72.5)
        self.assertEqual(result["date"], "2026-12-06")
        self.assertEqual(result["time"], "00:15")
        self.assertEqual(result["timezone"], "Asia/Tokyo")
        self.assertIn("Thunderstorms", result["message"])
        self.assertIn("sunscreen", result["message"])
        self.assertEqual(request.call_args.kwargs["params"]["temperature_unit"], "fahrenheit")
        self.assertEqual(request.call_args.kwargs["params"]["timezone"], "auto")

    def test_advice_and_thresholds(self):
        cases = [
            ((61, 70, 7, 80), "umbrella"),
            ((0, 70, 6, 0), "sunscreen"),
            ((71, 30, 0, 90), "Snow"),
            ((66, 32, 0, 90), "ice"),
            ((45, 60, 0, 0), "Fog"),
            ((0, 49, 0, 0), "jacket"),
            ((0, 90, 0, 0), "water"),
            ((0, 70, 0, 50), "waterproof"),
            ((0, 70, 5.9, 49), "Have a great day!"),
        ]
        for args, expected in cases:
            with self.subTest(args=args):
                self.assertIn(expected, get_weather_message(*args))

    def test_missing_data_and_network_failure(self):
        response = Mock()
        response.json.return_value = {"daily": {}}
        with patch("weather.requests.get", return_value=response):
            with self.assertRaisesRegex(RuntimeError, "incomplete"):
                get_today_forecast()
        with patch("weather.requests.get", side_effect=requests.Timeout):
            with self.assertRaisesRegex(RuntimeError, "connect"):
                get_today_forecast()


if __name__ == "__main__":
    unittest.main()
