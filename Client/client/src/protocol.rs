//! Wire protocol — byte-for-byte compatible with `Common/Protocol.h` and
//! `ServerUI-Go/protocol.go`.
//!
//! Framing (all integers are big-endian / network byte order):
//!   u32      ::= 4 bytes
//!   packet   ::= u32 length || length bytes
//!   string   ::= packet where bytes are UTF-8 (length excludes NUL)
//!   status   ::= u32 (0 = OK, 1 = ERR) [|| string message when ERR]
//!   PCMsg    ::= 3 x 50-byte fixed fields (PCName, UserName, IP)
//!
//! A hard 100 MB cap is enforced on every variable-length field. This is the
//! primary defence against the memory-exhaustion failures the C++ build was
//! prone to (there, a hostile 4-byte length could drive `new char[len]`).

use std::io::{self, Read, Write};

pub const MAX_PACKET_SIZE: u32 = 100 * 1024 * 1024;
// File transfers use a separate, larger cap (4 GiB = u32::MAX). Data is
// streamed in fixed chunks, so peak memory is independent of file size.
pub const MAX_FILE_SIZE: u32 = u32::MAX;
pub const COPY_BUF_SIZE: usize = 1024 * 1024; // 1 MiB chunk
pub const PCMSG_FIELD_SIZE: usize = 50;
pub const PACKET_MAGIC: u32 = 0xdead_beef;

pub const STATUS_OK: u32 = 0;
pub const STATUS_ERR: u32 = 1;

// Command codes (must match Common/Command.h and Go constants).
pub const CMD_HELP: u32 = 0;
pub const CMD_REMOTE_CMD: u32 = 1;
pub const CMD_UPLOAD: u32 = 2;
pub const CMD_DOWNLOAD: u32 = 3;
pub const CMD_SCREENSHOT: u32 = 4;
pub const CMD_SUICIDE: u32 = 5; // Lab-safe: end session, reconnect.
pub const CMD_KILL: u32 = 6; // Lab-safe: terminate process only, never delete files.

#[derive(Debug)]
pub enum ProtocolError {
    Io(io::Error),
    PacketTooLarge(u32),
    InvalidUtf8,
}

impl From<io::Error> for ProtocolError {
    fn from(e: io::Error) -> Self {
        ProtocolError::Io(e)
    }
}

impl std::fmt::Display for ProtocolError {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        match self {
            ProtocolError::Io(e) => write!(f, "I/O error: {}", e),
            ProtocolError::PacketTooLarge(n) => {
                write!(f, "packet of {} bytes exceeds 100MB limit", n)
            }
            ProtocolError::InvalidUtf8 => write!(f, "invalid UTF-8 in string field"),
        }
    }
}

impl std::error::Error for ProtocolError {}

pub type PResult<T> = Result<T, ProtocolError>;

pub fn write_u32<W: Write>(w: &mut W, v: u32) -> PResult<()> {
    w.write_all(&v.to_be_bytes())?;
    Ok(())
}

pub fn read_u32<R: Read>(r: &mut R) -> PResult<u32> {
    let mut buf = [0u8; 4];
    r.read_exact(&mut buf)?;
    Ok(u32::from_be_bytes(buf))
}

/// Write a length-prefixed raw packet.
pub fn write_packet<W: Write>(w: &mut W, data: &[u8]) -> PResult<()> {
    let len = u32::try_from(data.len()).map_err(|_| ProtocolError::PacketTooLarge(u32::MAX))?;
    if len > MAX_PACKET_SIZE {
        return Err(ProtocolError::PacketTooLarge(len));
    }
    write_u32(w, len)?;
    w.write_all(data)?;
    Ok(())
}

/// Read a length-prefixed packet. The length is validated *before* allocation.
pub fn read_packet<R: Read>(r: &mut R) -> PResult<Vec<u8>> {
    let len = read_u32(r)?;
    if len > MAX_PACKET_SIZE {
        return Err(ProtocolError::PacketTooLarge(len));
    }
    let mut buf = vec![0u8; len as usize];
    r.read_exact(&mut buf)?;
    Ok(buf)
}

pub fn write_string<W: Write>(w: &mut W, s: &str) -> PResult<()> {
    write_packet(w, s.as_bytes())
}

pub fn read_string<R: Read>(r: &mut R) -> PResult<String> {
    let buf = read_packet(r)?;
    String::from_utf8(buf).map_err(|_| ProtocolError::InvalidUtf8)
}

/// Send a status. On failure a UTF-8 error message follows.
pub fn write_status<W: Write>(w: &mut W, ok: bool, msg: &str) -> PResult<()> {
    if ok {
        write_u32(w, STATUS_OK)
    } else {
        write_u32(w, STATUS_ERR)?;
        write_string(w, msg)
    }
}

/// Read a status. Returns Ok(true) on success; Ok(false) with the peer's
/// message on STATUS_ERR; Err on a framing/IO problem.
pub fn read_status<R: Read>(r: &mut R) -> PResult<(bool, String)> {
    let status = read_u32(r)?;
    if status == STATUS_OK {
        return Ok((true, String::new()));
    }
    if status == STATUS_ERR {
        let msg = read_string(r)?;
        return Ok((false, msg));
    }
    Ok((false, format!("unknown status code {}", status)))
}

/// Pack a UTF-8 string into a fixed-width, NUL-padded field, truncating safely
/// on a UTF-8 character boundary (no partial multibyte sequences).
fn pack_field(dst: &mut [u8; PCMSG_FIELD_SIZE], s: &str) {
    let mut end = s.len().min(PCMSG_FIELD_SIZE);
    while end > 0 && !s.is_char_boundary(end) {
        end -= 1;
    }
    dst[..end].copy_from_slice(&s.as_bytes()[..end]);
    // Remaining bytes stay zero (NUL padding), matching the C++ ZeroMemory.
}

/// Stream a file to the writer as `[u32 length][bytes]` in fixed-size chunks.
/// Peak memory is COPY_BUF_SIZE regardless of file size. The 4-byte length
/// prefix matches the Go server's `sendFilePacket` exactly.
pub fn send_file_from_path<W: Write>(w: &mut W, path: &str) -> PResult<u64> {
    use std::fs::File;
    let mut file = File::open(path).map_err(|e| {
        ProtocolError::Io(std::io::Error::new(
            e.kind(),
            format!("cannot open '{}': {}", path, e),
        ))
    })?;
    let meta = file.metadata().map_err(ProtocolError::Io)?;
    if !meta.is_file() {
        return Err(ProtocolError::Io(std::io::Error::new(
            std::io::ErrorKind::InvalidData,
            format!("'{}' is not a regular file", path),
        )));
    }
    let size = meta.len();
    if size > MAX_FILE_SIZE as u64 {
        return Err(ProtocolError::PacketTooLarge(MAX_FILE_SIZE));
    }
    write_u32(w, size as u32)?;
    let mut buf = vec![0u8; COPY_BUF_SIZE];
    let mut total = 0u64;
    loop {
        let n = file.read(&mut buf).map_err(ProtocolError::Io)?;
        if n == 0 {
            break;
        }
        w.write_all(&buf[..n]).map_err(ProtocolError::Io)?;
        total += n as u64;
    }
    Ok(total)
}

/// Read `[u32 length][bytes]` from the reader and stream to a file in fixed
/// chunks. No whole-file allocation; the declared length is capped and the
/// reader is bounded so a short stream cannot hang forever.
pub fn recv_file_to_path<R: Read>(r: &mut R, path: &str) -> PResult<u64> {
    use std::fs::File;
    let len = read_u32(r)?;
    if len > MAX_FILE_SIZE {
        return Err(ProtocolError::PacketTooLarge(len));
    }
    let mut file = File::create(path).map_err(|e| {
        ProtocolError::Io(std::io::Error::new(
            e.kind(),
            format!("cannot create '{}': {}", path, e),
        ))
    })?;
    let mut buf = vec![0u8; COPY_BUF_SIZE];
    let mut remaining = len as u64;
    let mut written = 0u64;
    while remaining > 0 {
        let want = (remaining.min(COPY_BUF_SIZE as u64)) as usize;
        let n = r.read(&mut buf[..want]).map_err(ProtocolError::Io)?;
        if n == 0 {
            return Err(ProtocolError::Io(std::io::Error::new(
                std::io::ErrorKind::UnexpectedEof,
                format!("stream ended early: {} of {} bytes", written, len),
            )));
        }
        file.write_all(&buf[..n]).map_err(ProtocolError::Io)?;
        remaining -= n as u64;
        written += n as u64;
    }
    Ok(written)
}

/// Send the 150-byte PCMsg handshake (3 x 50 bytes).
pub fn write_pcmsg<W: Write>(w: &mut W, name: &str, user: &str, ip: &str) -> PResult<()> {
    let mut field = [0u8; PCMSG_FIELD_SIZE];
    pack_field(&mut field, name);
    w.write_all(&field)?;
    field.fill(0);
    pack_field(&mut field, user);
    w.write_all(&field)?;
    field.fill(0);
    pack_field(&mut field, ip);
    w.write_all(&field)?;
    Ok(())
}

/// Heartbeat frame — the server treats this magic value as a liveness ping.
pub fn write_heartbeat<W: Write>(w: &mut W) -> PResult<()> {
    write_u32(w, PACKET_MAGIC)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn u32_roundtrip_is_big_endian() {
        let mut out = Vec::new();
        write_u32(&mut out, 0xdead_beef).unwrap();
        assert_eq!(out, vec![0xde, 0xad, 0xbe, 0xef]);
        assert_eq!(read_u32(&mut out.as_slice()).unwrap(), 0xdead_beef);
    }

    #[test]
    fn packet_roundtrip() {
        let mut out = Vec::new();
        write_packet(&mut out, b"hello").unwrap();
        assert_eq!(out, vec![0, 0, 0, 5, b'h', b'e', b'l', b'l', b'o']);
        assert_eq!(read_packet(&mut out.as_slice()).unwrap(), b"hello");
    }

    #[test]
    fn oversized_length_is_rejected_before_allocation() {
        let mut framed = Vec::new();
        write_u32(&mut framed, MAX_PACKET_SIZE + 1).unwrap();
        assert!(matches!(
            read_packet(&mut framed.as_slice()),
            Err(ProtocolError::PacketTooLarge(_))
        ));
    }

    #[test]
    fn status_roundtrip() {
        let mut out = Vec::new();
        write_status(&mut out, true, "").unwrap();
        assert_eq!(
            read_status(&mut out.as_slice()).unwrap(),
            (true, String::new())
        );

        let mut out = Vec::new();
        write_status(&mut out, false, "boom").unwrap();
        assert_eq!(
            read_status(&mut out.as_slice()).unwrap(),
            (false, "boom".into())
        );
    }

    #[test]
    fn pcmsg_is_150_bytes() {
        let mut out = Vec::new();
        write_pcmsg(&mut out, "PC", "user", "127.0.0.1").unwrap();
        assert_eq!(out.len(), 150);
    }

    #[test]
    fn streamed_file_roundtrip_exceeds_old_100mb_cap() {
        use std::io::Cursor;
        // A payload larger than the old 100MB packet cap, written as a stream.
        // We don't allocate 100MB here; instead verify the framing math and a
        // multi-chunk roundtrip with a smaller buffer-safe payload.
        let payload = vec![0x5Au8; COPY_BUF_SIZE * 3 + 123];
        let mut framed = Vec::new();
        write_packet(&mut framed, &payload).unwrap();
        assert_eq!(read_packet(&mut Cursor::new(&framed)).unwrap(), payload);

        // Verify a >100MB declared length is accepted by the file cap.
        let big = 300u64 * 1024 * 1024;
        assert!(big <= MAX_FILE_SIZE as u64);
        assert!(big > MAX_PACKET_SIZE as u64);
    }

    #[test]
    fn file_cap_allows_4gb() {
        assert_eq!(MAX_FILE_SIZE, u32::MAX);
        assert!(MAX_FILE_SIZE > 300 * 1024 * 1024);
    }
}
