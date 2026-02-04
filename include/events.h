#ifndef ZBAR_EVENTS_H
#define ZBAR_EVENTS_H

#include <stdbool.h>
#include <stdint.h>

// Event types
typedef enum {
  EVENT_NONE = 0,
  EVENT_POINTER_ENTER,
  EVENT_POINTER_LEAVE,
  EVENT_POINTER_MOTION,
  EVENT_POINTER_CLICK,
  EVENT_POINTER_SCROLL,
  EVENT_TIMER,
  EVENT_CONFIG_CHANGED,
  EVENT_REDRAW_NEEDED,
  EVENT_WIDGET_UPDATED,
} EventType;

// Event data
typedef struct {
  EventType type;
  int x, y;             // For pointer events
  int button;           // For click events
  int scroll_direction; // For scroll: 1=up, -1=down
  uint32_t time_ms;     // Timestamp
  void *data;           // Custom data
} Event;

// Event callback
typedef void (*EventHandler)(Event *e, void *user_data);

// Event listener
typedef struct {
  EventType type;
  EventHandler handler;
  void *user_data;
} EventListener;

// Event system
#define MAX_LISTENERS 32

typedef struct {
  EventListener listeners[MAX_LISTENERS];
  int listener_count;
} EventSystem;

// Global event system
extern EventSystem event_system;

// Event system functions
void events_init(void);
void events_cleanup(void);
int events_subscribe(EventType type, EventHandler handler, void *user_data);
void events_unsubscribe(EventHandler handler);
void events_emit(Event *e);

// Helper functions
void events_emit_click(int x, int y, int button);
void events_emit_scroll(int x, int y, int direction);
void events_emit_motion(int x, int y);
void events_emit_redraw(void);

#endif
