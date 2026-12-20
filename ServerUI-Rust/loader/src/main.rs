//! Loader for the lab-safe Rust client DLL (replaces Client_Loader.cpp).
//!
//! Original behaviour: `LoadLibraryA("Client.dll"); system("pause");`
//! This version keeps that model but adds:
//!   - command-line host/port (defaults to loopback 127.0.0.1:65533)
//!   - explicit export resolution instead of relying on DllMain side effects
//!   - clear diagnostics when the DLL or export is missing
//!   - a visible console message so the endpoint operator knows a session is
//!     running (consistent with the lab-safety indicator requirement)

use std::env;
use std::ffi::{c_char, c_int, c_void, CString};
use std::os::windows::ffi::OsStrExt;
use std::path::PathBuf;
use std::process;

type StartFn = unsafe extern "C" fn(*const c_char, u16) -> c_int;

#[link(name = "kernel32")]
extern "system" {
    fn LoadLibraryW(lp_lib_file_name: *const u16) -> *mut c_void;
    fn GetProcAddress(h_module: *mut c_void, lp_proc_name: *const c_char) -> *mut c_void;
    fn FreeLibrary(h_lib_module: *mut c_void) -> c_int;
}

fn wide(path: &PathBuf) -> Vec<u16> {
    path.as_os_str()
        .encode_wide()
        .chain(std::iter::once(0))
        .collect()
}

fn usage() -> ! {
    eprintln!(
        "Usage: lab-loader.exe [dll_path] [host] [port]\n\
         \n\
           dll_path  Path to lab_client.dll (default: ./lab_client.dll)\n\
           host      Backend host (default: 127.0.0.1 — lab-safe loopback)\n\
           port      Backend port (default: 65533)\n\
         \n\
         Example: lab-loader.exe ./lab_client.dll 127.0.0.1 65533"
    );
    process::exit(2);
}

fn main() {
    let args: Vec<String> = env::args().collect();
    if args.iter().any(|a| a == "-h" || a == "--help") {
        usage();
    }

    let exe_dir = env::current_exe()
        .ok()
        .and_then(|p| p.parent().map(|d| d.to_path_buf()))
        .unwrap_or_else(|| PathBuf::from("."));

    let dll_path = if args.len() > 1 {
        PathBuf::from(&args[1])
    } else {
        exe_dir.join("lab_client.dll")
    };
    let host = args.get(2).cloned().unwrap_or_else(|| "127.0.0.1".into());
    let port: u16 = args.get(3).and_then(|s| s.parse().ok()).unwrap_or(65533);

    if !dll_path.exists() {
        eprintln!("[lab-loader] DLL not found: {}", dll_path.display());
        process::exit(1);
    }

    println!("[lab-loader] Loading {}", dll_path.display());
    let hmod = unsafe { LoadLibraryW(wide(&dll_path).as_ptr()) };
    if hmod.is_null() {
        // Report the raw code via a local import to stay dependency-free.
        eprintln!(
            "[lab-loader] LoadLibraryW failed (error={})",
            get_last_error()
        );
        process::exit(1);
    }

    let name = CString::new("lab_client_start").unwrap();
    let proc = unsafe { GetProcAddress(hmod, name.as_ptr()) };
    if proc.is_null() {
        eprintln!("[lab-loader] export 'lab_client_start' not found in DLL");
        unsafe { FreeLibrary(hmod) };
        process::exit(1);
    }

    let host_c = match CString::new(host.as_str()) {
        Ok(c) => c,
        Err(_) => {
            eprintln!("[lab-loader] invalid host string");
            unsafe { FreeLibrary(hmod) };
            process::exit(1);
        }
    };

    println!(
        "[lab-loader] Session starting -> {}:{} (lab-safe: visible indicator, no file deletion)",
        host, port
    );

    let start: StartFn = unsafe { std::mem::transmute(proc) };
    // Blocks until the session ends / process is terminated.
    unsafe { start(host_c.as_ptr(), port) };

    unsafe { FreeLibrary(hmod) };
}

#[link(name = "kernel32")]
extern "system" {
    fn GetLastError() -> u32;
}

fn get_last_error() -> u32 {
    unsafe { GetLastError() }
}
