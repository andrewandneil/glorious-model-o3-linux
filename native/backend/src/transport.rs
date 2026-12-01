//! Platform layer: find the mouse's vendor HID channel (usage page 0xFF00) and exchange
//! 64-byte feature reports with it.
//!
//! - Linux: hidraw directly (`/sys/class/hidraw`, ioctls). No extra dependencies.
//! - macOS / Windows: hidapi.
//!
//! Build with `--features hidapi-linux` to use the hidapi path on Linux too, so the code that
//! macOS and Windows run can be tested against a real mouse on Linux.

use crate::protocol::{Error, Result};
use std::path::PathBuf;

pub const REPORT_LEN: usize = 64;

/// Where the vendor channel is. Paths are platform-specific strings.
#[derive(Debug, Default, PartialEq)]
pub struct Devices {
    pub receiver: Option<String>,
    /// The mouse itself on a USB cable (3794:a312, or any other Glorious device).
    pub cable: Option<String>,
}

pub use imp::{find_devices, Channel};

/// Name of the backend in use, for "Device information".
pub const BACKEND: &str = if cfg!(all(target_os = "linux", not(feature = "hidapi-linux"))) {
    "hidraw"
} else {
    "hidapi"
};

/// What to tell the user when the system refuses to open the mouse.
pub const PERMISSION_HINT: &str = if cfg!(target_os = "macos") {
    "macOS refused access to the mouse — allow this app under System Settings → Privacy & \
     Security → Input Monitoring, then reopen it"
} else if cfg!(windows) {
    "Couldn't open the mouse — quit Glorious Core (and its tray icon), then reopen this app"
} else {
    "No permission to open the mouse — install 70-glorious-o3.rules"
};

/// Lock file shared by every program that talks to the mouse (same path as o3.py).
pub fn lock_path() -> PathBuf {
    #[cfg(target_os = "linux")]
    {
        if let Some(run) = std::env::var_os("XDG_RUNTIME_DIR") {
            return PathBuf::from(run).join("glorious-o3.lock");
        }
        // SAFETY: getuid has no preconditions
        PathBuf::from(format!("/tmp/glorious-o3-{}.lock", unsafe { libc::getuid() }))
    }
    #[cfg(not(target_os = "linux"))]
    {
        // per-user on macOS ($TMPDIR) and Windows (%TEMP%)
        std::env::temp_dir().join("glorious-o3.lock")
    }
}

// --- Linux: hidraw ----------------------------------------------------------------------------
#[cfg(all(target_os = "linux", not(feature = "hidapi-linux")))]
mod imp {
    use super::{Devices, Error, Result, REPORT_LEN};
    use std::fs::{self, File, OpenOptions};
    use std::io;
    use std::os::fd::AsRawFd;

    const RECEIVER_ID: &str = "00003794:0000A300";

    /// _IOC(READ|WRITE, 'H', nr, size)
    fn ioc(nr: u64, size: usize) -> u64 {
        (3 << 30) | ((size as u64) << 16) | ((b'H' as u64) << 8) | nr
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

    pub struct Channel(File);

    impl Channel {
        pub fn open(path: &str) -> Result<Self> {
            OpenOptions::new().read(true).write(true).open(path).map(Channel).map_err(|e| {
                if e.kind() == io::ErrorKind::PermissionDenied {
                    Error::Permission
                } else {
                    Error::Io(e)
                }
            })
        }

        fn ioctl(&self, nr: u64, buf: &mut [u8; REPORT_LEN]) -> Result<()> {
            // SAFETY: buf is a valid, writable REPORT_LEN-byte buffer, matching the size
            // encoded in the request number.
            let r = unsafe { libc::ioctl(self.0.as_raw_fd(), ioc(nr, REPORT_LEN) as _, buf.as_mut_ptr()) };
            if r < 0 {
                return Err(io::Error::last_os_error().into());
            }
            Ok(())
        }

        /// buf[0] is the report ID.
        pub fn send_feature(&self, buf: &mut [u8; REPORT_LEN]) -> Result<()> {
            self.ioctl(0x06, buf)
        }

        /// buf[0] must hold the report ID; the reply overwrites buf.
        pub fn get_feature(&self, buf: &mut [u8; REPORT_LEN]) -> Result<()> {
            self.ioctl(0x07, buf)
        }
    }
}

// --- macOS / Windows (and Linux with `hidapi-linux`): hidapi -------------------------------------
#[cfg(any(not(target_os = "linux"), feature = "hidapi-linux"))]
mod imp {
    use super::{Devices, Error, Result, REPORT_LEN};
    use hidapi::{HidApi, HidDevice, HidError};
    use std::ffi::CString;
    use std::io;

    const VID: u16 = 0x3794;
    const RECEIVER_PID: u16 = 0xA300;

    /// The receiver/mouse also expose keyboard, mouse and media collections; only the vendor
    /// one (usage page 0xFF00) carries the config feature report.
    const VENDOR_USAGE_PAGE: u16 = 0xFF00;

    pub(super) fn io_err(e: HidError) -> Error {
        let msg = e.to_string();
        let lower = msg.to_lowercase();
        // Linux "Permission denied", Windows "Access is denied", macOS "not permitted"
        // (kIOReturnNotPermitted 0xE00002E2 = Input Monitoring not granted)
        if lower.contains("permission") || lower.contains("access is denied")
            || lower.contains("not permitted") || lower.contains("e00002e2")
        {
            Error::Permission
        } else {
            Error::Io(io::Error::other(msg))
        }
    }

    pub fn find_devices() -> Result<Devices> {
        let api = HidApi::new().map_err(io_err)?;
        let mut list: Vec<_> = api
            .device_list()
            .filter(|d| d.vendor_id() == VID && d.usage_page() == VENDOR_USAGE_PAGE)
            .map(|d| (d.path().to_string_lossy().into_owned(), d.product_id() == RECEIVER_PID))
            .collect();
        list.sort();
        let mut found = Devices::default();
        for (path, is_receiver) in list {
            let slot = if is_receiver { &mut found.receiver } else { &mut found.cable };
            slot.get_or_insert(path);
        }
        Ok(found)
    }

    pub struct Channel(HidDevice);

    impl Channel {
        pub fn open(path: &str) -> Result<Self> {
            let api = HidApi::new().map_err(io_err)?;
            let c = CString::new(path).map_err(|_| Error::Invalid("bad device path".into()))?;
            api.open_path(&c).map(Channel).map_err(io_err)
        }

        /// buf[0] is the report ID.
        pub fn send_feature(&self, buf: &mut [u8; REPORT_LEN]) -> Result<()> {
            self.0.send_feature_report(&buf[..]).map_err(io_err)
        }

        /// buf[0] must hold the report ID; the reply overwrites buf.
        pub fn get_feature(&self, buf: &mut [u8; REPORT_LEN]) -> Result<()> {
            self.0.get_feature_report(&mut buf[..]).map(|_| ()).map_err(io_err)
        }
    }
}

#[cfg(all(test, any(not(target_os = "linux"), feature = "hidapi-linux")))]
mod tests {
    use super::imp::io_err;
    use crate::protocol::Error;
    use hidapi::HidError;

    fn mapped(message: &str) -> bool {
        matches!(io_err(HidError::HidApiError { message: message.into() }), Error::Permission)
    }

    #[test]
    fn permission_errors_on_each_platform() {
        // exact message from a macOS test without Input Monitoring permission
        assert!(mapped("hid_open_path: failed to open IOHIDDevice from mach entry: (0xE00002E2) \
                        (iokit/common) not permitted"));
        assert!(mapped("Permission denied"));
        assert!(mapped("Access is denied."));
        assert!(!mapped("hid_error is not implemented yet"));
    }
}
