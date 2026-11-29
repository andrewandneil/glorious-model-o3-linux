//! Glorious Model O 3 Wireless protocol (receiver 3794:a300, wired mouse 3794:a312).
//!
//! Same protocol as ../../o3.py (see its docstring for the full notes):
//!   write: SET_FEATURE  03 bb <cmd> <len> <data…>            (no reply)
//!   read : SET_FEATURE  03 <target> <cmd|0x80> [<len> <args>]
//!          GET_FEATURE  03 <target> <cmd|0x80> <len> <data…>  (~100 ms later)
//!   target 0xBB = mouse, 0xAA = receiver

use std::fmt;
use std::fs::{self, File, OpenOptions};
use std::io;
use std::os::fd::AsRawFd;
use std::path::PathBuf;
use std::thread;
use std::time::Duration;

pub const MOUSE: u8 = 0xBB;
pub const RECEIVER: u8 = 0xAA;
const REPORT_ID: u8 = 3;
const REPORT_LEN: usize = 64;
const RECEIVER_ID: &str = "00003794:0000A300";
pub const DPI_SLOTS: usize = 6;
pub const DEBOUNCE_MAX: u8 = 16;
pub const STANDBY_MAX_MIN: u32 = 60;
pub const SPEED_MIN: u8 = 10;
/// All set in Glorious Core captures; the wired connection tops out at 1000 Hz.
pub const POLLING_RATES_WIRED: [u16; 4] = [125, 250, 500, 1000];
pub const POLLING_RATES_WIRELESS: [u16; 7] = [125, 250, 500, 1000, 2000, 4000, 8000];
pub const LIFTOFF_CODES: [u8; 2] = [0x00, 0x01]; // 0.7 mm, 1.0 mm
/// Lighting modes that carry a colour.
pub const COLOUR_MODES: [u8; 5] = [0x02, 0x05, 0x07, 0x08, 0x09];

#[derive(Debug)]
pub enum Error {
    NotFound,
    Permission,
    Timeout(String),
    Invalid(String),
    Io(io::Error),
}

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        match self {
            Error::NotFound => write!(f, "Glorious receiver / mouse not found"),
            Error::Permission => write!(f, "permission denied opening the mouse"),
            Error::Timeout(s) | Error::Invalid(s) => write!(f, "{s}"),
            Error::Io(e) => write!(f, "{e}"),
        }
    }
}

impl From<io::Error> for Error {
    fn from(e: io::Error) -> Self {
        Error::Io(e)
    }
}

pub type Result<T> = std::result::Result<T, Error>;

fn invalid<T>(msg: impl Into<String>) -> Result<T> {
    Err(Error::Invalid(msg.into()))
}

/// _IOC(READ|WRITE, 'H', nr, size)
fn ioc(nr: u64, size: usize) -> u64 {
    (3 << 30) | ((size as u64) << 16) | ((b'H' as u64) << 8) | nr
}

/// Hidraw paths of the vendor channel.
#[derive(Debug, Default, PartialEq)]
pub struct Devices {
    pub receiver: Option<String>,
    /// The mouse itself on a USB cable (3794:a312, or any other Glorious device).
    pub cable: Option<String>,
}

pub fn find_devices() -> Result<Devices> {
    let mut entries: Vec<_> = fs::read_dir("/sys/class/hidraw")?.filter_map(|e| e.ok()).collect();
    entries.sort_by_key(|e| e.file_name());
    let mut found = Devices::default();
    for entry in entries {
        let dev = entry.path().join("device");
        let uevent = fs::read_to_string(dev.join("uevent")).unwrap_or_default();
        if !uevent.contains("0003:00003794:") {
            continue;
        }
        let desc = fs::read(dev.join("report_descriptor")).unwrap_or_default();
        if desc.starts_with(&[0x06, 0x00, 0xff]) {
            let path = format!("/dev/{}", entry.file_name().to_string_lossy());
            let slot = if uevent.contains(RECEIVER_ID) { &mut found.receiver } else { &mut found.cable };
            slot.get_or_insert(path);
        }
    }
    Ok(found)
}

#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Battery {
    pub state: u8, // 0 absent, 1 charging, 2 discharging, 3 full
    pub percent: u8,
    pub millivolts: u16,
}

#[derive(Clone, Debug, PartialEq)]
pub struct DpiSlot {
    pub idx: u8,
    pub dpi: u16,
    pub rgb: [u8; 3],
}

#[derive(Clone, Debug, PartialEq)]
pub struct Lighting {
    pub raw: Vec<u8>,
}

impl Lighting {
    pub fn mode(&self) -> u8 {
        at(&self.raw, 0)
    }
    pub fn wired(&self) -> u8 {
        at(&self.raw, 1)
    }
    pub fn wireless(&self) -> u8 {
        at(&self.raw, 2)
    }
    pub fn speed(&self) -> u8 {
        at(&self.raw, 4)
    }
    pub fn rgb(&self) -> Option<[u8; 3]> {
        (at(&self.raw, 6) != 0).then(|| [at(&self.raw, 7), at(&self.raw, 8), at(&self.raw, 9)])
    }
}

fn at(d: &[u8], i: usize) -> u8 {
    d.get(i).copied().unwrap_or(0)
}

fn u16_at(d: &[u8], i: usize) -> u16 {
    u16::from_be_bytes([at(d, i), at(d, i + 1)])
}

fn u32_at(d: &[u8], i: usize) -> u32 {
    u32::from_be_bytes([at(d, i), at(d, i + 1), at(d, i + 2), at(d, i + 3)])
}

/// One lock shared by the o3 CLI, o3-native and anything else using them, so only one program talks
/// to the mouse at a time (replies would otherwise get mixed up). Same path as o3.py.
fn lock_path() -> PathBuf {
    match std::env::var_os("XDG_RUNTIME_DIR") {
        Some(run) => PathBuf::from(run).join("glorious-o3.lock"),
        // SAFETY: getuid has no preconditions
        None => PathBuf::from(format!("/tmp/glorious-o3-{}.lock", unsafe { libc::getuid() })),
    }
}

/// Holds the flock until dropped.
pub struct LockGuard<'a>(&'a File);

impl Drop for LockGuard<'_> {
    fn drop(&mut self) {
        // SAFETY: valid open fd
        unsafe { libc::flock(self.0.as_raw_fd(), libc::LOCK_UN) };
    }
}

/// Talks to the mouse over the cable when it's plugged in, otherwise through the receiver.
/// Receiver/dock requests (target 0xAA) always go to the receiver, which keeps answering for
/// itself and the dock while the mouse is on the cable. (The mouse ignores 0xBB requests sent
/// through the receiver while it's wired, and rejects 0xAA requests sent down the cable.)
pub struct O3 {
    lock_file: File,
    file: File,
    receiver: Option<File>,
    pub path: String,
    pub via_receiver: bool,
}

impl O3 {
    pub fn open() -> Result<Self> {
        let devs = find_devices()?;
        let path = devs.cable.clone().or(devs.receiver.clone()).ok_or(Error::NotFound)?;
        let open = |p: &str| {
            OpenOptions::new().read(true).write(true).open(p).map_err(|e| {
                if e.kind() == io::ErrorKind::PermissionDenied {
                    Error::Permission
                } else {
                    Error::Io(e)
                }
            })
        };
        let file = open(&path)?;
        let receiver = match &devs.receiver {
            Some(r) => Some(open(r)?),
            None => None,
        };
        let lock_file = OpenOptions::new().read(true).write(true).create(true).truncate(false)
            .open(lock_path())?;
        Ok(O3 { lock_file, file, receiver, path, via_receiver: devs.cable.is_none() })
    }

    pub fn has_receiver(&self) -> bool {
        self.receiver.is_some()
    }

    /// True if the mouse got plugged in by cable since we connected through the receiver.
    pub fn better_path_available(&self) -> bool {
        self.via_receiver && find_devices().map(|d| d.cable.is_some()).unwrap_or(false)
    }

    fn file_for(&self, target: u8) -> Result<&File> {
        if target != RECEIVER {
            return Ok(&self.file);
        }
        self.receiver.as_ref().ok_or_else(|| Error::Timeout("no receiver connected".into()))
    }

    fn lock(&self) -> LockGuard<'_> {
        // SAFETY: valid open fd; blocks until the other program finishes its exchange
        unsafe { libc::flock(self.lock_file.as_raw_fd(), libc::LOCK_EX) };
        LockGuard(&self.lock_file)
    }

    // --- transport ----------------------------------------------------------------
    fn ioctl(&self, target: u8, nr: u64, buf: &mut [u8; REPORT_LEN]) -> Result<()> {
        let fd = self.file_for(target)?.as_raw_fd();
        // SAFETY: buf is a valid, writable REPORT_LEN-byte buffer, matching the size encoded
        // in the request number.
        let r = unsafe { libc::ioctl(fd, ioc(nr, REPORT_LEN) as _, buf.as_mut_ptr()) };
        if r < 0 {
            return Err(io::Error::last_os_error().into());
        }
        Ok(())
    }

    fn send(&self, payload: &[u8]) -> Result<()> {
        let mut buf = [0u8; REPORT_LEN];
        buf[0] = REPORT_ID;
        buf[1..1 + payload.len()].copy_from_slice(payload);
        self.ioctl(payload[0], 0x06, &mut buf)
    }

    /// Send a request and wait for its reply. The mouse and receiver now and then ignore a
    /// request (~1 in 20); re-sending it gets an answer, so try up to 3 times.
    pub fn query(&self, target: u8, cmd: u8, args: &[u8], retries: u32) -> Result<Vec<u8>> {
        let mut p = vec![target, cmd];
        p.extend_from_slice(args);
        let _lock = self.lock();
        for _ in 0..3 {
            self.send(&p)?;
            for _ in 0..retries {
                thread::sleep(Duration::from_millis(110));
                let mut buf = [0u8; REPORT_LEN];
                buf[0] = REPORT_ID;
                self.ioctl(target, 0x07, &mut buf)?;
                if buf[1] == target && buf[2] == cmd {
                    let n = (buf[3] as usize).min(REPORT_LEN - 4);
                    return Ok(buf[4..4 + n].to_vec());
                }
            }
        }
        Err(Error::Timeout(format!("no reply to {target:02x} {cmd:02x} (mouse asleep or off?)")))
    }

    pub fn read(&self, cmd: u8, args: &[u8]) -> Result<Vec<u8>> {
        self.query(MOUSE, cmd | 0x80, args, 5)
    }

    pub fn write(&self, cmd: u8, data: &[u8]) -> Result<()> {
        let mut p = vec![MOUSE, cmd, data.len() as u8];
        p.extend_from_slice(data);
        let _lock = self.lock();
        self.send(&p)?;
        thread::sleep(Duration::from_millis(150));
        Ok(())
    }

    // --- info -----------------------------------------------------------------------
    pub fn model(&self) -> Result<String> {
        match self.query(MOUSE, 0x99, &[0x01, 0x01], 3) {
            Ok(d) => Ok(String::from_utf8_lossy(&d).trim_end_matches('\0').to_string()),
            Err(Error::Timeout(_)) => Ok("MOUSE_O3_WIRELESS".into()), // Core never asked the wired mouse
            Err(e) => Err(e),
        }
    }

    fn version(d: &[u8]) -> String {
        d.iter().map(|b| b.to_string()).collect::<Vec<_>>().join(".")
    }

    /// (mouse, receiver, dock) firmware versions.
    pub fn firmware(&self) -> Result<(String, Option<String>, Option<String>)> {
        let mouse = Self::version(&self.query(MOUSE, 0x80, &[], 5)?);
        if !self.has_receiver() {
            return Ok((mouse, None, None));
        }
        let receiver = Self::version(&self.query(RECEIVER, 0x80, &[], 5)?);
        if self.dock_battery()?.is_none() {
            // the receiver still reports the last dock's firmware after the dock is removed
            return Ok((mouse, Some(receiver), None));
        }
        let dock = match self.query(RECEIVER, 0xEE, &[], 3) {
            Ok(d) => Some(Self::version(&d)),
            Err(Error::Timeout(_)) => None,
            Err(e) => return Err(e),
        };
        Ok((mouse, Some(receiver), dock))
    }

    /// Swappable battery, then the built-in reserve.
    pub fn batteries(&self) -> Result<Vec<Battery>> {
        let d = self.query(MOUSE, 0x82, &[], 5)?;
        Ok(d.chunks_exact(4)
            .map(|c| Battery { state: c[0], percent: c[1], millivolts: u16_at(c, 2) })
            .collect())
    }

    /// None when there's no dock (no receiver, receiver straight in the PC, or no reply).
    /// Still works while the mouse is on a cable, as long as the receiver is in.
    pub fn dock_battery(&self) -> Result<Option<Battery>> {
        if !self.has_receiver() {
            return Ok(None);
        }
        let d = match self.query(RECEIVER, 0xE2, &[], 4) {
            Ok(d) => d,
            Err(Error::Timeout(_)) => return Ok(None),
            Err(e) => return Err(e),
        };
        if d.len() >= 5 && d[4] == 0 {
            return Ok(None);
        }
        Ok(Some(Battery { state: at(&d, 0), percent: at(&d, 1), millivolts: u16_at(&d, 2) }))
    }

    // --- DPI ------------------------------------------------------------------------
    pub fn dpi_slot(&self, idx: u8) -> Result<DpiSlot> {
        let d = self.read(0x0F, &[0x01, idx])?;
        Ok(DpiSlot { idx: at(&d, 0), dpi: u16_at(&d, 1), rgb: [at(&d, 3), at(&d, 4), at(&d, 5)] })
    }

    /// Enabled slots only (dpi != 0).
    pub fn dpi_table(&self) -> Result<Vec<DpiSlot>> {
        let mut v = Vec::new();
        for i in 0..DPI_SLOTS as u8 {
            let s = self.dpi_slot(i)?;
            if s.dpi != 0 {
                v.push(s);
            }
        }
        Ok(v)
    }

    pub fn current_stage(&self) -> Result<u8> {
        Ok(at(&self.read(0x10, &[])?, 0))
    }

    pub fn set_default_stage(&self, idx: u8) -> Result<()> {
        if !self.dpi_table()?.iter().any(|s| s.idx == idx) {
            return invalid("that stage isn't enabled");
        }
        self.write(0x10, &[idx])?;
        crate::state::set_default_stage(Some(idx));
        Ok(())
    }

    pub fn set_dpi(&self, idx: u8, dpi: u16, rgb: Option<[u8; 3]>) -> Result<()> {
        if !(100..=26000).contains(&dpi) || dpi % 50 != 0 {
            return invalid("DPI must be 100..26000 in steps of 50");
        }
        if idx as usize >= DPI_SLOTS {
            return invalid(format!("stage must be 1..{DPI_SLOTS}"));
        }
        let rgb = match rgb {
            Some(c) => c,
            None => {
                let s = self.dpi_slot(idx)?;
                if s.dpi == 0 {
                    return invalid("enabling a stage needs a colour");
                }
                s.rgb
            }
        };
        let [hi, lo] = dpi.to_be_bytes();
        self.write(0x0F, &[idx, hi, lo, rgb[0], rgb[1], rgb[2], rgb[0], rgb[1], rgb[2]])
    }

    pub fn disable_stage(&self, idx: u8) -> Result<()> {
        let enabled: Vec<u8> = self.dpi_table()?.iter().map(|s| s.idx).collect();
        if !enabled.contains(&idx) {
            return Ok(());
        }
        if enabled.len() <= 1 {
            return invalid("can't disable the only stage");
        }
        if self.current_stage()? == idx {
            return invalid("that's the current stage — switch to another with the DPI button first");
        }
        let mut data = [0u8; 9];
        data[0] = idx;
        self.write(0x0F, &data)?;
        if crate::state::default_stage() == Some(idx) {
            crate::state::set_default_stage(None);
        }
        Ok(())
    }

    // --- performance ----------------------------------------------------------------
    pub fn polling(&self, wireless: bool) -> Result<u16> {
        Ok(u16_at(&self.read(if wireless { 0x0E } else { 0x0D }, &[])?, 0))
    }

    pub fn set_polling(&self, wireless: bool, hz: u16) -> Result<()> {
        let rates: &[u16] = if wireless { &POLLING_RATES_WIRELESS } else { &POLLING_RATES_WIRED };
        if !rates.contains(&hz) {
            let kind = if wireless { "wireless" } else { "wired" };
            return invalid(format!("{kind} polling rate must be one of {rates:?}"));
        }
        self.write(if wireless { 0x0E } else { 0x0D }, &hz.to_be_bytes())
    }

    pub fn liftoff(&self) -> Result<u8> {
        Ok(at(&self.read(0x09, &[])?, 0))
    }

    pub fn set_liftoff(&self, code: u8) -> Result<()> {
        if !LIFTOFF_CODES.contains(&code) {
            return invalid("unknown lift-off setting");
        }
        self.write(0x09, &[code])
    }

    pub fn motion_sync(&self) -> Result<bool> {
        Ok(at(&self.read(0x15, &[])?, 0) != 0)
    }

    pub fn set_motion_sync(&self, on: bool) -> Result<()> {
        self.write(0x15, &[on as u8])
    }

    /// (left & right, other buttons) in ms.
    pub fn debounce(&self) -> Result<(u8, u8)> {
        Ok((at(&self.read(0x07, &[])?, 0), at(&self.read(0x06, &[])?, 0)))
    }

    pub fn set_debounce(&self, left_right: bool, ms: u8) -> Result<()> {
        if ms > DEBOUNCE_MAX {
            return invalid(format!("debounce must be 0..{DEBOUNCE_MAX} ms"));
        }
        if left_right {
            let mut cur = self.read(0x07, &[])?;
            if cur.is_empty() {
                return invalid("unexpected debounce reply");
            }
            cur[0] = ms;
            self.write(0x07, &cur)
        } else {
            self.write(0x06, &[ms])
        }
    }

    // --- power ----------------------------------------------------------------------
    pub fn standby_ms(&self) -> Result<u32> {
        Ok(u32_at(&self.read(0x04, &[])?, 0))
    }

    pub fn set_standby(&self, minutes: u32) -> Result<()> {
        if minutes > STANDBY_MAX_MIN {
            return invalid(format!("standby must be 0..{STANDBY_MAX_MIN} min (0 = disabled)"));
        }
        let mut cur = self.read(0x04, &[])?;
        cur.resize(8, 0);
        cur[0..4].copy_from_slice(&(minutes * 60_000).to_be_bytes());
        self.write(0x04, &cur)
    }

    // --- lighting -------------------------------------------------------------------
    pub fn lighting(&self) -> Result<Lighting> {
        Ok(Lighting { raw: self.read(0x14, &[])? })
    }

    pub fn set_lighting(
        &self,
        mode: u8,
        rgb: Option<[u8; 3]>,
        wired: Option<u8>,
        wireless: Option<u8>,
        speed: Option<u8>,
    ) -> Result<()> {
        let mut cur = self.lighting()?.raw;
        cur.resize(10, 0);
        let colour_mode = COLOUR_MODES.contains(&mode);
        let rgb = match (colour_mode, rgb) {
            (true, Some(c)) => Some(c),
            (true, None) if cur[6] != 0 => Some([cur[7], cur[8], cur[9]]),
            (true, None) => return invalid("this effect needs a colour"),
            (false, _) => None,
        };
        for (name, v, lo) in [("wired", wired, 0), ("wireless", wireless, 0), ("speed", speed, SPEED_MIN)] {
            if let Some(v) = v {
                if !(lo..=100).contains(&v) {
                    return invalid(format!("{name} must be {lo}..100"));
                }
            }
        }
        cur[0] = mode;
        if let Some(v) = wired {
            cur[1] = v;
        }
        if let Some(v) = wireless {
            cur[2] = v;
        }
        if let Some(v) = speed {
            cur[4] = v;
        }
        match rgb {
            Some(c) => cur[6..10].copy_from_slice(&[1, c[0], c[1], c[2]]),
            None => cur[6..10].copy_from_slice(&[0; 4]),
        }
        self.write(0x14, &cur)
    }

    // --- buttons --------------------------------------------------------------------
    pub fn button_action(&self, button: &str) -> Result<String> {
        let id = button_id(button).ok_or_else(|| Error::Invalid(format!("unknown button {button}")))?;
        let d = self.read(0x18, &[0x01, id])?;
        Ok(decode_action(&d[1.min(d.len())..]))
    }

    pub fn set_button(&self, button: &str, action: &str) -> Result<()> {
        let id = button_id(button).ok_or_else(|| Error::Invalid(format!("unknown button {button}")))?;
        if button == "dock" && self.dock_battery()?.is_none() {
            return invalid("the dock isn't connected, so its button can't be remapped");
        }
        let a = encode_action(action)?;
        self.write(0x18, &[id, a[0], a[1], a[2], a[3], a[4]])
    }
}

// --- buttons & actions -------------------------------------------------------------------
pub const BUTTONS: [(&str, u8); 7] = [
    ("left", 0x00), ("right", 0x01), ("middle", 0x02), ("forward", 0x07), ("back", 0x08),
    ("dpi", 0x13), ("dock", 0x15),
];

/// action bytes: type (00 none, 01 mouse, 04 key, 05 modifiers, 06 combo, 07 media, 08 function) + 4
const ACTIONS: [(&str, [u8; 5]); 18] = [
    ("none", [0x00, 0, 0, 0, 0]),
    ("left", [0x01, 0, 0x00, 0, 0]),
    ("right", [0x01, 0, 0x01, 0, 0]),
    ("middle", [0x01, 0, 0x02, 0, 0]),
    ("back", [0x01, 0, 0x03, 0, 0]),
    ("forward", [0x01, 0, 0x04, 0, 0]),
    ("cycle-lighting", [0x08, 0, 0x02, 0, 0]),
    ("battery-check", [0x08, 0, 0x06, 0, 0]),
    ("dpi-up", [0x08, 0, 0x09, 0, 0]),
    ("dpi-down", [0x08, 0, 0x0A, 0, 0]),
    ("media-player", [0x07, 0x01, 0x83, 0, 0]),
    ("play-pause", [0x07, 0, 0xCD, 0, 0]),
    ("stop", [0x07, 0, 0xB7, 0, 0]),
    ("mute", [0x07, 0, 0xE2, 0, 0]),
    ("volume-up", [0x07, 0, 0xE9, 0, 0]),
    ("volume-down", [0x07, 0, 0xEA, 0, 0]),
    ("next-track", [0x07, 0, 0xB5, 0, 0]),
    ("previous-track", [0x07, 0, 0xB6, 0, 0]),
];

/// HID modifier bits (ctrl 01, shift 02, alt 04, meta 08; right-hand << 4).
const MODIFIERS: [(&str, u8); 8] = [
    ("ctrl", 0x01), ("shift", 0x02), ("alt", 0x04), ("meta", 0x08),
    ("rctrl", 0x10), ("rshift", 0x20), ("ralt", 0x40), ("rmeta", 0x80),
];

pub fn button_id(name: &str) -> Option<u8> {
    BUTTONS.iter().find(|b| b.0 == name).map(|b| b.1)
}

/// Standard USB HID keyboard usage IDs.
fn key_table() -> Vec<(String, u8)> {
    let mut v: Vec<(String, u8)> = (0..26u8).map(|i| (((b'a' + i) as char).to_string(), 0x04 + i)).collect();
    for n in 1..=10u8 {
        v.push(((n % 10).to_string(), 0x1D + n));
    }
    for (k, u) in [
        ("enter", 0x28), ("esc", 0x29), ("backspace", 0x2A), ("tab", 0x2B), ("space", 0x2C),
        ("-", 0x2D), ("=", 0x2E), ("[", 0x2F), ("]", 0x30), ("\\", 0x31), (";", 0x33), ("'", 0x34),
        ("`", 0x35), (",", 0x36), (".", 0x37), ("/", 0x38), ("capslock", 0x39), ("printscreen", 0x46),
        ("scrolllock", 0x47), ("pause", 0x48), ("insert", 0x49), ("home", 0x4A), ("pageup", 0x4B),
        ("delete", 0x4C), ("end", 0x4D), ("pagedown", 0x4E), ("right", 0x4F), ("left", 0x50),
        ("down", 0x51), ("up", 0x52),
    ] {
        v.push((k.to_string(), u));
    }
    for n in 1..=12u8 {
        v.push((format!("f{n}"), 0x39 + n));
    }
    v
}

fn key_usage(name: &str) -> Option<u8> {
    key_table().into_iter().find(|k| k.0 == name).map(|k| k.1)
}

fn key_name(usage: u8) -> Option<String> {
    key_table().into_iter().find(|k| k.1 == usage).map(|k| k.0)
}

fn modifier(name: &str) -> Option<u8> {
    let name = match name {
        "lctrl" | "control" => "ctrl",
        "lshift" => "shift",
        "lalt" => "alt",
        "super" | "win" | "lmeta" => "meta",
        "altgr" => "ralt",
        n => n,
    };
    MODIFIERS.iter().find(|m| m.0 == name).map(|m| m.1)
}

fn mod_names(mask: u8) -> Vec<String> {
    MODIFIERS.iter().filter(|m| mask & m.1 != 0).map(|m| m.0.to_string()).collect()
}

/// 'dpi-up', 'left', … or 'key:j', 'key:ctrl+shift+a', 'key:rshift', 'key:fn' -> 5 bytes.
pub fn encode_action(name: &str) -> Result<[u8; 5]> {
    if let Some(spec) = name.strip_prefix("key:") {
        let spec = spec.to_lowercase();
        if spec == "fn" {
            return Ok([0x04, 0, 0, 0, 0]); // Core sends usage 0 for Fn
        }
        let (mut mods, mut key) = (0u8, 0u8);
        for part in spec.split('+') {
            if let Some(m) = modifier(part) {
                mods |= m;
            } else if let (Some(k), 0) = (key_usage(part), key) {
                key = k;
            } else {
                return invalid(format!("unknown key {part:?}"));
            }
        }
        return Ok(match (mods, key) {
            (0, 0) => return invalid("empty key"),
            (0, k) => [0x04, 0, k, 0, k],
            (m, 0) => [0x05, 0, m, 0, 0],
            (m, k) => [0x06, 0, m, 0, k],
        });
    }
    ACTIONS.iter().find(|a| a.0 == name).map(|a| a.1)
        .ok_or_else(|| Error::Invalid(format!("unknown action {name:?}")))
}

pub fn decode_action(b: &[u8]) -> String {
    let b: [u8; 5] = std::array::from_fn(|i| at(b, i));
    if let Some(a) = ACTIONS.iter().find(|a| a.1 == b) {
        return a.0.to_string();
    }
    match b {
        [0x04, 0, 0, 0, 0] => return "key:fn".into(),
        [0x04, _, k, _, _] if key_name(k).is_some() => return format!("key:{}", key_name(k).unwrap()),
        [0x05, _, m, _, _] if m != 0 => return format!("key:{}", mod_names(m).join("+")),
        [0x06, _, m, _, k] if key_name(k).is_some() => {
            let mut parts = mod_names(m);
            parts.push(key_name(k).unwrap());
            return format!("key:{}", parts.join("+"));
        }
        _ => {}
    }
    format!("raw:{}", b.iter().map(|x| format!("{x:02x}")).collect::<Vec<_>>().join(" "))
}

/// Where the default stage is remembered (shared with the Python CLI).
pub fn state_path() -> PathBuf {
    let home = std::env::var_os("HOME").map(PathBuf::from).unwrap_or_else(|| PathBuf::from("."));
    home.join(".config").join("glorious-o3.json")
}

#[cfg(test)]
mod tests {
    use super::*;

    fn hex(s: &str) -> Vec<u8> {
        s.split_whitespace().map(|b| u8::from_str_radix(b, 16).unwrap()).collect()
    }

    /// Every action byte string Glorious Core sent in captures 3, 5 and 6.
    #[test]
    fn actions_match_captures() {
        let cases = [
            ("left", "01 00 00 00 00"), ("right", "01 00 01 00 00"), ("middle", "01 00 02 00 00"),
            ("back", "01 00 03 00 00"), ("forward", "01 00 04 00 00"), ("none", "00 00 00 00 00"),
            ("dpi-up", "08 00 09 00 00"), ("dpi-down", "08 00 0a 00 00"),
            ("cycle-lighting", "08 00 02 00 00"), ("battery-check", "08 00 06 00 00"),
            ("media-player", "07 01 83 00 00"), ("play-pause", "07 00 cd 00 00"),
            ("stop", "07 00 b7 00 00"), ("mute", "07 00 e2 00 00"), ("volume-up", "07 00 e9 00 00"),
            ("volume-down", "07 00 ea 00 00"), ("next-track", "07 00 b5 00 00"),
            ("previous-track", "07 00 b6 00 00"),
            ("key:j", "04 00 0d 00 0d"), ("key:f1", "04 00 3a 00 3a"), ("key:tab", "04 00 2b 00 2b"),
            ("key:esc", "04 00 29 00 29"), ("key:capslock", "04 00 39 00 39"),
            ("key:enter", "04 00 28 00 28"), ("key:backspace", "04 00 2a 00 2a"),
            ("key:shift+a", "06 00 02 00 04"), ("key:ctrl+a", "06 00 01 00 04"),
            ("key:alt+a", "06 00 04 00 04"), ("key:meta+a", "06 00 08 00 04"),
            ("key:shift", "05 00 02 00 00"), ("key:rshift", "05 00 20 00 00"),
            ("key:ctrl", "05 00 01 00 00"), ("key:rctrl", "05 00 10 00 00"),
            ("key:meta", "05 00 08 00 00"), ("key:fn", "04 00 00 00 00"),
        ];
        for (name, bytes) in cases {
            assert_eq!(encode_action(name).unwrap().to_vec(), hex(bytes), "encode {name}");
            assert_eq!(decode_action(&hex(bytes)), name, "decode {bytes}");
        }
    }

    #[test]
    fn keys() {
        assert_eq!(key_usage("1"), Some(0x1E));
        assert_eq!(key_usage("0"), Some(0x27));
        assert_eq!(key_usage("f12"), Some(0x45));
        assert_eq!(encode_action("key:ctrl+shift+t").unwrap(), [0x06, 0, 0x03, 0, 0x17]);
        assert!(encode_action("key:nope").is_err());
    }

    #[test]
    fn lighting_fields() {
        let l = Lighting { raw: hex("05 64 3c 00 32 08 01 ff 00 00") };
        assert_eq!((l.mode(), l.wired(), l.wireless(), l.speed()), (5, 100, 60, 50));
        assert_eq!(l.rgb(), Some([0xff, 0, 0]));
    }
}
