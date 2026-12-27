<p align="center">
  <img src="docs/banner.svg" width="100%" alt="XInputPS5: Xbox and Switch Pro controllers on PS5, recognized as a real DualSense">
</p>

<p align="center">
  <a href="https://github.com/BallerIsLeet/AnyController/releases/latest"><img src="https://img.shields.io/github/v/release/BallerIsLeet/AnyController" alt="Latest release"></a>
  <a href="https://github.com/BallerIsLeet/AnyController/actions/workflows/build.yml"><img src="https://github.com/BallerIsLeet/AnyController/actions/workflows/build.yml/badge.svg" alt="Build"></a>
  <a href="LICENSE"><img src="https://img.shields.io/github/license/BallerIsLeet/AnyController" alt="License: GPL-3.0"></a>
</p>

Use non-PlayStation controllers on a jailbroken PS5. XInputPS5 is an ELF payload that reads USB and Bluetooth controllers and registers them with the PS5 as **virtual DualSense** controllers, so the whole system sees a normal DualSense. That includes the home screen, the user picker, the PS button menu and every game, with no game patching.

Based on upstream [AnyController](https://github.com/BallerIsLeet/AnyController) (GPL-3.0), extended with:
- Wired USB/GIP support for Xbox One (1537, 2015, Elite), Xbox One S (1708), Xbox Elite Series 2, Xbox Adaptive Controller, and Xbox Series X|S (1914)
- Wireless Bluetooth pairing via the PS5's internal Bluetooth chip (see [NOTICE](NOTICE))
- Built-in web app on port `8080` for one-click controller **Connect**, startup/live debug logs, and PS/rumble/disconnect controls
- PS5 startup debug popup notifications

## Supported controllers

| Controller | Connection | Status |
|---|---|---|
| Nintendo Switch Pro Controller (`057e:2009`) | USB cable | Working |
| Xbox 360 / XInput controllers (`045e:028e`) | USB cable or 2.4GHz dongle | Working |
| GameSir T4 Pro | 2.4GHz dongle (X-input mode) | Working |
| Original Xbox One model 1537 (`045e:02d1`) | USB cable | Implemented; not hardware-verified |

Many third-party pads and dongles have an X-input mode that reports as an Xbox 360 controller, so they should work too.

Up to 4 controllers can be connected at once. Each one becomes its own DualSense, so local co-op works alongside a real DualSense.

The upstream controllers were reported tested on PS5 firmware **13.60**. This Xbox One driver has not been tested on hardware or on firmware **14.42**, so compatibility is not claimed.

## Requirements

- A jailbroken PS5 running an ELF loader that accepts payloads on port 9021, such as [elfldr](https://github.com/ps5-payload-dev/elfldr).
- The original wired Xbox One model 1537 plugged into a PS5 USB port.

## Download

Get `anycontroller.elf` from the **[latest release](https://github.com/BallerIsLeet/AnyController/releases/latest)**. No toolchain is needed. Each release also has a `SHA256SUMS` file to verify the download, and an `anycontroller.elf.json` for Payload Manager.

## Usage

1. Send the payload to the console with any payload sender, or with the script in this repo:
   ```bash
   python3 send_payload.py <PS5_IP> xinputps5.elf
   ```
   With Payload Manager, copy `xinputps5.elf` and `xinputps5.elf.json` into `/data/pldmgr/payloads/xinputps5/` and launch it from there.
2. Startup debug notifications show version, drivers, `/dev/hid`, USB scan results, Bluetooth chip status, and the web app URL (`http://<PS5_IP>:8080`). Plug in a USB controller or open the web app to scan and click **Connect** on a wireless Xbox controller.

Sending the payload again replaces the copy that's already running.

## Button mapping

Buttons are mapped **by position**, so the bottom face button is always Cross:

<p align="center">
  <img src="docs/button-mapping.svg" width="100%" alt="Switch Pro B, A, Y, X and Xbox A, B, X, Y map by position to Cross, Circle, Square and Triangle">
</p>

| PS5 | Switch Pro | Xbox / XInput |
|---|---|---|
| Cross ✕ | B | A |
| Circle ○ | A | B |
| Square □ | Y | X |
| Triangle △ | X | Y |
| L1 / R1 | L / R | LB / RB |
| L2 / R2 | ZL / ZR (digital) | LT / RT (analog) |
| L3 / R3 | Stick clicks | Stick clicks |
| Options | + | Start |
| Create | − | Back |
| Touchpad click | Capture | — |
| PS button | Home | Guide |

For the original Xbox One driver, View maps to Create and Menu maps to Options. The Xbox/Guide button uses a separate GIP message and is currently ignored.

## Original Xbox One USB protocol

The original model is identified as Microsoft `045e:02d1`. It uses Xbox Game Input Protocol (GIP) over vendor-specific USB interrupt endpoints. It is not the 20-byte Xbox 360/XInput format. The driver accepts GIP input command `0x20` and validates its header and payload length before reading any fields.

The supported report has a four-byte GIP header and a 14-byte gamepad payload:

| GIP payload offset | Data | Translation |
|---:|---|---|
| 0 | Menu, View, A/B/X/Y bits | Options, Create, Cross/Circle/Square/Triangle |
| 1 | D-pad, LB/RB, L3/R3 bits | Matching DualSense buttons |
| 2, 4 | LT and RT, little-endian 10-bit values | Scaled to 0..255; any nonzero value also sets digital L2/R2 |
| 6, 8, 10, 12 | LX, LY, RX, RY, signed little-endian 16-bit values | Centered at 128, inverted Y, 4096-count per-axis dead zone |

On connect, the driver sends the common GIP power-on packet used by Linux `xpad` (`05 20 00 01 00`). It does not send rumble or LED packets. The field layout and initialization packet are based on the maintained Linux `xpad` implementation; see [Linux xpad.c](https://github.com/torvalds/linux/blob/master/drivers/input/joystick/xpad.c).

## Firmware 14.42 and API boundary

The payload build uses the current community [PS5 payload SDK](https://github.com/ps5-payload-dev/sdk), which provides the FreeBSD userland headers, CRT, and ELF build rules. The SDK documentation does not state that this payload has been validated on firmware 14.42. This input driver adds no kernel offsets or firmware-specific patching.

Virtual DualSense creation is the important exception: the inherited [`src/vpad.c`](src/vpad.c) uses a reverse-engineered `/dev/hid` ioctl interface and report layout documented by community projects such as [FGG-XSense](https://github.com/FGGstore/FGG-XSense). It is not a documented Sony homebrew API, and this project's evidence does not establish that the interface is unchanged on 14.42. The USB access path also depends on the PS5 exposing FreeBSD `ugen` nodes and accepting the interface detach/claim operations used by [`src/transport/usb.c`](src/transport/usb.c).

If either interface is unavailable on 14.42, there is no verified public Sony API to substitute in this project. A legitimate fallback is a licensed PS5 controller adapter that explicitly supports the original Xbox One wired controller; verify model 1537 support with the adapter maker before buying. The payload must be tested on a console at the exact firmware before claiming support.

## Building

Requires the PS5 payload SDK from **[ps5-payload-dev/sdk](https://github.com/ps5-payload-dev/sdk)**, v0.45 or newer, plus clang-18 and lld-18. On Windows, use an installed WSL2 Linux distribution; `build_ps5.sh` invokes the build inside WSL. Set the SDK path inside that Linux environment:

> The older `john-tornblom/ps5-payload-sdk` repository stopped being updated in 2024. Payloads built with it crash in their startup code under current ELF loaders.

```bash
export PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk
make clean
make
make send PS5_HOST=192.168.1.50
```

The resulting `xinputps5.elf` can be sent to a compatible payload loader on port 9021. The repository's `send_payload.py` is used by `make send`. The `PS5_PAYLOAD_SDK` environment variable must point to an installed SDK distribution (use `ps5-payload-dev/sdk` `master` with Dec 2026 commits for PS5 14.40/14.42 support).

This workspace did not have WSL, clang, or an installed PS5 payload SDK, so the ELF could not be built here.

### Firmware 14.42 hardware validation plan

1. Build with SDK v0.45 or later and load the ELF on a jailbroken PS5 running exactly 14.42.
2. Confirm the USB log identifies `045e:02d1`, the GIP power-on write succeeds, and GIP input reports arrive.
3. Check every mapped button individually and in combinations; confirm Menu/View map to Options/Create.
4. Sweep each stick through center and endpoints to check dead zone, range, and Y direction. Sweep each trigger through released, partial, and fully pressed positions.
5. Unplug/replug the controller and stop the payload; confirm the USB descriptors close and virtual DualSense unregisters cleanly.
6. Repeat in the system UI and at least one game. Record the console model, USB port, controller firmware if known, loader, SDK version, logs, and results.

Until those checks pass on the target hardware, status remains unverified.

### Releasing

Every push to `main` is built by the [Build workflow](.github/workflows/build.yml), and the ELF is attached to the run as an artifact. To publish a release, bump the version in [`include/xinputps5.h`](include/xinputps5.h), commit, then push a matching tag:

```bash
git tag v0.1.0
git push origin v0.1.0
```

The [Release workflow](.github/workflows/release.yml) builds the payload and publishes a GitHub release with the ELF, checksums and Payload Manager metadata. It refuses to publish if the tag doesn't match the version in the header.

## How it works

<p align="center">
  <img src="docs/how-it-works.svg" width="100%" alt="Controller, then USB access through ugen, then a driver, then the /dev/hid virtual pad, then the PS5 sees a DualSense">
</p>

- **Virtual DualSense:** `/dev/hid` accepts three ioctls (add device, insert input, delete device) that libScePad uses for virtual pads, and it doesn't check who is calling. A payload can register a pad the kernel treats as a real DualSense. Interface discovered by [FGG-XSense](https://github.com/FGGstore/FGG-XSense). See [`src/vpad.c`](src/vpad.c).
- **USB access:** the PS5 has no `uhid` device. Controllers appear only as FreeBSD `ugen` nodes (`/dev/usb/B.A.E`). XInputPS5 identifies devices by their USB descriptor, detaches Sony's HID driver, claims the interface and reads reports from the interrupt endpoints. See [`src/transport/usb.c`](src/transport/usb.c).
- **Switch Pro Controller:** over USB it drops off the bus every second or so until the host sends the USB handshake and the "no timeout" command. The driver sends the same sequence as Linux's `hid-nintendo`, then enables full 0x30 reports and the motion sensor. See [`src/controllers/switch_pro.c`](src/controllers/switch_pro.c).
- **Xbox 360 / XInput:** standard 20-byte input reports. The driver sends the player-LED command on connect, which also makes multi-mode dongles stay in X-input mode instead of cycling. See [`src/controllers/xbox360.c`](src/controllers/xbox360.c).
- **Original Xbox One 1537:** GIP power-on and input-message parsing for VID/PID `045e:02d1`. See [`src/controllers/xboxone.c`](src/controllers/xboxone.c).
- **Brief drops:** if a controller drops off USB, its virtual DualSense is kept for 3 seconds. A quick reconnect then resumes on the same pad, without a disconnect or user re-pick.

### Adding a controller

Each controller type is a `ControllerDriver` (see [`include/controller.h`](include/controller.h)): a VID/PID, an optional `setup` step for handshakes, and a `parse_input` that turns raw reports into a `NormalizedInput`. Register it in [`src/controller.c`](src/controller.c).

## Debugging

XInputPS5 logs to the kernel log, `/data/xinputps5/xinputps5.log`, and the live web app log viewer (`http://<PS5_IP>:8080`). With a klog server running on the console (port 3232), you'll see attach and detach events, per-5-second report counts and any errors:

```
[XInputPS5] usb 1.3: opened Xbox One S (USB) (045e:02ea)
[XInputPS5] slot 0: Xbox One S (USB) -> vpad handle=328461
[XInputPS5] slot 0: 166 reports/5s, 0 submit failures
```

## Not yet supported

- Bluetooth controllers
- Rumble from games, and the light bar
- Motion controls (gyro)
- Xbox One S, Xbox Series, DualShock 4, and generic HID gamepads
- Rumble and Xbox/Guide button translation for the model 1537 driver

## Credits

- [FGG-XSense](https://github.com/FGGstore/FGG-XSense): discovery of the `/dev/hid` virtual pad interface
- [ps5-payload-dev](https://github.com/ps5-payload-dev): the payload SDK, ELF loader and klog server
- [dekuNukem/Nintendo_Switch_Reverse_Engineering](https://github.com/dekuNukem/Nintendo_Switch_Reverse_Engineering): Switch controller protocol
- Linux `hid-nintendo` and `xpad` drivers: reference handshake sequences
- [Linux `xpad.c`](https://github.com/torvalds/linux/blob/master/drivers/input/joystick/xpad.c): Xbox One GIP input layout and common power-on message
- [MissionControl](https://github.com/ndeadly/MissionControl) and [PoorDS4](https://github.com/ItsBlurf/PoorDS4): inspiration

## License

GPL-3.0. See [LICENSE](LICENSE).

Not affiliated with Sony, Nintendo or Microsoft.
