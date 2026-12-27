/*
 * Debug logging & PS5 popup notifications.
 *
 * Every log line is written to:
 *   - PS5 kernel log (klog, TCP port 3232)
 *   - An in-memory circular buffer served by the web app (/api/log)
 *   - /data/xinputps5/xinputps5.log (best effort)
 */

#ifndef DEBUG_LOG_H
#define DEBUG_LOG_H

#include <stddef.h>

#define DEBUG_LOG_PATH      "/data/xinputps5/xinputps5.log"
#define DEBUG_LOG_LINES     160
#define DEBUG_LOG_LINE_LEN  200

void debug_log_init(const char *log_path);
void debug_log_shutdown(void);

/* Append one formatted line (no trailing newline required). */
void debug_log_line(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* Send an on-screen PS5 notification AND log the same message. */
void debug_notify(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* Copy recent log lines as newline-separated text into out. Returns bytes written. */
size_t debug_log_dump(char *out, size_t max);

#endif /* DEBUG_LOG_H */
