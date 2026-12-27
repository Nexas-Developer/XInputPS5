/*
 * Wired Xbox One / One S / Elite / Elite 2 / Adaptive / Series X|S USB driver.
 *
 * Uses Microsoft's Xbox Game Input Protocol (GIP) over USB interrupt endpoints.
 * Init sequences, Guide-button ACK, Share-button offset, and PIDs follow
 * Linux drivers/input/joystick/xpad.c.
 */

#include "../../include/controllers/xboxone.h"
#include "../../include/debug_log.h"
#include "../../include/transport/usb.h"

#include <stdint.h>
#include <string.h>

#define XBOXONE_STICK_DEADZONE 4096

/* Common GIP init packets (from Linux xpad.c). */
static const uint8_t pkt_power_on[] = {
    XBOXONE_GIP_CMD_POWER, XBOXONE_GIP_OPT_INTERNAL, 0x00, 0x01, 0x00
};

/* Required for Xbox One S (02ea) and Elite 2 (0b00) previously used via BT. */
static const uint8_t pkt_s_init[] = {
    XBOXONE_GIP_CMD_POWER, XBOXONE_GIP_OPT_INTERNAL, 0x00, 0x0F, 0x06
};

/* Solid white Xbox logo LED on connect. */
static const uint8_t pkt_led_on[] = {
    XBOXONE_GIP_CMD_LED, XBOXONE_GIP_OPT_INTERNAL, 0x00, 0x03, 0x00, 0x01, 0x14
};

/* Completes initialization on pads expecting auth-done. */
static const uint8_t pkt_auth_done[] = {
    XBOXONE_GIP_CMD_AUTH, XBOXONE_GIP_OPT_INTERNAL, 0x00, 0x02, 0x01, 0x00
};

typedef struct {
    NormalizedInput last;
    bool            has_last;
} XboxOneState;

static XboxOneState g_states[MAX_CONTROLLERS];

static uint16_t read_le16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static int32_t read_le_s16(const uint8_t *p)
{
    uint16_t value = read_le16(p);
    return (value & 0x8000u) ? ((int32_t)value - 65536) : (int32_t)value;
}

static uint8_t normalize_axis(int32_t value)
{
    if (value > -XBOXONE_STICK_DEADZONE && value < XBOXONE_STICK_DEADZONE)
        return 128;

    if (value >= XBOXONE_STICK_DEADZONE) {
        int32_t usable = 32767 - XBOXONE_STICK_DEADZONE;
        int32_t scaled = ((value - XBOXONE_STICK_DEADZONE) * 127) / usable;
        return (uint8_t)(128 + scaled);
    }

    int32_t magnitude = -value;
    int32_t usable = 32768 - XBOXONE_STICK_DEADZONE;
    int32_t scaled = ((magnitude - XBOXONE_STICK_DEADZONE) * 128) / usable;
    return (uint8_t)(128 - scaled);
}

static uint8_t normalize_trigger(uint16_t value)
{
    if (value > 1023)
        value = 1023;
    return (uint8_t)((value * 255u) / 1023u);
}

static void init_neutral(NormalizedInput *in)
{
    memset(in, 0, sizeof(*in));
    in->left_stick_x  = 128;
    in->left_stick_y  = 128;
    in->right_stick_x = 128;
    in->right_stick_y = 128;
}

static int xboxone_init(Controller *ctrl)
{
    if (!ctrl || ctrl->slot < 0 || ctrl->slot >= MAX_CONTROLLERS)
        return -1;

    XboxOneState *st = &g_states[ctrl->slot];
    init_neutral(&st->last);
    st->has_last = false;
    ctrl->priv = st;
    return 0;
}

static void send_init_pkt(int fd, const char *label, const uint8_t *pkt, int len)
{
    int written = usb_write_report(fd, pkt, len);
    if (written != len)
        debug_log_line("xboxone: init %s write returned %d (expected %d)", label, written, len);
}

static int xboxone_setup(Controller *ctrl)
{
    if (!ctrl || ctrl->fd < 0)
        return -1;

    uint16_t pid = ctrl->product_id;
    send_init_pkt(ctrl->fd, "power_on", pkt_power_on, (int)sizeof(pkt_power_on));
    if (pid == XBOXONE_S_PID || pid == XBOXONE_ELITE2_PID)
        send_init_pkt(ctrl->fd, "s_init", pkt_s_init, (int)sizeof(pkt_s_init));
    send_init_pkt(ctrl->fd, "led_on", pkt_led_on, (int)sizeof(pkt_led_on));
    send_init_pkt(ctrl->fd, "auth_done", pkt_auth_done, (int)sizeof(pkt_auth_done));

    debug_log_line("xboxone: GIP init sent for %04x:%04x", ctrl->vendor_id, pid);
    return 0;
}

static void ack_virtual_key(int fd, uint8_t seq)
{
    uint8_t ack[] = {
        XBOXONE_GIP_CMD_ACK, XBOXONE_GIP_OPT_INTERNAL, seq, 0x09,
        0x00, XBOXONE_GIP_CMD_VIRTUAL_KEY, XBOXONE_GIP_OPT_INTERNAL,
        0x02, 0x00, 0x00, 0x00, 0x00, 0x00
    };
    usb_write_report(fd, ack, (int)sizeof(ack));
}

static int xboxone_parse_input(Controller *ctrl,
                               const uint8_t *report,
                               int len,
                               NormalizedInput *out)
{
    if (!ctrl || !report || !out || len < XBOXONE_GIP_HEADER_SIZE)
        return -1;

    XboxOneState *st = (XboxOneState *)ctrl->priv;
    if (!st)
        return -1;

    /* Xbox / Guide button arrives as a separate GIP virtual-key report. */
    if (report[0] == XBOXONE_GIP_CMD_VIRTUAL_KEY && len >= 5) {
        if (report[1] == (XBOXONE_GIP_OPT_ACK | XBOXONE_GIP_OPT_INTERNAL))
            ack_virtual_key(ctrl->fd, report[2]);

        st->last.ps_button = (report[4] & 0x03u) != 0;
        if (!st->has_last) {
            st->last.left_stick_x  = 128;
            st->last.left_stick_y  = 128;
            st->last.right_stick_x = 128;
            st->last.right_stick_y = 128;
            st->has_last = true;
        }
        *out = st->last;
        return 0;
    }

    /* Main gamepad input report (GIP length is LEB128, payload >= 14 bytes). */
    uint8_t payload_len = report[3];
    if (report[0] != XBOXONE_GIP_CMD_INPUT ||
        (payload_len & 0x80u) != 0 ||
        payload_len < XBOXONE_GIP_INPUT_SIZE ||
        len < XBOXONE_GIP_HEADER_SIZE + payload_len)
        return -1;

    const uint8_t *p = report + XBOXONE_GIP_HEADER_SIZE;
    bool prev_ps = st->last.ps_button;
    memset(out, 0, sizeof(*out));

    /* Payload byte 0: Menu, View, and the four face buttons. */
    out->options  = (p[0] & (1u << 2)) != 0; /* Menu -> Options */
    out->create   = (p[0] & (1u << 3)) != 0; /* View -> Create */
    out->cross    = (p[0] & (1u << 4)) != 0; /* A -> Cross */
    out->circle   = (p[0] & (1u << 5)) != 0; /* B -> Circle */
    out->square   = (p[0] & (1u << 6)) != 0; /* X -> Square */
    out->triangle = (p[0] & (1u << 7)) != 0; /* Y -> Triangle */
    out->ps_button = prev_ps;

    /* Payload byte 1: D-pad, bumpers, and stick clicks. */
    out->dpad_up    = (p[1] & (1u << 0)) != 0;
    out->dpad_down  = (p[1] & (1u << 1)) != 0;
    out->dpad_left  = (p[1] & (1u << 2)) != 0;
    out->dpad_right = (p[1] & (1u << 3)) != 0;
    out->l1         = (p[1] & (1u << 4)) != 0;
    out->r1         = (p[1] & (1u << 5)) != 0;
    out->l3         = (p[1] & (1u << 6)) != 0;
    out->r3         = (p[1] & (1u << 7)) != 0;

    out->l2_analog = normalize_trigger(read_le16(p + 2));
    out->r2_analog = normalize_trigger(read_le16(p + 4));

    out->left_stick_x  = normalize_axis(read_le_s16(p + 6));
    out->left_stick_y  = normalize_axis(-read_le_s16(p + 8));
    out->right_stick_x = normalize_axis(read_le_s16(p + 10));
    out->right_stick_y = normalize_axis(-read_le_s16(p + 12));

    /* Xbox Series X|S Share button (see MAP_SHARE_OFFSET = 26 in Linux xpad.c). */
    if (ctrl->product_id == XBOXONE_SERIES_PID && len >= 26) {
        if (report[len - 26] & 0x01u)
            out->create = true;
    }

    st->last = *out;
    st->has_last = true;
    return 0;
}

static int xboxone_build_output(Controller *ctrl,
                                uint8_t large_motor,
                                uint8_t small_motor,
                                uint8_t r,
                                uint8_t g,
                                uint8_t b,
                                uint8_t *buf,
                                int max_len)
{
    (void)ctrl; (void)large_motor; (void)small_motor;
    (void)r; (void)g; (void)b; (void)buf; (void)max_len;
    return 0;
}

static void xboxone_cleanup(Controller *ctrl)
{
    if (ctrl)
        ctrl->priv = NULL;
}

#define XBOXONE_DRIVER(sym, label, pid_val)               \
    static const ControllerDriver sym = {                 \
        .name         = label,                            \
        .type         = CTRL_TYPE_XBOX_ONE,               \
        .vendor_id    = XBOXONE_VID,                      \
        .product_id   = pid_val,                          \
        .init         = xboxone_init,                     \
        .setup        = xboxone_setup,                    \
        .parse_input  = xboxone_parse_input,              \
        .build_output = xboxone_build_output,             \
        .cleanup      = xboxone_cleanup,                  \
    }

XBOXONE_DRIVER(drv_xb1_1537,     "Xbox One (Model 1537 / USB)",    XBOXONE_1537_PID);
XBOXONE_DRIVER(drv_xb1_2015,     "Xbox One (2015 / USB)",          XBOXONE_2015_PID);
XBOXONE_DRIVER(drv_xb1_elite,    "Xbox One Elite (USB)",           XBOXONE_ELITE_PID);
XBOXONE_DRIVER(drv_xb1_s,        "Xbox One S (USB)",               XBOXONE_S_PID);
XBOXONE_DRIVER(drv_xb1_elite2,   "Xbox Elite Series 2 (USB)",      XBOXONE_ELITE2_PID);
XBOXONE_DRIVER(drv_xb1_adaptive, "Xbox Adaptive Controller (USB)", XBOXONE_ADAPTIVE_PID);
XBOXONE_DRIVER(drv_xb_series,    "Xbox Series X|S (USB)",          XBOXONE_SERIES_PID);

const ControllerDriver *xboxone_get_driver(void)
{
    return &drv_xb1_1537;
}

void xboxone_register_drivers(void)
{
    controller_driver_register(&drv_xb1_1537);
    controller_driver_register(&drv_xb1_2015);
    controller_driver_register(&drv_xb1_elite);
    controller_driver_register(&drv_xb1_s);
    controller_driver_register(&drv_xb1_elite2);
    controller_driver_register(&drv_xb1_adaptive);
    controller_driver_register(&drv_xb_series);
}
