# Research and Implementation Plan

Date: 2026-06-07

## Sources Checked

- Microsoft MS-RDPBCGR, current published version 62.0 dated 2026-03-09:
  https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rdpbcgr/5073f4ed-1e93-45e1-b039-6e30c385867c
- Microsoft RDP external security protocols:
  https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rdpbcgr/422e59a0-98c8-4a28-af9f-235a572b6e4d
- FreeRDP repository:
  https://github.com/FreeRDP/FreeRDP
- FreeRDP introduction and architecture notes:
  https://freerdp-freerdp.mintlify.app/introduction
- FreeRDP compilation wiki:
  https://github.com/FreeRDP/FreeRDP/wiki/Compilation
- FreeRDP SDL client API reference:
  https://pub.freerdp.com/api/sdl__freerdp_8c.html
- rdesktop repository:
  https://github.com/rdesktop/rdesktop

## Key Findings

Microsoft documents RDP through the MS-RDPBCGR open specification. The 2026-03-09
published revision is 62.0, so the protocol surface is still actively updated.
The base protocol covers graphics remoting from the server and input transport
from the client.

Modern RDP security is not optional for normal Windows targets. Microsoft lists
TLS 1.0, TLS 1.1, TLS 1.2, TLS 1.3, CredSSP, RDSTLS, and RDS AAD Auth as
external security protocols used by RDP. TLS and CredSSP require certificate or
authentication infrastructure outside the core RDP parser.

FreeRDP is the best implementation reference. It is Apache 2.0 licensed, has an
embeddable C library, supports modern RDP including NLA/TLS/CredSSP, and already
has SDL2/SDL3 client code. Its latest GitHub release checked during research was
3.26.0 on 2026-05-06. The downside is size and dependency load: WinPR,
OpenSSL or MbedTLS for crypto, optional codecs, optional channels, and CMake
platform assumptions.

rdesktop is simpler C code, but it is GPL-3.0 licensed, no longer maintained,
has known unreviewed vulnerabilities according to its own README, and implements
RDP 4/5-era protocol support. It is useful as a readability reference for old
orders and bitmap update flow, not as the preferred base for an Xbox client.

## Constraints

Original Xbox constraints should drive the feature set:

- 64 MB retail RAM means no broad caching, large decode queues, or heavy channel
  plugins in the first version.
- CPU is a 733 MHz Pentium III-class part, so software codecs and TLS are
  possible but must be measured early.
- Native display target is naturally 640x480. NXDK can expose higher modes on
  the right AV path, including 1280x720p and 1920x1080i on HDTV/component with
  the corresponding console settings enabled, and 800x600/1024x768 on VGA.
  For this client, 720p is the realistic next experiment; 1080i should wait
  until bandwidth, decode cost, and memory use are measured.
- Input needs a deliberate mapping layer because RDP expects keyboard scancodes
  and pointer events. USB keyboard/mouse support should not rely on SDL on Xbox:
  the nxdk SDL Xbox event pump is a stub, so raw USB HID boot reports are the
  hardware path.
- nxdk/lwIP can handle TCP, but FreeRDP's transport code expects POSIX/WinPR
  abstractions that will need an Xbox platform shim.

## Architecture

Use a small platform shell around a sharply reduced RDP core:

```text
main.c
  app state, configuration, event loop

platform_xbox/
  net_lwip.c       TCP connect/read/write/select shims
  time_xbox.c      monotonic ticks, sleeps, timeouts
  log_xbox.c       debugPrint-backed logging
  alloc_xbox.c     bounded allocation helpers and counters

ui_sdl/
  framebuffer.c    SDL streaming texture or surface update path
  input.c          controller to pointer/key events
  overlay.c        connection/status UI

rdp_core/
  transport.c      ISO/T.125/MCS and RDP negotiation
  security.c       initial stub, later TLS/CredSSP adapter
  orders.c         bitmap and basic orders
  input.c          RDP input PDU encoding
  settings.c       fixed MVP profile
```

At first, `rdp_core` can be either an extracted FreeRDP subset or a clean-room
minimal client guided by FreeRDP and Microsoft docs. Prefer extracted FreeRDP
code only where dependencies can be contained; otherwise use FreeRDP as a
behavioral oracle and write smaller Xbox-specific modules.

## MVP Server Profile

Start with a lab server that can be configured to remove as much protocol weight
as possible:

- xrdp or a Windows test VM with NLA disabled
- 640x480, 16 bpp or 32 bpp
- bitmap updates/basic graphics orders
- no RemoteFX, H.264, audio, clipboard, drive redirection, printers, smartcard,
  gateway, multimon, or dynamic resolution

This profile lets us validate transport, display, and input before committing to
TLS/CredSSP and modern graphics channels.

## Milestones

### 0. Project Shell

Status: started in this folder.

- Make an nxdk app that enables both `NXDK_SDL = y` and `NXDK_NET = y`.
- Initialize video, SDL, and lwIP.
- Show a streaming texture so the future framebuffer path has a known landing
  zone.
- Print the assigned IP through `debugPrint`.

### 1. TCP and RDP Negotiation Probe

Status: first probe module added.

- Add fixed settings for host, port, username, password placeholder, width,
  height, and bpp.
- Implement DNS or fixed IPv4 parsing.
- Connect to TCP 3389 with lwIP/BSD sockets.
- Send the initial X.224 connection request and RDP negotiation request.
- Parse server negotiation response and log selected security protocol.
- Confirm behavior against xrdp and Windows with NLA disabled.

Current implementation notes:

- `rdp_config.h` owns compile-time defaults.
- `rdp_negotiation.c` builds a TPKT/X.224 Connection Request with an
  `RDP_NEG_REQ` block.
- The parser handles `RDP_NEG_RSP`, `RDP_NEG_FAILURE`, bad TPKT, and bad X.224
  response cases. A Connection Confirm with no negotiation block after the fixed
  X.224 fields is treated as accepted standard RDP security for the raw MVP
  profile.
- Connect/read/write operations use bounded waits so a missing lab server does
  not stall startup indefinitely.
- The app logs the result with `debugPrint` and colors the placeholder texture
  by broad result class.

Current Windows LAN test hosts accept TCP 3389, reject raw RDP with
`SSL_REQUIRED_BY_SERVER`, and accept `PROTOCOL_SSL`. MCS/GCC for these hosts
therefore runs over TLS.

Exit criteria: Xbox reaches a deterministic negotiation result and cleanly
disconnects without heap growth.

### 2. Basic Session Bring-Up

Status: TLS/MCS/Client Info/licensing/activation now reaches Font Map in xemu.

- Implement enough TPKT, X.224, MCS, GCC, and RDP security exchange for the lab
  profile.
- Build a tiny packet trace harness on PC so byte streams can be replayed into
  the Xbox parser.
- Keep all packet reads length-checked and fuzzable on PC.

Current implementation notes:

- `rdp_mcs.c` builds the MCS Connect Initial with GCC Conference Create Request
  using client core, cluster, security, and network blocks.
- A local Python TLS probe validated the packet bytes before each Xbox run. One
  important packet bug was fixed: the GCC
  `ConferenceCreateRequest` and `userData` length fields need the PER long-form
  high bit (`0x8000`) set.
- `rdp_mcs.c` parses the server Connect Response, extracts GCC `McDn` server
  blocks, and records server core/security/network values.
- `rdp_tls.c` uses BearSSL over lwIP sockets, ignores trust-anchor failures for
  lab bring-up, and completes TLS 1.2 against the Windows test host.
- The Xbox path now sends MCS Erect Domain, Attach User, Channel Join, and
  Client Info after TLS/MCS.
- The server returns a 34-byte License Error PDU with `STATUS_VALID_CLIENT`
  (`0x00000007`) and `ST_NO_TRANSITION` (`0x00000002`); this is the successful
  end of the licensing phase for the current target.
- The next server packet is Demand Active. The classifier originally mistook it
  for a licensing PDU because the Share Control Header length `0x01c9`
  overlapped the `SEC_LICENSE_PKT` bit when read as security flags. The parser
  now checks for a plausible Share Control Header before interpreting user data
  as a security header.
- The client now parses Demand Active's `shareId`, sends Confirm Active with a
  conservative rdesktop-style capability set, sends Client Synchronize, Control
  Cooperate, Control Request Control, and Font List, then reads Server
  Synchronize, Control, Control, and Font Map.
- `tools/run_xemu.ps1` writes `[net] enable = true` into the generated xemu
  config so the adapter setting persists across wrapper launches.

Exit criteria: client reaches RDP active/session-ready state on the lab server.

### 2a. Activation Boundary

Status: done for the current Windows test host.

- Parse and store the Demand Active `shareId`.
- Build Confirm Active with a Windows-acceptable capability set for the MVP
  profile.
- Send Client Synchronize, Control Cooperate, Control Request Control, and Font
  List with correct Share Data Header lengths.
- Read Server Synchronize, Control Cooperate, Granted Control, and Font Map.

Host replay notes:

- A rdesktop-style RDP 5-era Confirm Active capability block is accepted by the
  server and reaches Font Map on the Xbox path.
- Minimal Confirm Active attempts were reset by the server.
- Share Data Header `uncompressedLength` is the specific PDU data size plus 4,
  not merely the specific PDU data payload size.

### 2b. Session Update Loop

Status: milestone reached.

- Split the current one-shot `XbRdp_TlsMcsProbe` into connect/step/session
  state so the TLS socket remains open after Font Map.
- Read and classify incoming Data PDUs after session-ready.
- Parse slow-path and Fast-Path Update PDUs, starting with bitmap updates.
- Copy decoded rectangles into a fixed framebuffer and present them with the SDL
  streaming texture already used by the placeholder shell.

Current implementation notes:

- `XbRdp_SessionOpen` now returns an opaque live session and the old
  `XbRdp_TlsMcsProbe` remains as a wrapper that opens then closes.
- `XbRdp_SessionReadNext` checks BearSSL for already-buffered plaintext before
  polling the socket, so multiple PDUs delivered in one TLS record are drained
  instead of getting stranded behind an idle socket poll.
- Confirm Active advertises Fast-Path output support. The Windows target sends
  bitmap output as Fast-Path updates after Font Map and Save Session Info.
- Added Fast-Path output framing, bitmap-update parsing, and fragment
  reassembly for FIRST/NEXT/LAST update fragments.
- Added parsing for slow-path bitmap update metadata, uncompressed 16 bpp
  rectangles, and 16 bpp Interleaved RLE-compressed rectangles. Decoded RGB565
  pixels are converted into the ARGB framebuffer.
- The xemu smoke test now shows remote desktop pixels under the overlay. The
  verified capture is `rdp_client/xemu_capture_remote_pixels.png`.
- Added full-screen Client Window Status, Refresh Rect, suppress/allow display
  toggling, an empty persistent bitmap key list, and a basic pointer-event
  sender for future input bring-up.

### 3. Bitmap Display

- Harden bitmap update parsing and keep RLE decode bounded for Xbox memory.
- Add 24 bpp/32 bpp paths only after the 16 bpp route is stable.
- Convert remote pixels into `SDL_PIXELFORMAT_ARGB8888`.
- Dirty-rect copy into a configurable backing buffer, then update the SDL
  streaming texture. Status: display and desktop dimensions are now compile-time
  configurable, defaulting to 640x480.

Exit criteria: static desktop or login screen renders correctly. Initial xemu
smoke test is passing; polish remains.

### 4. Input

Status: USB keyboard/mouse path implemented and validated on real Xbox hardware.

- Send pointer and keyboard input PDUs.
- Keep SDL mouse/keyboard event handling as an emulator/fallback path.
- Initialize nxdk's USB host core, HID class driver, and XID driver from the app.
- Bind HID boot keyboards and mice, set boot protocol, and read interrupt-in
  reports.
- Convert USB keyboard usages to RDP Set 1 scancodes, including modifiers and
  extended keys.
- Convert boot mouse relative movement, left/right/middle buttons, and wheel
  reports to RDP pointer events.
- Expose `USB K/M/R/E/ERR` counters on the overlay for real-hardware diagnosis.
- Draw a local high-contrast cursor over the SDL output using the same local
  pointer coordinates sent to RDP.
- Parse RDP pointer update metadata. Status: slow-path and Fast-Path pointer
  update diagnostics are parsed for hide/default/position/cache/shape summaries
  and exposed through the overlay.
- Decode and draw server-provided cursor shapes when available. Status: first
  bounded 96x96 XOR/AND-mask decoder is implemented for common 32/24/16/15/8/1
  bpp pointer formats, with local-cursor fallback when a shape is unsupported or
  not yet available.
- Add a small multi-slot cursor cache. Status: implemented with static storage,
  cached-pointer hit/miss counters, and cache-valid-slot diagnostics.
- Add overlay controls so diagnostics can be hidden during normal use. Status:
  done with full, minimal, and hidden overlay modes.
- Tune mouse movement scale on real hardware. Status: runtime speed control is
  implemented with USB/SDL `F9` slower, `F10` faster, and `F11` reset. Speed is
  clamped from 25% to 400% and small deltas are preserved with fixed-point
  remainders.
- Next: tune acceleration, wheel amount, and button edge behavior on real
  hardware.
- Next: map left stick to pointer motion and A/B/X/Y/Start/Back/D-pad to
  configurable mouse buttons and key scancodes.
- Next: expand pointer shape diagnostics if cache misses continue on hardware.

Exit criteria: user can see the pointer, move it, click, type, and interact with
a simple desktop.

### 4a. Usability Controls

- Add a keyboard shortcut to toggle the diagnostic overlay. Status: done with
  USB/SDL `F12`; the key is consumed locally.
- Add a small minimal HUD mode with only connection, IP, update count, and input
  state. Status: done.
- Add local mouse speed controls. Status: done with USB/SDL `F9`, `F10`, and
  `F11`; the keys are consumed locally.
- Add a reconnect or disconnect screen instead of silently dropping to a stale
  framebuffer.
- Add basic profile selection once the single hardcoded lab profile is stable.

### 4b. Controller Path

- Poll XID controllers from the USB stack already initialized for HID. Status:
  implemented.
- Map left analog stick to cursor movement with deadzone and acceleration.
  Status: first deadzone/scaled movement pass implemented.
- Map A to left click, B to right click, X to middle click, D-pad/White/Black to
  wheel, Y to controller speed, and Back to overlay controls. Status:
  implemented.
- Add controller counters to the overlay. Status: done with `C` and `PAD R/E`.
- Add controller speed modes. Status: done; Y cycles 200%, 400%, and 800%.
- Next: tune stick deadzone on hardware.
- Next: add optional right-stick scrolling and Start/Menu behavior.
- Keep keyboard/mouse primary and make controller behavior additive.

### 4c. Display Profiles

- Keep 640x480 as the default real-hardware profile.
- Use `XBRDP_DISPLAY_WIDTH/HEIGHT` for the Xbox video mode and SDL window.
- Use `XBRDP_DESKTOP_WIDTH/HEIGHT/DEPTH` for the RDP desktop and framebuffer.
- Status: compile-time knobs are wired through video setup, SDL texture sizing,
  RDP desktop negotiation, render scaling, refresh/window-status PDUs, and USB
  input clamps.
- Next: test `1280x720` on component/HDTV output with 720p enabled in the Xbox
  video settings, then measure update rate and input latency.

### 5. Usability and Performance

- Add connection profile file or compile-time config.
- Add reconnect and timeout handling.
- Measure frame update cost, network throughput, heap use, and controller
  latency.
- Add 8/16/32 bpp conversion paths and choose the cheapest viable profile.

Exit criteria: stable 10-minute session in xemu and on real hardware.

### 6. Security Upgrade

Status: required earlier for the current test host.

- Choose MbedTLS or OpenSSL based on nxdk build friction, code size, and TLS
  compatibility.
- Add TLS transport wrapper.
- Add CredSSP/NLA only after TLS is working.
- Avoid storing plaintext credentials on disk unless the user explicitly opts in.

Exit criteria: modern Windows Server or Windows Pro host connects with a clear
documented security mode.

## Test Plan

- PC-side parser tests for every variable-length PDU.
- Captured-session replay tests generated from FreeRDP or Wireshark traces.
- xemu smoke tests for startup, IP logging, failed connect, and disconnect.
- Real Xbox tests for DHCP, sustained TCP reads, SDL texture update rate, and
  heap stability.
- Negative tests for truncated packets, oversized rectangles, unsupported codecs,
  server disconnects, and authentication failure.

## Immediate Next Steps

1. Run the current ISO on real Xbox hardware with the USB keyboard and mouse
   attached.
2. Confirm the overlay changes from `USB K0 M0 R0 E0 ERR 0` to detected keyboard
   and mouse counts.
3. Move/click/type against the remote desktop and confirm `INPUT` and `USB E`
   both increment.
4. If no HID devices appear, inspect whether the keyboard/mouse adapter exposes
   boot protocol interfaces or only report-protocol descriptors.
5. Add XID controller mapping after the HID path is confirmed on hardware.
