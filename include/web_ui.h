/*
 * Embedded HTTP web app for one-click wireless Xbox controller connection
 * and live startup/runtime debug diagnostics (port 8080).
 */

#ifndef WEB_UI_H
#define WEB_UI_H

#include "../src/bt/host.h"
#include <stdbool.h>
#include <stdint.h>

#define WEB_UI_PORT 8080

enum {
    WEB_BT_TRYING = 0,
    WEB_BT_OK     = 1,
    WEB_BT_FAILED = 2,
};

typedef struct {
    int      slot;          /* 0..MAX_CONTROLLERS-1 */
    bool     is_bt;
    int      bt_slot;       /* 0..HOST_MAX_PADS-1 if is_bt, else -1 */
    char     name[64];
    char     addr[18];      /* BT MAC or "" */
    int32_t  vpad_handle;
    unsigned reports;
    int      battery;       /* -1 if unknown */
    bool     charging;
} WebConnectedSlot;

typedef struct {
    host_t       **bt_host;
    int           *bt_state;
    const char    *bt_reason;
    bool          *bt_retry;
    bool          *hid_ok;
    int           *hid_errno;
    volatile bool *running;
    const char    *version;
    const char    *ip;
    int            pid;
    uint64_t       start_ms;
    int          (*get_connected)(WebConnectedSlot *out, int max_slots);
    bool         (*press_ps)(int slot);
    void         (*on_notify)(const char *msg);
} WebUiConfig;

/* Determine the console's active local IPv4 address (fallback "127.0.0.1"). */
bool web_ui_local_ip(char out[16]);

/* Start non-blocking TCP server on port. Returns 0 on success, -1 on error (errno set). */
int  web_ui_start(const WebUiConfig *cfg, int port);

/* Non-blocking accept / read / handle loop. Safe to call frequently. */
void web_ui_poll(void);

void web_ui_stop(void);

#endif /* WEB_UI_H */
