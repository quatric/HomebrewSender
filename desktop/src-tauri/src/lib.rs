mod proto;

use serde::Deserialize;
use std::io::Read;
use std::net::{IpAddr, Ipv4Addr, SocketAddr, TcpStream, ToSocketAddrs, UdpSocket};
use std::sync::atomic::{AtomicBool, AtomicUsize, Ordering};
use std::sync::Mutex;
use std::time::Duration;
use tauri::ipc::{InvokeBody, Request, Response};
use tauri::{AppHandle, Emitter};

const MAX_DOWNLOAD: u64 = 512 * 1024 * 1024;

#[derive(Deserialize)]
struct SendMeta {
    host: String,
    port: u16,
    /// "wiiload", "3dslink" or "nxlink"
    proto: String,
    name: String,
    #[serde(default)]
    args: String,
}

fn connect(host: &str, port: u16) -> Result<TcpStream, String> {
    let host = host.trim();
    if host.is_empty() {
        return Err("Enter the console's IP address.".into());
    }
    if port == 0 {
        return Err("Enter a port from 1 to 65535.".into());
    }
    let addr = (host, port)
        .to_socket_addrs()
        .map_err(|_| "Connection failed: can't find that address.".to_string())?
        .find(|a| a.is_ipv4())
        .ok_or_else(|| "Connection failed: can't find that address.".to_string())?;
    let s = TcpStream::connect_timeout(&addr, Duration::from_secs(10)).map_err(|e| {
        let why = match e.kind() {
            std::io::ErrorKind::TimedOut => "timed out".to_string(),
            std::io::ErrorKind::ConnectionRefused => "connection refused".to_string(),
            _ => e.to_string(),
        };
        format!("Connection failed: {why}.")
    })?;
    s.set_nodelay(true).ok();
    s.set_read_timeout(Some(Duration::from_secs(30))).ok();
    s.set_write_timeout(Some(Duration::from_secs(30))).ok();
    Ok(s)
}

fn run_send(app: &AppHandle, meta: SendMeta, data: Vec<u8>) -> Result<(), String> {
    let mut stream = connect(&meta.host, meta.port)?;
    let mut last = -1.0f64;
    let mut progress = |f: f64| {
        // a progress event per 1% is plenty
        if f - last >= 0.01 || f >= 1.0 {
            last = f;
            let _ = app.emit("send-progress", f);
        }
    };
    match meta.proto.as_str() {
        "wiiload" => {
            proto::send_wiiload(&mut stream, &data, &meta.name, &meta.args, &mut progress)?;
            // wiiload closes its side once it has everything
            let _ = stream.shutdown(std::net::Shutdown::Write);
        }
        "3dslink" | "nxlink" => {
            let probe = stream.try_clone().map_err(|e| e.to_string())?;
            let mut set_slow = |slow: bool| {
                let _ = probe.set_read_timeout(Some(Duration::from_secs(if slow { 60 } else { 30 })));
            };
            proto::send_netloader(
                &mut stream,
                &data,
                &meta.name,
                &meta.args,
                meta.proto == "3dslink",
                &mut progress,
                &mut set_slow,
            )?;
        }
        other => return Err(format!("Unknown protocol {other}.")),
    }
    Ok(())
}

/// The file's bytes are the raw request body; the rest rides in an `x-meta`
/// header as URL-encoded JSON, so the file never gets re-encoded.
#[tauri::command]
async fn send(app: AppHandle, request: Request<'_>) -> Result<(), String> {
    let data = match request.body() {
        InvokeBody::Raw(b) => b.clone(),
        _ => return Err("No file was sent.".into()),
    };
    let meta = request
        .headers()
        .get("x-meta")
        .and_then(|v| v.to_str().ok())
        .ok_or("Missing request details.")?;
    let meta = percent_encoding::percent_decode_str(meta)
        .decode_utf8()
        .map_err(|e| e.to_string())?;
    let meta: SendMeta = serde_json::from_str(&meta).map_err(|e| e.to_string())?;
    tauri::async_runtime::spawn_blocking(move || run_send(&app, meta, data))
        .await
        .map_err(|e| e.to_string())?
}

fn local_ipv4() -> Option<Ipv4Addr> {
    let s = UdpSocket::bind("0.0.0.0:0").ok()?;
    s.connect("10.255.255.255:1").ok()?; // no packet is sent; this only picks a route
    match s.local_addr().ok()?.ip() {
        IpAddr::V4(v4) => Some(v4),
        _ => None,
    }
}

/// First host on this computer's /24 with `port` open, nearest addresses first.
fn scan_subnet(port: u16) -> Option<String> {
    let me = local_ipv4()?;
    let [a, b, c, mine] = me.octets();
    let mut hosts: Vec<u8> = (1..=254u8).filter(|h| *h != mine).collect();
    hosts.sort_by_key(|h| (*h as i32 - mine as i32).abs());
    let next = AtomicUsize::new(0);
    let found: Mutex<Option<String>> = Mutex::new(None);
    let done = AtomicBool::new(false);
    std::thread::scope(|s| {
        for _ in 0..64 {
            s.spawn(|| loop {
                let i = next.fetch_add(1, Ordering::Relaxed);
                if i >= hosts.len() || done.load(Ordering::Relaxed) {
                    return;
                }
                let ip = Ipv4Addr::new(a, b, c, hosts[i]);
                let addr = SocketAddr::new(IpAddr::V4(ip), port);
                if TcpStream::connect_timeout(&addr, Duration::from_millis(800)).is_ok()
                    && !done.swap(true, Ordering::Relaxed)
                {
                    *found.lock().unwrap() = Some(ip.to_string());
                }
            });
        }
    });
    found.into_inner().unwrap()
}

#[tauri::command]
async fn scan(port: u16) -> Result<Option<String>, String> {
    if port == 0 {
        return Err("invalid port".into());
    }
    tauri::async_runtime::spawn_blocking(move || scan_subnet(port))
        .await
        .map_err(|e| e.to_string())
}

/// Fetches a link for the "get the file from a link" box. The webview can't
/// read most hosts (CORS), so this goes through the app instead.
#[tauri::command]
async fn fetch_url(url: String) -> Result<Response, String> {
    if !(url.starts_with("http://") || url.starts_with("https://")) {
        return Err("only http and https links".into());
    }
    tauri::async_runtime::spawn_blocking(move || {
        let resp = ureq::AgentBuilder::new()
            .timeout(Duration::from_secs(60))
            .user_agent("homebrew-sender")
            .build()
            .get(&url)
            .call()
            .map_err(|e| e.to_string())?;
        let mut data = Vec::new();
        resp.into_reader()
            .take(MAX_DOWNLOAD + 1)
            .read_to_end(&mut data)
            .map_err(|e| e.to_string())?;
        if data.len() as u64 > MAX_DOWNLOAD {
            return Err("file too large".to_string());
        }
        Ok(Response::new(data))
    })
    .await
    .map_err(|e| e.to_string())?
}

#[cfg_attr(mobile, tauri::mobile_entry_point)]
pub fn run() {
    tauri::Builder::default()
        .invoke_handler(tauri::generate_handler![send, scan, fetch_url])
        .run(tauri::generate_context!())
        .expect("error while running Homebrew Sender");
}
