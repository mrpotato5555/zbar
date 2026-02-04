#ifndef ZBAR_WIDGETS_NETWORK_H
#define ZBAR_WIDGETS_NETWORK_H

#include "render.h"

typedef enum {
  NETWORK_DISCONNECTED = 0,
  NETWORK_ETHERNET = 1,
  NETWORK_WIFI_WEAK = 2,
  NETWORK_WIFI_OK = 3,
  NETWORK_WIFI_GOOD = 4,
  NETWORK_WIFI_EXCELLENT = 5
} NetworkStatus;

// Init
int network_init(void);

// Update
void network_update(void);

// Get width
int network_get_width(void);

// Draw
void network_draw(ZbarRender *r, int x, int y, int height);

// Getters
NetworkStatus network_get_status(void);
int network_get_signal(void); // 0-100
const char *network_get_interface(void);

#endif
