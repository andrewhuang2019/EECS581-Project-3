from weather import get_today_forecast
from google_api import GoogleAPI
from network import Network
import ipaddress 
import json

def main():
    try:
        forecast = get_today_forecast()
        print(forecast)  # replace with LCD output later
    except RuntimeError as error:
        print(f"Weather unavailable: {error}")

    api = GoogleAPI()
    counter = True
    for event in api.get_events():
        if counter: 
            with open("example.json", "w") as f:
                json.dump(event, f, indent=2, ensure_ascii=False)
            counter = False

    while True:
        raw_ip = input("Please input an IP address: ").strip()
        try:
            ip_obj = ipaddress.ip_address(raw_ip)
            print(f"Valid IPv{ip_obj.version} address: {ip_obj}")

            valid_ip = str(ip_obj)
            break;
        except ValueError:
            print("Invalid address. Please try again. ")

    while True:
        try:
            port = input("Please input a port number: ")
            break;
        except ValueError: 
            print("Invalid input. Please enter a whole number.")

    while True:
        try:
            run = input("Do you want to send the data? [Y/N]: ")
            if (run == "Y"):
                api = GoogleAPI()
                network = Network(valid_ip, port) # placeholder port/IP for now 
                network.set_google_api_obj(api)
                network.send_google_api_events_for_day()
                break;
        except Exception as e:
            print(f"Error {e} occurred, restart the program")
        
    '''
    try:
        api = GoogleAPI()
        event = api.create_event(
            "Test event from Python",
            "2026-11-24T10:00:00",
            "2026-11-24T11:00:00",
            timezone="America/Chicago",
        )
        print("Created:", event.get("htmlLink"))
        weekly_event = api.create_weekly_event(
            "Test weekly event",
            "2026-11-24T7:00:00",
            "2026-11-24T8:00:00",
            timezone="America/Chicago",
        )
        print("Created:", weekly_event.get("htmlLink"))
        api.print_events(api.get_events())
    except Exception as e: 
        print(f"A generic error occurred: {e}")
    '''

if __name__ == "__main__":
    main()

