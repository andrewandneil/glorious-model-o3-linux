# Glorious Model O 3 Wireless on Linux

Unofficial Linux tools for the **Glorious Model O 3 Wireless**. Glorious Core is
Windows-only, and the mouse isn't supported by libratbag/Piper or OpenRGB. These tools fill
that gap:

- **`o3`**: a Python command-line tool for reading and changing every setting
- **`o3-native`**: a desktop app with a C++/Qt 6 GUI on a Rust backend

![o3-native showing battery levels and DPI stages](docs/screenshot.png)

The protocol was reverse-engineered from USB captures of Glorious Core. Nothing here comes
from Glorious, and it isn't affiliated with or endorsed by them.

## What works

| | |
|---|---|
| **Batteries** | swappable battery, built-in reserve and dock: level, voltage, charging state |
| **DPI** | 6 stages (enable/disable, DPI 100–26000, colour), default stage, live current stage |
| **Performance** | polling rate (wired / wireless), lift-off distance (0.7 / 1.0 mm), motion sync, debounce |
| **Lighting** | all 12 effects, colour, wired / wireless brightness, speed |
| **Buttons** | remap all 7 buttons (incl. dock button) to clicks, DPI, media keys, keys, key combos (several modifiers allowed), lone modifiers |
| **Power** | standby timer |
| **Info** | model, mouse / receiver / dock firmware |

It works through the 2.4 GHz receiver (`3794:a300`), with or without the dock. The mouse on
a USB cable (`3794:a312`) uses the same protocol.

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
- Leaving a gap between enabled DPI stages is allowed but wasn't something Glorious Core does.
- Tested with mouse firmware 1.3.3, receiver 1.3.0, dock 1.0.0.
