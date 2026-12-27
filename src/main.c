/*
 * XInputPS5 — main entry point.
 *
 * Bridges both USB controllers (Switch Pro, Xbox 360 / XInput, Xbox One 1537)
 * and Bluetooth controllers (Xbox One S / Series X|S, DS4, Switch Pro, etc.
 * via the PS5's internal Bluetooth chip) to virtual DualSense pads over
 * /dev/hid. Serves a local web app on port 8080 for one-click controller
 * connection and live startup/runtime debug diagnostics.
 */

#include "../include/xinputps5.h"
#include "../include/controller.h"
#include "../include/debug_log.h"
#include "../include/transport/usb.h"
#include "../include/vpad.h"
#include "../include/web_ui.h"
#include "../src/bt/hci_usb.h"
#include "../src/bt/host.h"
#include "../src/bt/profiles.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <sys/user.h>
#include <time.h>
#include <unistd.h>

#define PID_FILE         "/data/xinputps5.pid"
#define BT_DB_PATH       "/data/xinputps5/pads.db"
#define SCAN_EVERY_N     3          /* frames between USB rescans (~25ms) */
#define BT_OPEN_TRIES    3
#define BT_RETRY_MS      3000ULL
#define PS_PULSE_US      700000ULL  /* 700 ms virtual PS button press */

#define RETRY_BACKOFF_US 2000000ULL
#define RESUME_GRACE_US  3000000ULL
#define KEEPALIVE_US     1000000ULL
#define STATS_WINDOW_US  5000000ULL
#define STALL_US         500000ULL

typedef struct {
    uint64_t last_report_us;
    uint64_t last_keepalive_us;
    uint64_t window_start_us;
    uint64_t grace_deadline_us;   /* nonzero: USB gone, vpad kept until then */
    unsigned reports;
    unsigned total_reports;
    unsigned submits_failed;
    bool     stalled;
    bool     ps_down;
} SlotStats;

/* Unified virtual DualSense slots shared by USB and Bluetooth controllers. */
static Controller      controllers[MAX_CONTROLLERS];
static Vpad           *vpads[MAX_CONTROLLERS];
static bool            vpad_is_bt[MAX_CONTROLLERS];
static SlotStats       stats[MAX_CONTROLLERS];
static NormalizedInput last_inputs[MAX_CONTROLLERS];
static uint64_t        ps_pulse_until_us[MAX_CONTROLLERS];
static uint64_t        next_attach_us;
static bool            vpad_failure_notified;

/* Bluetooth state */
static host_t  *g_bt_host;
static int      g_bt_state = WEB_BT_TRYING;
static char     g_bt_reason[200];
static bool     g_bt_retry;
static int      g_bt_attempt;
static uint64_t g_bt_next_ms;

static int      bt_to_vpad[HOST_MAX_PADS];
static char     bt_names[HOST_MAX_PADS][64];
static char     bt_addrs[HOST_MAX_PADS][18];
static unsigned bt_reports[HOST_MAX_PADS];
static int      bt_battery[HOST_MAX_PADS];
static bool     bt_charging[HOST_MAX_PADS];

/* System / web state */
static volatile bool running = true;
static bool          g_hid_ok;
static int           g_hid_errno;
static char          g_ip[16] = "127.0.0.1";
static char          g_version_str[24];
static uint64_t      g_start_ms;

static void signal_handler(int sig)
{
    (void)sig;
    running = false;
}

static uint64_t get_time_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)ts.tv_nsec / 1000ULL;
}

static uint64_t get_time_ms(void)
{
    return get_time_us() / 1000ULL;
}

static void fmt_bt_addr(char out[18], const unsigned char a[6])
{
    snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X",
             a[5], a[4], a[3], a[2], a[1], a[0]);
}

static bool is_payload_process(pid_t pid)
{
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, pid};
    struct kinfo_proc kp;
    size_t len = sizeof(kp);
    memset(&kp, 0, sizeof(kp));
    /* The PS5 kinfo_proc is larger than the SDK's, so sysctl reports ENOMEM
     * but still fills the leading fields; check those instead of the result. */
    sysctl(mib, 4, &kp, &len, NULL, 0);
    return kp.ki_pid == pid && strcmp(kp.ki_comm, "payload.elf") == 0;
}

/* Stop a previously deployed instance so two copies don't fight over USB/BT. */
static void take_over_previous_instance(void)
{
    FILE *f = fopen(PID_FILE, "r");
    if (f) {
        int old = 0;
        if (fscanf(f, "%d", &old) == 1 && old > 0 && old != getpid() &&
            is_payload_process(old)) {
            debug_log_line("stopping previous instance pid=%d", old);
            kill(old, SIGTERM);
            for (int i = 0; i < 50 && kill(old, 0) == 0; i++)
                usleep(20000);
            debug_notify("Debug: stopped previous instance pid=%d", old);
        }
        fclose(f);
    }
    f = fopen(PID_FILE, "w");
    if (f) {
        fprintf(f, "%d\n", getpid());
        fclose(f);
    }
}

static void init_neutral_input(NormalizedInput *in)
{
    memset(in, 0, sizeof(*in));
    in->left_stick_x = 128;
    in->left_stick_y = 128;
    in->right_stick_x = 128;
    in->right_stick_y = 128;
}

static void submit_neutral(int i)
{
    NormalizedInput idle;
    init_neutral_input(&idle);
    last_inputs[i] = idle;
    if (vpads[i])
        vpad_submit_input(vpads[i], &idle);
}

static int find_free_vpad_slot(void)
{
    for (int i = 0; i < MAX_CONTROLLERS; i++) {
        if (!vpads[i] && !stats[i].grace_deadline_us &&
            controllers[i].state != CTRL_STATE_CONNECTED)
            return i;
    }
    return -1;
}

static void release_usb(int i)
{
    Controller *ctrl = &controllers[i];
    if (ctrl->driver && ctrl->driver->cleanup)
        ctrl->driver->cleanup(ctrl);
    usb_close_device(ctrl->fd);
    const ControllerDriver *drv = ctrl->driver;
    memset(ctrl, 0, sizeof(*ctrl));
    ctrl->driver = drv;   /* remembered so a resume only matches the same type */
    ctrl->fd = -1;
    ctrl->state = CTRL_STATE_DISCONNECTED;
}

static void drop_slot(int i, const char *why)
{
    debug_log_line("slot %d: %s", i, why);
    if (vpads[i]) {
        vpad_destroy(vpads[i]);
        vpads[i] = NULL;
    }
    vpad_is_bt[i] = false;
    ps_pulse_until_us[i] = 0;
    release_usb(i);
    controllers[i].driver = NULL;
    memset(&stats[i], 0, sizeof(stats[i]));
    init_neutral_input(&last_inputs[i]);
}

/* ---- Bluetooth callbacks --------------------------------------------------- */

static void bt_on_idle(void *ud)
{
    (void)ud;
    web_ui_poll();
}

static void pad_state_to_normalized(const pad_state *st, NormalizedInput *out)
{
    init_neutral_input(out);
    out->cross         = (st->buttons & PAD_CROSS) != 0;
    out->circle        = (st->buttons & PAD_CIRCLE) != 0;
    out->square        = (st->buttons & PAD_SQUARE) != 0;
    out->triangle      = (st->buttons & PAD_TRIANGLE) != 0;
    out->l1            = (st->buttons & PAD_L1) != 0;
    out->r1            = (st->buttons & PAD_R1) != 0;
    out->l3            = (st->buttons & PAD_L3) != 0;
    out->r3            = (st->buttons & PAD_R3) != 0;
    out->dpad_up       = (st->buttons & PAD_UP) != 0;
    out->dpad_down     = (st->buttons & PAD_DOWN) != 0;
    out->dpad_left     = (st->buttons & PAD_LEFT) != 0;
    out->dpad_right    = (st->buttons & PAD_RIGHT) != 0;
    out->options       = (st->buttons & PAD_OPTIONS) != 0;
    out->create        = (st->buttons & PAD_CREATE) != 0;
    out->ps_button     = (st->buttons & PAD_PS) != 0;
    out->touchpad      = (st->buttons & PAD_TOUCHPAD) != 0;
    out->left_stick_x  = st->lx;
    out->left_stick_y  = st->ly;
    out->right_stick_x = st->rx;
    out->right_stick_y = st->ry;
    out->l2_analog     = st->l2;
    out->r2_analog     = st->r2;
    if (st->has_battery) {
        out->battery_level = st->battery_pct;
        out->charging      = st->charging != 0;
    }
}

static void bt_on_connect(void *ud, int bt_slot, const pad_info *info)
{
    (void)ud;
    if (bt_slot < 0 || bt_slot >= HOST_MAX_PADS)
        return;

    const char *name = pad_display_name(info->vid, info->pid, info->profile);
    snprintf(bt_names[bt_slot], sizeof(bt_names[bt_slot]), "%s", name);
    fmt_bt_addr(bt_addrs[bt_slot], info->addr);
    bt_reports[bt_slot] = 0;
    bt_battery[bt_slot] = -1;
    bt_charging[bt_slot] = false;

    int vslot = find_free_vpad_slot();
    if (vslot < 0) {
        debug_notify("BT: no free DualSense slot for %s", name);
        return;
    }
    vpads[vslot] = vpad_create(VPAD_DEFAULT_USER);
    if (!vpads[vslot]) {
        debug_log_line("BT slot %d: vpad_create failed errno=%d", bt_slot, errno);
        debug_notify("BT: failed to create DualSense for %s (errno=%d)", name, errno);
        return;
    }
    vpad_is_bt[vslot] = true;
    bt_to_vpad[bt_slot] = vslot;
    init_neutral_input(&last_inputs[vslot]);
    debug_notify("%s (BT) connected as DualSense (slot %d)", name, vslot + 1);
}

static void bt_on_state(void *ud, int bt_slot, const pad_state *st)
{
    (void)ud;
    if (bt_slot < 0 || bt_slot >= HOST_MAX_PADS)
        return;
    int vslot = bt_to_vpad[bt_slot];
    if (vslot < 0 || vslot >= MAX_CONTROLLERS || !vpads[vslot])
        return;

    NormalizedInput in;
    pad_state_to_normalized(st, &in);
    uint64_t now = get_time_us();
    in.timestamp_us = now;
    if (ps_pulse_until_us[vslot] && now < ps_pulse_until_us[vslot])
        in.ps_button = true;

    last_inputs[vslot] = in;
    if (vpad_submit_input(vpads[vslot], &in) != 0 && bt_reports[bt_slot] == 0)
        debug_log_line("BT slot %d: vpad submit failed errno=%d", bt_slot, errno);

    bt_reports[bt_slot]++;
    if (st->has_battery) {
        bt_battery[bt_slot] = st->battery_pct;
        bt_charging[bt_slot] = st->charging != 0;
    }
}

static void bt_on_disconnect(void *ud, int bt_slot)
{
    (void)ud;
    if (bt_slot < 0 || bt_slot >= HOST_MAX_PADS)
        return;
    int vslot = bt_to_vpad[bt_slot];
    if (vslot >= 0 && vslot < MAX_CONTROLLERS && vpads[vslot] && vpad_is_bt[vslot]) {
        vpad_destroy(vpads[vslot]);
        vpads[vslot] = NULL;
        vpad_is_bt[vslot] = false;
        ps_pulse_until_us[vslot] = 0;
        init_neutral_input(&last_inputs[vslot]);
    }
    bt_to_vpad[bt_slot] = -1;
    debug_notify("%s (BT) disconnected",
                 bt_names[bt_slot][0] ? bt_names[bt_slot] : "Controller");
    bt_names[bt_slot][0] = '\0';
    bt_addrs[bt_slot][0] = '\0';
    bt_reports[bt_slot] = 0;
    bt_battery[bt_slot] = -1;
    bt_charging[bt_slot] = false;
}

static void bt_begin_init(void)
{
    g_bt_attempt = 0;
    g_bt_next_ms = 0;
    g_bt_reason[0] = '\0';
    g_bt_state = WEB_BT_TRYING;
}

static void bt_try_open(uint64_t now_ms)
{
    host_events ev = {
        .on_connect    = bt_on_connect,
        .on_state      = bt_on_state,
        .on_disconnect = bt_on_disconnect,
        .ud            = NULL,
        .idle          = bt_on_idle,
    };
    hci_t hci;
    int attempt = ++g_bt_attempt;

    debug_log_line("BT init try %d/%d on internal chip (/dev/ugen0.2)",
                   attempt, BT_OPEN_TRIES);
    if (hci_usb_open(&hci)) {
        g_bt_host = host_open(hci, BT_DB_PATH, &ev);
        if (g_bt_host) {
            unsigned char bd[6];
            char bd_str[18];
            host_bd_addr(g_bt_host, bd);
            fmt_bt_addr(bd_str, bd);
            g_bt_state = WEB_BT_OK;
            g_bt_reason[0] = '\0';
            debug_notify("Debug: BT ready (%s, %d paired) - open http://%s:%d",
                         bd_str, host_paired_count(g_bt_host), g_ip, WEB_UI_PORT);
            return;
        }
        hci.ops->close(hci.ctx);
    }

    if (attempt >= BT_OPEN_TRIES) {
        g_bt_state = WEB_BT_FAILED;
        snprintf(g_bt_reason, sizeof(g_bt_reason),
                 "Internal BT chip (/dev/ugen0.2) did not answer after %d tries. Check log.",
                 attempt);
        debug_notify("Debug: BT FAILED after %d tries - see web log", attempt);
        return;
    }
    g_bt_next_ms = now_ms + BT_RETRY_MS;
}

static void bt_lost(const char *why)
{
    debug_log_line("BT transport lost: %s", why);
    if (g_bt_host) {
        host_close(g_bt_host);
        g_bt_host = NULL;
    }
    g_bt_state = WEB_BT_FAILED;
    snprintf(g_bt_reason, sizeof(g_bt_reason),
             "Bluetooth lost (%s). Press Retry Bluetooth.", why);
    debug_notify("Debug: BT lost - %s", why);
}

/* ---- Web UI callbacks ------------------------------------------------------ */

static int web_get_connected(WebConnectedSlot *out, int max_slots)
{
    int count = 0;

    for (int i = 0; i < MAX_CONTROLLERS && count < max_slots; i++) {
        if (!vpads[i])
            continue;
        if (vpad_is_bt[i]) {
            int bs = -1;
            for (int b = 0; b < HOST_MAX_PADS; b++) {
                if (bt_to_vpad[b] == i) {
                    bs = b;
                    break;
                }
            }
            if (bs < 0)
                continue;
            WebConnectedSlot *s = &out[count++];
            memset(s, 0, sizeof(*s));
            s->slot = i;
            s->is_bt = true;
            s->bt_slot = bs;
            snprintf(s->name, sizeof(s->name), "%s",
                     bt_names[bs][0] ? bt_names[bs] : "Bluetooth Controller");
            snprintf(s->addr, sizeof(s->addr), "%s", bt_addrs[bs]);
            s->vpad_handle = vpads[i]->handle;
            s->reports = bt_reports[bs];
            s->battery = bt_battery[bs];
            s->charging = bt_charging[bs];
        } else if (controllers[i].state == CTRL_STATE_CONNECTED) {
            WebConnectedSlot *s = &out[count++];
            memset(s, 0, sizeof(*s));
            s->slot = i;
            s->is_bt = false;
            s->bt_slot = -1;
            snprintf(s->name, sizeof(s->name), "%s",
                     controllers[i].driver ? controllers[i].driver->name : "USB Controller");
            s->vpad_handle = vpads[i]->handle;
            s->reports = stats[i].total_reports;
            s->battery = -1;
            s->charging = false;
        }
    }
    return count;
}

static bool web_press_ps(int slot)
{
    if (slot < 0 || slot >= MAX_CONTROLLERS || !vpads[slot])
        return false;
    ps_pulse_until_us[slot] = get_time_us() + PS_PULSE_US;
    NormalizedInput in = last_inputs[slot];
    in.ps_button = true;
    in.timestamp_us = get_time_us();
    vpad_submit_input(vpads[slot], &in);
    debug_log_line("web: PS button pulsed on slot %d", slot + 1);
    return true;
}

static void web_on_notify(const char *msg)
{
    debug_notify("%s", msg);
}

static void tick_ps_pulses(uint64_t now_us)
{
    for (int i = 0; i < MAX_CONTROLLERS; i++) {
        if (!ps_pulse_until_us[i])
            continue;
        if (!vpads[i]) {
            ps_pulse_until_us[i] = 0;
            continue;
        }
        if (now_us >= ps_pulse_until_us[i]) {
            ps_pulse_until_us[i] = 0;
            NormalizedInput in = last_inputs[i];
            in.timestamp_us = now_us;
            vpad_submit_input(vpads[i], &in);
        }
    }
}

/* ---- USB polling ----------------------------------------------------------- */

/* USB vanished: keep the virtual DualSense registered for a moment so a
 * short controller re-enumeration doesn't look like an unplug to the PS5. */
static void begin_grace(int i, uint64_t now)
{
    debug_log_line("slot %d: USB lost, holding DualSense for %llu ms",
                   i, (unsigned long long)(RESUME_GRACE_US / 1000));
    release_usb(i);
    submit_neutral(i);
    stats[i].grace_deadline_us = now + RESUME_GRACE_US;
    stats[i].window_start_us = 0;
}

static void expire_grace(uint64_t now)
{
    for (int i = 0; i < MAX_CONTROLLERS; i++) {
        if (stats[i].grace_deadline_us && now >= stats[i].grace_deadline_us) {
            const char *name = controllers[i].driver ? controllers[i].driver->name : "Controller";
            debug_notify("%s disconnected", name);
            drop_slot(i, "did not come back");
        }
    }
}

static int pick_usb_slot(const ControllerDriver *drv)
{
    for (int i = 0; i < MAX_CONTROLLERS; i++)
        if (stats[i].grace_deadline_us && controllers[i].driver == drv)
            return i;
    return find_free_vpad_slot();
}

static void attach_new_controllers(void)
{
    if (get_time_us() < next_attach_us)
        return;

    for (;;) {
        Controller found;
        memset(&found, 0, sizeof(found));
        found.fd = -1;
        if (usb_open_next_controller(&found) != 0)
            return;

        int i = pick_usb_slot(found.driver);
        if (i < 0) {
            debug_log_line("no free slot for %s", found.driver->name);
            usb_close_device(found.fd);
            next_attach_us = get_time_us() + RETRY_BACKOFF_US;
            return;
        }

        Controller *ctrl = &controllers[i];
        bool resuming = stats[i].grace_deadline_us != 0;
        *ctrl = found;
        ctrl->slot = i;

        if (ctrl->driver->init(ctrl) != 0) {
            release_usb(i);
            if (!resuming)
                ctrl->driver = NULL;
            return;
        }
        if (ctrl->driver->setup && ctrl->driver->setup(ctrl) != 0) {
            debug_log_line("slot %d: setup failed, will retry", i);
            release_usb(i);
            if (!resuming)
                ctrl->driver = NULL;
            next_attach_us = get_time_us() + RETRY_BACKOFF_US;
            return;
        }

        if (resuming) {
            stats[i].grace_deadline_us = 0;
            ctrl->state = CTRL_STATE_CONNECTED;
            debug_log_line("slot %d: %s resumed on vpad handle=%d",
                           i, ctrl->driver->name, vpads[i]->handle);
            continue;
        }

        vpads[i] = vpad_create(VPAD_DEFAULT_USER);
        if (!vpads[i]) {
            debug_log_line("vpad_create failed errno=%d", errno);
            drop_slot(i, "no virtual pad");
            next_attach_us = get_time_us() + RETRY_BACKOFF_US;
            if (!vpad_failure_notified) {
                vpad_failure_notified = true;
                debug_notify("XInputPS5: could not create virtual DualSense (errno=%d)", errno);
            }
            return;
        }

        vpad_is_bt[i] = false;
        init_neutral_input(&last_inputs[i]);
        ctrl->state = CTRL_STATE_CONNECTED;
        debug_log_line("slot %d: %s -> vpad handle=%d",
                       i, ctrl->driver->name, vpads[i]->handle);
        debug_notify("%s connected as DualSense (slot %d)", ctrl->driver->name, i + 1);
    }
}

static void send_keepalive(Controller *ctrl)
{
    uint8_t out[64];
    if (!ctrl->driver->build_output)
        return;
    int len = ctrl->driver->build_output(ctrl, 0, 0, 0, 0, 0, out, sizeof(out));
    if (len > 0)
        usb_write_report(ctrl->fd, out, len);
}

static void poll_slot(int i, uint64_t now)
{
    Controller *ctrl = &controllers[i];
    SlotStats *st = &stats[i];
    uint8_t buf[64];
    NormalizedInput input;
    bool have_input = false;

    if (st->window_start_us == 0) {
        st->window_start_us = now;
        st->last_report_us = now;
        st->last_keepalive_us = now;
    }

    for (;;) {
        int n = usb_read_report(ctrl->fd, buf, sizeof(buf));
        if (n < 0) {
            debug_log_line("slot %d: read failed errno=%d, %llu ms since last report",
                           i, errno, (unsigned long long)((now - st->last_report_us) / 1000));
            begin_grace(i, now);
            return;
        }
        if (n == 0)
            break;
        st->reports++;
        st->last_report_us = now;
        if (st->total_reports++ < 2) {
            char hex[3 * 24 + 1] = {0};
            for (int k = 0; k < n && k < 24; k++)
                snprintf(hex + 3 * k, 4, "%02x ", buf[k]);
            debug_log_line("slot %d: raw report (%d bytes): %s", i, n, hex);
        }
        if (st->stalled) {
            st->stalled = false;
            debug_log_line("slot %d: reports resumed", i);
        }
        if (ctrl->driver->parse_input(ctrl, buf, n, &input) == 0)
            have_input = true;
    }

    if (!st->stalled && now - st->last_report_us > STALL_US) {
        st->stalled = true;
        debug_log_line("slot %d: no reports for %llu ms",
                       i, (unsigned long long)((now - st->last_report_us) / 1000));
    }

    if (have_input) {
        if (input.ps_button != st->ps_down) {
            st->ps_down = input.ps_button;
            debug_log_line("slot %d: Home/PS %s", i,
                           input.ps_button ? "pressed" : "released");
        }
        if (ps_pulse_until_us[i] && now < ps_pulse_until_us[i])
            input.ps_button = true;
        input.timestamp_us = now;
        last_inputs[i] = input;
        if (vpad_submit_input(vpads[i], &input) != 0 && st->submits_failed++ == 0)
            debug_log_line("slot %d: input submit failed errno=%d", i, errno);
    }

    if (now - st->last_keepalive_us >= KEEPALIVE_US) {
        st->last_keepalive_us = now;
        send_keepalive(ctrl);
    }

    if (now - st->window_start_us >= STATS_WINDOW_US) {
        debug_log_line("slot %d: %u reports/5s, %u submit failures",
                       i, st->reports, st->submits_failed);
        st->window_start_us = now;
        st->reports = 0;
        st->submits_failed = 0;
    }
}

/* ---- Startup debug notifications ------------------------------------------- */

static void notify_usb_inventory(void)
{
    UsbScanEntry list[USB_SCAN_MAX];
    int n = usb_scan_inventory(list, USB_SCAN_MAX);
    if (n < 0) {
        debug_notify("Debug: USB scan failed (/dev open error)");
        return;
    }
    if (n == 0) {
        debug_notify("Debug: USB scan found 0 /dev/ugen* devices");
        return;
    }

    char summary[220];
    size_t pos = 0;
    int shown = 0;
    for (int i = 0; i < n; i++) {
        debug_log_line("USB ugen%s: %04x:%04x [%s]",
                       list[i].name, list[i].vendor_id, list[i].product_id, list[i].status);
        if (shown < 5) {
            int k = snprintf(summary + pos, sizeof(summary) - pos, "%s%04x:%04x%s",
                             shown == 0 ? "" : ", ",
                             list[i].vendor_id, list[i].product_id,
                             list[i].matched ? "*" :
                             (strcmp(list[i].status, "Internal BT chip") == 0 ? "(BT)" : ""));
            if (k > 0 && (size_t)k < sizeof(summary) - pos) {
                pos += (size_t)k;
                shown++;
            }
        }
    }
    debug_notify("Debug: USB %d dev(s): %s%s", n, summary, n > shown ? ", ..." : "");
}

int main(void)
{
    signal(SIGINT,  signal_handler);
    signal(SIGTERM, signal_handler);
    signal(SIGPIPE, SIG_IGN);

    g_start_ms = get_time_ms();
    snprintf(g_version_str, sizeof(g_version_str), "%d.%d.%d",
             XINPUTPS5_VERSION_MAJOR,
             XINPUTPS5_VERSION_MINOR,
             XINPUTPS5_VERSION_PATCH);

    debug_log_init(DEBUG_LOG_PATH);
    debug_notify("Debug: XInputPS5 v%s loaded (pid %d)", g_version_str, getpid());

    take_over_previous_instance();
    controller_drivers_init();
    debug_notify("Debug: Drivers OK (Switch Pro, X360, Xbox One/Series USB + BT)");

    memset(controllers, 0, sizeof(controllers));
    for (int i = 0; i < MAX_CONTROLLERS; i++) {
        controllers[i].fd = -1;
        init_neutral_input(&last_inputs[i]);
    }
    for (int i = 0; i < HOST_MAX_PADS; i++) {
        bt_to_vpad[i] = -1;
        bt_battery[i] = -1;
    }

    if (vpad_init() != 0) {
        g_hid_ok = false;
        g_hid_errno = errno;
        debug_notify("Debug: /dev/hid FAILED (errno=%d) - virtual pads disabled", g_hid_errno);
    } else {
        g_hid_ok = true;
        g_hid_errno = 0;
        debug_notify("Debug: /dev/hid OK");
    }

    usb_init();
    notify_usb_inventory();

    web_ui_local_ip(g_ip);
    WebUiConfig wcfg = {
        .bt_host       = &g_bt_host,
        .bt_state      = &g_bt_state,
        .bt_reason     = g_bt_reason,
        .bt_retry      = &g_bt_retry,
        .hid_ok        = &g_hid_ok,
        .hid_errno     = &g_hid_errno,
        .running       = &running,
        .version       = g_version_str,
        .ip            = g_ip,
        .pid           = getpid(),
        .start_ms      = g_start_ms,
        .get_connected = web_get_connected,
        .press_ps      = web_press_ps,
        .on_notify     = web_on_notify,
    };
    if (web_ui_start(&wcfg, WEB_UI_PORT) == 0) {
        debug_notify("Web app ready: http://%s:%d", g_ip, WEB_UI_PORT);
    } else {
        debug_notify("Debug: Web app FAILED on port %d (errno=%d)", WEB_UI_PORT, errno);
    }

    if (g_hid_ok) {
        bt_begin_init();
    } else {
        g_bt_state = WEB_BT_FAILED;
        snprintf(g_bt_reason, sizeof(g_bt_reason),
                 "/dev/hid open failed (errno=%d); Bluetooth was not started.", g_hid_errno);
    }

    unsigned frame = 0;
    while (running) {
        uint64_t frame_start_us = get_time_us();
        uint64_t frame_start_ms = frame_start_us / 1000ULL;

        web_ui_poll();

        if (g_hid_ok && frame++ % SCAN_EVERY_N == 0)
            attach_new_controllers();

        for (int i = 0; i < MAX_CONTROLLERS; i++) {
            if (controllers[i].state == CTRL_STATE_CONNECTED)
                poll_slot(i, frame_start_us);
        }
        expire_grace(frame_start_us);
        tick_ps_pulses(frame_start_us);

        if (g_bt_host) {
            host_poll(g_bt_host, 0);
            if (host_transport_lost(g_bt_host))
                bt_lost("chip stopped answering");
        } else if (g_bt_state == WEB_BT_TRYING && frame_start_ms >= g_bt_next_ms) {
            bt_try_open(frame_start_ms);
        }

        if (g_bt_retry) {
            g_bt_retry = false;
            if (g_hid_ok && !g_bt_host) {
                debug_log_line("retrying internal Bluetooth at user request");
                bt_begin_init();
            }
        }

        uint64_t elapsed = get_time_us() - frame_start_us;
        if (elapsed < POLL_INTERVAL_US)
            usleep((useconds_t)(POLL_INTERVAL_US - elapsed));
    }

    debug_log_line("shutting down");
    web_ui_stop();
    if (g_bt_host) {
        host_close(g_bt_host);
        g_bt_host = NULL;
    }
    for (int i = 0; i < MAX_CONTROLLERS; i++)
        if (controllers[i].state == CTRL_STATE_CONNECTED || vpads[i])
            drop_slot(i, "shutdown");
    vpad_shutdown();
    usb_shutdown();
    debug_notify("XInputPS5 stopped");
    debug_log_shutdown();
    return 0;
}
