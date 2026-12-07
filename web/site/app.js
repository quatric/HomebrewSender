// Homebrew Sender for the web. The protocols (wiiload, and the netloader that
// 3dslink and nxlink share) are built here, as in the iOS and Android apps;
// the bridge only carries the bytes, since a page can't open TCP connections.
"use strict";

const $ = (s) => document.querySelector(s);
const BRIDGE_PORT = Number(new URLSearchParams(location.search).get("bridge")) || 4300;
const BRIDGE = `ws://127.0.0.1:${BRIDGE_PORT}/`;

const PLATFORMS = {
  wii: { label: "Wii", port: 4299, proto: "wiiload", hint: "Start the Homebrew Channel on your Wii (it waits for a connection) and join the same network." },
  wiiu: { label: "Wii U", port: 4299, proto: "wiiload", hint: "Start the Homebrew Launcher on your Wii U (with the wiiload / network loader enabled) on the same network." },
  "3ds": { label: "3DS", port: 17491, proto: "3dslink", hint: "Open the Homebrew Launcher on your 3DS and press Y to start the NetLoader." },
  nx: { label: "Switch", port: 28280, proto: "nxlink", hint: "Open the Homebrew Menu on your Switch and press Y to start the NetLoader." },
};
const EXTS = { wii: ".dol,.elf", wiiu: ".elf,.rpx,.wuhb", "3ds": ".3dsx", nx: ".nro" };

// ── settings, remembered between visits ──────────────────────────────────────
const store = {
  get: (k, d) => { try { return JSON.parse(localStorage.getItem(`hs.${k}`)) ?? d; } catch { return d; } },
  set: (k, v) => localStorage.setItem(`hs.${k}`, JSON.stringify(v)),
};
let platform = store.get("platform", "wii");
if (!PLATFORMS[platform]) platform = "wii";
$("#ip").value = store.get("ip", "");
$("#args").value = store.get("args", "");
$("#port").value = store.get("port", PLATFORMS[platform].port);

function setPlatform(p, keepPort) {
  platform = p;
  store.set("platform", p);
  document.querySelectorAll("#console button").forEach((b) => b.setAttribute("aria-pressed", b.dataset.p === p));
  $("#hint").textContent = PLATFORMS[p].hint;
  $("#proto").textContent = `${PLATFORMS[p].proto}, port ${PLATFORMS[p].port} by default`;
  $("#file-input").accept = EXTS[p];
  if (!keepPort) { $("#port").value = PLATFORMS[p].port; store.set("port", PLATFORMS[p].port); }
}
document.querySelectorAll("#console button").forEach((b) => (b.onclick = () => setPlatform(b.dataset.p)));
setPlatform(platform, true);
$("#ip").oninput = () => store.set("ip", $("#ip").value.trim());
$("#args").oninput = () => store.set("args", $("#args").value);
$("#port").oninput = () => store.set("port", Number($("#port").value) || PLATFORMS[platform].port);

// theme: auto / light / dark
const THEMES = ["auto", "light", "dark"];
const applyTheme = (t) => { document.documentElement.dataset.theme = t; $("#theme").title = `Appearance: ${t === "auto" ? "System" : t[0].toUpperCase() + t.slice(1)}`; };
applyTheme(localStorage.getItem("theme") || "auto");
$("#theme").onclick = () => {
  const t = THEMES[(THEMES.indexOf(document.documentElement.dataset.theme) + 1) % 3];
  localStorage.setItem("theme", t);
  applyTheme(t);
};

// ── status line and the tab title ────────────────────────────────────────────
const BASE_TITLE = document.title;
function status(text, kind = "") {
  const el = $("#status");
  el.textContent = text;
  el.className = `status ${kind}`;
  el.hidden = !text;
}
function progress(frac, label) {
  const bar = $("#bar");
  bar.hidden = frac == null;
  if (frac != null) bar.value = frac;
  document.title = frac != null ? `${Math.round(frac * 100)}% ${label} | Homebrew Sender` : label ? `${label} | Homebrew Sender` : BASE_TITLE;
}

// ── the bridge ───────────────────────────────────────────────────────────────
// One WebSocket per job. Text frames are JSON replies and events; binary frames
// are bytes from the console (or a fetched file).
class Bridge {
  // A connection that neither opens nor fails is usually the browser asking
  // whether this site may reach devices on the local network.
  static async open(ms = 0) {
    const ws = new WebSocket(BRIDGE);
    ws.binaryType = "arraybuffer";
    await new Promise((ok, bad) => {
      ws.onopen = ok;
      ws.onerror = () => bad(new Error("bridge"));
      if (ms) setTimeout(() => { if (ws.readyState === 0) { bad(new Error("waiting")); ws.close(); } }, ms);
    });
    return new Bridge(ws);
  }
  constructor(ws) {
    this.ws = ws;
    this.replies = [];
    this.waiters = [];
    this.bytes = new Uint8Array(0);
    this.byteWaiters = [];
    this.closed = false;
    this.onclosed = null;
    ws.onmessage = (e) => {
      if (typeof e.data === "string") {
        const m = JSON.parse(e.data);
        if (m.event === "closed") { this.closed = true; this.onclosed?.(); this.flushBytes(); return; }
        const w = this.waiters.shift();
        if (w) w(m); else this.replies.push(m);
      } else {
        const add = new Uint8Array(e.data), all = new Uint8Array(this.bytes.length + add.length);
        all.set(this.bytes);
        all.set(add, this.bytes.length);
        this.bytes = all;
        this.flushBytes();
      }
    };
    ws.onclose = () => { this.closed = true; this.dead = true; this.onclosed?.(); this.flushBytes(); this.waiters.splice(0).forEach((w) => w({ ok: false, error: "the bridge closed the connection" })); };
  }
  request(obj) {
    this.ws.send(JSON.stringify(obj));
    return new Promise((r) => { const m = this.replies.shift(); if (m) r(m); else this.waiters.push(r); });
  }
  flushBytes() {
    while (this.byteWaiters.length) {
      const [n, ok, bad] = this.byteWaiters[0];
      if (this.bytes.length >= n) {
        this.byteWaiters.shift();
        ok(this.bytes.slice(0, n));
        this.bytes = this.bytes.slice(n);
      } else if (this.closed) {
        this.byteWaiters.shift();
        bad(new Error("No response from the console."));
      } else return;
    }
  }
  read(n, ms = 30000) {
    return new Promise((ok, bad) => {
      const t = setTimeout(() => bad(new Error("No response from the console.")), ms);
      this.byteWaiters.push([n, (v) => { clearTimeout(t); ok(v); }, (e) => { clearTimeout(t); bad(e); }]);
      this.flushBytes();
    });
  }
  // send bytes, waiting while the browser's buffer is full; reports bytes on the wire
  async write(data, onSent) {
    this.ws.send(data);
    while (this.ws.bufferedAmount > 1 << 20) {
      if (this.dead) throw new Error("The bridge closed the connection.");
      onSent?.(this.ws.bufferedAmount);
      await new Promise((r) => setTimeout(r, 20));
    }
    onSent?.(this.ws.bufferedAmount);
  }
  async drain(onSent) {
    while (this.ws.bufferedAmount > 0 && !this.dead) {
      onSent?.(this.ws.bufferedAmount);
      await new Promise((r) => setTimeout(r, 20));
    }
    onSent?.(0);
  }
  close() { try { this.ws.close(); } catch {} }
}

let bridgeOK = false, checking = null;
function checkBridge() {
  checking ??= (async () => {
    let state = "off";
    try {
      const b = await Bridge.open(3000);
      const r = await b.request({ op: "hello" });
      b.close();
      state = r.ok ? "on" : "off";
    } catch (e) { state = e.message === "waiting" ? "ask" : "off"; }
    bridgeOK = state === "on";
    $("#bridge").dataset.state = state;
    $("#bridge-text").textContent = { on: "Bridge running", off: "Bridge not running", ask: "Allow local network access" }[state];
    $("#bridge").title = state === "ask" ? "Your browser is asking whether this site may reach devices on your network: allow it so the page can talk to the bridge" : "The bridge carries the data to your console";
    if (!bridgeOK && !store.get("seenSetup", false)) $("#setup").open = true;
    checking = null;
    return bridgeOK;
  })();
  return checking;
}
$("#bridge").onclick = () => { $("#setup").open = true; $("#setup").scrollIntoView({ behavior: "smooth" }); };
$("#setup").ontoggle = () => { if ($("#setup").open) store.set("seenSetup", true); };
checkBridge();
setInterval(() => { if (!busy && document.visibilityState === "visible") checkBridge(); }, 4000);

async function needBridge() {
  if (await checkBridge()) return true;
  if ($("#bridge").dataset.state === "ask") { status("Your browser is asking whether this site may use devices on your local network. Allow it, then try again.", "fail"); return false; }
  status("Start the bridge on this computer first (see below), then try again.", "fail");
  $("#setup").open = true;
  $("#setup").scrollIntoView({ behavior: "smooth" });
  return false;
}

// ── the file ─────────────────────────────────────────────────────────────────
let file = null; // { name, data: Uint8Array }
function setFile(f) {
  file = f;
  $("#file-name").textContent = f ? f.name : "";
  $("#file-size").textContent = f ? fmtSize(f.data.length) : "";
  $("#file").hidden = !f;
  $("#drop").hidden = !!f;
  $("#send").disabled = !f;
  if (f) status("");
}
const fmtSize = (n) => n < 1024 ? `${n} B` : n < 1 << 20 ? `${(n / 1024).toFixed(1)} KB` : `${(n / 1048576).toFixed(1)} MB`;
async function takeFile(f) {
  if (!f) return;
  setFile({ name: f.name, data: new Uint8Array(await f.arrayBuffer()) });
  // pick the console from the file type when it says
  const ext = f.name.split(".").pop().toLowerCase();
  const guess = { dol: "wii", "3dsx": "3ds", nro: "nx", rpx: "wiiu", wuhb: "wiiu" }[ext];
  if (guess && guess !== platform && !(guess === "wii" && platform === "wiiu")) setPlatform(guess);
}
$("#file-input").onchange = (e) => { takeFile(e.target.files[0]); e.target.value = ""; };
$("#drop").onclick = () => $("#file-input").click();
$("#drop").onkeydown = (e) => { if (e.key === "Enter" || e.key === " ") { e.preventDefault(); $("#file-input").click(); } };
$("#remove").onclick = () => setFile(null);
for (const t of ["dragenter", "dragover"]) addEventListener(t, (e) => { e.preventDefault(); $("#drop").classList.add("over"); });
for (const t of ["dragleave", "drop"]) addEventListener(t, (e) => { e.preventDefault(); $("#drop").classList.remove("over"); });
addEventListener("drop", (e) => takeFile(e.dataTransfer.files[0]));

// a link: fetched by the page when the server allows it, else by the bridge
$("#url-form").onsubmit = async (e) => {
  e.preventDefault();
  const url = $("#url").value.trim();
  if (!url) return;
  status("Downloading…");
  const name = decodeURIComponent(new URL(url, location.href).pathname.split("/").pop() || "download");
  try {
    const r = await fetch(url);
    if (!r.ok) throw new Error(`HTTP ${r.status}`);
    setFile({ name, data: new Uint8Array(await r.arrayBuffer()) });
    $("#url").value = "";
    return;
  } catch { /* most hosts don't allow other sites to read their files: ask the bridge */ }
  if (!(await needBridge())) return;
  const b = await Bridge.open();
  try {
    const r = await b.request({ op: "fetch", url });
    if (!r.ok) throw new Error(r.error);
    setFile({ name: r.name || name, data: b.bytes.slice(0, r.size) });
    $("#url").value = "";
  } catch (err) {
    status(`Download failed: ${err.message}`, "fail");
  } finally { b.close(); }
};

// ── protocols ────────────────────────────────────────────────────────────────
// zlib (RFC 1950), as compress2 makes it in devkitPro's wiiload
async function deflate(data) {
  if (!data.length) return new Uint8Array(0);
  const cs = new Blob([data]).stream().pipeThrough(new CompressionStream("deflate"));
  return new Uint8Array(await new Response(cs).arrayBuffer());
}
const enc = new TextEncoder();
const splitArgs = (s) => s.split(" ").filter(Boolean);
function cat(...parts) {
  const out = new Uint8Array(parts.reduce((n, p) => n + p.length, 0));
  let o = 0;
  for (const p of parts) { out.set(p, o); o += p.length; }
  return out;
}
const z = new Uint8Array([0]);
const le32 = (v) => { const b = new Uint8Array(4); new DataView(b.buffer).setInt32(0, v, true); return b; };
const rdLE32 = (b) => new DataView(b.buffer, b.byteOffset, 4).getInt32(0, true);

async function sendWiiload(b, data, name, args, report) {
  // filename\0, then each argument and a \0
  const argBuf = cat(enc.encode(name), z, ...splitArgs(args).flatMap((a) => [enc.encode(a), z]));
  // the header's length field is 16 bits; a longer buffer would desync the stream
  if (argBuf.length > 0xffff) throw new Error("The arguments are too long (65535 bytes at most).");
  const packed = await deflate(data);
  const head = new Uint8Array(16), v = new DataView(head.buffer);
  head.set(enc.encode("HAXX"));
  head[4] = 0; head[5] = 5; // protocol 0.5
  v.setUint16(6, argBuf.length);
  v.setUint32(8, packed.length);
  v.setUint32(12, data.length);
  const total = head.length + packed.length + argBuf.length;
  let queued = 0;
  const onSent = (buffered) => report((queued - buffered) / total);
  for (const part of [head, ...chunks(packed, 128 * 1024), argBuf]) {
    queued += part.length;
    await b.write(part, onSent);
  }
  await b.drain(onSent);
  b.ws.send(JSON.stringify({ op: "shutdown" }));
}

async function sendLink(b, data, name, args, report, is3ds) {
  const packed = await deflate(data);
  const nameBytes = enc.encode(name);
  await b.write(cat(le32(nameBytes.length), nameBytes, le32(data.length)));
  const st = rdLE32(await b.read(4));
  if (st !== 0) {
    const reason = { [-1]: "the console couldn't create the file", [-2]: "the console has insufficient space", [-3]: "the console has insufficient memory" }[st] || `error code ${st}`;
    throw new Error(`Rejected: ${reason}.`);
  }
  let queued = 0;
  const total = packed.length;
  const onSent = (buffered) => report(Math.max(0, queued - buffered) / total);
  for (const c of chunks(packed, 16 * 1024)) {
    queued += c.length;
    await b.write(cat(le32(c.length), c), onSent);
  }
  await b.drain(onSent);
  await b.read(4, 60000);
  // 3dslink puts argv[0] first; nxlink sends only the user's arguments
  const argv = cat(...(is3ds ? [enc.encode(`sdmc:/3ds/${name}`), z] : []), ...splitArgs(args).flatMap((a) => [enc.encode(a), z]));
  await b.write(cat(le32(argv.length), argv));
  await b.drain();
}
function* chunks(data, n) { for (let o = 0; o < data.length; o += n) yield data.subarray(o, o + n); }

// ── send ─────────────────────────────────────────────────────────────────────
let busy = false;
$("#send-form").onsubmit = async (e) => {
  e.preventDefault();
  if (busy || !file) return;
  const host = $("#ip").value.trim(), port = Number($("#port").value);
  if (!host) { status("Enter the console's IP address, or press Scan.", "fail"); $("#ip").focus(); return; }
  if (!(port >= 1 && port <= 65535)) { status("Enter a port from 1 to 65535.", "fail"); return; }
  if (!(await needBridge())) return;
  busy = true;
  $("#send").disabled = true;
  status(`Connecting to ${host}…`);
  progress(null, "Connecting");
  let b;
  try {
    b = await Bridge.open();
    const r = await b.request({ op: "connect", host, port });
    if (!r.ok) throw new Error(`Connection failed: ${r.error}.`);
    const P = PLATFORMS[platform];
    status(`Sending ${file.name} to the ${P.label}…`);
    const report = (f) => { progress(f, "Sending"); };
    if (P.proto === "wiiload") await sendWiiload(b, file.data, file.name, $("#args").value, report);
    else await sendLink(b, file.data, file.name, $("#args").value, report, platform === "3ds");
    progress(null, document.hidden ? "✓ Sent" : "");
    const sent = file.name;
    setFile(null);
    status(`Sent ${sent}. It should be starting on the ${P.label}.`, "ok");
  } catch (err) {
    progress(null, document.hidden ? "✗ Failed" : "");
    status(err.message, "fail");
  } finally {
    setTimeout(() => b?.close(), 1500);
    busy = false;
    $("#send").disabled = !file;
  }
};
document.addEventListener("visibilitychange", () => { if (!document.hidden && !busy) document.title = BASE_TITLE; });

// ── scan ─────────────────────────────────────────────────────────────────────
$("#scan").onclick = async () => {
  if (busy || !(await needBridge())) return;
  busy = true;
  $("#scan").disabled = true;
  const port = Number($("#port").value) || PLATFORMS[platform].port;
  status(`Looking for a ${PLATFORMS[platform].label} on your network…`);
  progress(null, "Scanning");
  let b;
  try {
    b = await Bridge.open();
    const r = await b.request({ op: "scan", port });
    if (!r.ok) throw new Error(r.error);
    if (r.found) {
      $("#ip").value = r.found;
      store.set("ip", r.found);
      status(`Found one at ${r.found}.`, "ok");
    } else {
      status(`Nothing answered on port ${port}. ${PLATFORMS[platform].hint}`, "fail");
    }
  } catch (err) {
    status(`Scan failed: ${err.message}`, "fail");
  } finally {
    b?.close();
    progress(null, "");
    busy = false;
    $("#scan").disabled = false;
  }
};

// ── bridge downloads: point at the one for this computer ─────────────────────
{
  const ua = navigator.userAgent;
  const os = /Windows/.test(ua) ? "win" : /Mac OS X|Macintosh/.test(ua) ? "mac" : /Linux|X11/.test(ua) ? "linux" : null;
  if (os) document.querySelector(`#dl-${os}`)?.classList.add("primary");
}
