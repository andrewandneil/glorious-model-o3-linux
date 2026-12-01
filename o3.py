#!/usr/bin/env python3
"""Glorious Model O 3 Wireless (receiver 3794:a300) — command-line tool for Linux, macOS and Windows.

Protocol (decoded from Glorious Core USBPcap captures + live reads, 2026-11-28):
  Vendor HID interface (usage page 0xFF00), feature report ID 3, 64 bytes.
  write   : SET_FEATURE  03 <target> <cmd> <len> <data...>   (zero-padded, no reply)
  read    : SET_FEATURE  03 <target> <cmd|0x80> [<len> <args>]
            GET_FEATURE  03 <target> <cmd|0x80> <len> <data...>  (~100 ms later)
  target  : 0xBB = mouse (relayed over 2.4 GHz), 0xAA = receiver
  wired   : the mouse on a USB cable is 3794:a312 and takes the same bb commands

Mouse (bb) settings, write opcode / read = opcode|0x80:
  0d  wired polling rate, u16 BE Hz           (confirmed: 1000 <-> 125)
  0e  wireless polling rate, u16 BE Hz        (confirmed: 1000 <-> 125)
  0f  DPI stage slot: idx, dpi u16 BE, rgb, rgb  (6 slots; dpi 0 = unused)
  10  write: DEFAULT DPI stage index (what Core's "default DPI" sends)
      read (90): CURRENT stage — follows the DPI button, not the default.
      The default itself can't be read back (Core keeps its own copy), so this
      tool remembers the last default it set in glorious-o3.json (see _state_path).
  09  lift-off distance: 00 = 0.7 mm, 01 = 1.0 mm
  14  lighting, 10 bytes: mode, wired brightness, wireless brightness, 00, speed, 08,
      has-colour (01/00), r, g, b
      modes: 00 off, 01 Glorious Mode, 02 breathing single colour, 03 breathing,
             04 seamless breathing, 05 normally on (static colour)
  15  motion sync: 01 on, 00 off
  18  button mapping, 6 bytes: button id + 5 action bytes (see BUTTONS / ACTIONS).
      ids: left 00, right 01, middle 02, forward 07, back 08, DPI 13, dock 15
      read: 98 01 <id> -> <id> <action…>
  06  debounce, other buttons, ms (0..16)
  07  [0] debounce, left & right buttons, ms (0..16); [1:3] = 0a 14 unknown
  04  [0:4] standby time ms (0 = disabled, max 60 min); [4:8] = 60000 unknown
Info reads: bb 99 01 01 model, bb 80 mouse / aa 80 receiver / aa ee dock firmware.
  bb 82 -> mouse batteries, two 4-byte records: state, percent, millivolts BE16
           [0] = swappable battery, [1] = built-in reserve battery
           state 0 = absent, 1 = charging, 2 = discharging, 3 = full
  aa e2 -> dock battery: state, percent, millivolts BE16, 01
"""
import contextlib, glob, json, os, sys, tempfile, time

IS_LINUX = sys.platform.startswith("linux")
IS_WINDOWS = sys.platform == "win32"
if IS_WINDOWS:
    import msvcrt
else:
    import fcntl
# Linux talks to hidraw directly (no dependencies). macOS and Windows use the hidapi package
# (`pip install hidapi`). O3_BACKEND=hidapi forces hidapi on Linux, to test that code path.
USE_HIDAPI = not IS_LINUX or os.environ.get("O3_BACKEND") == "hidapi"

VID_PID = "00003794:0000A300"
MOUSE, RECEIVER = 0xBB, 0xAA
REPORT_ID, REPORT_LEN = 3, 64
DPI_SLOTS = 6
LIGHTING_MODES = {"off": 0x00, "glorious": 0x01, "breathing-single": 0x02, "breathing": 0x03,
                  "seamless": 0x04, "static": 0x05, "fairies": 0x06, "ghost": 0x07, "cascade": 0x08,
                  "prismatic": 0x09, "wave": 0x0A, "ripple": 0x0B}
COLOUR_MODES = {0x02, 0x05, 0x07, 0x08, 0x09}
SPEED_MIN = 10      # Glorious Core won't set lighting speed below 10
DEBOUNCE_MAX = 16
STANDBY_MAX_MIN = 60
LIFTOFF = {0x00: "0.7", 0x01: "1.0"}
WIRED_PID = 0xA312   # the mouse itself on a USB cable (capture 5)

# Button remapping (cmd 0x18): <button id> + 5 action bytes. Every button takes every action.
BUTTONS = {"left": 0x00, "right": 0x01, "middle": 0x02, "forward": 0x07, "back": 0x08,
           "dpi": 0x13, "dock": 0x15}
# action bytes: type, then type-specific. 01 = mouse button, 04 = keyboard (HID usage),
# 07 = consumer/media (HID usage, BE16), 08 = mouse function, 00 = disabled.
ACTIONS = {
    "none": (0x00, 0, 0, 0, 0),
    "left": (0x01, 0, 0x00, 0, 0), "right": (0x01, 0, 0x01, 0, 0), "middle": (0x01, 0, 0x02, 0, 0),
    "back": (0x01, 0, 0x03, 0, 0), "forward": (0x01, 0, 0x04, 0, 0),
    "cycle-lighting": (0x08, 0, 0x02, 0, 0), "battery-check": (0x08, 0, 0x06, 0, 0),
    "dpi-up": (0x08, 0, 0x09, 0, 0), "dpi-down": (0x08, 0, 0x0A, 0, 0),
    "media-player": (0x07, 0x01, 0x83, 0, 0), "play-pause": (0x07, 0, 0xCD, 0, 0),
    "stop": (0x07, 0, 0xB7, 0, 0), "mute": (0x07, 0, 0xE2, 0, 0),
    "volume-up": (0x07, 0, 0xE9, 0, 0), "volume-down": (0x07, 0, 0xEA, 0, 0),
    "next-track": (0x07, 0, 0xB5, 0, 0), "previous-track": (0x07, 0, 0xB6, 0, 0),
}
# Keyboard keys: standard USB HID usage IDs ("j" = 0x0d was captured; the rest follow the table).
KEY_USAGES = {chr(ord("a") + i): 0x04 + i for i in range(26)}
KEY_USAGES.update({str(n % 10): 0x1E + n - 1 for n in range(1, 11)})
KEY_USAGES.update({"enter": 0x28, "esc": 0x29, "backspace": 0x2A, "tab": 0x2B, "space": 0x2C,
                   "-": 0x2D, "=": 0x2E, "[": 0x2F, "]": 0x30, "\\": 0x31, ";": 0x33, "'": 0x34,
                   "`": 0x35, ",": 0x36, ".": 0x37, "/": 0x38, "capslock": 0x39,
                   "printscreen": 0x46, "scrolllock": 0x47, "pause": 0x48, "insert": 0x49,
                   "home": 0x4A, "pageup": 0x4B, "delete": 0x4C, "end": 0x4D, "pagedown": 0x4E,
                   "right": 0x4F, "left": 0x50, "down": 0x51, "up": 0x52})
KEY_USAGES.update({f"f{n}": 0x3A + n - 1 for n in range(1, 13)})
KEY_NAMES = {v: k for k, v in KEY_USAGES.items()}


# HID modifier bits (capture 6: ctrl 01, shift 02, alt 04, meta 08, right-hand ctrl 10 / shift 20).
# Several can be combined (ctrl+shift+t tested on hardware) even though Glorious Core allows one.
MODIFIERS = {"ctrl": 0x01, "shift": 0x02, "alt": 0x04, "meta": 0x08,
             "rctrl": 0x10, "rshift": 0x20, "ralt": 0x40, "rmeta": 0x80}
MOD_ALIASES = {"lctrl": "ctrl", "control": "ctrl", "lshift": "shift", "lalt": "alt",
               "super": "meta", "win": "meta", "lmeta": "meta", "altgr": "ralt"}


def _parse_key(spec):
    """'a', 'ctrl+a', 'ctrl+shift+f5', 'rshift' -> (modifier mask, usage or 0)."""
    mods, key = 0, 0
    for part in spec.lower().split("+"):
        part = MOD_ALIASES.get(part, part)
        if part in MODIFIERS:
            mods |= MODIFIERS[part]
        elif part in KEY_USAGES and not key:
            key = KEY_USAGES[part]
        else:
            raise SystemExit(f"unknown key {part!r}; keys: {' '.join(KEY_USAGES)}; "
                             f"modifiers: {' '.join(MODIFIERS)}")
    if not mods and not key:
        raise SystemExit("empty key")
    return mods, key


def encode_action(name):
    """'dpi-up', 'left', … or 'key:j', 'key:ctrl+a', 'key:rshift' -> 5 action bytes."""
    if name.startswith("key:"):
        if name[4:].lower() == "fn":                # Core sends usage 0 for Fn (no key)
            return (0x04, 0x00, 0x00, 0x00, 0x00)
        mods, key = _parse_key(name[4:])
        if mods and key:
            return (0x06, 0x00, mods, 0x00, key)   # combo:     06 00 <mods> 00 <key>
        if mods:
            return (0x05, 0x00, mods, 0x00, 0x00)  # modifiers: 05 00 <mods> 00 00
        return (0x04, 0x00, key, 0x00, key)        # single:    04 00 <key> 00 <key>
    if name not in ACTIONS:
        raise SystemExit(f"unknown action {name!r}; known: {', '.join(ACTIONS)}, key:<key>")
    return ACTIONS[name]


def _mod_names(mask):
    return [n for n, bit in MODIFIERS.items() if mask & bit]


def decode_action(b):
    b = tuple(b[:5])
    for name, v in ACTIONS.items():
        if v == b:
            return name
    if b[0] == 0x04 and b[2] in KEY_NAMES:
        return "key:" + KEY_NAMES[b[2]]
    if b == (0x04, 0, 0, 0, 0):
        return "key:fn"
    if b[0] == 0x05 and b[2]:
        return "key:" + "+".join(_mod_names(b[2]))
    if b[0] == 0x06 and b[4] in KEY_NAMES:
        return "key:" + "+".join(_mod_names(b[2]) + [KEY_NAMES[b[4]]])
    return "raw:" + bytes(b).hex(" ")


COLOURS = {"orange": "641900", "blue": "0000ff", "red": "ff0000", "green": "00ff00",
           "purple": "5500ff", "cyan": "00ffff"}
# all of these were set in Glorious Core captures; the wired connection tops out at 1000 Hz
POLLING_RATES_WIRED = (125, 250, 500, 1000)
POLLING_RATES_WIRELESS = (125, 250, 500, 1000, 2000, 4000, 8000)
BATTERY_STATES = {0: "not present", 1: "charging", 2: "discharging", 3: "full"}


def _ioc(nr, size):  # _IOC(READ|WRITE, 'H', nr, size)
    return (3 << 30) | (size << 16) | (ord("H") << 8) | nr


HIDIOCSFEATURE = lambda n: _ioc(0x06, n)
HIDIOCGFEATURE = lambda n: _ioc(0x07, n)


def lock_path():
    """One lock shared by the o3 CLI, o3-native and anything polling them, so only one program
    talks to the mouse at a time (replies would otherwise get mixed up)."""
    if IS_LINUX:
        run = os.environ.get("XDG_RUNTIME_DIR")
        return os.path.join(run, "glorious-o3.lock") if run else f"/tmp/glorious-o3-{os.getuid()}.lock"
    return os.path.join(tempfile.gettempdir(), "glorious-o3.lock")  # per-user on macOS / Windows


class NotFound(Exception):
    pass


if IS_LINUX:
    PERMISSION_HINT = "permission denied: install 70-glorious-o3.rules (see README) or use sudo"
elif sys.platform == "darwin":
    PERMISSION_HINT = ("macOS refused access to the mouse: allow your terminal (or the app) under "
                       "System Settings → Privacy & Security → Input Monitoring, then try again")
else:
    PERMISSION_HINT = "couldn't open the mouse: quit Glorious Core (and its tray icon) and try again"


VENDOR_USAGE_PAGE = 0xFF00


def _hid_module():
    """hidapi's Python bindings. On Linux use its hidraw backend: its default `hid` module goes
    through libusb, which would detach the receiver from the kernel and freeze the pointer."""
    try:
        if IS_LINUX:
            import hidraw as hid
        else:
            import hid
    except ImportError:
        raise SystemExit("the hidapi package is needed on this platform: pip install hidapi")
    if sys.platform == "darwin":
        # hidapi opens devices exclusively on macOS by default, and the Python bindings have no
        # option for it. The receiver's config channel shares an interface with mouse movement,
        # so an exclusive open freezes the pointer and locks out the app. Turn it off through
        # the C function the extension module exports.
        try:
            import ctypes
            ctypes.CDLL(hid.__file__).hid_darwin_set_open_exclusive(0)
        except (OSError, AttributeError):
            pass
    return hid


def find_devices():
    """Paths of the vendor channel: {"receiver": path | None, "cable": path | None}.
    'cable' is the mouse itself on a USB cable (3794:a312, or any other Glorious device).
    Paths are /dev/hidrawN on Linux and hidapi paths (bytes) elsewhere."""
    found = {"receiver": None, "cable": None}
    if USE_HIDAPI:
        for d in sorted(_hid_module().enumerate(0x3794, 0), key=lambda d: d["path"]):
            if d.get("usage_page") == VENDOR_USAGE_PAGE:
                kind = "receiver" if d["product_id"] == 0xA300 else "cable"
                found[kind] = found[kind] or d["path"]
        return found
    for d in sorted(glob.glob("/sys/class/hidraw/hidraw*")):
        dev = os.path.realpath(d + "/device")
        uevent = open(dev + "/uevent").read()
        if "0003:00003794:" not in uevent:
            continue
        if open(dev + "/report_descriptor", "rb").read().startswith(b"\x06\x00\xff"):
            kind = "receiver" if VID_PID in uevent else "cable"
            found[kind] = found[kind] or "/dev/" + os.path.basename(d)
    return found


class _HidrawChannel:
    """Linux: feature reports through hidraw ioctls."""

    def __init__(self, path):
        self.fd = os.open(path, os.O_RDWR)

    def send_feature(self, buf):
        fcntl.ioctl(self.fd, HIDIOCSFEATURE(REPORT_LEN), buf)

    def get_feature(self, buf):
        fcntl.ioctl(self.fd, HIDIOCGFEATURE(REPORT_LEN), buf)

    def close(self):
        os.close(self.fd)


class _HidapiChannel:
    """macOS / Windows: feature reports through hidapi. Works with both Python bindings that
    call themselves `hid`: `hidapi` (hid.device) and `hid` (hid.Device)."""

    def __init__(self, path):
        hid = _hid_module()
        try:
            if hasattr(hid, "device"):
                self.dev = hid.device()
                self.dev.open_path(path)
            else:
                self.dev = hid.Device(path=path)
        except OSError as e:
            # the bindings only say "open failed"; on macOS that's almost always the Input
            # Monitoring permission (kIOReturnNotPermitted), on Windows Glorious Core holding it
            raise PermissionError(str(e)) from e

    def send_feature(self, buf):
        self.dev.send_feature_report(bytes(buf))

    def get_feature(self, buf):
        data = bytes(self.dev.get_feature_report(buf[0], REPORT_LEN))
        buf[:len(data)] = data

    def close(self):
        self.dev.close()


def _open_channel(path):
    return _HidapiChannel(path) if USE_HIDAPI else _HidrawChannel(path)


def _linux_user():
    """The real user, even when run via sudo."""
    import pwd
    return pwd.getpwnam(os.environ["SUDO_USER"]) if os.environ.get("SUDO_USER") else pwd.getpwuid(os.getuid())


def _state_path():
    """Linux ~/.config, macOS ~/Library/Application Support, Windows %APPDATA%."""
    if IS_WINDOWS:
        base = os.environ.get("APPDATA") or os.path.expanduser("~")
    elif sys.platform == "darwin":
        base = os.path.expanduser("~/Library/Application Support")
    else:
        base = os.path.join(_linux_user().pw_dir, ".config")
    return os.path.join(base, "glorious-o3.json")


def load_state():
    try:
        with open(_state_path()) as f:
            return json.load(f)
    except (OSError, ValueError):
        return {}


def save_state(state):
    path = _state_path()
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        json.dump(state, f)
    if IS_LINUX and os.environ.get("SUDO_USER"):   # keep it owned by the real user
        u = _linux_user()
        os.chown(path, u.pw_uid, u.pw_gid)


def u16(b):
    return int.from_bytes(b[:2], "big")


class O3:
    """Talks to the mouse over the cable when it's plugged in, otherwise through the receiver.
    Receiver/dock requests (target 0xAA) always go to the receiver, which keeps answering for
    itself and the dock while the mouse is on the cable. (The mouse ignores 0xBB requests sent
    through the receiver while it's wired, and rejects 0xAA requests sent down the cable.)"""

    def __init__(self, path=None, via_receiver=True):
        if path is None:
            devs = find_devices()
            path = devs["cable"] or devs["receiver"]
            if path is None:
                raise NotFound("Glorious receiver / mouse not found")
            via_receiver = devs["cable"] is None
            receiver_path = devs["receiver"]
        else:
            receiver_path = path if via_receiver else None
        self.via_receiver = via_receiver
        self.path = path.decode(errors="replace") if isinstance(path, bytes) else path
        self.mouse = _open_channel(path)
        self.receiver_path = receiver_path
        if receiver_path is None:
            self.recv = None
        elif receiver_path == path:
            self.recv = self.mouse
        else:
            self.recv = _open_channel(receiver_path)
        self.lock_fd = os.open(lock_path(), os.O_RDWR | os.O_CREAT, 0o600)

    @property
    def has_receiver(self):
        return self.recv is not None

    def better_path_available(self):
        """True if the mouse got plugged in by cable since we connected through the receiver."""
        return self.via_receiver and find_devices()["cable"] is not None

    @contextlib.contextmanager
    def _exclusive(self):
        if IS_WINDOWS:   # byte-range lock; overlaps (and so excludes) o3-native's LockFileEx
            os.lseek(self.lock_fd, 0, os.SEEK_SET)
            while True:
                try:
                    msvcrt.locking(self.lock_fd, msvcrt.LK_LOCK, 1)
                    break
                except OSError:   # LK_LOCK gives up after ~10 s; keep waiting
                    continue
            try:
                yield
            finally:
                os.lseek(self.lock_fd, 0, os.SEEK_SET)
                msvcrt.locking(self.lock_fd, msvcrt.LK_UNLCK, 1)
            return
        fcntl.flock(self.lock_fd, fcntl.LOCK_EX)
        try:
            yield
        finally:
            fcntl.flock(self.lock_fd, fcntl.LOCK_UN)

    def close(self):
        if self.recv is not None and self.recv is not self.mouse:
            self.recv.close()
        self.mouse.close()
        os.close(self.lock_fd)

    # --- transport -------------------------------------------------------
    def _channel_for(self, target):
        if target != RECEIVER:
            return self.mouse
        if self.recv is None:
            raise TimeoutError("no receiver connected")
        return self.recv

    def _send(self, payload):
        req = bytearray(REPORT_LEN)
        req[0] = REPORT_ID
        req[1:1 + len(payload)] = payload
        self._channel_for(payload[0]).send_feature(req)

    def query(self, target, cmd, *args, delay=0.11, retries=4, sends=3):
        """Send a request and wait for its reply. The mouse and receiver now and then ignore
        a request (~1 in 20); re-sending it gets an answer, so try up to `sends` times."""
        with self._exclusive():
            for _ in range(sends):
                self._send(bytes((target, cmd, *args)))
                for _ in range(retries):
                    time.sleep(delay)
                    buf = bytearray(REPORT_LEN)
                    buf[0] = REPORT_ID
                    self._channel_for(target).get_feature(buf)
                    if buf[1] == target and buf[2] == cmd:
                        return bytes(buf[4:4 + buf[3]])
        raise TimeoutError(f"no reply to {target:02x} {cmd:02x} (mouse asleep or off?)")

    def read(self, cmd, *args):
        return self.query(MOUSE, cmd | 0x80, *args)

    def write(self, cmd, data):
        with self._exclusive():
            self._send(bytes((MOUSE, cmd, len(data))) + bytes(data))
            time.sleep(0.15)

    # --- info ------------------------------------------------------------
    def model(self):
        try:
            return self.query(MOUSE, 0x99, 0x01, 0x01, retries=3).rstrip(b"\0").decode("ascii", "replace")
        except TimeoutError:   # Core never asked the wired mouse for its name
            return "MOUSE_O3_WIRELESS"

    def firmware(self, target=MOUSE):
        return ".".join(str(b) for b in self.query(target, 0x80))

    def batteries(self):
        d = self.query(MOUSE, 0x82)
        return [{"state": d[i], "percent": d[i + 1], "millivolts": u16(d[i + 2:])}
                for i in range(0, len(d) - 3, 4)]

    def dock_battery(self):
        """None when there's no dock: no receiver, receiver plugged straight into the PC,
        or no reply. Byte 4 stayed 01 with the dock slot empty, so it's taken as 'dock
        connected'. Still works while the mouse is on a cable, as long as the receiver is in."""
        if not self.has_receiver:
            return None
        try:
            d = self.query(RECEIVER, 0xE2)
        except TimeoutError:
            return None
        if len(d) >= 5 and d[4] == 0:
            return None
        return {"state": d[0], "percent": d[1], "millivolts": u16(d[2:])}

    def firmware_all(self):
        fw = {"mouse": self.firmware(MOUSE), "receiver": None, "dock": None}
        if self.has_receiver:
            fw["receiver"] = self.firmware(RECEIVER)
            if self.dock_battery() is None:   # the receiver still reports the last dock's
                return fw                     # firmware after the dock is removed
            try:
                fw["dock"] = ".".join(str(b) for b in self.query(RECEIVER, 0xEE, retries=3))
            except TimeoutError:
                pass
        return fw

    # --- settings --------------------------------------------------------
    def dpi_slot(self, idx):
        d = self.read(0x0F, 0x01, idx)
        return {"idx": d[0], "dpi": u16(d[1:]), "rgb": d[3:6], "rgb2": d[6:9]}

    def dpi_table(self):
        return [s for s in (self.dpi_slot(i) for i in range(DPI_SLOTS)) if s["dpi"]]

    def current_stage(self):
        return self.read(0x10)[0]

    def set_default_stage(self, idx):
        n = len(self.dpi_table())
        if not 0 <= idx < n:
            raise SystemExit(f"stage must be 1..{n}")
        self.write(0x10, [idx])
        save_state({**load_state(), "default_stage": idx})

    def set_dpi(self, idx, dpi, rgb=None):
        """Set or enable any of the 6 DPI slots. Colour kept unless given.
        Gaps between enabled stages are fine: Glorious Core makes them too (capture 5)."""
        if not 100 <= dpi <= 26000 or dpi % 50:
            raise SystemExit("dpi must be 100..26000 in steps of 50")
        if not 0 <= idx < DPI_SLOTS:
            raise SystemExit(f"stage must be 1..{DPI_SLOTS}")
        if rgb is None:
            s = self.dpi_slot(idx)
            if not s["dpi"]:
                raise SystemExit("enabling a stage needs a colour")
            rgb = s["rgb"]
        self.write(0x0F, [idx, dpi >> 8, dpi & 0xFF, *rgb, *rgb])

    def disable_stage(self, idx):
        enabled = [s["idx"] for s in self.dpi_table()]
        if idx not in enabled:
            return
        if len(enabled) <= 1:
            raise SystemExit("can't disable the only stage")
        if self.current_stage() == idx:
            raise SystemExit("that's the current stage — switch to another with the DPI button first")
        self.write(0x0F, [idx] + [0] * 8)
        st = load_state()
        if st.get("default_stage") == idx:
            st.pop("default_stage")
            save_state(st)

    def liftoff(self):
        return self.read(0x09)[0]

    def set_liftoff(self, mm):
        code = {v: k for k, v in LIFTOFF.items()}.get(mm)
        if code is None:
            raise SystemExit(f"lift-off must be one of {', '.join(LIFTOFF.values())}")
        self.write(0x09, [code])

    def button_action(self, button):
        """Action name currently assigned to a button ('left', 'dpi-up', 'key:j', …)."""
        d = self.read(0x18, 0x01, BUTTONS[button])
        return decode_action(d[1:6])

    def set_button(self, button, action):
        if button not in BUTTONS:
            raise SystemExit(f"button must be one of {', '.join(BUTTONS)}")
        if button == "dock" and self.dock_battery() is None:
            raise SystemExit("the dock isn't connected, so its button can't be remapped")
        self.write(0x18, [BUTTONS[button], *encode_action(action)])

    def polling(self, wireless):
        return u16(self.read(0x0E if wireless else 0x0D))

    def set_polling(self, wireless, hz):
        rates = POLLING_RATES_WIRELESS if wireless else POLLING_RATES_WIRED
        if hz not in rates:
            raise SystemExit(f"{'wireless' if wireless else 'wired'} rate must be one of {rates}")
        self.write(0x0E if wireless else 0x0D, [hz >> 8, hz & 0xFF])

    def lighting(self):
        return self.read(0x14)

    def lighting_info(self):
        d = self.lighting()
        return {"mode": d[0], "wired": d[1], "wireless": d[2], "speed": d[4],
                "rgb": d[7:10] if d[6] else None, "raw": d}

    def set_lighting(self, mode, rgb=None, wired=None, wireless=None, speed=None):
        cur = bytearray(self.lighting())
        if mode in COLOUR_MODES and rgb is None:
            if not cur[6]:
                raise SystemExit("this effect needs a colour, e.g. `lighting static #ff0000`")
            rgb = bytes(cur[7:10])
        for name, v in (("wired", wired), ("wireless", wireless), ("speed", speed)):
            lo = SPEED_MIN if name == "speed" else 0
            if v is not None and not lo <= v <= 100:
                raise SystemExit(f"{name} must be {lo}..100")
        cur[0] = mode
        if wired is not None:
            cur[1] = wired
        if wireless is not None:
            cur[2] = wireless
        if speed is not None:
            cur[4] = speed
        cur[6:10] = bytes((1, *rgb)) if mode in COLOUR_MODES else bytes(4)
        self.write(0x14, cur)

    def debounce(self):
        return self.read(0x07)[0], self.read(0x06)[0]  # (left&right, other)

    def set_debounce(self, which, ms):
        if not 0 <= ms <= DEBOUNCE_MAX:
            raise SystemExit(f"debounce must be 0..{DEBOUNCE_MAX} ms")
        if which == "lr":
            cur = bytearray(self.read(0x07))
            cur[0] = ms
            self.write(0x07, cur)
        else:
            self.write(0x06, [ms])

    def set_standby(self, minutes):
        if not 0 <= minutes <= STANDBY_MAX_MIN:
            raise SystemExit(f"standby must be 0..{STANDBY_MAX_MIN} min (0 = disabled)")
        cur = bytearray(self.read(0x04))
        cur[0:4] = (minutes * 60000).to_bytes(4, "big")
        self.write(0x04, cur)

    def motion_sync(self):
        return bool(self.read(0x15)[0])

    def set_motion_sync(self, on):
        self.write(0x15, [1 if on else 0])

    def sleep_timers(self):
        d = self.read(0x04)
        return int.from_bytes(d[0:4], "big"), int.from_bytes(d[4:8], "big")


def state_name(s):
    return BATTERY_STATES.get(s, f"state {s}")


def fmt_batt(b):
    if b["state"] == 0:
        return "not present"
    return f"{b['percent']}%  {b['millivolts']} mV  ({state_name(b['state'])})"


def parse_colour(s):
    s = COLOURS.get(s.lower(), s.lstrip("#"))
    try:
        rgb = bytes.fromhex(s)
    except ValueError:
        rgb = b""
    if len(rgb) != 3:
        raise SystemExit(f"colour must be #rrggbb or one of {', '.join(COLOURS)}")
    return rgb


def fmt_ms(ms):
    return f"{ms // 60000} min" if ms % 60000 == 0 else f"{ms / 1000:g} s"


def print_status(m):
    print("model:             ", m.model())
    print("connection:        ", "receiver" if m.via_receiver else
          "USB cable" + (" (receiver also connected)" if m.has_receiver else ""))
    fw = m.firmware_all()
    print("firmware:          ", "  ".join(f"{k} {v}" for k, v in fw.items() if v))
    for label, b in zip(("battery (swap):", "battery (built-in):"), m.batteries()):
        print(f"{label:20s}{fmt_batt(b)}")
    dock = m.dock_battery()
    print(f"{'battery (dock):':20s}{fmt_batt(dock) if dock else 'no dock'}")
    current = m.current_stage()
    default = load_state().get("default_stage")
    for s in m.dpi_table():
        tags = [t for t, i in (("current", current), ("default", default)) if s["idx"] == i]
        mark = f"  <- {', '.join(tags)}" if tags else ""
        print(f"dpi stage {s['idx'] + 1}:        {s['dpi']:5d}  #{s['rgb'].hex()}{mark}")
    if default is None:
        print("                    (default not known — the mouse can't report it; set it with `default N`)")
    print("polling rate:       wired", m.polling(False), "Hz   wireless", m.polling(True), "Hz")
    li = m.lighting_info()
    name = {v: k for k, v in LIGHTING_MODES.items()}.get(li["mode"], f"mode {li['mode']:02x}")
    colour = f"  #{li['rgb'].hex()}" if li["rgb"] else ""
    print(f"lighting:           {name}{colour}  brightness wired {li['wired']} / wireless {li['wireless']}"
          f"  speed {li['speed']}")
    a, _ = m.sleep_timers()
    print("standby:           ", "disabled" if a == 0 else fmt_ms(a))
    lr, other = m.debounce()
    print(f"debounce:           left/right {lr} ms   other {other} ms")
    print("motion sync:       ", "on" if m.motion_sync() else "off")
    lo = m.liftoff()
    print("lift-off:          ", LIFTOFF.get(lo, f"code {lo}"), "mm")
    for b in BUTTONS:
        try:
            act = m.button_action(b)
        except TimeoutError:
            act = "no reply"
        print(f"{'button ' + b + ':':20s}{act}")


def battery_json():
    """For scripts and panel widgets: always prints one JSON object and exits 0."""
    out = {"connected": False}
    try:
        m = O3()
    except NotFound as e:
        out["error"] = str(e)
    except PermissionError:
        out["error"] = PERMISSION_HINT
    except OSError as e:
        out["error"] = f"couldn't open the mouse: {e}"
    else:
        try:
            out.update(connected=True, via_receiver=m.via_receiver,
                       mouse=m.batteries(), dock=m.dock_battery())
        except TimeoutError:
            out.update(connected=True, asleep=True)
        except OSError as e:
            out["error"] = str(e)
        finally:
            m.close()
    print(json.dumps(out))


USAGE = """usage: o3.py COMMAND
  status                          all decoded settings (read-only)
  info                            alias for status
  battery [--json]                battery levels only (--json for scripts / panel widgets)
  default N                       set the default DPI stage (1-based)
  dpi N VALUE [COLOUR]            set DPI of stage N (1-6); enabling a stage needs COLOUR
                                  (COLOUR: #rrggbb or orange/blue/red/green/purple/cyan)
  dpi-off N                       disable stage N
  polling wired|wireless HZ       wired 125/250/500/1000, wireless also 2000/4000/8000
  lighting EFFECT [COLOUR] [wired=N] [wireless=N] [speed=N]
                                  EFFECT: off, glorious, breathing, seamless, fairies,
                                  ripple, breathing-single COLOUR, static COLOUR,
                                  wave, ghost COLOUR, cascade COLOUR, prismatic COLOUR
                                  brightness 0..100, speed 10..100 (unchanged if omitted)
  debounce lr|other MS            button debounce, 0..16 ms
  standby MIN                     minutes before standby, 0..60 (0 = disabled)
  motion-sync on|off              sensor motion sync
  liftoff 0.7|1.0                 lift-off distance in mm
  button BUTTON ACTION            remap a button
                                  BUTTON: left right middle forward back dpi dock
                                  ACTION: none left right middle back forward dpi-up
                                  dpi-down cycle-lighting battery-check media-player
                                  play-pause stop mute volume-up volume-down
                                  next-track previous-track key:<key>
                                  (e.g. key:j, key:f5, key:ctrl+shift+a, key:rshift)"""


def main():
    a = sys.argv[1:]
    if not a or a[0] in ("-h", "--help", "help"):
        raise SystemExit(USAGE)
    if a == ["battery", "--json"]:
        return battery_json()
    try:
        m = O3()
    except NotFound as e:
        raise SystemExit(str(e))
    except PermissionError:
        raise SystemExit(PERMISSION_HINT)
    except OSError as e:
        raise SystemExit(f"couldn't open the mouse: {e}")
    try:
        cmd = a[0]
        if cmd in ("status", "info"):
            print_status(m)
        elif cmd == "battery":
            bats = m.batteries()
            dock = m.dock_battery()
            if dock:
                bats.append(dock)
            print("  ".join(f"{n}: " + ("absent" if b["state"] == 0 else f"{b['percent']}% {state_name(b['state'])}")
                            for n, b in zip(("swap", "built-in", "dock"), bats)))
        elif cmd == "default" and len(a) == 2:
            idx = int(a[1]) - 1
            m.set_default_stage(idx)
            s = m.dpi_slot(idx)
            print(f"default stage {idx + 1}: {s['dpi']} DPI  (current is now stage {m.current_stage() + 1})")
        elif cmd == "dpi" and len(a) in (3, 4):
            idx = int(a[1]) - 1
            m.set_dpi(idx, int(a[2]), parse_colour(a[3]) if len(a) == 4 else None)
            s = m.dpi_slot(idx)
            print(f"stage {idx + 1}: {s['dpi']} DPI  #{s['rgb'].hex()}")
        elif cmd == "dpi-off" and len(a) == 2:
            m.disable_stage(int(a[1]) - 1)
            print("stages:", ", ".join(str(s["dpi"]) for s in m.dpi_table()))
        elif cmd == "liftoff" and len(a) == 2:
            m.set_liftoff(a[1])
            print("lift-off:", LIFTOFF.get(m.liftoff()), "mm")
        elif cmd == "button" and len(a) == 3:
            m.set_button(a[1], a[2])
            print(f"{a[1]} button: {m.button_action(a[1])}")
        elif cmd == "polling" and len(a) == 3 and a[1] in ("wired", "wireless"):
            w = a[1] == "wireless"
            m.set_polling(w, int(a[2]))
            print(f"{a[1]} polling: {m.polling(w)} Hz")
        elif cmd == "lighting" and len(a) >= 2 and a[1] in LIGHTING_MODES:
            opts, rgb = {}, None
            for arg in a[2:]:
                k, sep, v = arg.partition("=")
                if sep and k in ("wired", "wireless", "speed"):
                    opts[k] = int(v)
                elif not sep and rgb is None:
                    rgb = parse_colour(arg)
                else:
                    raise SystemExit(USAGE)
            m.set_lighting(LIGHTING_MODES[a[1]], rgb, **opts)
            li = m.lighting_info()
            print(f"lighting: mode {li['mode']:02x}  wired {li['wired']} wireless {li['wireless']} "
                  f"speed {li['speed']}" + (f"  #{li['rgb'].hex()}" if li["rgb"] else ""))
        elif cmd == "debounce" and len(a) == 3 and a[1] in ("lr", "other"):
            m.set_debounce(a[1], int(a[2]))
            lr, other = m.debounce()
            print(f"debounce: left/right {lr} ms  other {other} ms")
        elif cmd == "standby" and len(a) == 2:
            m.set_standby(int(a[1]))
            s = m.sleep_timers()[0]
            print("standby:", "disabled" if s == 0 else fmt_ms(s))
        elif cmd == "motion-sync" and len(a) == 2 and a[1] in ("on", "off"):
            m.set_motion_sync(a[1] == "on")
            print("motion sync:", "on" if m.motion_sync() else "off")
        else:
            raise SystemExit(USAGE)
    finally:
        m.close()


if __name__ == "__main__":
    main()
