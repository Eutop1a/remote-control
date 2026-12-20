//! Visible endpoint session indicator.
//!
//! Lab-safety requirement: an active remote session must be obvious to the
//! person sitting at the endpoint. A small, always-on-top window is shown for
//! the lifetime of a connection and destroyed when the session ends. The C++
//! build had the same window; it is intentionally preserved here.

use crate::win32;
use std::ffi::c_void;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Mutex;

const CLASS_NAME: &[u16] = &[
    'L' as u16, 'a' as u16, 'b' as u16, 'R' as u16, 'e' as u16, 'm' as u16, 'o' as u16, 't' as u16,
    'e' as u16, 'I' as u16, 'n' as u16, 'd' as u16, 'i' as u16, 'c' as u16, 'a' as u16, 't' as u16,
    'o' as u16, 'r' as u16, 0,
];

// RustDesk-style visual: a clear title plus a short, calm explanation.
const TITLE: &str = "远程会话进行中";
const SUBTITLE: &str = "Remote session active · 从控制台断开即可结束";

// Window geometry — a compact horizontal strip.
const WIN_W: i32 = 420;
const WIN_H: i32 = 84;
const MARGIN: i32 = 28;

static VISIBLE: AtomicBool = AtomicBool::new(false);
static THREAD_HANDLE: Mutex<Option<std::thread::JoinHandle<()>>> = Mutex::new(None);

/// Paint a RustDesk-style notification strip: dark rounded card, a blue status
/// dot, a bold title and a muted subtitle. All GDI objects are released.
unsafe fn paint(hwnd: win32::HWND) {
    let mut ps = win32::PAINTSTRUCT::default();
    let hdc = win32::BeginPaint(hwnd, &mut ps);
    let mut rc = win32::RECT::default();
    win32::GetClientRect(hwnd, &mut rc);

    // Panel background (#181E28) with a subtle border (#2A3341).
    let bg = win32::CreateSolidBrush(win32::rgb(0x18, 0x1E, 0x28));
    win32::RoundRect(hdc, 0, 0, rc.right, rc.bottom, 20, 20);
    win32::FillRect(hdc, &rc, bg);
    win32::DeleteObject(bg as win32::HGDIOBJ);

    let border = win32::CreateSolidBrush(win32::rgb(0x2A, 0x33, 0x41));
    win32::SelectObject(hdc, border as win32::HGDIOBJ);
    win32::RoundRect(hdc, 0, 0, rc.right, rc.bottom, 20, 20);
    win32::DeleteObject(border as win32::HGDIOBJ);

    // Status dot — blue accent (#3B82F6).
    let dot = win32::CreateSolidBrush(win32::rgb(0x3B, 0x82, 0xF6));
    win32::SelectObject(hdc, dot as win32::HGDIOBJ);
    win32::Ellipse(hdc, 20, 34, 36, 50);
    win32::DeleteObject(dot as win32::HGDIOBJ);

    // Text is drawn with a transparent background so the card shows through.
    win32::SetBkMode(hdc, win32::TRANSPARENT);

    let face: Vec<u16> = "Segoe UI"
        .encode_utf16()
        .chain(std::iter::once(0))
        .collect();
    let title_font = win32::CreateFontW(
        -17,
        0,
        0,
        0,
        win32::FW_SEMIBOLD,
        0,
        0,
        0,
        win32::DEFAULT_CHARSET,
        win32::OUT_DEFAULT_PRECIS,
        win32::CLIP_DEFAULT_PRECIS,
        win32::DEFAULT_QUALITY,
        win32::DEFAULT_PITCH,
        face.as_ptr(),
    );
    let sub_font = win32::CreateFontW(
        -12,
        0,
        0,
        0,
        win32::FW_NORMAL,
        0,
        0,
        0,
        win32::DEFAULT_CHARSET,
        win32::OUT_DEFAULT_PRECIS,
        win32::CLIP_DEFAULT_PRECIS,
        win32::DEFAULT_QUALITY,
        win32::DEFAULT_PITCH,
        face.as_ptr(),
    );

    let title_wide: Vec<u16> = TITLE.encode_utf16().chain(std::iter::once(0)).collect();
    let sub_wide: Vec<u16> = SUBTITLE.encode_utf16().chain(std::iter::once(0)).collect();

    let mut title_rc = win32::RECT {
        left: 50,
        top: 16,
        right: rc.right - 16,
        bottom: 44,
        ..Default::default()
    };
    let mut sub_rc = win32::RECT {
        left: 50,
        top: 44,
        right: rc.right - 16,
        bottom: 72,
        ..Default::default()
    };

    win32::SelectObject(hdc, title_font as win32::HGDIOBJ);
    win32::SetTextColor(hdc, win32::rgb(0xE8, 0xEC, 0xF3));
    win32::DrawTextW(
        hdc,
        title_wide.as_ptr(),
        -1,
        &mut title_rc,
        win32::DT_LEFT | win32::DT_VCENTER | win32::DT_SINGLELINE | win32::DT_NOPREFIX,
    );

    win32::SelectObject(hdc, sub_font as win32::HGDIOBJ);
    win32::SetTextColor(hdc, win32::rgb(0xAA, 0xB3, 0xC2));
    win32::DrawTextW(
        hdc,
        sub_wide.as_ptr(),
        -1,
        &mut sub_rc,
        win32::DT_LEFT | win32::DT_VCENTER | win32::DT_SINGLELINE | win32::DT_NOPREFIX,
    );

    win32::DeleteObject(title_font as win32::HGDIOBJ);
    win32::DeleteObject(sub_font as win32::HGDIOBJ);
    win32::EndPaint(hwnd, &ps);
}

unsafe extern "system" fn wnd_proc(
    hwnd: win32::HWND,
    msg: u32,
    wparam: win32::WPARAM,
    lparam: win32::LPARAM,
) -> win32::LRESULT {
    match msg {
        win32::WM_PAINT => {
            paint(hwnd);
            0
        }
        win32::WM_CLOSE => {
            win32::DestroyWindow(hwnd);
            0
        }
        win32::WM_DESTROY => {
            win32::PostQuitMessage(0);
            0
        }
        _ => win32::DefWindowProcW(hwnd, msg, wparam, lparam),
    }
}

fn indicator_loop() {
    unsafe {
        let hinstance = win32::GetModuleHandleW(std::ptr::null());
        let wc = win32::WNDCLASSW {
            style: win32::CS_HREDRAW | win32::CS_VREDRAW,
            lpfnWndProc: Some(wnd_proc),
            cbClsExtra: 0,
            cbWndExtra: 0,
            hInstance: hinstance,
            hIcon: std::ptr::null_mut(),
            hCursor: std::ptr::null_mut(),
            hbrBackground: std::ptr::null_mut(),
            lpszMenuName: std::ptr::null(),
            lpszClassName: CLASS_NAME.as_ptr(),
        };
        if win32::RegisterClassW(&wc) == 0
            && win32::GetLastError() != win32::ERROR_CLASS_ALREADY_EXISTS
        {
            return;
        }

        // Borderless popup; the rounded look comes from a window region.
        let hwnd = win32::CreateWindowExW(
            win32::WS_EX_TOPMOST | win32::WS_EX_TOOLWINDOW | win32::WS_EX_NOACTIVATE,
            CLASS_NAME.as_ptr(),
            std::ptr::null(),
            win32::WS_VISIBLE | win32::WS_POPUP,
            MARGIN,
            MARGIN,
            WIN_W,
            WIN_H,
            std::ptr::null_mut(),
            std::ptr::null_mut(),
            hinstance,
            std::ptr::null_mut() as *mut c_void,
        );
        if hwnd.is_null() {
            return;
        }
        // Clip the window to rounded corners for a modern, frameless card.
        let region = win32::CreateRoundRectRgn(0, 0, WIN_W + 1, WIN_H + 1, 20, 20);
        if !region.is_null() {
            win32::SetWindowRgn(hwnd, region, 1);
            // After SetWindowRgn succeeds the system owns the region — do not
            // free it here.
        }

        let mut msg = win32::MSG::default();
        while win32::GetMessageW(&mut msg, std::ptr::null_mut(), 0, 0) > 0 {
            win32::TranslateMessage(&msg);
            win32::DispatchMessageW(&msg);
        }
    }
}

/// Show the indicator window (idempotent).
pub fn show() {
    if VISIBLE.swap(true, Ordering::SeqCst) {
        return;
    }
    let mut guard = match THREAD_HANDLE.lock() {
        Ok(g) => g,
        Err(_) => return,
    };
    if guard.is_none() {
        *guard = Some(std::thread::spawn(indicator_loop));
    }
}

/// Hide the indicator window and join its thread.
pub fn hide() {
    if !VISIBLE.swap(false, Ordering::SeqCst) {
        return;
    }
    unsafe {
        let hwnd = win32::FindWindowExW(
            std::ptr::null_mut(),
            std::ptr::null_mut(),
            CLASS_NAME.as_ptr(),
            std::ptr::null(),
        );
        if !hwnd.is_null() {
            win32::PostMessageW(hwnd, win32::WM_CLOSE, 0, 0);
        }
    }
    if let Ok(mut guard) = THREAD_HANDLE.lock() {
        if let Some(handle) = guard.take() {
            let _ = handle.join();
        }
    }
}
