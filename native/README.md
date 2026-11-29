# o3-native — C++/Qt GUI on a Rust backend

Desktop app for the Glorious Model O 3 Wireless: a Qt 6 Widgets GUI on a Rust backend.

```
backend/   Rust: hidraw protocol, commands, worker thread  ->  libo3_backend.a
gui/       C++17/20 Qt 6 Widgets GUI
```

The Rust library exposes three C functions (`gui/o3_backend.h`); commands and events are
small JSON messages. Events arrive on the Rust worker thread and are queued onto the Qt
GUI thread by `Backend`.

## Build

```
cmake -S . -B build -G Ninja
cmake --build build          # runs cargo for the backend, then links the GUI
./build/o3-native
```

Needs Rust (cargo), a C++20 compiler, CMake ≥ 3.21 and qt6-qtbase-devel. Access to the
mouse uses the udev rule in the repo root (`../70-glorious-o3.rules`).

## Testing

- `cd backend && cargo test` — action/key encodings checked against Glorious Core captures
- `cargo run --example status` — read-only dump of everything the backend reads
- `O3_SNAPSHOT=/some/dir QT_QPA_PLATFORM=offscreen ./build/o3-native` — screenshots every tab
