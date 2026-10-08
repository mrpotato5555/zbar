/**
 * @file integrations.c
 * @brief Generic plugin integration system for zbar
 *
 * This module manages script execution and caching.
 * It is plugin-agnostic - no plugin-specific logic here.
 *
 * Scripts run in background processes (see proc.c): the event loop keeps
 * rendering while a slow plugin (HTTP, busctl, zmenu) is running.
 */
#include "widgets/integrations.h"
#include "proc.h"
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

// Background processes: periodic output query and interactive --click run.
static ZbarProc query_proc;
static ZbarProc command_proc;
static int query_script_index = 0;

// ============================================================================
// INITIALIZATION
// ============================================================================
int integrations_init(ZbarScripts *scripts) {
  current_scripts = scripts;
  return 0;
}

void integrations_cleanup(void) {
  proc_cancel(&query_proc);
  proc_cancel(&command_proc);
  script_cache.valid = false;
}

// ============================================================================
// SCRIPT EXECUTION
// ============================================================================

static void first_line(char *dst, size_t dst_size, const char *src) {
  size_t i = 0;
  while (src[i] && src[i] != '\n' && i + 1 < dst_size) {
    dst[i] = src[i];
    i++;
  }
  dst[i] = '\0';
}

static void query_done(ZbarProc *p, void *user_data) {
  (void)user_data;

  char line[1024];
  first_line(line, sizeof(line), p->buf);
  if (line[0] == '\0')
    strcpy(line, " ");

  strncpy(combined_output, line, sizeof(combined_output) - 1);
  combined_output[sizeof(combined_output) - 1] = '\0';

  strncpy(script_cache.output, combined_output,
          sizeof(script_cache.output) - 1);
  script_cache.output[sizeof(script_cache.output) - 1] = '\0';
  script_cache.timestamp = time(NULL);
  script_cache.script_index = query_script_index;
  script_cache.valid = true;
}

static void command_done(ZbarProc *p, void *user_data) {
  (void)p;
  (void)user_data;
  // The script may have changed its own state (e.g. location); force a
  // fresh query on the next update.
  script_cache.valid = false;
}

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

  // Cache miss or expired. Keep the previous text on screen while a run
  // is still in flight instead of blocking the UI.
  if (query_proc.running)
    return;

  const char *path = current_scripts->paths[current_script_index];
  if (!path)
    return;

  char *argv[] = {"python3", (char *)path, NULL};
  query_script_index = current_script_index;
  if (proc_spawn(&query_proc, argv, query_done, NULL) != 0)
    fprintf(stderr, "zbar: failed to run plugin %s\n", path);
}

// Read end of the running plugin process (for poll()), or -1.
int integrations_poll_fd(void) { return proc_poll_fd(&query_proc); }

// Drain process output/completion; called once per event loop iteration.
void integrations_poll(void) {
  proc_poll(&query_proc);
  proc_poll(&command_proc);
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

  // Drop a still-running query from the previous script and force a
  // fresh run of the selected one.
  proc_cancel(&query_proc);
  script_cache.valid = false;
  return 1;
}

int integrations_right_click(void) {
  if (!current_scripts || current_scripts->count == 0)
    return 0;

  const char *path = current_scripts->paths[current_script_index];
  if (!path)
    return 0;

  if (command_proc.running)
    return 1; // A --click run is already in progress.

  // Run the script with --click; it handles its own UI (e.g. zmenu) and
  // the bar stays responsive while it is open.
  char *argv[] = {"python3", (char *)path, "--click", NULL};
  if (proc_spawn(&command_proc, argv, command_done, NULL) != 0)
    return 0;

  return 1;
}
