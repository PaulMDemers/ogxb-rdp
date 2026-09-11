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
- Pre-connection menu with persistent profile loading/saving
- Local status screen while connecting or waiting for the first desktop update
- Diagnostic overlays and performance counters
- Multiple compile-time video/RDP desktop profiles
- Direct framebuffer presentation for 1:1 profiles, with SDL fallback

Not implemented yet:

- NLA/CredSSP authentication
- Clipboard, audio, drive, printer, gateway, or dynamic virtual channels
- Modern codecs such as RemoteFX, AVC/H.264, or RDPGFX
- Full settings UI beyond connection profiles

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

At startup the pre-connection menu loads profiles from `E:\xbrdp_profiles.ini`.
If that file does not exist, it tries `D:\xbrdp_profiles.ini`, then falls back to
the compile-time defaults above and attempts to seed `E:\xbrdp_profiles.ini`.

Profile files use a small INI-style format:

```ini
# OGXB RDP profiles v1

[profile]
name=Lab PC
host=192.168.1.50
port=3389
domain=
username=xbox
password=change-me
protocols=0x00000001
```

Multiple `[profile]` blocks are supported. Profiles can also be created, edited,
deleted, saved, and reloaded from the pre-connection menu.

## Build

From this directory:

```sh
export NXDK_DIR=/c/path/to/xb_homebrew/.nxdk
export PATH="$NXDK_DIR/bin:$PATH"
make
```

Profile targets build named ISOs and named XBEs. These targets now set only the
startup/default video profile; the pre-connection menu can switch modes at
runtime before connecting:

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

The pre-connection menu shows the git revision in the header, which makes
hardware screenshots easier to match to the exact binary under test.

Generated XBEs, ISOs, object files, dependency files, emulator screenshots, and
local configuration are ignored by Git.

## Video Profiles

The default profile is `480p` and is the safest mode for broad testing. Press
`F7` in the pre-connection menu to cycle the runtime video profile:
`480p -> 480w -> 540p -> 720p -> 1080i`. Higher resolution profiles are useful
on component or HDMI-adapter setups when the Xbox dashboard video flags allow
those modes.

- `480p`: 640x480 local video and 640x480 RDP desktop. This is the best overall
  performance profile and the recommended first test.
- `480w`: 720x480 local video and 720x480 RDP desktop. This is useful for widescreen
  480p displays and remains direct-rendered when the video mode matches.
- `540p`: 1280x720 local video with a 960x540 RDP desktop. This deliberately
  scales the desktop and uses the SDL fallback path.
- `720p`: 1280x720 local video and 1280x720 RDP desktop. It is usable on hardware,
  but large updates such as dragging windows cost more CPU and memory bandwidth.
- `1080i`: 1920x1080 local video and 1920x1080 RDP desktop. It is usable for
  normal desktop interaction on tested hardware, with the same heavy-motion
  caveat as 720p.

The pre-connection menu shows a compact video line:

```text
VID 720p L1280x720 Q1280x720 R1280x720 direct AV111
```

- `L`: the local Xbox video mode that was actually selected
- `Q`: the requested local video mode for the selected runtime profile
- `R`: the RDP desktop size requested from the server
- `direct`: direct framebuffer presentation is active; `sdl-scale` means the
  desktop is intentionally scaled; `sdl-fallback` means the requested mode was
  not accepted and the app fell back to SDL rendering
- `AV111`: dashboard video flags for 480p, 720p, and 1080i, in that order

Composite cables may still accept high-resolution runtime profiles, but the
console or adapter can downscale the output. Use the 480p or 480w modes for
composite/downscaled testing unless you specifically want to validate
high-resolution behavior.

## Controls

Pre-connection menu:

- `F1`, controller White, or click `Help`: open Help/About
- Up/down arrows or controller D-pad up/down: select a profile
- USB mouse: move the local pointer, click profile rows and buttons
- `Enter`, `Space`, controller A, controller Start, or click `Connect`: connect
  to the selected profile
- `F2`, controller X, or click `Edit`: edit the selected profile
- `F3` or controller Start+X: create a new profile
- `Delete` or controller Black: delete the selected profile
- Controller Y: cycle controller pointer speed
- `F7`: cycle runtime video profile before connecting
- `F8`: toggle direct render copy mode between crisp and fast
- `F5`: save the current loaded profile list to `E:\xbrdp_profiles.ini`
- `F6`: reload profiles from disk
- `Esc` or controller B: return from a disconnected state to the profile menu

Profile editor:

- Type with a USB keyboard to edit the selected field
- USB mouse: click fields, `Save`, or `Cancel`
- Up/down arrows or D-pad up/down: select a field
- `Enter`, `Tab`, controller A, or controller Start: move to the next field
- `Shift+Tab`: move to the previous field
- `Home`/`End`: jump to the first/last field
- `Backspace`: remove the last character
- `Delete` or controller Black: clear the selected field
- `F5` or click `Save`: save and return to the profile list
- `Esc`, controller B, or click `Cancel`: discard edits

Keyboard:

- During a remote session, USB keyboard usages are forwarded as PC set-1
  scancodes, including modifiers, arrows, navigation keys, function keys,
  Windows keys, and the menu/application key.
- `F12`: cycle diagnostic overlay mode
- `F7`: reserved by the client; video mode changes happen before connecting
- `F8`: toggle direct render copy mode between crisp and fast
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

The client starts with the compact overlay. The overlay has full, performance,
minimal, and hidden modes.

Useful performance fields:

- `RATE U/R/KB/PTR/IN`: update PDUs, bitmap rectangles, KB, pointer updates,
  and input events per second
- `TIM T/P/D/U/G/O/V`: milliseconds per second spent in TLS read, PDU handling,
  bitmap decode, texture upload, graphics render, overlay draw, and present
- `DRAW R/S/D`: SDL-rendered frames, skipped frames, and direct framebuffer
  presents per second
- `DRAW V/L`: direct framebuffer video rectangles per second and last present
  rectangle count
- `DT/DA/DF/FR/DI/DL`: direct-present totals, attempts, failures, failure
  reason, idle skips, and last direct-present duration
- `VID` and `MODE`: selected Xbox video mode and requested RDP desktop size
- `ENC`: detected AV pack and enabled 480p/720p/1080i flags

For 32 bpp, 1:1 display/RDP modes, the client presents through a direct
framebuffer path. Remote pixels, overlays, and the cursor are composed into a
shadow framebuffer first, then copied to video memory as finished dirty
rectangles through `XVideoGetFB()`. SDL remains the fallback for scaled modes,
unsupported video modes, and development smoke testing.

Direct mode has two runtime copy modes:

- `crisp`: default; preserves the earlier sharper output path.
- `fast`: toggled with `F8`; copies remote-only dirty rectangles to shadow and
  video memory in one pass. This can feel smoother at high resolutions, but may
  look softer on some displays/adapters.

## Troubleshooting

The pre-connection menu keeps the last connection failure in the main status
panel. Common messages:

| Message | Likely cause |
| --- | --- |
| `Probe failed: tcp connect` | The Xbox cannot reach the host/port. Check IP, port 3389, firewall, and network isolation. |
| `Probe failed: server refused protocol` | The server rejected the requested RDP security protocol. Try TLS with NLA disabled on the server. |
| `Server selected Standard RDP; TLS required` | The server did not negotiate TLS. This client currently expects TLS transport. |
| `RDP failed: client info` | The client-info/login packet was rejected or could not be built. Check profile fields and credentials. |
| `RDP failed: activation` | The session reached the desktop activation phase but did not complete it. This often means an unsupported server response or server policy mismatch. |
| `Disconnected: TLS read failed` | The session was established, then the socket/TLS stream failed. Check server sleep, Wi-Fi stability, and firewall resets. |

## Development Notes

This is intentionally a narrow RDP implementation. FreeRDP and rdesktop are
useful references, but this codebase currently implements only the pieces needed
for a basic LAN desktop session on constrained Xbox hardware.

The current renderer is optimized for low-motion desktop use. Large animated
regions and window dragging can still flood the client with bitmap updates,
especially at 720p and 1080i, so future work should focus on update coalescing,
motion-heavy scheduling, and RDP performance hints.

## Repository Layout

- `main.c`: application loop, video setup, overlays, presentation, and input glue
- `rdp_tls.c`: TCP/TLS session, activation flow, packet reads, and input PDUs
- `rdp_mcs.c`: MCS/GCC connect and channel join helpers
- `rdp_pdu.c`: RDP PDU parsing, bitmap decode, pointer decode, and client PDUs
- `rdp_input.c`: keyboard/scancode helpers
- `usb_input.c`: USB HID and Xbox controller input
- `third_party/bearssl-0.6`: vendored BearSSL source

## License

The original project code is released under the MIT License. See [`LICENSE`](LICENSE).
BearSSL retains its original license under `third_party/bearssl-0.6/LICENSE.txt`.
