//! Write test that changes nothing: re-send the current motion-sync value, read it back.
use o3_backend::protocol::O3;
fn main() {
    let d = O3::open().expect("open");
    let before = d.motion_sync().expect("read");
    d.set_motion_sync(before).expect("write");
    println!("motion sync before {before}, after {}", d.motion_sync().expect("read"));
}
