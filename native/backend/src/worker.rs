//! Background worker: owns the device, runs commands, emits JSON events.

use crate::protocol::{self, Battery, Error, O3};
use crate::state;
use serde_json::{json, Value};
use std::sync::atomic::{AtomicUsize, Ordering};
use std::sync::mpsc::{Receiver, RecvTimeoutError};
use std::sync::Arc;
use std::time::Duration;

const BATTERY_FALLBACK: Duration = Duration::from_secs(30); // when the UI isn't polling
const RETRY: Duration = Duration::from_secs(3);

pub enum Job {
    Refresh,
    Batteries,
    Current,
    Command(Value),
    Stop,
}

pub struct Worker<F: Fn(Value)> {
    emit: F,
    dev: Option<O3>,
    loaded: bool,
    pending: Arc<AtomicUsize>,
}

fn rgb_hex(c: [u8; 3]) -> String {
    format!("{:02x}{:02x}{:02x}", c[0], c[1], c[2])
}

fn parse_rgb(v: &Value) -> Option<[u8; 3]> {
    let s = v.as_str()?.trim_start_matches('#');
    if s.len() != 6 {
        return None;
    }
    let n = u32::from_str_radix(s, 16).ok()?;
    Some([(n >> 16) as u8, (n >> 8) as u8, n as u8])
}

fn battery_json(b: &Battery) -> Value {
    json!({"state": b.state, "percent": b.percent, "millivolts": b.millivolts})
}

fn bad(msg: &str) -> Error {
    Error::Invalid(msg.into())
}

impl<F: Fn(Value)> Worker<F> {
    pub fn new(emit: F, pending: Arc<AtomicUsize>) -> Self {
        Worker { emit, dev: None, loaded: false, pending }
    }

    fn state(&self, message: &str, connected: bool) {
        (self.emit)(json!({"type": "state", "message": message, "connected": connected}));
    }

    fn connect(&mut self) -> bool {
        match O3::open() {
            Ok(d) => {
                self.dev = Some(d);
                true
            }
            Err(Error::NotFound) => {
                self.state("Receiver or mouse not found — plug in the receiver or cable", false);
                false
            }
            Err(Error::Permission) => {
                self.state("No permission to open the mouse — install 70-glorious-o3.rules", false);
                false
            }
            Err(e) => {
                self.state(&format!("Can't open the mouse: {e}"), false);
                false
            }
        }
    }

    fn drop_device(&mut self, msg: &str) {
        self.dev = None;
        self.loaded = false;
        self.state(msg, false);
    }

    fn read_batteries(&self, d: &O3) -> protocol::Result<()> {
        let mouse: Vec<Value> = d.batteries()?.iter().map(battery_json).collect();
        let dock = d.dock_battery()?.as_ref().map(battery_json);
        (self.emit)(json!({"type": "batteries", "mouse": mouse, "dock": dock}));
        Ok(())
    }

    fn read_all(&mut self) -> protocol::Result<()> {
        let d = self.dev.as_ref().expect("device");
        let model = d.model()?;
        let (fw_mouse, fw_receiver, fw_dock) = d.firmware()?;
        let connection = match (d.via_receiver, d.has_receiver()) {
            (true, _) => "Receiver",
            (false, true) => "USB cable (receiver also connected)",
            (false, false) => "USB cable",
        };
        (self.emit)(json!({"type": "info", "model": model, "connection": connection, "path": d.path,
            "backend": crate::transport::BACKEND,
            "firmware": {"mouse": fw_mouse, "receiver": fw_receiver, "dock": fw_dock}}));
        self.read_batteries(d)?;
        let stages: Vec<Value> = d.dpi_table()?.iter()
            .map(|s| json!({"idx": s.idx, "dpi": s.dpi, "rgb": rgb_hex(s.rgb)}))
            .collect();
        let (lr, other) = d.debounce()?;
        let light = d.lighting()?;
        let mut buttons = serde_json::Map::new();
        for (name, _) in protocol::BUTTONS {
            let v = match d.button_action(name) {
                Ok(a) => Value::from(a),
                Err(Error::Timeout(_)) => Value::Null,
                Err(e) => return Err(e),
            };
            buttons.insert(name.into(), v);
        }
        (self.emit)(json!({
            "type": "settings",
            "stages": stages, "current": d.current_stage()?, "default": state::default_stage(),
            "poll_wired": d.polling(false)?, "poll_wireless": d.polling(true)?,
            "liftoff": d.liftoff()?, "motion_sync": d.motion_sync()?,
            "debounce_lr": lr, "debounce_other": other, "standby_ms": d.standby_ms()?,
            "lighting": {"mode": light.mode(), "wired": light.wired(), "wireless": light.wireless(),
                         "speed": light.speed(), "rgb": light.rgb().map(rgb_hex)},
            "buttons": buttons,
        }));
        self.loaded = true;
        let how = if d.via_receiver { "receiver" } else { "USB cable" };
        self.state(&format!("Connected to {model} via {how}"), true);
        Ok(())
    }

    fn command(d: &O3, c: &Value) -> protocol::Result<()> {
        let u = |k: &str| c.get(k).and_then(Value::as_u64).ok_or_else(|| bad(&format!("missing {k}")));
        let b = |k: &str| c.get(k).and_then(Value::as_bool).unwrap_or(false);
        let s = |k: &str| c.get(k).and_then(Value::as_str).ok_or_else(|| bad(&format!("missing {k}")));
        let opt = |k: &str| c.get(k).and_then(Value::as_u64).map(|v| v as u8);
        match c.get("cmd").and_then(Value::as_str).unwrap_or("") {
            "set_dpi" => d.set_dpi(u("idx")? as u8, u("dpi")? as u16, c.get("rgb").and_then(parse_rgb)),
            "disable_stage" => d.disable_stage(u("idx")? as u8),
            "set_default_stage" => d.set_default_stage(u("idx")? as u8),
            "set_polling" => d.set_polling(b("wireless"), u("hz")? as u16),
            "set_liftoff" => d.set_liftoff(u("code")? as u8),
            "set_motion_sync" => d.set_motion_sync(b("on")),
            "set_debounce" => d.set_debounce(s("which")? == "lr", u("ms")? as u8),
            "set_standby" => d.set_standby(u("minutes")? as u32),
            "set_lighting" => d.set_lighting(u("mode")? as u8, c.get("rgb").and_then(parse_rgb),
                                             opt("wired"), opt("wireless"), opt("speed")),
            "set_button" => d.set_button(s("button")?, s("action")?),
            other => Err(bad(&format!("unknown command {other:?}"))),
        }
    }

    pub fn run(mut self, rx: Receiver<Job>) {
        loop {
            let timeout = if self.loaded { BATTERY_FALLBACK } else { RETRY };
            let job = match rx.recv_timeout(timeout) {
                Ok(j) => j,
                Err(RecvTimeoutError::Timeout) => Job::Batteries,
                Err(RecvTimeoutError::Disconnected) => return,
            };
            if matches!(job, Job::Batteries | Job::Current) {
                let _ = self.pending.try_update(Ordering::SeqCst, Ordering::SeqCst, |v| v.checked_sub(1));
            }
            if matches!(job, Job::Stop) {
                return;
            }
            if self.dev.is_none() && !self.connect() {
                continue;
            }
            let result = (|| -> protocol::Result<()> {
                match &job {
                    Job::Current => {
                        if self.loaded {
                            let cur = self.dev.as_ref().unwrap().current_stage()?;
                            (self.emit)(json!({"type": "current", "stage": cur}));
                        }
                        Ok(())
                    }
                    Job::Batteries if self.loaded => self.read_batteries(self.dev.as_ref().unwrap()),
                    Job::Command(c) => {
                        if let Err(e) = Self::command(self.dev.as_ref().unwrap(), c) {
                            match e {
                                Error::Invalid(msg) => (self.emit)(json!({"type": "error", "message": msg})),
                                other => return Err(other),
                            }
                        }
                        self.read_all() // resync the UI either way
                    }
                    _ => self.read_all(),
                }
            })();
            match result {
                Ok(()) => {}
                Err(Error::Timeout(_)) => {
                    if self.dev.as_ref().is_some_and(|d| d.better_path_available()) {
                        // the mouse was plugged in by cable: it stops answering via the receiver
                        self.drop_device("Mouse plugged in by cable — switching over…");
                        if self.connect() {
                            if let Err(e) = self.read_all() {
                                self.state(&format!("Couldn't read the mouse over the cable: {e}"), false);
                            }
                        }
                    } else {
                        self.state(
                            "Mouse not responding — is it asleep or switched off? Move it to wake it.",
                            self.loaded,
                        )
                    }
                }
                Err(Error::Invalid(msg)) => (self.emit)(json!({"type": "error", "message": msg})),
                Err(e) => self.drop_device(&format!("Lost connection ({e}) — reconnecting…")),
            }
        }
    }
}
