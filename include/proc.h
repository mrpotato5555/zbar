#ifndef ZBAR_PROC_H
#define ZBAR_PROC_H

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

// Captured stdout buffer size for a tracked process.
#define ZBAR_PROC_BUF_SIZE 4096

typedef struct ZbarProc ZbarProc;

// Called exactly once, when the process has exited and its output has
// been drained (buf/len already updated).
typedef void (*ZbarProcDoneFn)(ZbarProc *p, void *user_data);

struct ZbarProc {
  pid_t pid;
  int fd; // read end of the stdout pipe, -1 when closed
  char buf[ZBAR_PROC_BUF_SIZE];
  size_t len;
  int status;
  bool running;
  bool exited;
  ZbarProcDoneFn on_done;
  void *user_data;
};

// Spawn argv[0] with stdout captured (non-blocking) and stderr sent to
// /dev/null. Returns 0 on success, -1 on error.
int proc_spawn(ZbarProc *p, char *const argv[], ZbarProcDoneFn on_done,
               void *user_data);

// Poll for output and process exit. Returns true exactly once, when the
// process has finished and on_done (if any) has been called.
bool proc_poll(ZbarProc *p);

// Read end to include in a poll() set, or -1 when there is nothing to
// poll.
int proc_poll_fd(const ZbarProc *p);

// Terminate a running process and release its resources. on_done is not
// called.
void proc_cancel(ZbarProc *p);

// Fire-and-forget variant: stdin/stdout/stderr are /dev/null and the
// process is not tracked. Returns 0 on success, -1 on error.
int proc_spawn_detached(char *const argv[]);

#endif // ZBAR_PROC_H
