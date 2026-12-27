/*
 * USB transport over FreeBSD ugen nodes (see usb.h).
 */

#include "../../include/transport/usb.h"
#include "../../include/controller.h"
#include "../../include/debug_log.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <dirent.h>
#include <sys/ioctl.h>
#include <dev/usb/usb.h>
#include <dev/usb/usb_ioctl.h>

#define REJECT_MAX  32
#define NAME_LEN    16

static UsbDevice    usb_devices[USB_MAX_DEVICES];
static UsbScanEntry scan_cache[USB_SCAN_MAX];
static int          scan_cache_count;

/* Devices whose descriptor we read and that no driver supports. Rebuilt on
 * every scan from the nodes still present, so a reused address is retried.
 * Keeps the fast rescan from re-opening the PS5's internal USB devices. */
static char rejected[REJECT_MAX][NAME_LEN];
static int  rejected_count;

int usb_init(void)
{
    memset(usb_devices, 0, sizeof(usb_devices));
    memset(scan_cache, 0, sizeof(scan_cache));
    scan_cache_count = 0;
    rejected_count = 0;
    return 0;
}

static void record_scan_entry(const char *name, uint16_t vid, uint16_t pid,
                              const char *status, bool matched)
{
    for (int i = 0; i < scan_cache_count; i++) {
        if (strcmp(scan_cache[i].name, name) == 0) {
            scan_cache[i].vendor_id = vid;
            scan_cache[i].product_id = pid;
            snprintf(scan_cache[i].status, sizeof(scan_cache[i].status), "%s", status);
            scan_cache[i].matched = matched;
            return;
        }
    }
    if (scan_cache_count < USB_SCAN_MAX) {
        UsbScanEntry *e = &scan_cache[scan_cache_count++];
        snprintf(e->name, sizeof(e->name), "%s", name);
        e->vendor_id = vid;
        e->product_id = pid;
        snprintf(e->status, sizeof(e->status), "%s", status);
        e->matched = matched;
    }
}

int usb_scan_inventory(UsbScanEntry *out, int max_entries)
{
    DIR *d = opendir("/dev");
    if (!d) {
        debug_log_line("usb: opendir(/dev) failed errno=%d", errno);
        return -1;
    }

    scan_cache_count = 0;
    memset(scan_cache, 0, sizeof(scan_cache));

    struct dirent *ent;
    while ((ent = readdir(d))) {
        if (strncmp(ent->d_name, "ugen", 4) != 0)
            continue;
        const char *name = ent->d_name + 4;
        char path[64];
        snprintf(path, sizeof(path), "/dev/usb/%s.0", name);

        int cfd = open(path, O_RDONLY);
        if (cfd < 0)
            cfd = open(path, O_RDWR);
        if (cfd < 0) {
            char msg[48];
            snprintf(msg, sizeof(msg), "open err %d", errno);
            record_scan_entry(name, 0, 0, msg, false);
            continue;
        }

        struct usb_device_descriptor dd;
        memset(&dd, 0, sizeof(dd));
        if (ioctl(cfd, USB_GET_DEVICE_DESC, &dd) != 0) {
            char msg[48];
            snprintf(msg, sizeof(msg), "desc err %d", errno);
            record_scan_entry(name, 0, 0, msg, false);
            close(cfd);
            continue;
        }
        close(cfd);

        uint16_t vid = UGETW(dd.idVendor);
        uint16_t pid = UGETW(dd.idProduct);
        const ControllerDriver *drv = controller_driver_find(vid, pid);
        if (drv) {
            record_scan_entry(name, vid, pid, drv->name, true);
        } else if (strcmp(name, "0.2") == 0 || (vid == 0x0e8d && pid == 0x3603) ||
                   dd.bDeviceClass == 0xE0) {
            record_scan_entry(name, vid, pid, "Internal BT chip", false);
        } else {
            record_scan_entry(name, vid, pid, "ignored", false);
        }
    }
    closedir(d);

    int count = scan_cache_count;
    if (out && max_entries > 0) {
        if (count > max_entries)
            count = max_entries;
        memcpy(out, scan_cache, (size_t)count * sizeof(UsbScanEntry));
    }
    return scan_cache_count;
}

int usb_get_inventory(const UsbScanEntry **out)
{
    if (out)
        *out = scan_cache;
    return scan_cache_count;
}

static bool is_held(const char *name)
{
    for (int i = 0; i < USB_MAX_DEVICES; i++)
        if (usb_devices[i].active && strcmp(usb_devices[i].name, name) == 0)
            return true;
    return false;
}

static void reject(const char *name)
{
    if (rejected_count < REJECT_MAX)
        snprintf(rejected[rejected_count++], NAME_LEN, "%s", name);
}

static int try_open(const char *name, Controller *ctrl)
{
    char path[64];
    snprintf(path, sizeof(path), "/dev/usb/%s.0", name);

    int cfd = open(path, O_RDWR);
    if (cfd < 0) return -1;

    struct usb_device_descriptor dd;
    memset(&dd, 0, sizeof(dd));
    if (ioctl(cfd, USB_GET_DEVICE_DESC, &dd) != 0) {
        close(cfd);
        return -1;
    }
    uint16_t vid = UGETW(dd.idVendor);
    uint16_t pid = UGETW(dd.idProduct);

    const ControllerDriver *drv = controller_driver_find(vid, pid);
    if (!drv) {
        if (strcmp(name, "0.2") == 0 || (vid == 0x0e8d && pid == 0x3603) ||
            dd.bDeviceClass == 0xE0) {
            record_scan_entry(name, vid, pid, "Internal BT chip", false);
        } else {
            record_scan_entry(name, vid, pid, "ignored", false);
        }
        reject(name);
        close(cfd);
        return -1;
    }

    UsbDevice *slot = NULL;
    for (int i = 0; i < USB_MAX_DEVICES; i++)
        if (!usb_devices[i].active) { slot = &usb_devices[i]; break; }
    if (!slot) {
        close(cfd);
        return -1;
    }

    int iface = 0;
    ioctl(cfd, USB_IFACE_DRIVER_DETACH, &iface);
    iface = 0;
    if (ioctl(cfd, USB_CLAIM_INTERFACE, &iface) != 0)
        debug_log_line("usb %s: claim interface errno=%d", name, errno);

    /* ugen exposes each direction of an endpoint separately and refuses an
     * open in a direction the endpoint lacks (EPERM), so probe for the first
     * IN and first OUT endpoint instead of assuming one bidirectional ep. */
    int in_fd = -1, out_fd = -1, in_ep = 0, out_ep = 0;
    for (int ep = 1; ep <= USB_MAX_ENDPOINT && in_fd < 0; ep++) {
        snprintf(path, sizeof(path), "/dev/usb/%s.%d", name, ep);
        in_fd = open(path, O_RDONLY | O_NONBLOCK);
        in_ep = ep;
    }
    for (int ep = 1; ep <= USB_MAX_ENDPOINT && out_fd < 0; ep++) {
        snprintf(path, sizeof(path), "/dev/usb/%s.%d", name, ep);
        out_fd = open(path, O_WRONLY | O_NONBLOCK);
        out_ep = ep;
    }
    if (in_fd < 0) {
        debug_log_line("usb %s: no readable endpoint, skipping device", name);
        record_scan_entry(name, vid, pid, "no IN ep", false);
        if (out_fd >= 0) close(out_fd);
        close(cfd);
        reject(name);
        return -1;
    }
    int one = 1;
    ioctl(in_fd, USB_SET_RX_SHORT_XFER, &one);
    debug_log_line("usb %s: IN ep%d, OUT %s%d", name, in_ep,
                   out_fd >= 0 ? "ep" : "none ", out_fd >= 0 ? out_ep : 0);

    slot->ctrl_fd    = cfd;
    slot->in_fd      = in_fd;
    slot->out_fd     = out_fd;
    slot->vendor_id  = vid;
    slot->product_id = pid;
    snprintf(slot->name, NAME_LEN, "%s", name);
    slot->active     = true;

    ctrl->driver     = drv;
    ctrl->transport  = TRANSPORT_USB;
    ctrl->fd         = in_fd;
    ctrl->vendor_id  = vid;
    ctrl->product_id = pid;
    ctrl->state      = CTRL_STATE_CONNECTING;

    record_scan_entry(name, vid, pid, drv->name, true);
    debug_log_line("usb %s: opened %s (%04x:%04x)", name, drv->name, vid, pid);
    return 0;
}

int usb_open_next_controller(Controller *ctrl)
{
    DIR *d = opendir("/dev");
    if (!d) return -1;

    char prev[REJECT_MAX][NAME_LEN];
    int  prev_count = rejected_count;
    memcpy(prev, rejected, sizeof(prev));
    rejected_count = 0;

    int result = -1;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (strncmp(e->d_name, "ugen", 4) != 0) continue;
        const char *name = e->d_name + 4;

        bool was_rejected = false;
        for (int i = 0; i < prev_count && !was_rejected; i++)
            was_rejected = strcmp(prev[i], name) == 0;
        if (was_rejected) {
            reject(name);
            continue;
        }
        if (result == 0 || is_held(name)) continue;
        if (try_open(name, ctrl) == 0) result = 0;
    }
    closedir(d);
    return result;
}

int usb_read_report(int fd, uint8_t *buf, int max_len)
{
    int n = read(fd, buf, max_len);
    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK)
            return 0;
        return -1;
    }
    return n;
}

static UsbDevice *find_by_in_fd(int fd)
{
    for (int i = 0; i < USB_MAX_DEVICES; i++)
        if (usb_devices[i].active && usb_devices[i].in_fd == fd)
            return &usb_devices[i];
    return NULL;
}

int usb_write_report(int fd, const uint8_t *buf, int len)
{
    UsbDevice *dev = find_by_in_fd(fd);
    if (!dev || dev->out_fd < 0) return -1;
    int n = write(dev->out_fd, buf, len);
    if (n < 0) return -1;
    return n;
}

static void close_device(UsbDevice *dev)
{
    close(dev->in_fd);
    if (dev->out_fd >= 0) close(dev->out_fd);
    close(dev->ctrl_fd);
    dev->active = false;
}

void usb_close_device(int fd)
{
    UsbDevice *dev = find_by_in_fd(fd);
    if (dev) close_device(dev);
}

void usb_shutdown(void)
{
    for (int i = 0; i < USB_MAX_DEVICES; i++)
        if (usb_devices[i].active)
            close_device(&usb_devices[i]);
}
