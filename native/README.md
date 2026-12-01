# o3-native — C++/Qt GUI on a Rust backend

Desktop app for the Glorious Model O 3 Wireless: a Qt 6 Widgets GUI on a Rust backend.

```
backend/   Rust: protocol, commands, worker thread  ->  static library
           src/transport.rs = the only platform-specific part (hidraw on Linux, hidapi elsewhere)
gui/       C++20 Qt 6 Widgets GUI
```

The Rust library exposes three C functions (`gui/o3_backend.h`); commands and events are
small JSON messages. Events arrive on the Rust worker thread and are queued onto the Qt
GUI thread by `Backend`.

## Build

See the main [README](../README.md#native-app-c--qt-6--rust) for Linux, macOS and Windows
steps. CMake fetches [Corrosion](https://github.com/corrosion-rs/corrosion) to build the Rust
crate and link it into the Qt app.

On Linux, `-DO3_HIDAPI_ON_LINUX=ON` builds with the hidapi transport that macOS and Windows
use, so that code path can be tried against a real mouse on Linux.

## Testing

- `cd backend && cargo test` — action/key encodings checked against Glorious Core captures
- `cargo run --example status` — read-only dump of everything the backend reads
  (add `--features hidapi-linux` on Linux to read it through hidapi)
- `O3_SNAPSHOT=/some/dir QT_QPA_PLATFORM=offscreen ./build/o3-native` — screenshots every tab
