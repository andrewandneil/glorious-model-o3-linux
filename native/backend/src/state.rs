//! Remembers the default DPI stage, which the mouse can't report.
//! Same file and format as the Python CLI (o3.py): glorious-o3.json {"default_stage": n},
//! in the platform's settings folder (see protocol::state_path).

use serde_json::{Map, Value};
use std::fs;

fn load() -> Map<String, Value> {
    fs::read_to_string(crate::protocol::state_path())
        .ok()
        .and_then(|s| serde_json::from_str::<Value>(&s).ok())
        .and_then(|v| v.as_object().cloned())
        .unwrap_or_default()
}

pub fn default_stage() -> Option<u8> {
    load().get("default_stage").and_then(Value::as_u64).map(|v| v as u8)
}

pub fn set_default_stage(idx: Option<u8>) {
    let mut m = load();
    match idx {
        Some(i) => m.insert("default_stage".into(), Value::from(i)),
        None => m.remove("default_stage"),
    };
    let path = crate::protocol::state_path();
    if let Some(dir) = path.parent() {
        let _ = fs::create_dir_all(dir);
    }
    let _ = fs::write(path, Value::Object(m).to_string());
}
