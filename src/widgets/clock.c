#include "widgets/clock.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static char time_str[64];
static char date_str[64];
static bool calendar_open = false;

void clock_init(void) { clock_update(); }

void clock_update(void) {
  time_t rawtime;
  struct tm *timeinfo;

  time(&rawtime);
  timeinfo = localtime(&rawtime);

  strftime(time_str, sizeof(time_str), "%H:%M", timeinfo);
  strftime(date_str, sizeof(date_str), "%d %b %Y", timeinfo);
}

const char *clock_get_time(void) { return time_str; }
const char *clock_get_date(void) { return date_str; }

int clock_get_width(ZbarRender *r) {
  char full_text[160];
  snprintf(full_text, sizeof(full_text), "%s -- %s", time_str, date_str);
  return render_text_width(r, full_text) + 20;
}

void clock_draw(ZbarRender *r, int x, int y, int height) {
  char full_text[160];
  snprintf(full_text, sizeof(full_text), "%s -- %s", time_str, date_str);

  int cy = y + (height / 2) + 4;
  render_text(r, x, cy, full_text, 0xFFFFFFFF);
}

int clock_click(int click_x, int start_x, int end_x) {
  if (click_x >= start_x && click_x <= end_x) {
    calendar_open = !calendar_open;
    return 1;
  }
  return 0;
}

bool clock_is_open(void) { return calendar_open; }

void clock_close(void) { calendar_open = false; }

static int get_days_in_month(int month, int year) {
  int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (month == 1 && ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0))
    return 29;
  return days[month];
}

void clock_draw_calendar(ZbarRender *r, int x, int y, int width, int height) {
  render_rect(r, x, y, width, height, 0xFF1e1e2e);
  render_rect_outline(r, x, y, width, height, 0xFFFFFFFF, 1);

  time_t rawtime;
  struct tm *t;
  time(&rawtime);
  t = localtime(&rawtime);

  int current_day = t->tm_mday;
  int current_month = t->tm_mon;
  int current_year = t->tm_year + 1900;

  char header[64];
  strftime(header, sizeof(header), "%B %Y", t);

  int header_w = render_text_width(r, header);
  render_text(r, x + (width - header_w) / 2, y + 25, header, 0xFFFFFFFF);

  const char *weekdays[] = {"Do", "Se", "Te", "Qu", "Qu", "Se", "Sa"};
  int col_width = width / 7;
  int row_height = 25;
  int start_y = y + 55;

  for (int i = 0; i < 7; i++) {
    int dx =
        x + i * col_width + (col_width - render_text_width(r, weekdays[i])) / 2;
    render_text(r, dx, start_y, weekdays[i], 0xFFAAAAAA);
  }

  struct tm first_day = *t;
  first_day.tm_mday = 1;
  mktime(&first_day);
  int start_wday = first_day.tm_wday;

  int days_in_month = get_days_in_month(current_month, current_year);
  int draw_y = start_y + row_height;
  int draw_x_idx = start_wday;

  for (int day = 1; day <= days_in_month; day++) {
    int dx = x + draw_x_idx * col_width;
    int dy = draw_y;

    if (day == current_day) {
      render_rect(r, dx + 2, dy - 15, col_width - 4, row_height - 2,
                  0xFF336699);
    }

    char day_str[16];
    snprintf(day_str, sizeof(day_str), "%d", day);
    int txt_w = render_text_width(r, day_str);
    render_text(r, dx + (col_width - txt_w) / 2, dy, day_str, 0xFFFFFFFF);

    draw_x_idx++;
    if (draw_x_idx >= 7) {
      draw_x_idx = 0;
      draw_y += row_height;
    }
  }
}
