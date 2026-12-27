/* Bluetooth HID host for game controllers, on a controller shared with the
 * console's own driver.
 *
 * Runs on one thread: host_poll() pumps the transport, dispatches what
 * arrived and advances every link's state machine. Every step that needs a
 * reply is retried or timed out, since a few packets go to the system's
 * driver instead of here.
 *
 *   pairing:    host_pair() searches for a pad in pairing mode, connects,
 *               pairs, reads its vendor/product id over SDP and opens the
 *               HID channels. The link key and ids are stored.
 *   reconnect:  a stored pad that is switched on connects by itself; it is
 *               accepted, authenticated with the stored key and its HID
 *               channels accepted or opened.
 */
#ifndef PH_HOST_H
#define PH_HOST_H

#include "hci.h"
#include "pad.h"

#define HOST_MAX_PADS  4
#define HOST_MAX_FOUND 24

typedef struct host host_t;

typedef struct {
    void (*on_connect)(void *ud, int slot, const pad_info *info);
    void (*on_state)(void *ud, int slot, const pad_state *st);
    void (*on_disconnect)(void *ud, int slot);
    void *ud;
    /* Called every time the host waits (at least every 50 ms), including
     * while it waits for the controller to answer at start-up, so that the
     * menu keeps serving. Must be quick and must not call into the host.
     * NULL: nothing to do. */
    void (*idle)(void *ud);
} host_events;

/* Prepares the controller and loads the paired pads from db_path. Returns
 * NULL if the controller does not answer. */
host_t *host_open(hci_t hci, const char *db_path, const host_events *ev);
void    host_close(host_t *h);

void host_poll(host_t *h, int timeout_ms);

/* Searches for pads in pairing mode for `seconds`. */
int  host_pair(host_t *h, int seconds);

/* Sends rumble and lights to the pad in `slot`. Returns 0 if it is not
 * connected or takes no output. */
int  host_set_output(host_t *h, int slot, const pad_output *out);

/* Rumbles the pad in `slot` for `ms` (100..2000) and stops it: a test from
 * the web page. Lights are left as they are. Returns 0 if the slot has no
 * connected pad or the pad takes no output. */
int  host_rumble_pulse(host_t *h, int slot, int ms);

int  host_connected(const host_t *h, int slot);
int  host_paired_count(const host_t *h);

/* The controller went away (rest mode): close and open again. */
int  host_transport_lost(const host_t *h);

/* ---- for the web page ---- */

typedef struct {
    unsigned char addr[6];      /* identity address */
    uint16_t vid, pid;
    int le;                     /* Bluetooth LE */
    int connected;
} host_paired_info;

/* Seconds left in the pairing window, 0 if not pairing. */
int  host_pairing_left(const host_t *h);

/* The i-th paired pad (0 <= i < host_paired_count). Returns 0 past the end. */
int  host_paired_get(const host_t *h, int i, host_paired_info *out);

/* A connected, ready pad's identity and latest state. Returns 0 if none. */
int  host_pad_get(const host_t *h, int slot, pad_info *info, pad_state *st);

/* Forgets a paired pad: disconnects it if linked and drops its keys.
 * Returns 0 if it was not paired. */
int  host_forget(host_t *h, const unsigned char addr[6]);

/* ---- discovery & explicit click-to-connect (web app) ---- */

typedef struct {
    unsigned char addr[6];
    uint8_t  addr_type;         /* LE: 0 public, 1 random */
    uint8_t  le;                /* 1: Bluetooth LE, 0: Classic BT */
    uint8_t  connectable;       /* 1 if connectable advert or Classic inquiry */
    uint8_t  psrm;              /* Classic page scan repetition mode */
    uint16_t clock_offset;      /* Classic clock offset */
    uint32_t cod;               /* Classic Class of Device */
    uint16_t appearance;        /* LE GAP appearance */
    uint8_t  has_hid;           /* LE advert lists HID service 0x1812 */
    uint8_t  is_ms;             /* LE manufacturer data 0x0006 (Microsoft) */
    uint8_t  is_gamepad;        /* Looks like a gamepad */
    uint8_t  is_xbox;           /* Looks like an Xbox controller */
    int8_t   rssi;              /* dBm (0 if unavailable) */
    char     name[32];          /* Advertised/EIR name, empty if unknown */
    long     last_seen_ms;
} host_found_info;

/* Scan for nearby controllers and list them without auto-connecting unpaired pads. */
int  host_scan_start(host_t *h, int seconds);
void host_scan_stop(host_t *h);
int  host_scanning_left(const host_t *h);
int  host_found_count(const host_t *h);
int  host_found_get(const host_t *h, int i, host_found_info *out);

/* Connect & pair to one discovered device by address. Returns 1 if started. */
int  host_connect_found(host_t *h, const unsigned char addr[6]);

/* Disconnect a connected Bluetooth pad in slot (0..HOST_MAX_PADS-1). */
int  host_disconnect_slot(host_t *h, int slot);

/* Local Bluetooth controller address (LSB first, 6 bytes). */
void host_bd_addr(const host_t *h, unsigned char out[6]);

#endif
