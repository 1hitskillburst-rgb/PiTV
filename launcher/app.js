(function () {
  "use strict";

  const PAGE = document.body.dataset.page || "launcher";

  /* Extract token from ?token=... once and persist per-origin */
  const params = new URLSearchParams(window.location.search);
  if (params.has("token")) {
    localStorage.setItem("pitv_token", params.get("token"));
    params.delete("token");
    const clean = window.location.pathname + (params.toString() ? "?" + params.toString() : "") + window.location.hash;
    window.history.replaceState(null, "", clean);
  }

  function getToken() {
    return localStorage.getItem("pitv_token") || "";
  }

  async function api(path, opts) {
    const headers = Object.assign(
      { "Authorization": "Bearer " + getToken() },
      (opts && opts.headers) || {}
    );
    if (opts && opts.body && !headers["Content-Type"]) {
      headers["Content-Type"] = "application/json";
    }
    const res = await fetch(path, Object.assign({}, opts, { headers }));
    return res.json();
  }

  function setMode(mode) {
    if (!getToken()) return;
    fetch("/api/mode", {
      method: "POST",
      headers: {
        "Authorization": "Bearer " + getToken(),
        "Content-Type": "application/json"
      },
      body: JSON.stringify({ mode }),
      keepalive: true
    }).catch(() => {});
    const badge = document.getElementById("mode-badge");
    if (badge) badge.textContent = mode === "ui" ? "UI Mode" : "Pointer Mode";
  }

  /* Auto-switch pitvd between UI mode (launcher/overlay focused) and Pointer mode */
  window.addEventListener("focus", () => setMode("ui"));
  window.addEventListener("pageshow", () => setMode("ui"));
  window.addEventListener("blur", () => setMode("pointer"));
  window.addEventListener("pagehide", () => setMode("pointer"));
  document.addEventListener("visibilitychange", () => {
    setMode(document.hidden ? "pointer" : "ui");
  });

  /* 2D spatial focus navigation for 10-foot D-pad / Arrow keys */
  function getFocusables() {
    return Array.from(document.querySelectorAll(".focusable")).filter((el) => {
      if (el.disabled || el.offsetParent === null) return false;
      return !el.closest("[hidden]");
    });
  }

  function moveFocus(dir) {
    const list = getFocusables();
    if (!list.length) return;
    const cur = document.activeElement;
    if (!cur || !list.includes(cur)) {
      list[0].focus();
      return;
    }

    const r = cur.getBoundingClientRect();
    const cx = r.left + r.width / 2;
    const cy = r.top + r.height / 2;

    let best = null;
    let bestScore = Infinity;

    for (const el of list) {
      if (el === cur) continue;
      const er = el.getBoundingClientRect();
      const ex = er.left + er.width / 2;
      const ey = er.top + er.height / 2;
      const dx = ex - cx;
      const dy = ey - cy;

      if (dir === "ArrowRight" && dx <= 8) continue;
      if (dir === "ArrowLeft" && dx >= -8) continue;
      if (dir === "ArrowDown" && dy <= 8) continue;
      if (dir === "ArrowUp" && dy >= -8) continue;

      const primary = (dir === "ArrowLeft" || dir === "ArrowRight") ? Math.abs(dx) : Math.abs(dy);
      const ortho = (dir === "ArrowLeft" || dir === "ArrowRight") ? Math.abs(dy) : Math.abs(dx);
      const score = primary + ortho * 2.2;
      if (score < bestScore) {
        bestScore = score;
        best = el;
      }
    }
    if (best) {
      best.focus();
      best.scrollIntoView({ block: "nearest", inline: "nearest" });
    }
  }

  document.addEventListener("keydown", (ev) => {
    if (["ArrowUp", "ArrowDown", "ArrowLeft", "ArrowRight"].includes(ev.key)) {
      const active = document.activeElement;
      if (active && active.tagName === "INPUT" && (ev.key === "ArrowLeft" || ev.key === "ArrowRight")) {
        return;
      }
      ev.preventDefault();
      moveFocus(ev.key);
    } else if (ev.key === "Escape") {
      if (PAGE === "overlay") {
        window.close();
      } else {
        const settingsView = document.getElementById("view-settings");
        if (settingsView && !settingsView.hidden) {
          showHome();
        }
      }
    }
  });

  /* Clock + live status */
  function updateClock() {
    const el = document.getElementById("clock");
    if (!el) return;
    const d = new Date();
    el.textContent = d.toLocaleTimeString([], { hour: "2-digit", minute: "2-digit" });
  }
  updateClock();
  setInterval(updateClock, 15000);

  let currentVol = 100;
  async function refreshStatus() {
    try {
      const s = await api("/api/status");
      currentVol = typeof s.volume === "number" ? s.volume : 100;
      const net = document.getElementById("status-net");
      const vol = document.getElementById("status-vol");
      const tmp = document.getElementById("status-temp");
      const ovSt = document.getElementById("ov-status");
      const ovVol = document.getElementById("ov-vol-val");
      const setVol = document.getElementById("audio-vol-label");

      if (net) net.textContent = s.network || "Offline";
      if (vol) vol.textContent = s.muted ? "Muted" : "Vol " + currentVol + "%";
      if (tmp) tmp.textContent = s.temp_c.toFixed(0) + "°C";
      if (ovSt) ovSt.textContent = s.temp_c.toFixed(0) + "°C • " + (s.network || "Offline");
      if (ovVol) ovVol.textContent = s.muted ? "Muted" : currentVol + "%";
      if (setVol) setVol.textContent = s.muted ? "Muted" : currentVol + "%";
    } catch (_) {}
  }

  /* ==================== OVERLAY PAGE ==================== */
  if (PAGE === "overlay") {
    setMode("ui");
    refreshStatus();

    const closeOv = () => { setMode("pointer"); window.close(); };
    document.getElementById("ov-close").onclick = closeOv;
    document.getElementById("ov-vol-down").onclick = async () => {
      await api("/api/audio", { method: "POST", body: JSON.stringify({ volume: Math.max(0, currentVol - 5) }) });
      refreshStatus();
    };
    document.getElementById("ov-vol-up").onclick = async () => {
      await api("/api/audio", { method: "POST", body: JSON.stringify({ volume: Math.min(100, currentVol + 5) }) });
      refreshStatus();
    };
    document.getElementById("ov-vol-mute").onclick = async () => {
      await api("/api/audio", { method: "POST", body: JSON.stringify({ mute: "toggle" }) });
      refreshStatus();
    };
    document.getElementById("ov-osk").onclick = () => api("/api/osk", { method: "POST" });
    document.getElementById("ov-mode").onclick = () => api("/api/mode", { method: "POST", body: JSON.stringify({ mode: "toggle" }) });
    document.getElementById("ov-pair").onclick = async () => {
      const r = await api("/api/bluetooth/pair", { method: "POST", body: JSON.stringify({ action: "pair_xbox" }) });
      document.getElementById("ov-status").textContent = r.message || "Scanning...";
    };
    document.getElementById("ov-home").onclick = () => {
      window.open("http://127.0.0.1:" + (window.location.port || "8787") + "/", "_blank");
      window.close();
    };
    document.getElementById("ov-ext").onclick = () => {
      window.open("brave://extensions", "_blank");
      window.close();
    };
    document.getElementById("ov-settings").onclick = () => {
      window.open("http://127.0.0.1:" + (window.location.port || "8787") + "/#settings", "_blank");
      window.close();
    };
    document.getElementById("ov-reboot").onclick = () => api("/api/power", { method: "POST", body: JSON.stringify({ action: "reboot" }) });
    document.getElementById("ov-shutdown").onclick = () => api("/api/power", { method: "POST", body: JSON.stringify({ action: "shutdown" }) });

    if (window.location.hash === "#power") {
      document.getElementById("ov-reboot").focus();
    } else {
      document.getElementById("ov-home").focus();
    }
    return;
  }

  /* ==================== LAUNCHER PAGE ==================== */
  let tiles = [];

  async function loadTiles() {
    try {
      const res = await fetch("/tiles.json", { cache: "no-store" });
      tiles = await res.json();
    } catch (_) {
      tiles = [];
    }
    renderTiles();
    renderTilesEditor();
  }

  function renderTiles() {
    const grid = document.getElementById("tiles-grid");
    grid.innerHTML = "";

    tiles.forEach((t) => {
      const btn = document.createElement("button");
      btn.className = "tile focusable";
      const badge = document.createElement("span");
      badge.className = "tile-badge";
      badge.style.background = t.color || "#2563eb";
      badge.textContent = t.badge || (t.name || "?").slice(0, 2).toUpperCase();

      const title = document.createElement("div");
      title.className = "tile-title";
      title.textContent = t.name;

      const sub = document.createElement("div");
      sub.className = "tile-sub";
      sub.textContent = t.url;

      btn.append(badge, title, sub);
      btn.onclick = () => {
        setMode("pointer");
        window.location.href = t.url;
      };
      grid.appendChild(btn);
    });

    /* Built-in Settings tile */
    const setTile = document.createElement("button");
    setTile.className = "tile focusable";
    setTile.innerHTML = '<span class="tile-badge" style="background:#334155">SET</span>' +
                        '<div class="tile-title">Settings</div>' +
                        '<div class="tile-sub">Wi-Fi, Bluetooth, Audio, Display, Tiles</div>';
    setTile.onclick = showSettings;
    grid.appendChild(setTile);

    const first = grid.querySelector(".tile");
    if (first && document.getElementById("view-settings").hidden) {
      first.focus();
    }
  }

  function showHome() {
    document.getElementById("view-settings").hidden = true;
    document.getElementById("view-home").hidden = false;
    const first = document.querySelector("#tiles-grid .tile");
    if (first) first.focus();
  }

  function showSettings() {
    document.getElementById("view-home").hidden = true;
    document.getElementById("view-settings").hidden = false;
    document.querySelector(".tab-btn.active").focus();
    loadWifi();
  }

  document.getElementById("btn-settings-top").onclick = showSettings;
  document.getElementById("btn-back-home").onclick = showHome;

  /* Settings tabs */
  document.querySelectorAll(".tab-btn").forEach((btn) => {
    btn.onclick = () => {
      document.querySelectorAll(".tab-btn").forEach((b) => b.classList.remove("active"));
      document.querySelectorAll(".panel").forEach((p) => (p.hidden = true));
      btn.classList.add("active");
      const tab = btn.dataset.tab;
      document.getElementById("panel-" + tab).hidden = false;
      if (tab === "wifi") loadWifi();
      if (tab === "bluetooth") loadBluetooth();
      if (tab === "audio") loadAudio();
      if (tab === "display") loadDisplay();
      if (tab === "tiles") renderTilesEditor();
    };
  });

  /* Wi-Fi */
  let selectedSsid = "";
  async function loadWifi() {
    const list = document.getElementById("wifi-list");
    list.innerHTML = "<div class='hint'>Scanning...</div>";
    const nets = await api("/api/wifi");
    list.innerHTML = "";
    nets.forEach((n) => {
      const row = document.createElement("div");
      row.className = "list-row";
      const info = document.createElement("div");
      info.textContent = (n.active ? "● " : "") + n.ssid + " (" + n.signal + "% • " + (n.security || "Open") + ")";
      const btn = document.createElement("button");
      btn.className = "btn focusable";
      btn.textContent = n.active ? "Connected" : "Connect";
      btn.onclick = () => {
        selectedSsid = n.ssid;
        document.getElementById("wifi-target-label").textContent = "Connect to " + n.ssid + ":";
        document.getElementById("wifi-pass").value = "";
        document.getElementById("wifi-form").hidden = false;
        document.getElementById("wifi-pass").focus();
      };
      row.append(info, btn);
      list.appendChild(row);
    });
  }
  document.getElementById("btn-wifi-scan").onclick = loadWifi;
  document.getElementById("btn-wifi-cancel").onclick = () => {
    document.getElementById("wifi-form").hidden = true;
  };
  document.getElementById("btn-wifi-connect").onclick = async () => {
    const msg = document.getElementById("wifi-msg");
    msg.textContent = "Connecting...";
    const r = await api("/api/wifi/connect", {
      method: "POST",
      body: JSON.stringify({
        ssid: selectedSsid,
        password: document.getElementById("wifi-pass").value
      })
    });
    msg.textContent = r.ok ? "Connected to " + selectedSsid : (r.message || "Connection failed");
    document.getElementById("wifi-form").hidden = true;
    loadWifi();
    refreshStatus();
  };

  /* Bluetooth */
  async function loadBluetooth() {
    const list = document.getElementById("bt-list");
    const devs = await api("/api/bluetooth");
    list.innerHTML = "";
    if (!devs.length) {
      list.innerHTML = "<div class='hint'>No paired Bluetooth devices yet.</div>";
      return;
    }
    devs.forEach((d) => {
      const row = document.createElement("div");
      row.className = "list-row";
      const label = document.createElement("div");
      label.textContent = (d.connected ? "● " : "") + d.name + " [" + d.mac + "]";
      const btns = document.createElement("div");
      btns.style.display = "flex";
      btns.style.gap = "0.5rem";

      const act = document.createElement("button");
      act.className = "btn focusable";
      act.textContent = d.connected ? "Disconnect" : "Connect";
      act.onclick = async () => {
        await api("/api/bluetooth/pair", {
          method: "POST",
          body: JSON.stringify({ action: d.connected ? "disconnect" : "connect", mac: d.mac })
        });
        loadBluetooth();
      };

      const rem = document.createElement("button");
      rem.className = "btn btn-danger focusable";
      rem.textContent = "Forget";
      rem.onclick = async () => {
        await api("/api/bluetooth/pair", {
          method: "POST",
          body: JSON.stringify({ action: "remove", mac: d.mac })
        });
        loadBluetooth();
      };
      btns.append(act, rem);
      row.append(label, btns);
      list.appendChild(row);
    });
  }
  document.getElementById("btn-bt-refresh").onclick = loadBluetooth;
  document.getElementById("btn-bt-xbox").onclick = async () => {
    const r = await api("/api/bluetooth/pair", {
      method: "POST",
      body: JSON.stringify({ action: "pair_xbox" })
    });
    document.getElementById("bt-msg").textContent = r.message || "Scanning...";
    setTimeout(loadBluetooth, 6000);
  };

  /* Audio */
  async function loadAudio() {
    const a = await api("/api/audio");
    currentVol = a.volume;
    document.getElementById("audio-vol-label").textContent = a.muted ? "Muted" : a.volume + "%";
    const list = document.getElementById("audio-sinks");
    list.innerHTML = "";
    (a.sinks || []).forEach((s) => {
      const row = document.createElement("div");
      row.className = "list-row";
      const label = document.createElement("div");
      label.textContent = (s.default ? "● " : "") + s.name;
      const btn = document.createElement("button");
      btn.className = "btn focusable";
      btn.textContent = s.default ? "Active" : "Use Output";
      btn.onclick = async () => {
        await api("/api/audio", { method: "POST", body: JSON.stringify({ sink: s.id }) });
        loadAudio();
      };
      row.append(label, btn);
      list.appendChild(row);
    });
  }
  document.getElementById("btn-vol-down").onclick = async () => {
    await api("/api/audio", { method: "POST", body: JSON.stringify({ volume: Math.max(0, currentVol - 5) }) });
    loadAudio();
    refreshStatus();
  };
  document.getElementById("btn-vol-up").onclick = async () => {
    await api("/api/audio", { method: "POST", body: JSON.stringify({ volume: Math.min(100, currentVol + 5) }) });
    loadAudio();
    refreshStatus();
  };
  document.getElementById("btn-audio-mute").onclick = async () => {
    await api("/api/audio", { method: "POST", body: JSON.stringify({ mute: "toggle" }) });
    loadAudio();
    refreshStatus();
  };

  /* Display */
  async function loadDisplay() {
    const d = await api("/api/display");
    document.getElementById("display-output-name").textContent =
      d.output ? "Output: " + d.output : "No Wayland output detected";
    const list = document.getElementById("display-modes");
    list.innerHTML = "";
    (d.modes || []).forEach((m) => {
      const row = document.createElement("div");
      row.className = "list-row";
      const label = document.createElement("div");
      label.textContent = (m.current ? "● " : "") + m.mode;
      const btn = document.createElement("button");
      btn.className = "btn focusable";
      btn.textContent = m.current ? "Current" : "Apply";
      btn.onclick = async () => {
        await api("/api/display", {
          method: "POST",
          body: JSON.stringify({ output: d.output, mode: m.mode })
        });
        loadDisplay();
      };
      row.append(label, btn);
      list.appendChild(row);
    });
  }
  document.getElementById("btn-display-refresh").onclick = loadDisplay;

  /* Tiles editor */
  async function saveTiles() {
    const r = await api("/api/tiles", { method: "POST", body: JSON.stringify(tiles) });
    document.getElementById("tiles-edit-msg").textContent = r.ok ? "Saved tiles.json" : "Save failed";
    renderTiles();
    renderTilesEditor();
  }

  function renderTilesEditor() {
    const list = document.getElementById("tiles-edit-list");
    if (!list) return;
    list.innerHTML = "";
    tiles.forEach((t, idx) => {
      const row = document.createElement("div");
      row.className = "list-row";
      const info = document.createElement("div");
      info.textContent = t.name + " — " + t.url;
      const del = document.createElement("button");
      del.className = "btn btn-danger focusable";
      del.textContent = "Remove";
      del.onclick = () => {
        tiles.splice(idx, 1);
        saveTiles();
      };
      row.append(info, del);
      list.appendChild(row);
    });
  }

  document.getElementById("btn-tile-add").onclick = () => {
    const name = document.getElementById("tile-new-name").value.trim();
    const url = document.getElementById("tile-new-url").value.trim();
    const badge = document.getElementById("tile-new-badge").value.trim() || name.slice(0, 2).toUpperCase();
    if (!name || !url) return;
    tiles.push({ name, url, badge, color: "#2563eb" });
    document.getElementById("tile-new-name").value = "";
    document.getElementById("tile-new-url").value = "";
    document.getElementById("tile-new-badge").value = "";
    saveTiles();
  };

  /* System actions */
  document.querySelectorAll("[data-nav-url]").forEach((btn) => {
    btn.onclick = () => {
      setMode("pointer");
      window.location.href = btn.dataset.navUrl;
    };
  });
  document.getElementById("btn-restart-brave").onclick = () =>
    api("/api/power", { method: "POST", body: JSON.stringify({ action: "restart-brave" }) });
  document.getElementById("btn-sys-update").onclick = async () => {
    document.getElementById("sys-msg").textContent = "Running apt upgrade in background...";
    await api("/api/power", { method: "POST", body: JSON.stringify({ action: "update" }) });
  };
  document.getElementById("btn-sys-reboot").onclick = () =>
    api("/api/power", { method: "POST", body: JSON.stringify({ action: "reboot" }) });
  document.getElementById("btn-sys-shutdown").onclick = () =>
    api("/api/power", { method: "POST", body: JSON.stringify({ action: "shutdown" }) });

  /* Boot init */
  setMode("ui");
  refreshStatus();
  setInterval(refreshStatus, 10000);
  loadTiles().then(() => {
    if (window.location.hash === "#settings") {
      showSettings();
    }
  });
})();
