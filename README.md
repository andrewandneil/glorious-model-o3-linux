# Glorious Model O 3 Wireless tools for Linux, macOS and Windows

Unofficial tools for the **Glorious Model O 3 Wireless** that read and change all of its
settings without Glorious Core, on Linux, macOS and Windows. On Linux there was no other way:
the mouse isn't supported by libratbag/Piper or OpenRGB.

- **`o3`**: a Python command-line tool for reading and changing every setting
- **`o3-native`**: a desktop app with a C++/Qt 6 GUI on a Rust backend

| Linux (KDE Plasma) | macOS | Windows 11 |
|---|---|---|
| ![o3-native on Linux showing battery levels and DPI stages](docs/screenshot.png) | ![o3-native on macOS showing battery levels and DPI stages](docs/screenshot-macos.png) | ![o3-native on Windows 11 showing battery levels and DPI stages](docs/screenshot-windows.png) |

The protocol was reverse-engineered from USB captures of Glorious Core. Nothing here comes
from Glorious, and it isn't affiliated with or endorsed by them.

## Lightweight, with nothing running in the background

Glorious Core stays running in the background. These tools don't need to: the mouse stores its
settings in its own memory, so once a setting is written there's nothing left to do.

- **Nothing in the background:** no tray icon, service or startup entry. `o3.py` exits as soon
  as a command finishes, and the app runs only while its window is open.
- **Small:** the CLI is a single 33 KB Python file, with no dependencies on Linux and only
  `hidapi` on macOS and Windows. The app is a 1.4 MB binary on Linux, plus the Qt libraries
  (bundled alongside it on macOS and Windows).
- **Quiet:** the app checks batteries only while its window is open, and less often when it's
  minimised.
- **Offline:** neither tool makes network connections, and there's no account or sign-in.

## Features

Everything below can be changed from both the CLI and the desktop app. Changes are written
straight to the mouse's onboard memory, so they stay after unplugging and work on any computer.

### DPI

- **6 DPI stages.** Enable or disable any of them, in any combination.
- **DPI per stage** from 100 to 26,000 in steps of 50.
- **Colour per stage** (any RGB colour), shown on the mouse's DPI indicator.
- **Default stage**: the stage the mouse starts on.
- The app also shows the **current stage** live as you press the DPI button.

### Performance

- **Polling rate**, set separately for wired and wireless: 125, 250, 500 or 1000 Hz wired,
  and also 2000, 4000 or 8000 Hz wireless.
- **Lift-off distance**: 0.7 mm or 1.0 mm.
- **Motion sync**: on or off.
- **Debounce time**, 0–16 ms, set separately for the left and right buttons and for all
  other buttons.

### Lighting

- **12 effects:** Off, Glorious Mode, Breathing, Breathing (single colour), Seamless
  breathing, Normally on, Fairies, Ghost, Cascade, Prismatic, Wave and Ripple.
- **Colour** (any RGB colour) for the effects that use one: Breathing (single colour),
  Normally on, Ghost, Cascade and Prismatic.
- **Brightness**, 0–100, set separately for wired and wireless use.
- **Effect speed**, 10–100.

### Buttons

All 7 buttons can be remapped: **left, right, middle (wheel), forward, back, the DPI button
and the dock's button**. Each one can do any of:

- **Mouse clicks:** left, right, middle, back, forward
- **Mouse functions:** DPI cycle up / down, cycle lighting effect, battery status check
- **Media keys:** open media player, play / pause, stop, mute, volume up / down,
  next / previous track
- **Any keyboard key:** letters, numbers, F1–F12, arrows, Enter, Esc, Tab, Backspace, Home /
  End, Page Up / Down, Insert / Delete, punctuation and more, plus Fn
- **Key combinations** such as Ctrl+A or Ctrl+Shift+T. Several modifiers can be combined,
  which Glorious Core itself doesn't allow.
- **A modifier on its own**, left or right: Ctrl, Shift, Alt or Meta
- **Disabled**

The app asks for confirmation before remapping the left button, so you can't accidentally
lose your main click.

### Power

- **Standby timer**: 1–60 minutes before the mouse sleeps, or disabled.

### Status (read-only)

- **Batteries:** the swappable battery, the built-in reserve battery and the dock's charging
  battery, each with level, voltage and state (charging, discharging, full or not present).
  The dock is left out when the receiver is plugged straight into the PC or the mouse is on
  a cable.
- **Firmware versions** of the mouse, receiver and dock.
- **Connection:** through the receiver or a USB cable.

### Connections

It works through the 2.4 GHz receiver (`3794:a300`), with or without the dock, and with the
mouse on a USB cable (`3794:a312`). With the cable and the receiver both plugged in, mouse
settings go over the cable and the dock battery is still read through the receiver.

## Platforms

| | Status | How it talks to the mouse |
|---|---|---|
| **Linux** | tested | hidraw, directly (no extra dependencies) |
| **macOS** | tested: receiver, dock and USB cable | hidapi |
| **Windows** | tested: receiver and dock (USB cable not yet) | hidapi |

The protocol is the same everywhere; only the code that finds the mouse and sends the USB
reports differs.

## Setup

**Linux:** give your user access to the mouse (once), so nothing needs `sudo`:

```sh
sudo cp 70-glorious-o3.rules /etc/udev/rules.d/
sudo udevadm control --reload && sudo udevadm trigger
```

**macOS:** the first time, macOS may refuse access and ask for **Input Monitoring** permission
for your terminal (for `o3.py`) or for the app. Allow it under System Settings → Privacy &
Security → Input Monitoring, then try again.

**Windows:** nothing to set up, but **quit Glorious Core** (including its tray icon / background
service) first. It talks to the same channel, and running both would mix up their replies.

## Python CLI

On Linux it needs only Python 3. On macOS and Windows it also needs hidapi:

```sh
pip install hidapi        # macOS / Windows only
```

On Windows, run the commands below as `python o3.py …` instead of `./o3.py …`.

```sh
./o3.py status                          # everything, decoded
./o3.py battery                         # swap: 85% discharging  built-in: 93% ...
./o3.py battery --json                  # for scripts / panel widgets
./o3.py default 2                       # default DPI stage
./o3.py dpi 5 6400 purple               # enable / change a stage
./o3.py dpi-off 5
./o3.py polling wireless 1000
./o3.py lighting static '#ff0000' wired=100 wireless=50
./o3.py lighting wave speed=70
./o3.py button dock key:ctrl+shift+t
./o3.py button back play-pause
./o3.py help                            # all commands
```

## Native app (C++ / Qt 6 + Rust)

Needs Rust, CMake ≥ 3.22, a C++20 compiler, Qt 6 and git (CMake downloads
[Corrosion](https://github.com/corrosion-rs/corrosion), which builds the Rust part).

**Linux** (Fedora: `sudo dnf install cargo cmake ninja-build gcc-c++ qt6-qtbase-devel`):

```sh
cd native
cmake -S . -B build -G Ninja
cmake --build build
./build/o3-native
```

**macOS** (with [Homebrew](https://brew.sh)):

```sh
brew install qt cmake ninja rust
cd native
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH="$(brew --prefix qt)"
cmake --build build
open build/o3-native.app
```

The app needs **Input Monitoring** permission; macOS won't let it open the mouse otherwise.
On some Macs it asks the first time the app is opened. On others (for example Macs with a
managed privacy profile) no prompt appears, and the app has to be added by hand:

1. Open System Settings → Privacy & Security → Input Monitoring.
2. Click **+** and choose `o3-native.app` (the app's dialog shows where it is, and has a *Show
   App in Finder* button).
3. Make sure its switch is on, then reopen the app.

Dragging the app into the list doesn't always work; use **+**.

**After a rebuild** the permission no longer matches the app, because the build signs it
ad-hoc and the signature changes. If the app is listed and switched on but still refused,
remove it with **−** and add it again with **+**. To avoid this, sign with a stable identity,
e.g. a Developer ID or a self-signed code-signing certificate made in Keychain Access:

```sh
cmake -S . -B build -DO3_CODESIGN_IDENTITY="Your Certificate Name"
```

The app's *Reset Permission* button (or `tccutil reset ListenEvent local.glorious.o3native`)
clears the app's permission so macOS asks again. That removes a working permission too, and
on Macs where the prompt never appears it doesn't help; use **+** there.

**Windows**: install Visual Studio 2022 or 2026 (or the Build Tools) with *Desktop development
with C++*, [Rust](https://rustup.rs) (default MSVC toolchain), CMake and Qt 6 for MSVC 2022 (Qt
online installer). Then, from an *x64 Native Tools Command Prompt* for your Visual Studio
version:

```bat
cd native
cmake -S . -B build -DCMAKE_PREFIX_PATH=C:\Qt\6.8.0\msvc2022_64
cmake --build build --config Release
C:\Qt\6.8.0\msvc2022_64\bin\windeployqt build\Release\o3-native.exe
build\Release\o3-native.exe
```

(Use your own Qt version in the paths; `windeployqt` copies the Qt DLLs next to the exe.)

See [`native/README.md`](native/README.md) for how the two halves talk to each other.

The CLI and the app share a lock file, so they can run at the same time.

## Protocol in brief

Everything goes over the receiver's vendor HID interface (usage page `0xFF00`) as 64-byte
feature reports with ID 3:

```
write: SET_FEATURE  03 bb <cmd> <len> <data…>              (no reply)
read:  SET_FEATURE  03 <target> <cmd|0x80> [<len> <args>]
       GET_FEATURE  03 <target> <cmd|0x80> <len> <data…>    (~100 ms later)
target: bb = mouse (relayed over 2.4 GHz), aa = receiver
```

The full command list is in the docstring at the top of [`o3.py`](o3.py). `tools/` has
the small pcapng / USBPcap decoders used to read Glorious Core captures, if you want to
extend it.

## Caveats

- The mouse can't report its **default** DPI stage, only the current one. The default shown
  is the last one set with these tools, saved in `glorious-o3.json` in `~/.config` (Linux),
  `~/Library/Application Support` (macOS) or `%APPDATA%` (Windows).
- Tested with mouse firmware 1.3.3, receiver 1.3.0, dock 1.0.0.

## License

MIT — see [LICENSE](LICENSE).
