#!/usr/bin/env python3
"""Homebrew Sender bridge: lets the Homebrew Sender web page reach a console.

Web pages can't open the plain TCP connections that wiiload (Wii / Wii U),
3dslink (3DS) and nxlink (Switch) use. This small program runs on your
computer and passes bytes between the page and the console; the page itself
builds and compresses everything it sends. Only the standard library is used.

    python3 homebrewsender-bridge.py

Then open https://homebrewsender.quatricsoftware.com and send. The bridge only
answers that page (and pages served from this computer), and only connects to
addresses on your local network, unless told otherwise:

    --port N          listen on port N (default 4300)
    --allow-origin O  also answer the page at origin O (repeatable)
    --any-host        allow consoles outside private address ranges
"""
import argparse
import base64
import concurrent.futures
import hashlib
import ipaddress
import json
import socket
import socketserver
import struct
import sys
import threading
import urllib.parse
import urllib.request

VERSION = 1
SITE = "https://homebrewsender.quatricsoftware.com"
GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
MAX_MESSAGE = 512 * 1024 * 1024

ARGS = None


def origin_allowed(origin):
    if not origin:
        return False
    if origin == SITE or origin in ARGS.allow_origin:
        return True
    try:
        u = urllib.parse.urlsplit(origin)
    except ValueError:
        return False
    return u.scheme in ("http", "https") and u.hostname in ("localhost", "127.0.0.1", "::1")


def host_allowed(host):
    """A console address: private, link-local or (with --any-host) anything."""
    try:
        infos = socket.getaddrinfo(host, None, socket.AF_INET, socket.SOCK_STREAM)
    except OSError:
        return None, "can't find that address"
    ip = ipaddress.ip_address(infos[0][4][0])
    if ARGS.any_host or ip.is_private or ip.is_link_local:
        if ip.is_loopback and not ARGS.any_host:
            return None, "that address is this computer, not a console"
        return str(ip), None
    return None, "that address isn't on your local network (start the bridge with --any-host to allow it)"


def local_ipv4():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("10.255.255.255", 1))  # no packet is sent; this only picks a route
        return s.getsockname()[0]
    except OSError:
        return None
    finally:
        s.close()


def scan(port, timeout=0.8):
    """First host on this computer's /24 with `port` open, nearest addresses first."""
    me = local_ipv4()
    if not me:
        return None, 0
    base = me.rsplit(".", 1)[0]
    mine = int(me.rsplit(".", 1)[1])
    hosts = sorted((h for h in range(1, 255) if h != mine), key=lambda h: abs(h - mine))
    found = threading.Event()
    result = []

    def probe(h):
        if found.is_set():
            return
        ip = f"{base}.{h}"
        try:
            with socket.create_connection((ip, port), timeout=timeout):
                if not found.is_set():
                    result.append(ip)
                    found.set()
        except OSError:
            pass

    with concurrent.futures.ThreadPoolExecutor(96) as pool:
        list(pool.map(probe, hosts))
    return (result[0] if result else None), len(hosts)


class Handler(socketserver.BaseRequestHandler):
    def setup(self):
        self.send_lock = threading.Lock()
        self.tcp = None
        self.rfile = self.request.makefile("rb")

    # ---- WebSocket framing (RFC 6455) ----
    def read_exact(self, n):
        data = self.rfile.read(n)
        if len(data) != n:
            raise ConnectionError("closed")
        return data

    def recv_message(self):
        """(opcode, payload) of the next whole message; answers pings itself."""
        parts, first_op, total = [], None, 0
        while True:
            b0, b1 = self.read_exact(2)
            fin, op = b0 & 0x80, b0 & 0x0F
            n = b1 & 0x7F
            if n == 126:
                n = struct.unpack(">H", self.read_exact(2))[0]
            elif n == 127:
                n = struct.unpack(">Q", self.read_exact(8))[0]
            total += n
            if n > MAX_MESSAGE or total > MAX_MESSAGE:
                raise ConnectionError("message too large")
            mask = self.read_exact(4) if b1 & 0x80 else None
            data = self.read_exact(n)
            if mask and n:
                # XOR the whole payload at once; a per-byte loop takes minutes on a big file
                key = (mask * (n // 4 + 1))[:n]
                data = (int.from_bytes(data, "big") ^ int.from_bytes(key, "big")).to_bytes(n, "big")
            if op == 0x9:
                self.send_frame(0xA, bytes(data))
                continue
            if op == 0xA:
                continue
            if op == 0x8:
                return 0x8, bytes(data)
            if op != 0:
                first_op = op
            parts.append(bytes(data))
            if fin:
                return first_op, b"".join(parts)

    def send_frame(self, op, data):
        n = len(data)
        head = bytes([0x80 | op])
        if n < 126:
            head += bytes([n])
        elif n < 65536:
            head += bytes([126]) + struct.pack(">H", n)
        else:
            head += bytes([127]) + struct.pack(">Q", n)
        with self.send_lock:
            self.request.sendall(head + data)

    def send_json(self, obj):
        self.send_frame(0x1, json.dumps(obj).encode())

    # ---- HTTP upgrade ----
    def handshake(self):
        lines = []
        while True:
            line = self.rfile.readline(8192)
            if not line or line in (b"\r\n", b"\n"):
                break
            lines.append(line.decode("latin-1").rstrip("\r\n"))
            if len(lines) > 100:
                return False
        if not lines:
            return False
        headers = {}
        for l in lines[1:]:
            k, _, v = l.partition(":")
            headers[k.strip().lower()] = v.strip()
        origin = headers.get("origin", "")
        cors = (
            f"Access-Control-Allow-Origin: {origin}\r\nAccess-Control-Allow-Private-Network: true\r\n"
            "Access-Control-Allow-Methods: GET\r\nAccess-Control-Allow-Headers: *\r\n"
            if origin_allowed(origin) else ""
        )
        key = headers.get("sec-websocket-key")
        if "websocket" not in headers.get("upgrade", "").lower() or not key:
            # a plain request (or a preflight): say who we are, for a quick check
            body = json.dumps({"name": "homebrewsender-bridge", "version": VERSION}).encode()
            self.request.sendall(
                (f"HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n{cors}"
                 f"Content-Length: {len(body)}\r\nConnection: close\r\n\r\n").encode() + body)
            return False
        if not origin_allowed(origin):
            self.request.sendall(b"HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")
            log(f"refused a page at {origin or 'an unknown origin'}")
            return False
        accept = base64.b64encode(hashlib.sha1((key + GUID).encode()).digest()).decode()
        self.request.sendall(
            ("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
             f"Sec-WebSocket-Accept: {accept}\r\n\r\n").encode())
        return True

    # ---- console side ----
    def pump_console(self):
        """Console -> page, until the console closes its end."""
        try:
            while True:
                data = self.tcp.recv(65536)
                if not data:
                    break
                self.send_frame(0x2, data)
        except OSError:
            pass
        try:
            self.send_json({"event": "closed"})
        except OSError:
            pass

    def handle(self):
        try:
            if not self.handshake():
                return
            while True:
                op, data = self.recv_message()
                if op == 0x8:
                    try:
                        self.send_frame(0x8, data[:2])
                    except OSError:
                        pass
                    return
                if op == 0x2:
                    if self.tcp:
                        self.tcp.sendall(data)
                    continue
                msg = json.loads(data)
                self.command(msg)
        except (ConnectionError, OSError, ValueError):
            pass
        finally:
            if self.tcp:
                self.tcp.close()

    def command(self, msg):
        op = msg.get("op")
        if op == "hello":
            self.send_json({"ok": True, "name": "homebrewsender-bridge", "version": VERSION})
        elif op == "connect":
            port = msg.get("port")
            if not isinstance(port, int) or not 1 <= port <= 65535:
                return self.send_json({"ok": False, "error": "invalid port"})
            ip, err = host_allowed(str(msg.get("host", "")).strip())
            if err:
                return self.send_json({"ok": False, "error": err})
            try:
                self.tcp = socket.create_connection((ip, port), timeout=10)
                self.tcp.settimeout(30)
                self.tcp.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            except OSError as e:
                return self.send_json({"ok": False, "error": e.strerror or str(e)})
            log(f"connected to {ip}:{port}")
            threading.Thread(target=self.pump_console, daemon=True).start()
            self.send_json({"ok": True, "host": ip})
        elif op == "shutdown":
            if self.tcp:
                try:
                    self.tcp.shutdown(socket.SHUT_WR)
                except OSError:
                    pass
        elif op == "scan":
            port = msg.get("port")
            if not isinstance(port, int) or not 1 <= port <= 65535:
                return self.send_json({"ok": False, "error": "invalid port"})
            ip, n = scan(port)
            self.send_json({"ok": True, "found": ip, "hosts": n})
        elif op == "fetch":
            url = str(msg.get("url", ""))
            if urllib.parse.urlsplit(url).scheme not in ("http", "https"):
                return self.send_json({"ok": False, "error": "only http and https links"})
            try:
                req = urllib.request.Request(url, headers={"User-Agent": "homebrewsender-bridge"})
                with urllib.request.urlopen(req, timeout=60) as r:
                    data = r.read(MAX_MESSAGE + 1)
                    final = r.geturl()
            except Exception as e:  # noqa: BLE001  any failure goes back to the page
                return self.send_json({"ok": False, "error": str(e)})
            if len(data) > MAX_MESSAGE:
                return self.send_json({"ok": False, "error": "file too large"})
            self.send_frame(0x2, data)
            name = urllib.parse.unquote(urllib.parse.urlsplit(final).path.rsplit("/", 1)[-1])
            self.send_json({"ok": True, "name": name, "size": len(data)})
        else:
            self.send_json({"ok": False, "error": f"unknown request {op!r}"})


def log(msg):
    print(f"  {msg}", flush=True)


class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True


def main():
    global ARGS
    p = argparse.ArgumentParser(description="Lets the Homebrew Sender web page send homebrew to a console on your network.")
    p.add_argument("--port", type=int, default=4300)
    p.add_argument("--allow-origin", action="append", default=[])
    p.add_argument("--any-host", action="store_true")
    ARGS = p.parse_args()
    try:
        srv = Server(("127.0.0.1", ARGS.port), Handler)
    except OSError as e:
        sys.exit(f"Can't listen on port {ARGS.port}: {e.strerror or e}. Is the bridge already running?")
    print(f"Homebrew Sender bridge is running on port {ARGS.port}.")
    print(f"Open {SITE} to send homebrew. Close this window (or press Ctrl+C) to stop.", flush=True)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
