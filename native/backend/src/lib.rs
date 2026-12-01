//! C ABI for the C++ GUI. Commands go in as JSON strings, events come back as JSON strings
//! through a callback invoked on the worker thread (copy the string before returning).
//!
//!   void *o3_start(o3_event_cb cb, void *user);
//!   void  o3_send(void *handle, const char *json);
//!   void  o3_stop(void *handle);

pub mod protocol;
pub mod state;
pub mod transport;
mod worker;

use serde_json::Value;
use std::ffi::{c_char, c_void, CStr, CString};
use std::sync::atomic::{AtomicUsize, Ordering};
use std::sync::mpsc::{self, Sender};
use std::sync::Arc;
use std::thread::JoinHandle;
use worker::{Job, Worker};

pub type EventCb = extern "C" fn(json: *const c_char, user: *mut c_void);

pub struct Handle {
    tx: Sender<Job>,
    pending: Arc<AtomicUsize>,
    thread: Option<JoinHandle<()>>,
}

/// The C++ side owns `user`; we only hand it back.
struct UserPtr(*mut c_void);
// SAFETY: the pointer is opaque to Rust and only passed back to the callback, which the
// C++ side makes thread-safe (it queues work onto the Qt main thread).
unsafe impl Send for UserPtr {}

/// Start the worker. It connects and emits a first round of events right away.
#[no_mangle]
pub extern "C" fn o3_start(cb: EventCb, user: *mut c_void) -> *mut Handle {
    let (tx, rx) = mpsc::channel();
    let pending = Arc::new(AtomicUsize::new(0));
    let user = UserPtr(user);
    let p = pending.clone();
    let _ = tx.send(Job::Refresh);
    let thread = std::thread::spawn(move || {
        let user = user;
        let emit = move |v: Value| {
            if let Ok(s) = CString::new(v.to_string()) {
                cb(s.as_ptr(), user.0);
            }
        };
        Worker::new(emit, p).run(rx);
    });
    Box::into_raw(Box::new(Handle { tx, pending, thread: Some(thread) }))
}

/// Send a command: {"cmd": "refresh" | "poll_batteries" | "poll_current" | "set_…", …}.
/// Polls are dropped while another poll is still queued.
///
/// # Safety
/// `h` must come from `o3_start` and not be stopped; `json` must be a valid C string.
#[no_mangle]
pub unsafe extern "C" fn o3_send(h: *mut Handle, json: *const c_char) {
    if h.is_null() || json.is_null() {
        return;
    }
    let h = &*h;
    let Ok(text) = CStr::from_ptr(json).to_str() else { return };
    let Ok(v) = serde_json::from_str::<Value>(text) else { return };
    let job = match v.get("cmd").and_then(Value::as_str) {
        Some("refresh") => Job::Refresh,
        Some(poll @ ("poll_batteries" | "poll_current")) => {
            if h.pending.fetch_add(1, Ordering::SeqCst) > 0 {
                h.pending.fetch_sub(1, Ordering::SeqCst);
                return;
            }
            if poll == "poll_batteries" { Job::Batteries } else { Job::Current }
        }
        _ => Job::Command(v),
    };
    let _ = h.tx.send(job);
}

/// Stop the worker and free the handle. No callbacks happen after this returns.
///
/// # Safety
/// `h` must come from `o3_start`; it is invalid afterwards.
#[no_mangle]
pub unsafe extern "C" fn o3_stop(h: *mut Handle) {
    if h.is_null() {
        return;
    }
    let mut h = Box::from_raw(h);
    let _ = h.tx.send(Job::Stop);
    if let Some(t) = h.thread.take() {
        let _ = t.join();
    }
}
