#!/usr/bin/env python3
"""Drives the simulator through each screen and checks what Home Assistant was asked. Run: make && ./test.py"""
import subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).parent
MAIN, SIDE, AC, TIMER = ('"entity_id":"%s"' % e for e in ("light.desk", "light.shelf", "climate.example", "timer.example_off"))
LIGHTS, AIRCON, BACK, POWER = "tap 200 150\n", "tap 150 370\n", "tap 54 48\n", "tap 426 48\n"
SETTINGS, HOME_APP, POCKET3 = "boot\n", "tap 240 155\nwait 100\n", "tap 240 270\nwait 100\n"
MODE, TIMERS = AIRCON + "tap 100 425\n", AIRCON + "tap 350 425\n"
OFF = "set A off|26|quiet|heat\n"
AC_OFF = [f'climate/set_hvac_mode {{{AC},"hvac_mode":"off"}}']
FRESH = "home\nnetwork 0\nnetwork 1\nwait 200\n"   # reads what `set` changed
DAY, NIGHT = "hour 14\n" + FRESH + SETTINGS, "hour 22\n" + FRESH + SETTINGS
CHANGED = DAY + "tap 460 170\ntap 300 306\ntap 240 426\n"

WAKES = "network 0\nnetwork 1\nwait 400\n"          # reads the home, and sends what waits

# name, script, the exact calls (each light has its own connection, so only the order within one counts), and what `view` must hold
TESTS = [
    ("home light power turns both off", "tap 388 150\nwait 400\n", [f"light/turn_off {{{MAIN}}}", f"light/turn_off {{{SIDE}}}"], ["light0 on=0", "light1 on=0"]),
    ("home light power turns off only the lit one", "set S off|0|-|0|0|0\n" + FRESH + "tap 388 150\nwait 400\n", [f"light/turn_off {{{MAIN}}}"], []),
    ("home offers Evening by day", "hour 14\nset M off|0|-|0|0|0\nset S off|0|-|0|0|0\n" + FRESH + "tap 350 210\nwait 400\n",
     [f'light/turn_on {{{e},"brightness":138,"color_temp_kelvin":2267}}' for e in (MAIN, SIDE)], []),
    ("home offers Daylight by day", "hour 14\n" + FRESH + "tap 120 210\nwait 1800\n", [f'light/turn_on {{{MAIN},"brightness":255,"hs_color":[180,0]}}', f"light/turn_off {{{SIDE}}}"], []),
    ("home offers Night Light at night", "hour 22\n" + FRESH + "tap 120 210\nwait 400\n", [f'light/turn_on {{{e},"brightness":5,"hs_color":[21,100]}}' for e in (MAIN, SIDE)], []),
    ("home offers Red before seven", "hour 6\n" + FRESH + "tap 350 210\nwait 400\n", [f'light/turn_on {{{e},"brightness":5,"hs_color":[0,100]}}' for e in (MAIN, SIDE)], []),
    ("home offers Day by day", "hour 7\n" + FRESH + "tap 120 428\nwait 1300\n", [f'climate/set_temperature {{{AC},"temperature":25,"hvac_mode":"heat_cool"}}'], []),
    ("home offers Sleep at night", "hour 21\n" + FRESH + "tap 120 428\nwait 1500\n",
     [f'climate/set_fan_mode {{{AC},"fan_mode":"low"}}', f'climate/set_temperature {{{AC},"temperature":23,"hvac_mode":"heat_cool"}}'], []),
    ("home offers Heat", "tap 350 428\nwait 1300\n", [f'climate/set_temperature {{{AC},"temperature":24,"hvac_mode":"heat"}}'], ["ac mode=1"]),
    ("home aircon power is one signal", "tap 388 370\nwait 400\n", [f'climate/set_hvac_mode {{{AC},"hvac_mode":"off"}}'], ["ac mode=0"]),
    ("aircon turns back on in its last mode", OFF + FRESH + "tap 388 370\nwait 400\n", [f'climate/set_temperature {{{AC},"temperature":26,"hvac_mode":"heat"}}'], ["ac mode=1"]),
    ("Daylight is the main light alone", LIGHTS + "tap 120 160\nwait 1800\n", [f'light/turn_on {{{MAIN},"brightness":255,"hs_color":[180,0]}}', f"light/turn_off {{{SIDE}}}"], ["light1 on=0"]),
    ("Evening lights both", "set M off|0|-|0|0|0\nset S off|0|-|0|0|0\n" + FRESH + LIGHTS + "tap 350 160\nwait 400\n",
     [f'light/turn_on {{{e},"brightness":138,"color_temp_kelvin":2267}}' for e in (MAIN, SIDE)], []),
    ("Night Light", LIGHTS + "tap 120 300\nwait 400\n", [f'light/turn_on {{{e},"brightness":5,"hs_color":[21,100]}}' for e in (MAIN, SIDE)], []),
    ("Red", LIGHTS + "tap 350 300\nwait 400\n", [f'light/turn_on {{{e},"brightness":5,"hs_color":[0,100]}}' for e in (MAIN, SIDE)], []),
    ("side light brightness, by tap", LIGHTS + "tap 350 425\ntap 460 170\nwait 400\n", [f'light/turn_on {{{SIDE},"brightness":255}}'], ["light1 on=1 bri=255"]),
    ("warmth", LIGHTS + "tap 350 425\ntap 460 300\nwait 400\n", [f'light/turn_on {{{SIDE},"color_temp_kelvin":6500}}'], []),
    ("colour", LIGHTS + "tap 350 425\ntap 240 420\nwait 400\n", [f'light/turn_on {{{SIDE},"hs_color":[180,100]}}'], ["colored=1"]),
    ("a colour then a warmth sends the last alone", LIGHTS + "tap 350 425\ndelay 300\ntap 460 170\ntap 240 420\ntap 460 300\nwait 1500\n",
     [f'light/turn_on {{{SIDE},"brightness":255}}', f'light/turn_on {{{SIDE},"color_temp_kelvin":6500}}'], ["colored=0"]),
    ("quick steps go as one signal", AIRCON + "tap 420 174\ntap 420 174\ntap 420 174\nwait 1300\n", [f'climate/set_temperature {{{AC},"temperature":27}}'], ["temp=27"]),
    ("a step up and back sends nothing", AIRCON + "tap 420 174\ntap 76 174\nwait 1300\n", [], ["temp=24", "status=0"]),
    ("temperature stops at 30", "set A cool|29|quiet|cool\n" + FRESH + AIRCON + "tap 420 174\ntap 420 174\ntap 420 174\nwait 1300\n", [f'climate/set_temperature {{{AC},"temperature":30}}'], ["temp=30"]),
    ("Day", AIRCON + "tap 60 310\nwait 1300\n", [f'climate/set_temperature {{{AC},"temperature":25,"hvac_mode":"heat_cool"}}'], ["ac mode=3 temp=25 fan=1"]),
    ("Sleep sets the fan first", AIRCON + "tap 180 310\nwait 1500\n",
     [f'climate/set_fan_mode {{{AC},"fan_mode":"low"}}', f'climate/set_temperature {{{AC},"temperature":23,"hvac_mode":"heat_cool"}}'], ["ac mode=3 temp=23 fan=2"]),
    ("Heat", AIRCON + "tap 300 310\nwait 1300\n", [f'climate/set_temperature {{{AC},"temperature":24,"hvac_mode":"heat"}}'], ["ac mode=1"]),
    ("Heat again is sent again", "set A heat|24|quiet|heat\n" + FRESH + AIRCON + "tap 300 310\nwait 1300\n", [f'climate/set_temperature {{{AC},"temperature":24,"hvac_mode":"heat"}}'], ["status=0"]),
    ("Fan runs 15 minutes", AIRCON + "tap 420 310\nwait 1500\n",
     [f'timer/start {{{TIMER},"duration":"0:15:00"}}', f'climate/set_fan_mode {{{AC},"fan_mode":"low"}}', f'climate/set_temperature {{{AC},"temperature":24,"hvac_mode":"fan_only"}}'],
     ["ac mode=5", "timer=89"]),
    ("leaving Fan cancels its timer", "set A fan_only|24|low|fan_only\n" + FRESH + AIRCON + "tap 60 310\nwait 1300\n",
     [f"timer/cancel {{{TIMER}}}", f'climate/set_temperature {{{AC},"temperature":25,"hvac_mode":"heat_cool"}}'], ["timer=0"]),
    ("modes", MODE + "tap 420 160\nwait 1300\n", [f'climate/set_temperature {{{AC},"temperature":24,"hvac_mode":"dry"}}'], ["ac mode=4"]),
    ("fan speed", MODE + "tap 430 306\nwait 1300\n", [f'climate/set_fan_mode {{{AC},"fan_mode":"high"}}'], ["fan=4"]),
    ("Send Again", MODE + "tap 240 425\nwait 400\n", [f'climate/set_temperature {{{AC},"temperature":24,"hvac_mode":"cool"}}'], ["status=0"]),
    ("off timer", TIMERS + "tap 240 160\nwait 400\n", [f'timer/start {{{TIMER},"duration":"1:00:00"}}'], ["timer=3"]),
    ("off timer cancels", TIMERS + "tap 240 160\nwait 300\ntap 350 425\ntap 240 425\nwait 400\n", [f'timer/start {{{TIMER},"duration":"1:00:00"}}', f"timer/cancel {{{TIMER}}}"], ["timer=0"]),
    ("no off timer while off", OFF + FRESH + TIMERS + "tap 240 160\nwait 1300\n", [], ["timer=0"]),
    ("swipe back is no tap", LIGHTS + "press 60 160\nmove 100 160\nmove 160 160\nmove 230 160\nmove 300 160\nrelease\nwait 300\ntap 388 370\nwait 400\n", [f'climate/set_hvac_mode {{{AC},"hvac_mode":"off"}}'], []),
    ("a second tap goes by what the first one did", "delay 400\ntap 388 150\ntap 388 150\nwait 1500\n",
     [f"light/turn_{to} {{{e}}}" for e in (MAIN, SIDE) for to in ("off", "on")], ["light0 on=1", "light1 on=1"]),
    ("a slow light holds up nothing else and is asked once", "slow 20000\ntap 388 150\nwait 500\ntap 388 370\nwait 6500\n",
     [f"light/turn_off {{{MAIN}}}", f"light/turn_off {{{SIDE}}}", *AC_OFF], ["light0 on=0", "light1 on=0", "ac mode=0"]),
    ("a slow light still gets a second tap", "slow 25000\ntap 388 150\nwait 200\ntap 388 150\nwait 2500\n",
     [f"light/turn_{to} {{{e}}}" for e in (MAIN, SIDE) for to in ("off", "on")], ["light0 on=1", "light1 on=1"]),
    ("a Wi-Fi blip sends the aircon nothing twice", "delay 1500\ntap 388 370\nwait 300\nnetwork 0\nwait 200\nnetwork 1\nwait 4000\n", AC_OFF, ["ac mode=0", "status=0"]),
    ("a refusal undoes the light", "status 400\ntap 388 150\nwait 500\n", [], ["light0 on=1", "status=2"]),
    ("a refusal keeps the aircon for Send Again", "status 400\ntap 388 370\nwait 400\nstatus 200\nwait 3500\n" + MODE + "tap 240 425\nwait 400\n",
     [f'climate/set_hvac_mode {{{AC},"hvac_mode":"off"}}'], ["ac mode=0", "status=0"]),
    ("a busy Home Assistant is asked again", "status 503\ntap 388 370\nwait 700\nstatus 200\nwait 2500\n", [f'climate/set_hvac_mode {{{AC},"hvac_mode":"off"}}'], ["ac mode=0"]),
    ("a change waits for the network", "network 0\ntap 388 370\nwait 300\nnetwork 1\nwait 400\n", [f'climate/set_hvac_mode {{{AC},"hvac_mode":"off"}}'], ["ac mode=0"]),
    ("a timer is never started twice", TIMERS + "silent 1\ntap 240 160\nwait 700\nsilent 0\nwait 1500\n", [], ["timer_failed=1"]),
    ("too old is given up", "network 0\ntap 388 370\nwait 21500\nnetwork 1\nwait 600\n", [], ["ac mode=2", "status=2"]),
    ("an old change is not sent after a busy spell", "status 503\ntap 388 370\nwait 19000\nstatus 200\nwait 5000\n", [], ["ac mode=2"]),
    ("holding + stops where it was let go", AIRCON + "press 420 174\nwait 560\nrelease\nwait 1300\n", [f'climate/set_temperature {{{AC},"temperature":26}}'], ["temp=26"]),
    ("sleep undoes what was never sent", "status 503\ntap 388 150\nwait 100\npause\nstatus 200\nwait 600\n", [], ["light0 on=1", "light1 on=1", "status=0"]),
    ("a refused token says so", "status 401\n" + FRESH, [], ["link=3"]),
    ("the top of Home does not open Settings", "tap 240 22\nwait 100\ntap 388 370\nwait 400\n", AC_OFF, ["ac mode=0"]),
    ("BOOT opens Settings, from any page", AIRCON + "boot\ntap 240 426\n", [], ["buzz=0"]),
    ("BOOT opens Settings from the list", "hold\nboot\ntap 240 426\n", [], ["buzz=0"]),
    ("BOOT does nothing during Wi-Fi setup", "wifi\nboot\ntap 240 140\ntap 440 440\n", [], ["join Example with", "buzz=1"]),
    ("BOOT does nothing from the list during Wi-Fi setup", "wifi\nhold\nboot\n" + POCKET3, [], ["switch app 1"]),
    ("Settings: a drag dims the screen", DAY + "press 240 170\nmove 100 170\nmove 20 170\nrelease\n", [], ["brightness=5 off=15 buzz=1"]),
    ("Settings: brightest at the end", DAY + "press 240 170\nmove 470 170\nrelease\n", [], ["brightness=100 "]),
    ("Settings: lower still at night", NIGHT + "press 240 170\nmove 20 170\nrelease\n", [], ["brightness=1 "]),
    ("Settings last through the day", CHANGED + "hour 20\n" + FRESH, [], ["brightness=100 off=60 buzz=0"]),
    ("Settings go back to normal at nine", CHANGED + "hour 21\n" + FRESH, [], ["brightness=25 off=15 buzz=1"]),
    ("Settings go back to normal at seven", NIGHT + "tap 460 170\nhour 7\n" + FRESH, [], ["brightness=60 "]),
    ("Settings last past midnight", NIGHT + "tap 460 170\nhour 24\n" + FRESH, [], ["brightness=100 "]),
    ("dimmer from nine", "hour 21\n" + FRESH, [], ["brightness=25 "]),
    ("until midnight", "hour 23\n" + FRESH, [], ["brightness=25 "]),
    ("darkest from midnight", "hour 0\n" + FRESH, [], ["brightness=5 "]),
    ("darkest until seven", "hour 6\n" + FRESH, [], ["brightness=5 "]),
    ("bright from seven", "hour 7\n" + FRESH, [], ["brightness=60 "]),
    ("lights off by day stays bright", "hour 14\nset M off|0|-|0|0|0\nset S off|0|-|0|0|0\n" + FRESH, [], ["light0 on=0", "light1 on=0", "brightness=60 "]),
    ("Settings: screen off time and vibration", DAY + "tap 300 306\ntap 240 426\n", [], ["brightness=60 off=60 buzz=0"]),
    ("Settings goes back to Home", SETTINGS + BACK + "tap 388 370\nwait 400\n", AC_OFF, ["ac mode=0"]),
    ("holding BOOT lists the apps, and a tap switches", "hold\n" + POCKET3, [], ["switch app 1"]),
    ("the app that is open goes back to its page", AIRCON + "hold\n" + HOME_APP + "tap 420 174\nwait 1300\n", [f'climate/set_temperature {{{AC},"temperature":25}}'], ["temp=25"]),
    ("a swipe closes the list", AIRCON + "hold\npress 60 160\nmove 160 160\nmove 230 160\nmove 300 160\nrelease\nwait 300\ntap 420 174\nwait 1300\n", [f'climate/set_temperature {{{AC},"temperature":25}}'], ["temp=25"]),
    ("an app that is not installed leaves the list open", "hold\n" + POCKET3 + POCKET3, [], ["switch app 1\nswitch app 1"]),
    ("the list opens during Wi-Fi setup", "wifi\nhold\n" + POCKET3, [], ["switch app 1"]),
    ("the list goes back to the networks", "wifi\nhold\n" + HOME_APP + "tap 240 140\ntap 440 440\n", [], ["join Example with"]),
    ("the list goes back to the password", "wifi\nwait 50\ntap 240 140\nhold\n" + HOME_APP + "tap 440 440\n", [], ["join Example with"]),
    ("the list stays when the Wi-Fi joins", "wifi\nhold\nhome\n" + POCKET3, [], ["switch app 1"]),
    ("and then goes back to Home", "wifi\nhold\nhome\n" + HOME_APP + "tap 388 370\nwait 400\n", AC_OFF, ["ac mode=0"]),
    ("battery readings wait for 24, then go as one", "drain -100 690\n" + WAKES + "readings\ndrain -100 60\n" + WAKES + "readings\n", [],
     ["readings taken 0, waiting 23\n", "readings taken 24, waiting 1\n", '{"clock":', '"readings":[[0,1800000001,0,-100,3800,52,81,0,60,255],[1,1800000031,']),
    ("a long backlog goes in lots, one with each reading of the home", "drain -10 3000\n" + WAKES + "readings\n" + WAKES + WAKES + WAKES + WAKES + "readings\n", [], ["taken 24, waiting 76\n", "taken 96, waiting 4\n"]),
    ("readings that fail are kept, and sent again only after the next sleep", "refuse 503\ndrain -10 900\n" + WAKES + "readings\n" + WAKES + "readings\nrefuse 0\npause\nwait 400\nreadings\n", [],
     ["waiting 30\n{", "waiting 30\nreadings taken 24, waiting 6\n", "link=1"]),
    ("nor even then when the token may not", "refuse 401\ndrain -10 900\n" + WAKES + "readings\npause\nwait 400\nreadings\n", [], ["waiting 30\n{", "waiting 30\nlight0", "link=1"]),
    ("readings hold up no change", "drain -10 900\ndelay 300\nnetwork 0\nnetwork 1\nwait 450\ntap 388 370\nwait 1500\nreadings\n", AC_OFF, ["ac mode=0", "taken 24"]),
    ("a tap on the clock opens nothing", "hour 14\n" + FRESH + "tap 60 22\nwait 100\ntap 388 370\nwait 400\n", AC_OFF, ["ac mode=0"]),
    ("a change elsewhere shows", "set M off|0|-|0|0|0\nwait 10500\n", [], ["light0 on=0"]),
]
DRAG = LIGHTS + "tap 350 425\npress 20 170\n" + "".join(f"move {x} 170\n" for x in range(24, 460, 6)) + "release\nwait 700\n"


def simulate(script):
    out = subprocess.run([HERE / "build/sim", "0"], input=script + "calls\nview\n", capture_output=True, text=True, timeout=60)
    if out.returncode: return [], f"exit {out.returncode} {out.stderr}"
    said, rest = out.stdout.split("calls:\n")
    calls, view = rest.split("light0", 1)
    lane = lambda call: 0 if MAIN in call else 1 if SIDE in call else 2
    return sorted(calls.splitlines(), key=lane), said + "light0" + view


failed = subprocess.run([HERE / "build/battery"]).returncode
with ThreadPoolExecutor(40) as pool:
    results = list(pool.map(simulate, [t[1] for t in TESTS] + [DRAG]))
for (name, _, want, holds), (calls, view) in zip(TESTS, results):
    problems = ([f"calls {calls}\n    want  {want}"] if calls != want else []) + [f"no {h!r} in {view}" for h in holds if h not in view]
    failed += bool(problems)
    print("FAIL" if problems else "ok  ", name, *["\n    " + p for p in problems])
calls = results[-1][0]
ok = 3 <= len(calls) <= 12 and '"brightness":255' in calls[-1]
failed += not ok
print("ok  " if ok else "FAIL", f"a two-second drag sends {len(calls)} calls, the last one where the finger stopped")
print(f"{len(results) - failed} of {len(results)} passed")
sys.exit(bool(failed))
