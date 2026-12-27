// Each app or its simulator does these.
#pragma once
void platform_tick(void);               // one short buzz under the finger, unless the app has it off
void platform_switch_app(int app);      // restarts into it; returns only if it is not installed
void platform_battery(void);            // reads the gauge again
