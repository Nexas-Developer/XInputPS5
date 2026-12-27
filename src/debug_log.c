/*
 * Debug logging & PS5 popup notifications.
 */

#include "../include/debug_log.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>

#include <ps5/klog.h>

typedef struct {
    char useless1[45];
    char message[3075];
} notify_request_t;

int sceKernelSendNotificationRequest(int, notify_request_t *, size_t, int);

static char     g_lines[DEBUG_LOG_LINES][DEBUG_LOG_LINE_LEN];
static int      g_head;
static int      g_count;
static FILE    *g_file;
static uint64_t g_start_ms;

static uint64_t monotonic_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
}

void debug_log_init(const char *log_path)
{
    g_head = 0;
    g_count = 0;
    g_start_ms = monotonic_ms();
    if (log_path && *log_path) {
        mkdir("/data/xinputps5", 0755);
        g_file = fopen(log_path, "a");
        if (g_file) {
            fprintf(g_file, "\n--- XInputPS5 session start ---\n");
            fflush(g_file);
        }
    }
}

void debug_log_shutdown(void)
{
    if (g_file) {
        fflush(g_file);
        fclose(g_file);
        g_file = NULL;
    }
}

static void record_line(const char *msg)
{
    uint64_t elapsed = monotonic_ms() - g_start_ms;
    unsigned long sec = (unsigned long)(elapsed / 1000ULL);
    unsigned long ms  = (unsigned long)(elapsed % 1000ULL);

    char *slot = g_lines[g_head];
    snprintf(slot, DEBUG_LOG_LINE_LEN, "[%lu.%03lu] %s", sec, ms, msg);
    g_head = (g_head + 1) % DEBUG_LOG_LINES;
    if (g_count < DEBUG_LOG_LINES)
        g_count++;

    klog_printf("[XInputPS5] %s\n", msg);
    if (g_file) {
        fprintf(g_file, "%s\n", slot);
        fflush(g_file);
    }
}

void debug_log_line(const char *fmt, ...)
{
    char buf[DEBUG_LOG_LINE_LEN];
    va_list args;

    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    for (size_t i = 0; buf[i]; i++) {
        if ((unsigned char)buf[i] < 0x20)
            buf[i] = ' ';
    }
    record_line(buf);
}

void debug_notify(const char *fmt, ...)
{
    notify_request_t req;
    va_list args;

    memset(&req, 0, sizeof(req));
    va_start(args, fmt);
    vsnprintf(req.message, sizeof(req.message), fmt, args);
    va_end(args);

    sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
    record_line(req.message);
}

size_t debug_log_dump(char *out, size_t max)
{
    if (!out || max == 0)
        return 0;

    size_t pos = 0;
    int start = (g_head - g_count + DEBUG_LOG_LINES) % DEBUG_LOG_LINES;
    for (int i = 0; i < g_count; i++) {
        const char *line = g_lines[(start + i) % DEBUG_LOG_LINES];
        int n = snprintf(out + pos, max - pos, "%s\n", line);
        if (n < 0)
            break;
        if ((size_t)n >= max - pos) {
            pos = max - 1;
            break;
        }
        pos += (size_t)n;
    }
    out[pos] = '\0';
    return pos;
}
