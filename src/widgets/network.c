#include "widgets/network.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static NetworkStatus status = NETWORK_DISCONNECTED;
static int signal_strength = 0;
static char interface_name[32] = "unknown";

// Detect active network interface automatically
static void detect_interface(void) {
  DIR *dir = opendir("/sys/class/net");
  if (!dir)
    return;

  struct dirent *entry;
  while ((entry = readdir(dir)) != NULL) {
    // Skip loopback and current/parent dirs
    if (strcmp(entry->d_name, "lo") == 0 || strcmp(entry->d_name, ".") == 0 ||
        strcmp(entry->d_name, "..") == 0) {
      continue;
    }

    // Check if interface is up
    char path[320];
    snprintf(path, sizeof(path), "/sys/class/net/%s/operstate", entry->d_name);
    FILE *fp = fopen(path, "r");
    if (fp) {
      char state[32];
      if (fgets(state, sizeof(state), fp)) {
        // Remove newline
        state[strcspn(state, "\n")] = 0;
        if (strcmp(state, "up") == 0) {
          strncpy(interface_name, entry->d_name, sizeof(interface_name) - 1);
          fclose(fp);
          closedir(dir);
          return;
        }
      }
      fclose(fp);
    }
  }
  closedir(dir);
}

// Check if interface is wireless
static int is_wireless(const char *iface) {
  char path[128];
  snprintf(path, sizeof(path), "/sys/class/net/%s/wireless", iface);
  DIR *dir = opendir(path);
  if (dir) {
    closedir(dir);
    return 1;
  }
  return 0;
}

// Get WiFi signal quality
static int get_wifi_quality(const char *iface) {
  FILE *fp = fopen("/proc/net/wireless", "r");
  if (!fp)
    return 0;

  char buf[256];
  // Skip headers
  fgets(buf, sizeof(buf), fp);
  fgets(buf, sizeof(buf), fp);

  while (fgets(buf, sizeof(buf), fp)) {
    if (strstr(buf, iface)) {
      // Format: iface: status link level noise ...
      int quality = 0;
      if (sscanf(buf, "%*s %*d %d", &quality) == 1) {
        fclose(fp);
        return quality;
      }
    }
  }
  fclose(fp);
  return 0;
}

int network_init(void) {
  detect_interface();
  network_update();
  return 0;
}

void network_update(void) {
  detect_interface();

  if (strcmp(interface_name, "unknown") == 0) {
    status = NETWORK_DISCONNECTED;
    signal_strength = 0;
    return;
  }

  if (is_wireless(interface_name)) {
    signal_strength = get_wifi_quality(interface_name);
    if (signal_strength > 70) {
      status = NETWORK_WIFI_EXCELLENT;
    } else if (signal_strength > 50) {
      status = NETWORK_WIFI_GOOD;
    } else if (signal_strength > 30) {
      status = NETWORK_WIFI_WEAK;
    } else {
      status = NETWORK_WIFI_WEAK;
    }
  } else {
    status = NETWORK_ETHERNET;
    signal_strength = 100;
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
const char *network_get_interface(void) { return interface_name; }
