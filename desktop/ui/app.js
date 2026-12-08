// Homebrew Sender for desktop. The window is plain web UI; the network side
// (wiiload, and the netloader that 3dslink and nxlink share) lives in the
// Rust half of the app, which opens the TCP connections a web page can't.
"use strict";

const $ = (s) => document.querySelector(s);
const { invoke } = window.__TAURI__.core;
const { listen } = window.__TAURI__.event;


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


// ── a link: fetched by the app, since most hosts don't allow web pages to read their files
$("#url-form").onsubmit = async (e) => {
  e.preventDefault();
  const url = $("#url").value.trim();
  if (!url) return;
  status("Downloading…");
  let name = "download";
  try { name = decodeURIComponent(new URL(url).pathname.split("/").pop() || "download"); } catch {}
  try {
    const buf = await invoke("fetch_url", { url });
    setFile({ name, data: new Uint8Array(buf) });
    $("#url").value = "";
  } catch (err) {
    status(`Download failed: ${err}`, "fail");
  }
};

// ── send ─────────────────────────────────────────────────────────────────────
let busy = false;
listen("send-progress", (e) => { if (busy) progress(e.payload, "Sending"); });

$("#send-form").onsubmit = async (e) => {
  e.preventDefault();
  if (busy || !file) return;
  const host = $("#ip").value.trim(), port = Number($("#port").value);
  if (!host) { status("Enter the console's IP address, or press Scan.", "fail"); $("#ip").focus(); return; }
  if (!(port >= 1 && port <= 65535)) { status("Enter a port from 1 to 65535.", "fail"); return; }
  busy = true;
  $("#send").disabled = true;
  const P = PLATFORMS[platform];
  status(`Sending ${file.name} to the ${P.label} at ${host}…`);
  progress(0, "Sending");
  try {
    // the file is the raw request body; the details ride in a header
    const meta = { host, port, proto: P.proto, name: file.name, args: $("#args").value };
    await invoke("send", file.data, { headers: { "x-meta": encodeURIComponent(JSON.stringify(meta)) } });
    progress(null, document.hidden ? "✓ Sent" : "");
    const sent = file.name;
    setFile(null);
    status(`Sent ${sent}. It should be starting on the ${P.label}.`, "ok");
  } catch (err) {
    progress(null, document.hidden ? "✗ Failed" : "");
    status(String(err), "fail");
  } finally {
    busy = false;
    $("#send").disabled = !file;
  }
};
document.addEventListener("visibilitychange", () => { if (!document.hidden && !busy) document.title = BASE_TITLE; });

// ── scan ─────────────────────────────────────────────────────────────────────
$("#scan").onclick = async () => {
  if (busy) return;
  busy = true;
  $("#scan").disabled = true;
  const port = Number($("#port").value) || PLATFORMS[platform].port;
  status(`Looking for a ${PLATFORMS[platform].label} on your network…`);
  progress(null, "Scanning");
  try {
    const found = await invoke("scan", { port });
    if (found) {
      $("#ip").value = found;
      store.set("ip", found);
      status(`Found one at ${found}.`, "ok");
    } else {
      status(`Nothing answered on port ${port}. ${PLATFORMS[platform].hint}`, "fail");
    }
  } catch (err) {
    status(`Scan failed: ${err}`, "fail");
  } finally {
    progress(null, "");
    busy = false;
    $("#scan").disabled = false;
  }
};
