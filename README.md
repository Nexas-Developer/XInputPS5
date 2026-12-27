# XInput2PS5

A custom PS5 homebrew payload that brings Xbox controller support to jailbroken PlayStation 5 consoles.

## Overview

XInput2PS5 enables Xbox controllers to work on the PlayStation 5 by translating controller inputs into a DualSense-compatible format.

The project provides wired and wireless connectivity options, alongside a Bluetooth connection interface hosted by the PS5.

## Features

- Xbox controller support
- USB connectivity
- Bluetooth connectivity
- Controller detection
- Button input translation
- Analog stick support
- Analog trigger support
- D-pad support
- L3 and R3 support
- DualSense-compatible input translation
- PS5 system menu navigation
- In-game controller support

## Bluetooth Connection

XInput2PS5 provides a Bluetooth connection interface accessible through the PS5's local network.

**Connection address:**

```text
http://CONSOLE-IP:8080
```

Replace `CONSOLE-IP` with your PS5's local IP address.

The interface allows users to initiate the Bluetooth controller connection process.

## Compatibility

| Component | Compatibility |
|---|---|
| Console | PlayStation 5 |
| Firmware | 14.42 (tested) |
| Controller | Xbox controllers |
| Wired connection | USB |
| Wireless connection | Bluetooth |
| Bluetooth interface | Port 8080 |
| System | Jailbroken PS5 |

## Installation

1. Jailbreak your compatible PS5.
2. Load the XInput2PS5 payload using a compatible ELF loader.
3. Connect your controller through USB or use the Bluetooth interface.
4. For Bluetooth, open `http://CONSOLE-IP:8080` on a device connected to the same local network.
5. Follow the connection process.

## Development

XInput2PS5 was developed with AI-assisted programming and research.

**AI development assistance:**

- ChatGPT 5.6
- Google Gemini Helium — Very High

The project draws inspiration from existing PS5 homebrew research and controller compatibility projects, including AnyController.

## Project Status

**Fully working.**

Tested on a jailbroken PS5 running firmware 14.42.

## Disclaimer

XInput2PS5 is an unofficial community homebrew project.

It is not affiliated with, endorsed by, or supported by Sony Interactive Entertainment or Microsoft.

All trademarks belong to their respective owners.

## Credits

- ChatGPT 5.6
- Google Gemini Helium
- AnyController contributors
- PS5 homebrew community
