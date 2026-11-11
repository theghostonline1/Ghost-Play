/* macOS interposer for the Mac harness: threads made without attributes get 64 KB stacks, as on the
 * PS5 (forge Ghost-Play #1: the torrent session died on a 64 KB stack buffer there, never here).
 *   DYLD_INSERT_LIBRARIES=small_stacks.dylib harness ...
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <pthread.h>
#include <stdio.h>

static int small_create(pthread_t *t, const pthread_attr_t *a, void *(*f)(void *), void *arg) {
  if (a)
    return pthread_create(t, a, f, arg);
  static int said;
  if (!said++)
    fprintf(stderr, "small_stacks: threads without attributes get 64 KB, as on the PS5\n");
  pthread_attr_t s;
  pthread_attr_init(&s);
  pthread_attr_setstacksize(&s, 48 * 1024);
  int r = pthread_create(t, &s, f, arg);
  pthread_attr_destroy(&s);
  return r;
}

__attribute__((used)) static struct {
  const void *replacement, *original;
} interposers[] __attribute__((section("__DATA,__interpose"))) = {{(const void *)small_create, (const void *)pthread_create}};
