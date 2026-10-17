#include "bar.h"
#include "config.h"
#include "control.h"
#include "render.h"
#include "widgets/integrations.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>

static ZbarBar *bar = NULL;
static ZbarConfig config = {0};

/* IPC hooks: bridge the control-socket commands to live bar state. */
static void ipc_hook_redraw(void) {
  if (bar)
    bar_redraw(bar);
}

static void ipc_hook_apply(void) {
  if (bar)
    bar_apply_appearance(bar);
}

static void ipc_hook_visibility(int visible) {
  if (bar)
    bar_set_visible(bar, visible);
}

static int ipc_hook_get_visibility(void) { return bar ? bar_is_visible(bar) : 0; }

static void ipc_hook_reload(void) { zbar_reload_requested = 1; }

static void ipc_hook_notify(const char *text) {
  if (bar)
    bar_show_notify(bar, text);
}

static char *ipc_hook_widgets(void) { return bar ? bar_widgets_json(bar) : NULL; }

static void handle_signal(int sig) {
  if (sig == SIGHUP) {
    // Reload request: bar_run() returns and main() re-reads the config file.
    zbar_reload_requested = 1;
    return;
  }
  (void)sig;
  // Only set a flag: wayland teardown/roundtrips are not
  // async-signal-safe. bar_run() notices and returns.
  zbar_stop_requested = 1;
}

int main(int argc, char *argv[]) {
  struct sigaction sa = {0};
  sa.sa_handler = handle_signal;
  sigemptyset(&sa.sa_mask);
  sa.sa_flags = 0; // no SA_RESTART: interrupt poll() promptly
  sigaction(SIGINT, &sa, NULL);
  sigaction(SIGTERM, &sa, NULL);
  sigaction(SIGHUP, &sa, NULL);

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

  // Fast setup only. All blocking I/O (zurin IPC, script/volume popen) is
  // deferred to bar_run()'s first tick so the first frame is drawn as soon
  // as the compositor sends the layer-shell configure.
  integrations_init(&config.scripts);

  // Control socket: wired to the live config/bar via hooks (best effort;
  // the bar keeps working when the socket cannot be created).
  ZbarControlHooks ipc_hooks = {
      .config = &config,
      .config_path = config_path,
      .request_redraw = ipc_hook_redraw,
      .apply_appearance = ipc_hook_apply,
      .set_visibility = ipc_hook_visibility,
      .get_visibility = ipc_hook_get_visibility,
      .request_reload = ipc_hook_reload,
      .show_notify = ipc_hook_notify,
      .widgets_json = ipc_hook_widgets,
  };
  control_init(&ipc_hooks);

  bar = bar_create(&config);
  if (!bar) {
    fprintf(stderr, "Failed to create bar\n");
    config_free(&config);
    render_global_cleanup();
    return 1;
  }

  // Main loop with SIGHUP reloads: zbar has no live config apply, so the bar
  // is recreated from a freshly parsed config (the old config stays active
  // when the new file fails to parse).
  for (;;) {
    int rc = bar_run(bar);
    bar_destroy(bar);
    bar = NULL;
    if (rc != BAR_RUN_RELOAD)
      break;

    zbar_reload_requested = 0;
    ZbarConfig fresh = {0};
    if (config_load(&fresh, config_path) != 0) {
      fprintf(stderr, "zbar: reload failed, keeping the current config\n");
    } else {
      config_free(&config);
      config = fresh;
      integrations_cleanup();
      integrations_init(&config.scripts);
      control_emit_config_reloaded();
      fprintf(stderr, "zbar: config reloaded from %s\n", config_path);
    }

    bar = bar_create(&config);
    if (!bar) {
      fprintf(stderr, "Failed to recreate bar after reload\n");
      config_free(&config);
      render_global_cleanup();
      return 1;
    }
  }

  config_free(&config);
  control_shutdown();
  render_global_cleanup();
  return 0;
}
