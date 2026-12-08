//! The wiiload and netloader (3dslink / nxlink) protocols, written against
//! plain `Read`/`Write` so they can be tested with mock console listeners.

use flate2::{write::ZlibEncoder, Compression};
use std::io::{self, Read, Write};

/// zlib (RFC 1950), as `compress2` makes it in devkitPro's wiiload.
pub fn deflate(data: &[u8]) -> io::Result<Vec<u8>> {
    if data.is_empty() {
        return Ok(Vec::new());
    }
    let mut enc = ZlibEncoder::new(Vec::new(), Compression::default());
    enc.write_all(data)?;
    enc.finish()
}

fn split_args(s: &str) -> impl Iterator<Item = &str> {
    s.split(' ').filter(|a| !a.is_empty())
}

fn le32(v: u32) -> [u8; 4] {
    v.to_le_bytes()
}

/// Writes `parts` in chunks, reporting the fraction of `total` written.
fn write_all_progress<W: Write>(
    w: &mut W,
    data: &[u8],
    chunk: usize,
    done: &mut usize,
    total: usize,
    progress: &mut dyn FnMut(f64),
) -> io::Result<()> {
    for c in data.chunks(chunk) {
        w.write_all(c)?;
        *done += c.len();
        progress(*done as f64 / total.max(1) as f64);
    }
    Ok(())
}

/// wiiload 0.5: `HAXX` header, zlib payload, then `name\0 (arg\0)*`.
pub fn send_wiiload<W: Write>(
    w: &mut W,
    data: &[u8],
    name: &str,
    args: &str,
    progress: &mut dyn FnMut(f64),
) -> Result<(), String> {
    let mut arg_buf = Vec::new();
    arg_buf.extend_from_slice(name.as_bytes());
    arg_buf.push(0);
    for a in split_args(args) {
        arg_buf.extend_from_slice(a.as_bytes());
        arg_buf.push(0);
    }
    // the header's length field is 16 bits; a longer buffer would desync the stream
    if arg_buf.len() > 0xffff {
        return Err("The arguments are too long (65535 bytes at most).".into());
    }
    let packed = deflate(data).map_err(|e| e.to_string())?;
    let mut head = [0u8; 16];
    head[..4].copy_from_slice(b"HAXX");
    head[4] = 0;
    head[5] = 5; // protocol 0.5
    head[6..8].copy_from_slice(&(arg_buf.len() as u16).to_be_bytes());
    head[8..12].copy_from_slice(&(packed.len() as u32).to_be_bytes());
    head[12..16].copy_from_slice(&(data.len() as u32).to_be_bytes());

    let total = head.len() + packed.len() + arg_buf.len();
    let mut done = 0usize;
    let io = |e: io::Error| format!("Sending failed: {e}.");
    write_all_progress(w, &head, head.len(), &mut done, total, progress).map_err(io)?;
    write_all_progress(w, &packed, 128 * 1024, &mut done, total, progress).map_err(io)?;
    write_all_progress(w, &arg_buf, arg_buf.len().max(1), &mut done, total, progress).map_err(io)?;
    w.flush().map_err(io)?;
    Ok(())
}

/// The netloader 3dslink and nxlink share. `is_3ds` adds the `sdmc:/3ds/<name>`
/// argv[0] that 3dslink sends; nxlink sends only the user's arguments.
///
/// `slow_read` is applied (through `set_slow`) while waiting for the console to
/// unpack and write the file, which takes far longer than the other replies.
pub fn send_netloader<S: Read + Write>(
    s: &mut S,
    data: &[u8],
    name: &str,
    args: &str,
    is_3ds: bool,
    progress: &mut dyn FnMut(f64),
    set_slow: &mut dyn FnMut(bool),
) -> Result<(), String> {
    let io = |e: io::Error| match e.kind() {
        io::ErrorKind::TimedOut | io::ErrorKind::WouldBlock | io::ErrorKind::UnexpectedEof => {
            "No response from the console.".to_string()
        }
        _ => format!("Sending failed: {e}."),
    };
    let packed = deflate(data).map_err(|e| e.to_string())?;
    let name_bytes = name.as_bytes();
    let mut head = Vec::new();
    head.extend_from_slice(&le32(name_bytes.len() as u32));
    head.extend_from_slice(name_bytes);
    head.extend_from_slice(&le32(data.len() as u32));
    s.write_all(&head).map_err(io)?;

    let mut status = [0u8; 4];
    s.read_exact(&mut status).map_err(io)?;
    let st = i32::from_le_bytes(status);
    if st != 0 {
        let reason = match st {
            -1 => "the console couldn't create the file".to_string(),
            -2 => "the console has insufficient space".to_string(),
            -3 => "the console has insufficient memory".to_string(),
            n => format!("error code {n}"),
        };
        return Err(format!("Rejected: {reason}."));
    }

    let total = packed.len();
    let mut done = 0usize;
    for c in packed.chunks(16 * 1024) {
        s.write_all(&le32(c.len() as u32)).map_err(io)?;
        s.write_all(c).map_err(io)?;
        done += c.len();
        progress(done as f64 / total.max(1) as f64);
    }
    s.flush().map_err(io)?;
    set_slow(true);
    s.read_exact(&mut status).map_err(io)?;
    set_slow(false);

    let mut argv = Vec::new();
    if is_3ds {
        argv.extend_from_slice(format!("sdmc:/3ds/{name}").as_bytes());
        argv.push(0);
    }
    for a in split_args(args) {
        argv.extend_from_slice(a.as_bytes());
        argv.push(0);
    }
    s.write_all(&le32(argv.len() as u32)).map_err(io)?;
    s.write_all(&argv).map_err(io)?;
    s.flush().map_err(io)?;
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use flate2::read::ZlibDecoder;
    use std::net::{Shutdown, TcpListener, TcpStream};
    use std::thread;

    fn inflate(b: &[u8]) -> Vec<u8> {
        let mut out = Vec::new();
        ZlibDecoder::new(b).read_to_end(&mut out).unwrap();
        out
    }

    fn payload() -> Vec<u8> {
        (0..300_000u32).map(|i| (i % 251) as u8).collect()
    }

    #[test]
    fn wiiload_stream_matches_the_reference_layout() {
        let l = TcpListener::bind("127.0.0.1:0").unwrap();
        let addr = l.local_addr().unwrap();
        let server = thread::spawn(move || {
            let (mut c, _) = l.accept().unwrap();
            let mut all = Vec::new();
            c.read_to_end(&mut all).unwrap();
            all
        });
        let data = payload();
        let mut c = TcpStream::connect(addr).unwrap();
        let mut last = 0.0;
        send_wiiload(&mut c, &data, "boot.dol", "a  b", &mut |f| last = f).unwrap();
        c.shutdown(Shutdown::Write).unwrap();
        let got = server.join().unwrap();

        assert_eq!(&got[..4], b"HAXX");
        assert_eq!(&got[4..6], &[0, 5]);
        let arg_len = u16::from_be_bytes([got[6], got[7]]) as usize;
        let packed_len = u32::from_be_bytes(got[8..12].try_into().unwrap()) as usize;
        let unpacked = u32::from_be_bytes(got[12..16].try_into().unwrap()) as usize;
        assert_eq!(unpacked, data.len());
        assert_eq!(got.len(), 16 + packed_len + arg_len);
        assert_eq!(inflate(&got[16..16 + packed_len]), data);
        assert_eq!(&got[16 + packed_len..], b"boot.dol\0a\0b\0");
        assert!((last - 1.0).abs() < 1e-9);
    }

    #[test]
    fn wiiload_rejects_arguments_that_overflow_the_header() {
        let mut sink = Vec::new();
        let long = "x".repeat(70_000);
        let e = send_wiiload(&mut sink, b"abc", "a.dol", &long, &mut |_| {}).unwrap_err();
        assert!(e.contains("too long"));
        assert!(sink.is_empty());
    }

    fn mock_netloader(status: i32) -> (std::net::SocketAddr, thread::JoinHandle<(String, Vec<u8>, Vec<u8>)>) {
        let l = TcpListener::bind("127.0.0.1:0").unwrap();
        let addr = l.local_addr().unwrap();
        let h = thread::spawn(move || {
            let (mut c, _) = l.accept().unwrap();
            let mut n = [0u8; 4];
            c.read_exact(&mut n).unwrap();
            let mut name = vec![0u8; u32::from_le_bytes(n) as usize];
            c.read_exact(&mut name).unwrap();
            c.read_exact(&mut n).unwrap();
            let size = u32::from_le_bytes(n) as usize;
            c.write_all(&status.to_le_bytes()).unwrap();
            if status != 0 {
                return (String::from_utf8(name).unwrap(), vec![], vec![]);
            }
            let mut packed = Vec::new();
            while inflate_len(&packed) < size {
                c.read_exact(&mut n).unwrap();
                let mut chunk = vec![0u8; u32::from_le_bytes(n) as usize];
                c.read_exact(&mut chunk).unwrap();
                packed.extend(chunk);
            }
            c.write_all(&0i32.to_le_bytes()).unwrap();
            c.read_exact(&mut n).unwrap();
            let mut argv = vec![0u8; u32::from_le_bytes(n) as usize];
            c.read_exact(&mut argv).unwrap();
            (String::from_utf8(name).unwrap(), inflate(&packed), argv)
        });
        (addr, h)
    }

    /// bytes a (possibly partial) zlib stream inflates to so far
    fn inflate_len(b: &[u8]) -> usize {
        if b.is_empty() {
            return 0;
        }
        let mut out = Vec::new();
        let _ = ZlibDecoder::new(b).read_to_end(&mut out);
        out.len()
    }

    #[test]
    fn nxlink_sends_only_the_users_arguments() {
        let (addr, h) = mock_netloader(0);
        let data = payload();
        let mut c = TcpStream::connect(addr).unwrap();
        send_netloader(&mut c, &data, "game.nro", "-x y", false, &mut |_| {}, &mut |_| {}).unwrap();
        let (name, got, argv) = h.join().unwrap();
        assert_eq!(name, "game.nro");
        assert_eq!(got, data);
        assert_eq!(argv, b"-x\0y\0");
    }

    #[test]
    fn three_ds_link_puts_argv0_first() {
        let (addr, h) = mock_netloader(0);
        let data = payload();
        let mut c = TcpStream::connect(addr).unwrap();
        send_netloader(&mut c, &data, "game.3dsx", "", true, &mut |_| {}, &mut |_| {}).unwrap();
        let (_, got, argv) = h.join().unwrap();
        assert_eq!(got, data);
        assert_eq!(argv, b"sdmc:/3ds/game.3dsx\0");
    }

    #[test]
    fn a_rejecting_console_is_reported() {
        let (addr, h) = mock_netloader(-2);
        let mut c = TcpStream::connect(addr).unwrap();
        let e = send_netloader(&mut c, b"abc", "a.nro", "", false, &mut |_| {}, &mut |_| {}).unwrap_err();
        h.join().unwrap();
        assert_eq!(e, "Rejected: the console has insufficient space.");
    }
}
