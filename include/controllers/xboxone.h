/*
 * Wired Xbox One / One S / Elite / Adaptive / Series X|S controllers over USB/GIP.
 *
 * Official USB PIDs follow Linux drivers/input/joystick/xpad.c.
 */

#ifndef XBOXONE_H
#define XBOXONE_H

#include "../controller.h"

#define XBOXONE_VID                 0x045E
#define XBOXONE_1537_PID            0x02D1
#define XBOXONE_2015_PID            0x02DD
#define XBOXONE_ELITE_PID           0x02E3
#define XBOXONE_S_PID               0x02EA
#define XBOXONE_ELITE2_PID          0x0B00
#define XBOXONE_ADAPTIVE_PID        0x0B0A
#define XBOXONE_SERIES_PID          0x0B12

#define XBOXONE_GIP_CMD_ACK         0x01
#define XBOXONE_GIP_CMD_POWER       0x05
#define XBOXONE_GIP_CMD_AUTH        0x06
#define XBOXONE_GIP_CMD_VIRTUAL_KEY 0x07
#define XBOXONE_GIP_CMD_LED         0x0A
#define XBOXONE_GIP_CMD_INPUT       0x20

#define XBOXONE_GIP_OPT_ACK         0x10
#define XBOXONE_GIP_OPT_INTERNAL    0x20

#define XBOXONE_GIP_HEADER_SIZE     4
#define XBOXONE_GIP_INPUT_SIZE      14

/* Primary model 1537 driver (kept for compatibility). */
const ControllerDriver *xboxone_get_driver(void);

/* Register all supported wired Xbox One / One S / Elite / Series X|S USB drivers. */
void xboxone_register_drivers(void);

#endif /* XBOXONE_H */
