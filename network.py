# import asyncio
import json
import time
import socket 
from google_api import GoogleAPI

class Network:
    def __init__(self, address, port):
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.addr = (address, port)

    def set_google_api_obj(self, api : GoogleAPI):
        self.google_api = api

    def send_event(self, event):

        summary = event.get("summary")
        start       = event["start"].get("dateTime", event["start"].get("date"))
        end         = event["end"].get("dateTime", event["end"].get("date"))
        
        cmd = {"summary": summary, 
               "start": start,
               "end": end}

        self.sock.sendto(json.dumps(cmd).encode(), self.addr)
        time.sleep(0.05)

    def send_all_google_api_events(self):
        for event in self.google_api.get_events():
            self.send_event(event)

    def send_google_api_events_for_day(self):
        self.sock.sendto(b"%d" % time.time(), self.addr)
        for event in self.google_api.get_events_for_day():
            self.send_event(event)
