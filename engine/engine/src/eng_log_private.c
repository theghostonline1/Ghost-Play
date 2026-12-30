/* eng_log_private.c - see eng_log_private.h. */
#include "eng_log_private.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#define EXT_MAX 5   /* .m2ts, .flac, .webm: longer is part of a name */

/* An address in a log line ends at a space, a quote or an angle bracket. */
static size_t address_length(const char *s)
{
    return strcspn(s, " \t\r\n\"'<>");
}

/* The extension of the last part of a path of n bytes, dot included, or "". */
static void extension(const char *path, size_t n, char out[EXT_MAX + 2])
{
    size_t end = 0, dot = 0, slash = 0;
    int has_dot = 0, has_slash = 0;
    out[0] = 0;
    for (; end < n && path[end] != '?' && path[end] != '#'; end++) {
        if (path[end] == '/') {
            slash = end;
            has_slash = 1;
            has_dot = 0;
        } else if (path[end] == '.') {
            dot = end;
            has_dot = 1;
        }
    }
    /* "nas.local" is a server, not a .local file: only what follows a slash has one. */
    if (!has_slash || !has_dot || dot < slash || end - dot - 1 < 2 || end - dot - 1 > EXT_MAX)
        return;
    for (size_t i = dot + 1; i < end; i++)
        if (!isalnum((unsigned char)path[i]))
            return;
    memcpy(out, path + dot, end - dot);
    out[end - dot] = 0;
}

/* Puts `with` where line[at .. at+old) was; the tail is cut when it no longer fits. */
static size_t replace(char *line, size_t size, size_t at, size_t old, const char *with)
{
    const size_t len = strlen(line), add = strlen(with);
    if (at + add + 1 > size) {
        line[at] = 0;
        return at;
    }
    size_t tail = len - at - old;
    if (at + add + tail + 1 > size)
        tail = size - at - add - 1;
    memmove(line + at + add, line + at + old, tail);
    memcpy(line + at, with, add);
    line[at + add + tail] = 0;
    return at + add;
}

void eng_log_private(char *line, size_t size)
{
    char with[16 + EXT_MAX + 2], ext[EXT_MAX + 2];
    size_t at = 0;
    for (char *p; (p = strstr(line + at, "://"));) {
        at = (size_t)(p - line) + 3;
        const size_t n = address_length(line + at);
        if (!n)
            continue;           /* blanked already, or no address */
        extension(line + at, n, ext);
        snprintf(with, sizeof with, "<address>%s", ext);
        at = replace(line, size, at, n, with);
    }
    at = 0;
    for (char *p; (p = strstr(line + at, "magnet:"));) {
        at = (size_t)(p - line) + 7;
        const size_t n = address_length(line + at);
        if (n)
            at = replace(line, size, at, n, "<link>");
    }
    /* A bare server name, by the words around it. FFmpeg: "Failed to resolve hostname nas.example.com: ...",
     * libcurl: "Could not resolve host: nas", PS5 React: "download: nas:8096 refused a connection". */
    static const char *const before[] = {"hostname ", "resolve host: ", "connect to ", "pinned to "};
    static const char *const after[] = {" refused a connection", " accepts connections again", " unreachable (", " pinned to "};
    for (size_t i = 0; i < sizeof before / sizeof *before; i++) {
        at = 0;
        for (char *p; (p = strstr(line + at, before[i]));) {
            at = (size_t)(p - line) + strlen(before[i]);
            size_t n = address_length(line + at);
            while (n && strchr(":;,.", line[at + n - 1]))
                n--;
            if (n && !(n == 6 && !strncmp(line + at, "server", 6)))   /* "Couldn't connect to server" */
                at = replace(line, size, at, n, "<address>");
        }
    }
    for (size_t i = 0; i < sizeof after / sizeof *after; i++) {
        const char *p = strstr(line, after[i]);
        if (!p)
            continue;
        const size_t end = (size_t)(p - line);
        size_t from = end;
        while (from && !strchr(" \"'<>", line[from - 1]))
            from--;
        if (from < end)
            replace(line, size, from, end - from, "<address>");
    }
}

const char *eng_log_place(const char *where, char *out, size_t size)
{
    char root[32], ext[EXT_MAX + 2];
    if (!where || !*where) {
        snprintf(out, size, "nothing");
        return out;
    }
    const char *scheme = strstr(where, "://"), *path = scheme ? scheme + 3 : where;
    if (!strncmp(where, "magnet:", 7)) {
        snprintf(out, size, "magnet");
        return out;
    }
    if (scheme) {
        snprintf(root, sizeof root, "%.*s", (int)(scheme - where), where);
    } else {
        /* The console's own places say which drive it is: /mnt/usb0, /mnt/ext1, /data. */
        const char *end = where + 1;
        end += strcspn(end, "/");
        if (!strncmp(where, "/mnt/", 5))
            end = where + 5 + strcspn(where + 5, "/");
        snprintf(root, sizeof root, "%.*s", where[0] == '/' ? (int)(end - where) : 4, where[0] == '/' ? where : "file");
    }
    const size_t n = strcspn(path, "?#");
    size_t name = n, plain = 1;
    while (name && path[name - 1] != '/')
        name--;
    for (size_t i = name; i < n; i++)
        if ((unsigned char)path[i] >= 0x80 || path[i] == '%')
            plain = 0;
    extension(path, n, ext);
    snprintf(out, size, "%s%s%s, %zu byte name%s", root, ext[0] ? " " : "", ext, n - name, plain ? "" : " (not plain ASCII)");
    return out;
}
