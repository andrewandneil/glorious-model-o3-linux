// C interface of the Rust backend (../backend/src/lib.rs).
// Commands and events are JSON strings. The callback runs on the backend's worker thread;
// copy the string before returning.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*o3_event_cb)(const char *json, void *user);

void *o3_start(o3_event_cb cb, void *user);
void o3_send(void *handle, const char *json);
void o3_stop(void *handle);  // joins the worker; no callbacks after it returns

#ifdef __cplusplus
}
#endif
