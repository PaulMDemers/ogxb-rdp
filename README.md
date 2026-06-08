# ogxb-rdp

An experimental Remote Desktop Protocol client for the original Xbox, built with
[nxdk](https://github.com/XboxDev/nxdk), lwIP, USB HID input, and SDL.

The current client can connect to a TLS-enabled RDP server, negotiate a basic
desktop session, decode bitmap updates, and send keyboard, mouse, and controller
input from Xbox hardware. It is still a prototype, but it is already usable for
simple Windows desktop interaction on real hardware.

## Status

Working today:

- DHCP networking through nxdk/lwIP
- RDP negotiation over TLS
- MCS/GCC channel setup
- Client Info, licensing, Demand Active, and session activation flow
- Fast-Path and slow-path update handling
- 16 bpp bitmap update decoding, including Interleaved RLE
- USB boot keyboard and boot mouse support
- Xbox controller pointer/click/wheel mappings
- Local and server cursor rendering
- Diagnostic overlays and performance counters
- Multiple compile-time video/RDP desktop profiles

Not implemented yet:

- NLA/CredSSP authentication
- Clipboard, audio, drive, printer, gateway, or dynamic virtual channels
- Modern codecs such as RemoteFX, AVC/H.264, or RDPGFX
- A polished connection UI

The recommended target server configuration for now is a trusted LAN machine
with RDP TLS enabled and NLA disabled.

## Requirements

- Windows/MSYS2 development host, or equivalent nxdk-compatible environment
- nxdk available at `../.nxdk` relative to this repository, or `NXDK_DIR` set
- Original Xbox or xemu for smoke testing
- RDP server reachable from the Xbox network

The project vendors BearSSL 0.6 source under `third_party/` for TLS support.

## Configuration

Defaults live in [rdp_config.h](rdp_config.h).

For local credentials and host settings, create `rdp_config_local.h` next to
`rdp_config.h`:

```c
#ifndef XBRDP_CONFIG_LOCAL_H
#define XBRDP_CONFIG_LOCAL_H

#define XBRDP_SERVER_HOST "192.168.1.50"
#define XBRDP_USERNAME "xbox"
#define XBRDP_PASSWORD "change-me"
#define XBRDP_NEGOTIATION_PROTOCOLS 0x00000001u

#endif
```

`rdp_config_local.h` is intentionally ignored by Git.

## Build

From this directory:

```sh
export NXDK_DIR=/c/path/to/xb_homebrew/.nxdk
export PATH="$NXDK_DIR/bin:$PATH"
make
```

Profile targets build named ISOs and named XBEs:

```sh
make iso-480p   # 640x480 display and RDP desktop
make iso-480w   # 720x480 display and RDP desktop
make iso-540p   # 1280x720 display, 960x540 RDP desktop
make iso-720p   # 1280x720 display and RDP desktop
make iso-1080i  # 1920x1080 display and RDP desktop
```

The nxdk Makefile always emits the active executable as `bin/default.xbe`, so
the profile targets also copy named executables:

- `bin/xbrdp_client.xbe`
- `bin/xbrdp_client_480w.xbe`
- `bin/xbrdp_client_540p.xbe`
- `bin/xbrdp_client_720p.xbe`
- `bin/xbrdp_client_1080i.xbe`

Generated XBEs, ISOs, object files, dependency files, emulator screenshots, and
local configuration are ignored by Git.

## Controls

Keyboard:

- `F12`: cycle diagnostic overlay mode
- `F9`: decrease USB mouse speed
- `F10`: increase USB mouse speed
- `F11`: reset USB mouse speed

Controller:

- Left stick: move pointer
- A: left click
- B: right click
- X: middle click
- Y: cycle controller pointer speed
- D-pad up/down, White/Black: mouse wheel
- Back: cycle diagnostic overlay mode

## Diagnostics

The overlay has full, performance, minimal, and hidden modes.

Useful performance fields:

- `RATE U/R/KB/PTR/IN`: update PDUs, bitmap rectangles, KB, pointer updates,
  and input events per second
- `TIM T/P/D/U/G/O/V`: milliseconds per second spent in TLS read, PDU handling,
  bitmap decode, texture upload, graphics render, overlay draw, and present
- `DRAW R/S/D`: SDL-rendered frames, skipped frames, and direct framebuffer
  presents per second
- `DT/DA/DF/FR/DI/DL`: direct-present totals, attempts, failures, failure
  reason, hidden idle skips, and last direct-present duration
- `VID` and `MODE`: selected Xbox video mode and requested RDP desktop size
- `ENC`: detected AV pack and enabled 480p/720p/1080i flags

Hidden overlay mode can use an experimental direct framebuffer presenter for
32 bpp, 1:1 display/RDP modes. This bypasses SDL's software-present path and
copies dirty rectangles directly through `XVideoGetFB()`.

## Development Notes

This is intentionally a narrow RDP implementation. FreeRDP and rdesktop are
useful references, but this codebase currently implements only the pieces needed
for a basic LAN desktop session on constrained Xbox hardware.

The next major rendering milestone is to promote the direct framebuffer path
from hidden-overlay mode into the primary renderer, then draw the minimal/perf
overlay directly into the framebuffer. SDL should remain useful as a fallback
and development aid, but the Xbox SDL backend's software present path is the
current high-resolution bottleneck.

## Repository Layout

- `main.c`: application loop, video setup, overlays, presentation, and input glue
- `rdp_tls.c`: TCP/TLS session, activation flow, packet reads, and input PDUs
- `rdp_mcs.c`: MCS/GCC connect and channel join helpers
- `rdp_pdu.c`: RDP PDU parsing, bitmap decode, pointer decode, and client PDUs
- `rdp_input.c`: keyboard/scancode helpers
- `usb_input.c`: USB HID and Xbox controller input
- `third_party/bearssl-0.6`: vendored BearSSL source

## License

No project license has been selected yet. BearSSL retains its original license
under `third_party/bearssl-0.6/LICENSE.txt`.
