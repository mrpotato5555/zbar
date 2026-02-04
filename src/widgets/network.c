#include "widgets/network.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static NetworkStatus status = NETWORK_DISCONNECTED;
static int signal_strength = 0;

int network_init(void) {
  network_update();
  return 0;
}

void network_update(void) {
  FILE *fp = fopen("/proc/net/wireless", "r");
  if (fp) {
    char buf[256];
    if (fgets(buf, sizeof(buf), fp) && fgets(buf, sizeof(buf), fp) &&
        fgets(buf, sizeof(buf), fp)) {
      status = NETWORK_WIFI_GOOD;
    }
    fclose(fp);
  } else {
    status = NETWORK_ETHERNET;
  }
}

int network_get_width(void) { return 30; }

void network_draw(ZbarRender *r, int x, int y, int height) {
  int cx = x + 15;
  int cy = y + height / 2;

  int bars = 0;
  if (status == NETWORK_ETHERNET)
    bars = 4;
  else if (status >= NETWORK_WIFI_EXCELLENT)
    bars = 4;
  else if (status >= NETWORK_WIFI_GOOD)
    bars = 3;
  else if (status >= NETWORK_WIFI_WEAK)
    bars = 2;
  else if (status != NETWORK_DISCONNECTED)
    bars = 1;

  for (int i = 0; i < 4; i++) {
    int h = 3 * (i + 1);
    uint32_t col = (i < bars) ? 0xFFFFFFFF : 0xFF444444;

    int bx = cx - 8 + (i * 5);
    int by = cy + 6 - h;

    render_rect(r, bx, by, 3, h, col);
  }
}

NetworkStatus network_get_status(void) { return status; }
int network_get_signal(void) { return signal_strength; }
const char *network_get_interface(void) { return "wlan0"; }
