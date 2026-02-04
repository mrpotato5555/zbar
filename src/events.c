#include "events.h"
#include <string.h>
#include <time.h>

// Global event system
EventSystem event_system = {0};

void events_init(void) { memset(&event_system, 0, sizeof(event_system)); }

void events_cleanup(void) { event_system.listener_count = 0; }

int events_subscribe(EventType type, EventHandler handler, void *user_data) {
  if (event_system.listener_count >= MAX_LISTENERS) {
    return -1;
  }

  EventListener *l = &event_system.listeners[event_system.listener_count++];
  l->type = type;
  l->handler = handler;
  l->user_data = user_data;
  return 0;
}

void events_unsubscribe(EventHandler handler) {
  for (int i = 0; i < event_system.listener_count; i++) {
    if (event_system.listeners[i].handler == handler) {
      // Shift remaining listeners
      for (int j = i; j < event_system.listener_count - 1; j++) {
        event_system.listeners[j] = event_system.listeners[j + 1];
      }
      event_system.listener_count--;
      return;
    }
  }
}

void events_emit(Event *e) {
  // Set timestamp if not set
  if (e->time_ms == 0) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    e->time_ms = (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
  }

  for (int i = 0; i < event_system.listener_count; i++) {
    EventListener *l = &event_system.listeners[i];
    // Match specific type or EVENT_NONE (listens to all)
    if (l->type == e->type || l->type == EVENT_NONE) {
      l->handler(e, l->user_data);
    }
  }
}

void events_emit_click(int x, int y, int button) {
  Event e = {.type = EVENT_POINTER_CLICK, .x = x, .y = y, .button = button};
  events_emit(&e);
}

void events_emit_scroll(int x, int y, int direction) {
  Event e = {.type = EVENT_POINTER_SCROLL,
             .x = x,
             .y = y,
             .scroll_direction = direction};
  events_emit(&e);
}

void events_emit_motion(int x, int y) {
  Event e = {.type = EVENT_POINTER_MOTION, .x = x, .y = y};
  events_emit(&e);
}

void events_emit_redraw(void) {
  Event e = {.type = EVENT_REDRAW_NEEDED};
  events_emit(&e);
}
