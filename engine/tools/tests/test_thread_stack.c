/* The PS5's default thread stack is small, and std::thread can't ask for more: Ghost Play's torrent
 * session (a 64 KB buffer on its stack) died on its first call (forge Ghost-Play #1). src/gp_system.c's
 * __wrap_pthread_create gives attribute-less threads 1 MB. This runs that function (taken from the
 * source by run.sh) on the Mac: a thread made with no attributes gets 1 MB and survives the 64 KB
 * buffer, a thread given its own attributes keeps them, and the console's failure is reproduced with
 * a thread whose stack is too small for the buffer (it must die).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

int gp_thread_stack_set = -1;
size_t gp_thread_stack_kb;
#define __real_pthread_create pthread_create
#include "wrap_src.inc"

static void *session_like(void *arg) {
  volatile char buf[64 * 1024]; /* what the torrent session keeps on its stack */
  memset((char *)buf, 1, sizeof buf);
  *(size_t *)arg = pthread_get_stacksize_np(pthread_self());
  return (void *)(uintptr_t)buf[100];
}

int main(void) {
  pthread_t t;
  size_t got = 0;
  assert(__wrap_pthread_create(&t, NULL, session_like, &got) == 0);
  pthread_join(t, NULL);
  printf("no attributes: stack %zu KB (recorded: set %d, %zu KB)\n", got >> 10, gp_thread_stack_set, gp_thread_stack_kb);
  assert(gp_thread_stack_set == 0 && gp_thread_stack_kb == 1024);
  assert(got >= 1024 * 1024);

  pthread_attr_t a;
  pthread_attr_init(&a);
  pthread_attr_setstacksize(&a, 256 * 1024);
  got = 0;
  assert(__wrap_pthread_create(&t, &a, session_like, &got) == 0);
  pthread_join(t, NULL);
  printf("own attributes: stack %zu KB (kept)\n", got >> 10);
  assert(got >= 256 * 1024 && got < 1024 * 1024); /* macOS counts its guard pages too */

  /* the console's case: a stack smaller than the buffer, in a child that must not survive it */
  pid_t pid = fork();
  if (pid == 0) {
    pthread_attr_t small;
    pthread_attr_init(&small);
    pthread_attr_setstacksize(&small, 32 * 1024);
    size_t g = 0;
    if (pthread_create(&t, &small, session_like, &g) == 0)
      pthread_join(t, NULL);
    _exit(0);
  }
  int st = 0;
  waitpid(pid, &st, 0);
  printf("32 KB stack: %s\n", WIFSIGNALED(st) ? "died (as on the console)" : "survived");
  assert(WIFSIGNALED(st));
  puts("test_thread_stack: ok");
  return 0;
}
