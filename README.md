# XInput2PS5

**Xbox Controller Support for PlayStation 5**

XInput2PS5 is a custom PS5 homebrew payload that enables Xbox controller compatibility on jailbroken PlayStation 5 consoles through USB and Bluetooth connectivity.

**Current Version:** `0.2.0`

## Features

- Xbox controller support
- USB connectivity
- Bluetooth connectivity
- DualSense-compatible input translation
- Analog stick support
- Analog trigger support
- D-pad support
- Full button input translation
- L3 and R3 support
- PS5 system menu navigation
- In-game controller support
- Built-in Bluetooth connection interface

## Bluetooth Connection

XInput2PS5 provides a web interface for initiating Bluetooth controller connections.

Connect a device to the same local network as your PS5 and open:

```text
http://CONSOLE-IP:8080
```

Replace `CONSOLE-IP` with your PlayStation 5's local IP address.

Use the interface to initiate the controller connection process.

## Compatibility

| Component | Support |
|---|---|
| Platform | PlayStation 5 |
| Firmware | 14.42 (tested) |
| Environment | Jailbroken PS5 |
| Controller | Xbox controllers |
| Wired connection | USB |
| Wireless connection | Bluetooth |
| Bluetooth interface | Port 8080 |

## Installation

1. Jailbreak your compatible PS5.
2. Load the XInput2PS5 payload using a compatible ELF loader.
3. Connect your Xbox controller through USB or Bluetooth.
4. For Bluetooth, open `http://CONSOLE-IP:8080` from another device on the same network.
5. Follow the connection instructions.

## Release Information

### v0.2.0 — Initial Public Release

The first public release of XInput2PS5.

This release introduces Xbox controller compatibility, USB and Bluetooth connectivity, and a web-based Bluetooth connection interface.

## Development

XInput2PS5 was developed with AI-assisted programming and research.

**AI Development Assistance:**

- ChatGPT 5.6
- Google Gemini Helium — Very High

The project also draws inspiration from existing PS5 homebrew research and controller compatibility projects, including AnyController.

## Project Status

**Fully working.**

Tested on a jailbroken PlayStation 5 running firmware 14.42.

## Disclaimer

XInput2PS5 is an unofficial community homebrew project.

It is not affiliated with, endorsed by, or supported by Sony Interactive Entertainment or Microsoft.

All trademarks belong to their respective owners.

## Credits

- ChatGPT 5.6
- Google Gemini Helium
- AnyController contributors
- PS5 homebrew community
