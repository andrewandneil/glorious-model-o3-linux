//! Read-only: print what the backend reads from the mouse. `cargo run --example status`
use o3_backend::protocol::{O3, BUTTONS};

fn main() {
    let d = match O3::open() {
        Ok(d) => d,
        Err(e) => return eprintln!("{e}"),
    };
    println!("device:     {} (via receiver: {})", d.path, d.via_receiver);
    println!("model:      {:?}", d.model());
    println!("firmware:   {:?}", d.firmware());
    println!("batteries:  {:?}", d.batteries());
    println!("dock:       {:?}", d.dock_battery());
    println!("dpi:        {:?}", d.dpi_table());
    println!("current:    {:?}", d.current_stage());
    println!("polling:    {:?} / {:?}", d.polling(false), d.polling(true));
    println!("liftoff:    {:?}  motion sync: {:?}", d.liftoff(), d.motion_sync());
    println!("debounce:   {:?}  standby ms: {:?}", d.debounce(), d.standby_ms());
    println!("lighting:   {:?}", d.lighting().map(|l| (l.mode(), l.wired(), l.wireless(), l.speed(), l.rgb())));
    for (b, _) in BUTTONS {
        println!("button {b:8} {:?}", d.button_action(b));
    }
}
