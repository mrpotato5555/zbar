#ifndef ZBAR_IPC_H
#define ZBAR_IPC_H

#include <stdbool.h>

typedef struct {
  int id;
  char *name;
  char *monitor;
  bool active;
} ZurinWorkspace;

typedef struct {
  ZurinWorkspace *items;
  int count;
} ZurinWorkspaceList;

typedef struct {
  char *id;
  char *title;
  char *app_id;
} ZurinWindow;

// Connect to Zurin IPC socket
// Returns socket fd on success, -1 on error
int zurin_connect(void);

// Close connection
void zurin_disconnect(int fd);

// Send command and receive response
// Returns allocated string, caller must free
char *zurin_command(int fd, const char *cmd);

// Get list of workspaces
// Returns 0 on success, -1 on error
int zurin_get_workspaces(int fd, ZurinWorkspaceList *list);

// Free workspace list
void zurin_free_workspaces(ZurinWorkspaceList *list);

// Switch to workspace N
int zurin_set_workspace(int fd, int n);

// Get focused window info
// Returns 0 on success, -1 on error
int zurin_get_focused(int fd, ZurinWindow *window);

// Free window struct contents
void zurin_free_window(ZurinWindow *window);

#endif // ZBAR_ZURIN_IPC_H
