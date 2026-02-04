#include "bar.h"
#include "config.h"
#include "render.h"
#include "widgets/battery.h"
#include "widgets/clock.h"
#include "widgets/integrations.h"
#include "widgets/network.h"
#include "widgets/volume.h"
#include "widgets/window_title.h"
#include "widgets/workspaces.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>

static ZbarBar *bar = NULL;
static ZbarConfig config = {0};

void handle_signal(int sig) {
  (void)sig;
  if (bar) {
    bar_destroy(bar);
    config_free(&config);
    render_global_cleanup();
    exit(0);
  }
}

int main(int argc, char *argv[]) {
  signal(SIGINT, handle_signal);
  signal(SIGTERM, handle_signal);

  if (render_global_init() != 0)
    return 1;

  char config_path_buf[512] = {0};
  const char *config_path = NULL;

  if (argc > 1) {
    config_path = argv[1];
  } else {
    const char *home = getenv("HOME");
    if (home) {
      snprintf(config_path_buf, sizeof(config_path_buf),
               "%s/.config/zbar/config.toml", home);
      FILE *fp = fopen(config_path_buf, "r");
      if (fp) {
        fclose(fp);
        config_path = config_path_buf;
      }
    }

    if (!config_path) {
      FILE *fp = fopen("config.toml", "r");
      if (fp) {
        fclose(fp);
        config_path = "config.toml";
      }
    }

    if (!config_path) {
      config_path = config_get_default_path();
    }
  }

  if (config_load(&config, config_path) != 0) {
    fprintf(stderr, "Failed to load config, exiting...\n");
  }

  int zurin_fd = zurin_connect();
  if (zurin_fd >= 0) {
    zurin_disconnect(zurin_fd);
  }

  workspaces_init(-1);
  window_title_init(-1);
  integrations_init(&config.scripts);
  volume_init();
  network_init();
  battery_init();
  clock_init();

  bar = bar_create(&config);
  if (!bar) {
    fprintf(stderr, "Failed to create bar\n");
    return 1;
  }

  bar_run(bar);

  handle_signal(0);
  return 0;
}
