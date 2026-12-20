//! Lab-safe remote client — Rust rewrite of the C++ `Client.dll`.
//!
//! Safety model (unchanged from the lab-safe C++ build):
//!   - Connects only to the configured host; default is loopback 127.0.0.1.
//!   - Shows a visible session indicator on the endpoint.
//!   - Never deletes files; KILL terminates the process only.
//!   - No fake-death / hidden wake-up port.
//!
//! Design note: unlike the C++ build, we deliberately do NOT start work from
//! `DllMain`. Doing real work under the Windows loader lock risks deadlock.
//! Instead the DLL exports `lab_client_start`, which the loader calls after
//! `LoadLibraryW` has completed. This is both safer and equivalent in effect.

mod commands;
mod indicator;
mod protocol;
mod session;
mod win32;

use std::ffi::CStr;
use std::os::raw::{c_char, c_int};

/// Default backend port — matches Go UI's default listener (65533).
pub const DEFAULT_PORT: u16 = 65533;
pub const DEFAULT_HOST: &str = "127.0.0.1";

/// Start the client and block until the process is terminated.
///
/// # Safety
/// `host` must be a valid NUL-terminated UTF-8/ASCII C string, or null.
/// When null, `127.0.0.1` is used.
#[no_mangle]
pub unsafe extern "C" fn lab_client_start(host: *const c_char, port: u16) -> ! {
    let host_str = if host.is_null() {
        DEFAULT_HOST.to_string()
    } else {
        CStr::from_ptr(host)
            .to_str()
            .unwrap_or(DEFAULT_HOST)
            .to_string()
    };
    let port = if port == 0 { DEFAULT_PORT } else { port };
    session::run_forever(&host_str, port)
}

/// Start with the built-in defaults (loopback, 65533). Convenience export.
#[no_mangle]
pub extern "C" fn lab_client_start_default() -> ! {
    session::run_forever(DEFAULT_HOST, DEFAULT_PORT)
}

/// Return the protocol version tag so the loader can sanity-check the DLL.
#[no_mangle]
pub extern "C" fn lab_client_version() -> c_int {
    1
}
