# import asyncio
import json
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
        description = event.get("description")
        start       = event["start"].get("dateTime", e["start"].get("date"))
        end         = event["end"].get("dateTime", e["end"].get("date"))
        timezone    = event["start"].get("timeZone")
        recurrence  = event.get("recurrence")
        
        cmd = {"summary": summary, 
               "description": description, 
               "start": start,
               "end": end,
               "timezeone": timezone,
               "recurrence": recurrence}
        self.sock.sendto(json.dumps(cmd).encode(), self.addr)

    def send_all_events(self):
        for event in self.google_api.get_events():
            self.send_event(event)

    def send_events_for_day(self):
        for event in self.google_api.get_events_for_day():
            self.send_event(event)
