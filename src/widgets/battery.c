#include "widgets/battery.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int percentage = 100;
static BatteryState state = BATTERY_FULL;

int battery_init(void) {
  battery_update();
  return 0;
}

void battery_update(void) {
  const char *bats[] = {"BAT0", "BAT1", NULL};
  char path[256];

  for (int i = 0; bats[i]; i++) {
    snprintf(path, sizeof(path), "/sys/class/power_supply/%s/capacity",
             bats[i]);
    FILE *fp = fopen(path, "r");
    if (fp) {
      fscanf(fp, "%d", &percentage);
      fclose(fp);

      snprintf(path, sizeof(path), "/sys/class/power_supply/%s/status",
               bats[i]);
      fp = fopen(path, "r");
      if (fp) {
        char buf[32];
        fscanf(fp, "%s", buf);
        if (strcmp(buf, "Charging") == 0)
          state = BATTERY_CHARGING;
        else if (strcmp(buf, "Discharging") == 0)
          state = BATTERY_DISCHARGING;
        else if (strcmp(buf, "Full") == 0)
          state = BATTERY_FULL;
        fclose(fp);
      }
      return;
    }
  }
}

int battery_get_width(void) { return 40; }

void battery_draw(ZbarRender *r, int x, int y, int height) {
  int cx = x + 20;
  int cy = y + height / 2;

  render_rect_outline(r, cx - 12, cy - 6, 20, 12, 0xFFFFFFFF, 1);

  render_rect(r, cx + 8, cy - 3, 2, 6, 0xFFFFFFFF);

  int w = 18 * percentage / 100;
  if (w < 1)
    w = 1;
  if (w > 18)
    w = 18;

  uint32_t color = 0xFFFFFFFF;
  if (state == BATTERY_CHARGING) {
    color = 0xFF55FF55;
  } else if (percentage < 20) {
    color = 0xFFFF5555;
  }

  render_rect(r, cx - 11, cy - 5, w, 10, color);
}

int battery_get_percent(void) { return percentage; }
BatteryState battery_get_state(void) { return state; }
