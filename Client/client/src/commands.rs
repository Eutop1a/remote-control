//! Command handlers: remote shell, file transfer, screenshot.
//!
//! Every buffer here is bounded and every size computation uses checked
//! arithmetic. This directly addresses the memory-exhaustion/overflow class of
//! bugs in the C++ client (`new char[fileSize]`, unbounded `new wchar_t[CMDSIZE]`,
//! and unchecked `rowSz * h` in the screenshot path).

use crate::protocol::{self, PResult};
use crate::win32;
use std::io::Read;
use std::process::{Command, Stdio};

/// Upper bound on captured command output (mirrors C++ CMDSIZE = 8192 chars,
/// but enforced as bytes with a hard cap).
pub const MAX_OUTPUT_BYTES: usize = 8192 * 4;
/// Cap on a single command string received from the server.
pub const MAX_COMMAND_BYTES: usize = 8192;

/// Run a command through cmd.exe and return its combined output.
///
/// Safety notes:
/// - Output is read into a bounded buffer (no unbounded growth).
/// - No console window is allocated; stdio is piped.
/// - This is a lab tool; the endpoint operator sees the session indicator.
pub fn run_command(instruction: &str) -> Result<String, String> {
    if instruction.len() > MAX_COMMAND_BYTES {
        return Err(format!(
            "command too long ({} > {} bytes)",
            instruction.len(),
            MAX_COMMAND_BYTES
        ));
    }

    // cmd.exe output is decoded from the system ANSI code page in
    // `decode_console` (see there) — no chcp prefix needed for piped output.
    let mut child = Command::new("cmd")
        .arg("/C")
        .arg(instruction)
        .stdin(Stdio::null())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped())
        .spawn()
        .map_err(|e| format!("failed to spawn cmd.exe: {}", e))?;

    let mut out = Vec::with_capacity(4096);
    if let Some(mut stdout) = child.stdout.take() {
        read_bounded(&mut stdout, &mut out, MAX_OUTPUT_BYTES);
    }
    if out.len() < MAX_OUTPUT_BYTES {
        if let Some(mut stderr) = child.stderr.take() {
            let remaining = MAX_OUTPUT_BYTES - out.len();
            read_bounded(&mut stderr, &mut out, remaining);
        }
    }
    let _ = child.wait();

    // Local console code page is GBK on zh-CN systems; lossy conversion keeps
    // the wire format UTF-8 as the Go UI expects.
    Ok(decode_console(&out))
}

/// Read at most `limit` additional bytes into `out`.
fn read_bounded<R: Read>(r: &mut R, out: &mut Vec<u8>, limit: usize) {
    let mut buf = [0u8; 4096];
    while out.len() < limit {
        let want = (limit - out.len()).min(buf.len());
        match r.read(&mut buf[..want]) {
            Ok(0) => break,
            Ok(n) => out.extend_from_slice(&buf[..n]),
            Err(_) => break,
        }
    }
}

/// Decode console output. cmd.exe writes bytes in the system ANSI code page
/// (GBK on zh-CN) when stdout is a pipe — `chcp 65001` does not change that for
/// redirected output. Convert ACP -> UTF-16 -> UTF-8 so the Go UI renders CJK
/// correctly. Falls back to UTF-8/lossy when the API is unavailable.
fn decode_console(bytes: &[u8]) -> String {
    if bytes.is_empty() {
        return String::new();
    }
    unsafe {
        // First call queries the required UTF-16 buffer size.
        let wide_len = win32::MultiByteToWideChar(
            win32::CP_ACP,
            0,
            bytes.as_ptr() as *const i8,
            bytes.len() as i32,
            std::ptr::null_mut(),
            0,
        );
        if wide_len > 0 {
            let mut wide = vec![0u16; wide_len as usize];
            let written = win32::MultiByteToWideChar(
                win32::CP_ACP,
                0,
                bytes.as_ptr() as *const i8,
                bytes.len() as i32,
                wide.as_mut_ptr(),
                wide_len,
            );
            if written > 0 {
                wide.truncate(written as usize);
                return String::from_utf16_lossy(&wide);
            }
        }
    }
    // Fallback: try UTF-8, then lossy.
    match String::from_utf8(bytes.to_vec()) {
        Ok(s) => s,
        Err(_) => String::from_utf8_lossy(bytes).into_owned(),
    }
}

/// Receive a length-prefixed file from the server and stream it to `path`.
///
/// Memory stays at COPY_BUF_SIZE (1 MiB) regardless of file size — this is the
/// fix for the 300MB+ failures the old whole-buffer approach could not handle.
pub fn recv_file<R: Read>(r: &mut R, path: &str) -> PResult<u64> {
    protocol::recv_file_to_path(r, path)
}

/// Stream a local file to the wire for DOWNLOAD. Memory is constant even for
/// multi-gigabyte files. Returns the number of bytes actually sent.
pub fn send_file<W: std::io::Write>(w: &mut W, path: &str) -> PResult<u64> {
    protocol::send_file_from_path(w, path)
}

/// Capture the primary screen into a BMP byte buffer.
///
/// The C++ version computed `rowSz * h` in DWORD with no overflow check and
/// allocated `new char[totalSz]` — a classic overflow/under-allocation vector.
/// Here every step is checked with usize/u64 arithmetic and the final buffer is
/// a single bounded Vec that is freed automatically.
pub fn capture_screenshot() -> Result<Vec<u8>, String> {
    unsafe {
        let width = win32::GetSystemMetrics(win32::SM_CXSCREEN);
        let height = win32::GetSystemMetrics(win32::SM_CYSCREEN);
        if width <= 0 || height <= 0 {
            return Err("invalid screen dimensions".into());
        }
        let w = width as usize;
        let h = height as usize;

        // DWORD rowSz = ((w * 24 + 31) / 32) * 4;  — checked in u64.
        let row_size = ((w as u64)
            .checked_mul(24)
            .and_then(|v| v.checked_add(31))
            .ok_or("screenshot width overflow")?
            / 32)
            .checked_mul(4)
            .ok_or("screenshot row size overflow")?;
        let pixel_size = row_size
            .checked_mul(h as u64)
            .ok_or("screenshot size overflow")?;

        // BMP file header is exactly 14 bytes on disk. Do NOT use
        // size_of::<BITMAPFILEHEADER>() — #[repr(C)] pads it to 16 and would
        // shift every downstream field, producing an invalid BMP.
        const FILE_HEADER_SIZE: u64 = 14;
        const INFO_HEADER_SIZE: u64 = 40; // BITMAPINFOHEADER is 40 bytes.
        let file_header_size = FILE_HEADER_SIZE;
        let info_header_size = INFO_HEADER_SIZE;
        let total = file_header_size
            .checked_add(info_header_size)
            .and_then(|v| v.checked_add(pixel_size))
            .ok_or("screenshot total size overflow")?;

        if total > protocol::MAX_PACKET_SIZE as u64 {
            return Err(format!(
                "screenshot too large ({} bytes > 100MB cap)",
                total
            ));
        }

        let hscreen = win32::GetDC(std::ptr::null_mut());
        if hscreen.is_null() {
            return Err("GetDC failed".into());
        }
        let hmem = win32::CreateCompatibleDC(hscreen);
        let hbmp = win32::CreateCompatibleBitmap(hscreen, width, height);
        if hmem.is_null() || hbmp.is_null() {
            if !hmem.is_null() {
                win32::DeleteDC(hmem);
            }
            win32::ReleaseDC(std::ptr::null_mut(), hscreen);
            return Err("failed to create compatible bitmap".into());
        }
        let hold = win32::SelectObject(hmem, hbmp as win32::HGDIOBJ);
        win32::BitBlt(hmem, 0, 0, width, height, hscreen, 0, 0, win32::SRCCOPY);

        let mut bmp = vec![0u8; total as usize];

        // --- BITMAPFILEHEADER (14 bytes, little-endian, manual layout) ---
        bmp[0..2].copy_from_slice(&0x4D42u16.to_le_bytes()); // 'BM'
        bmp[2..6].copy_from_slice(&(total as u32).to_le_bytes()); // bfSize
        bmp[6..8].copy_from_slice(&0u16.to_le_bytes()); // bfReserved1
        bmp[8..10].copy_from_slice(&0u16.to_le_bytes()); // bfReserved2
        bmp[10..14].copy_from_slice(&((file_header_size + info_header_size) as u32).to_le_bytes());

        let pixel_offset = (file_header_size + info_header_size) as usize;

        // --- BITMAPINFOHEADER (40 bytes) via typed struct, then GetDIBits ---
        let mut bi = win32::BITMAPINFOHEADER {
            biSize: info_header_size as u32,
            biWidth: width,
            biHeight: height,
            biPlanes: 1,
            biBitCount: 24,
            biCompression: win32::BI_RGB,
            biSizeImage: pixel_size as u32,
            biXPelsPerMeter: 0,
            biYPelsPerMeter: 0,
            biClrUsed: 0,
            biClrImportant: 0,
        };
        let mut bmi = win32::BITMAPINFO {
            bmiHeader: bi,
            bmiColors: [0u32; 1],
        };
        let got = win32::GetDIBits(
            hmem,
            hbmp,
            0,
            height as u32,
            bmp[pixel_offset..].as_mut_ptr() as *mut std::ffi::c_void,
            &mut bmi,
            win32::DIB_RGB_COLORS,
        );
        bi = bmi.bmiHeader;
        // BITMAPINFOHEADER is 40 bytes with no padding, so the typed bytes are
        // safe to copy here.
        let info_bytes =
            std::slice::from_raw_parts(&bi as *const _ as *const u8, info_header_size as usize);
        bmp[file_header_size as usize..pixel_offset].copy_from_slice(info_bytes);

        // Restore GDI state and free all handles — no leaks across sessions.
        win32::SelectObject(hmem, hold);
        win32::DeleteObject(hbmp as win32::HGDIOBJ);
        win32::DeleteDC(hmem);
        win32::ReleaseDC(std::ptr::null_mut(), hscreen);

        if got == 0 {
            return Err("GetDIBits failed".into());
        }
        Ok(bmp)
    }
}
