/*
 * Adapter routing Bluetooth stack log_line() calls into XInputPS5's
 * debug ring buffer, klog, and optional log file.
 */

#include "log.h"
#include "../../include/debug_log.h"

#include <stdarg.h>
#include <stdio.h>

int log_open(const char *path)
{
    (void)path;
    return 1;
}

void log_close(void)
{
}

void log_line(const char *fmt, ...)
{
    char buf[DEBUG_LOG_LINE_LEN];
    va_list args;

    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    debug_log_line("[BT] %s", buf);
}
