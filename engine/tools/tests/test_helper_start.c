/* What Ghost Play says when its helper can't start. A payload built with an SDK that doesn't know the
 * firmware ends before main(), so the ELF loader takes it and nothing ever answers (1.2.0 on 14.xx).
 * This runs src/gp_system.c's helper code (taken from the source by run.sh) on the Mac against a stand-in
 * loader and helper, on free ports: no loader, a loader whose payload never answers, one whose payload
 * does, and a helper that already runs.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <arpa/inet.h>
#include <assert.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "gp_system.h"

static int loader_port, helper_port;
static uint16_t net_port(int port) { return htons((uint16_t)port); }
static uint16_t port_of(int wanted) { return net_port(wanted == 9021 ? loader_port : helper_port); }
static int open_own(const char *path, int flags) { return !strcmp(path, "/app0/ghostplay-helper.elf") ? open("/bin/ls", flags) : -1; }
static int short_sleep(unsigned us) { return usleep(us / 100); }

#define HELPER_PORT 9089
#define HELPER_VERSION 2
#define eng_bt(...) (printf("  log: " __VA_ARGS__), printf("\n"))
#undef htons
#define htons(p) port_of(p)
#define open(p, f) open_own(p, f)
#define usleep(us) short_sleep(us)
#include "helper_src.inc"
#undef open
#undef usleep
#undef htons

static int s_answers;   /* the payload the loader takes runs */

/* On *port, or a free one when it is 0. */
static int bound(int *port)
{
    int s = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK), .sin_port = net_port(*port)};
    socklen_t n = sizeof a;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    assert(bind(s, (struct sockaddr *)&a, n) == 0 && getsockname(s, (struct sockaddr *)&a, &n) == 0);
    *port = ntohs(a.sin_port);
    return s;
}

static void *helper(void *arg)
{
    const int s = (int)(intptr_t)arg;
    for (;;) {
        const int c = accept(s, NULL, NULL);
        char line[64] = {0};
        if (c < 0 || recv(c, line, sizeof line - 1, 0) <= 0) { close(c); continue; }
        const char *say = !strncmp(line, "version", 7) ? "ok 2\n" : "ok\n";
        send(c, say, strlen(say), 0);
        close(c);
    }
    return NULL;
}

static void *loader(void *arg)
{
    const int s = (int)(intptr_t)arg;
    for (;;) {
        const int c = accept(s, NULL, NULL);
        static char buf[65536];
        const ssize_t n = recv(c, buf, sizeof buf, 0);
        if (n > 0 && s_answers) {
            pthread_t t;
            const int hs = bound(&helper_port);
            listen(hs, 8);
            pthread_create(&t, NULL, helper, (void *)(intptr_t)hs);
        }
        while (recv(c, buf, sizeof buf, 0) > 0) { }
        close(c);
    }
    return NULL;
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    alarm(30);
    /* two free ports, closed again: a Mac lets a connection to a bound port that does not listen time out */
    const int a = bound(&loader_port), b = bound(&helper_port);
    close(a);
    close(b);

    int r = gp_helper_start();
    assert(r == GP_HELPER_NO_LOADER && strstr(gp_helper_problem(r), "ELF loader (port 9021)"));

    pthread_t t;
    const int ls = bound(&loader_port);
    listen(ls, 8);
    pthread_create(&t, NULL, loader, (void *)(intptr_t)ls);
    r = gp_helper_start();
    assert(r == GP_HELPER_SILENT && strstr(gp_helper_problem(r), "newer Ghost Play"));
    assert(!strstr(gp_helper_problem(r), "ELF loader"));

    s_answers = 1;
    r = gp_helper_start();
    assert(r == 0 && !gp_helper_problem(r));
    r = gp_helper_start();      /* it runs already */
    assert(r == 0);
    puts("helper start: PASS");
    return 0;
}
