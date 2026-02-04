#ifndef ZBAR_WIDGETS_BATTERY_H
#define ZBAR_WIDGETS_BATTERY_H

#include "render.h"

typedef enum {
  BATTERY_DISCHARGING = 0,
  BATTERY_CHARGING = 1,
  BATTERY_FULL = 2
} BatteryState;

// Initialize battery monitor
int battery_init(void);

// Update status
void battery_update(void);

// Get width for rendering
int battery_get_width(void);

// Draw battery
void battery_draw(ZbarRender *r, int x, int y, int height);

// Getters
int battery_get_percent(void);
BatteryState battery_get_state(void);

#endif
