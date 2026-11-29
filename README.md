# Glorious Model O 3 Wireless on Linux

Unofficial Linux tools for the **Glorious Model O 3 Wireless**. Glorious Core is
Windows-only, and the mouse isn't supported by libratbag/Piper or OpenRGB. These tools fill
that gap:

- **`o3`**: a Python command-line tool for reading and changing every setting
- **`o3-native`**: a desktop app with a C++/Qt 6 GUI on a Rust backend

![o3-native showing battery levels and DPI stages](docs/screenshot.png)

The protocol was reverse-engineered from USB captures of Glorious Core. Nothing here comes
from Glorious, and it isn't affiliated with or endorsed by them.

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

- **Polling rate**, set separately for wired and wireless: 125, 250, 500, 1000, 2000, 4000
  or 8000 Hz.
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

## Setup

Give your user access to the mouse (once), so nothing needs `sudo`:

```sh
sudo cp 70-glorious-o3.rules /etc/udev/rules.d/
sudo udevadm control --reload && sudo udevadm trigger
```

## Python CLI

Needs only Python 3, with no extra packages.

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

```sh
cd native
cmake -S . -B build -G Ninja
cmake --build build        # runs cargo for the Rust backend, then links the GUI
./build/o3-native
```

Needs Rust (cargo), a C++20 compiler, CMake ≥ 3.21 and Qt 6 development files
(`qt6-qtbase-devel` on Fedora). See [`native/README.md`](native/README.md) for how the two
halves talk to each other.

The CLI and the app share a lock (`$XDG_RUNTIME_DIR/glorious-o3.lock`), so they can run at the
same time.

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
  is the last one set with these tools (saved in `~/.config/glorious-o3.json`).
- Only 125 Hz and 1000 Hz polling have been seen in captures; other rates are offered but
  unverified.
- Tested with mouse firmware 1.3.3, receiver 1.3.0, dock 1.0.0.

## License

MIT — see [LICENSE](LICENSE).
