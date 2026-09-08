/**
 * @file integrations.c
 * @brief Generic plugin integration system for zbar
 *
 * This module manages script execution and caching.
 * It is plugin-agnostic - no plugin-specific logic here.
 */
#include "widgets/integrations.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// ============================================================================
// STATE
// ============================================================================
static ZbarScripts *current_scripts = NULL;
static char combined_output[1024] = " ";
static int current_script_index = 0;

// ============================================================================
// CACHE SYSTEM
// ============================================================================
typedef struct {
  char output[1024];
  time_t timestamp;
  int script_index;
  bool valid;
} ScriptCache;

static ScriptCache script_cache = {.valid = false};
static const int CACHE_TTL_SECONDS = 60;

// ============================================================================
// INITIALIZATION
// ============================================================================

int integrations_init(ZbarScripts *scripts) {
  // Only store the scripts pointer here. Script execution (popen) is
  // deferred to the first integrations_update() from the event loop so it
  // does not block the initial frame.
  current_scripts = scripts;
  return 0;
}

void integrations_cleanup(void) { script_cache.valid = false; }

// ============================================================================
// SCRIPT EXECUTION
// ============================================================================

void integrations_update(void) {
  if (!current_scripts || current_scripts->count == 0) {
    strcpy(combined_output, " ");
    return;
  }

  if (current_script_index >= current_scripts->count)
    current_script_index = 0;

  // Check if cache is valid
  time_t now = time(NULL);
  bool cache_hit = script_cache.valid &&
                   script_cache.script_index == current_script_index &&
                   (now - script_cache.timestamp) < CACHE_TTL_SECONDS;

  if (cache_hit) {
    strncpy(combined_output, script_cache.output, sizeof(combined_output) - 1);
    combined_output[sizeof(combined_output) - 1] = '\0';
    return;
  }

  // Cache miss or expired - execute script
  const char *path = current_scripts->paths[current_script_index];
  if (!path)
    return;

  char cmd[512];
  snprintf(cmd, sizeof(cmd), "python3 %s", path);

  combined_output[0] = '\0';

  FILE *fp = popen(cmd, "r");
  if (fp) {
    char buf[256];
    if (fgets(buf, sizeof(buf), fp)) {
      size_t len = strlen(buf);
      if (len > 0 && buf[len - 1] == '\n')
        buf[len - 1] = '\0';
      strncpy(combined_output, buf, sizeof(combined_output) - 1);
      combined_output[sizeof(combined_output) - 1] = '\0';
    }
    pclose(fp);
  }

  if (strlen(combined_output) == 0)
    strcpy(combined_output, " ");

  // Update cache
  strncpy(script_cache.output, combined_output,
          sizeof(script_cache.output) - 1);
  script_cache.output[sizeof(script_cache.output) - 1] = '\0';
  script_cache.timestamp = now;
  script_cache.script_index = current_script_index;
  script_cache.valid = true;
}

void integrations_invalidate_cache(void) { script_cache.valid = false; }

const char *integrations_get_text(void) { return combined_output; }

// ============================================================================
// RENDERING
// ============================================================================

void integrations_draw(ZbarRender *r, int x, int y, int width, int height) {
  int text_w = render_text_width(r, combined_output);
  int cx = x + (width - text_w) / 2;
  int cy = y + (height / 2) + 4;

  render_text(r, cx, cy, combined_output, 0xFFFFFFFF);
}

// ============================================================================
// INTERACTIONS
// ============================================================================

int integrations_click(int x, int width) {
  (void)x;
  (void)width;

  if (!current_scripts || current_scripts->count == 0)
    return 0;

  // Switch to next script if multiple scripts configured
  if (current_scripts->count > 1) {
    current_script_index++;
    if (current_script_index >= current_scripts->count)
      current_script_index = 0;
  }

  // Force cache invalidation and update
  script_cache.valid = false;
  integrations_update();
  return 1;
}

int integrations_right_click(void) {
  if (!current_scripts || current_scripts->count == 0)
    return 0;

  const char *path = current_scripts->paths[current_script_index];
  if (!path)
    return 0;

  // Call script with --click flag to handle interaction
  // Script is responsible for its own UI (e.g., using zmenu)
  // We block here until the user makes a selection
  char cmd[512];
  snprintf(cmd, sizeof(cmd), "python3 %s --click", path);
  int ret = system(cmd);
  (void)ret;

  // Invalidate cache and update after script completes
  // This ensures fresh data is fetched with new settings
  script_cache.valid = false;
  integrations_update();

  return 1;
}
