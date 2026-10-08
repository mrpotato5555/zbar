#include "proc.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

static void close_fd(int *fd) {
  if (*fd >= 0) {
    close(*fd);
    *fd = -1;
  }
}

int proc_spawn(ZbarProc *p, char *const argv[], ZbarProcDoneFn on_done,
               void *user_data) {
  if (!p || !argv || !argv[0] || p->running)
    return -1;

  p->pid = -1;
  p->fd = -1;
  p->len = 0;
  p->status = 0;
  p->running = false;
  p->exited = false;
  p->on_done = on_done;
  p->user_data = user_data;

  int pipefd[2];
  if (pipe(pipefd) != 0)
    return -1;
  fcntl(pipefd[0], F_SETFD, FD_CLOEXEC);
  fcntl(pipefd[1], F_SETFD, FD_CLOEXEC);

  pid_t pid = fork();
  if (pid < 0) {
    close(pipefd[0]);
    close(pipefd[1]);
    return -1;
  }

  if (pid == 0) {
    // Child: stdout goes to the pipe, stderr to /dev/null.
    if (dup2(pipefd[1], STDOUT_FILENO) < 0)
      _exit(127);
    int devnull = open("/dev/null", O_WRONLY);
    if (devnull >= 0) {
      dup2(devnull, STDERR_FILENO);
      if (devnull > STDERR_FILENO)
        close(devnull);
    }
    execvp(argv[0], argv);
    _exit(127);
  }

  close(pipefd[1]);
  int flags = fcntl(pipefd[0], F_GETFL, 0);
  if (flags >= 0)
    fcntl(pipefd[0], F_SETFL, flags | O_NONBLOCK);

  p->pid = pid;
  p->fd = pipefd[0];
  p->running = true;
  return 0;
}

int proc_poll_fd(const ZbarProc *p) {
  if (!p || !p->running || p->fd < 0)
    return -1;
  return p->fd;
}

static void drain_output(ZbarProc *p) {
  if (p->fd < 0)
    return;

  for (;;) {
    if (p->len + 1 >= sizeof(p->buf)) {
      // Buffer full: keep what we have and stop reading.
      close_fd(&p->fd);
      return;
    }

    ssize_t n = read(p->fd, p->buf + p->len, sizeof(p->buf) - 1 - p->len);
    if (n > 0) {
      p->len += (size_t)n;
      p->buf[p->len] = '\0';
      continue;
    }
    if (n == 0) {
      close_fd(&p->fd); // EOF
      return;
    }
    if (errno == EINTR)
      continue;
    if (errno == EAGAIN || errno == EWOULDBLOCK)
      return;
    close_fd(&p->fd);
    return;
  }
}

bool proc_poll(ZbarProc *p) {
  if (!p || !p->running)
    return false;

  drain_output(p);

  if (p->fd < 0 && !p->exited) {
    int status = 0;
    pid_t r = waitpid(p->pid, &status, WNOHANG);
    if (r == p->pid || r < 0) {
      p->status = (r == p->pid) ? status : -1;
      p->exited = true;
    }
    // r == 0: still running; retry on the next poll.
  }

  if (p->fd < 0 && p->exited) {
    p->buf[p->len] = '\0';
    p->running = false;
    if (p->on_done)
      p->on_done(p, p->user_data);
    return true;
  }
  return false;
}

void proc_cancel(ZbarProc *p) {
  if (!p || !p->running)
    return;

  if (p->pid > 0) {
    kill(p->pid, SIGTERM);
    waitpid(p->pid, NULL, 0);
  }
  close_fd(&p->fd);
  p->running = false;
  p->exited = true;
}

int proc_spawn_detached(char *const argv[]) {
  if (!argv || !argv[0])
    return -1;

  pid_t pid = fork();
  if (pid < 0)
    return -1;

  if (pid == 0) {
    // Double fork so the process is reparented to init and does not
    // become a zombie of the bar.
    pid_t grandchild = fork();
    if (grandchild < 0)
      _exit(127);
    if (grandchild > 0)
      _exit(0);

    setsid();
    int devnull = open("/dev/null", O_RDWR);
    if (devnull >= 0) {
      dup2(devnull, STDIN_FILENO);
      dup2(devnull, STDOUT_FILENO);
      dup2(devnull, STDERR_FILENO);
      if (devnull > STDERR_FILENO)
        close(devnull);
    }
    execvp(argv[0], argv);
    _exit(127);
  }

  waitpid(pid, NULL, 0); // reap the intermediate child
  return 0;
}
