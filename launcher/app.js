(function () {
  "use strict";

  const PAGE = document.body.dataset.page || "launcher";

  /* Clean legacy ?token= query parameter if ever present in URL */
  if (window.location.search.indexOf("token=") !== -1) {
    const p = new URLSearchParams(window.location.search);
    p.delete("token");
    const clean = window.location.pathname + (p.toString() ? "?" + p.toString() : "") + window.location.hash;
    window.history.replaceState(null, "", clean);
  }

  function isSafeHttpUrl(raw) {
    try {
      const u = new URL(raw);
      return u.protocol === "http:" || u.protocol === "https:";
    } catch (_) {
      return false;
    }
  }

  async function api(path, opts) {
    const headers = Object.assign({}, (opts && opts.headers) || {});
    if (opts && opts.body && !headers["Content-Type"]) {
      headers["Content-Type"] = "application/json";
    }
    const res = await fetch(path, Object.assign({ credentials: "same-origin" }, opts, { headers }));
    let data = null;
    const ctype = res.headers.get("content-type") || "";
    if (ctype.indexOf("application/json") !== -1) {
      try {
        data = await res.json();
      } catch (_) {
        data = null;
      }
    }
    if (!res.ok) {
      const msg = (data && (data.error || data.message)) || ("HTTP " + res.status);
      const err = new Error(msg);
      err.status = res.status;
      throw err;
    }
    return data;
  }

  function setMode(mode) {
    fetch("/api/mode", {
      method: "POST",
      credentials: "same-origin",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ mode }),
      keepalive: true
    }).catch(() => {});
    const badge = document.getElementById("mode-badge");
    if (badge) badge.textContent = mode === "ui" ? "UI Mode" : "Pointer Mode";
  }

  function bindConfirmedAction(btn, confirmLabel, onConfirm) {
    if (!btn) return;
    const origText = btn.textContent;
    let armed = false;
    let timer = null;

    const reset = () => {
      armed = false;
      btn.textContent = origText;
      if (timer) {
        clearTimeout(timer);
        timer = null;
      }
    };

    btn.addEventListener("blur", reset);
    btn.addEventListener("click", () => {
      if (!armed) {
        armed = true;
        btn.textContent = confirmLabel;
        timer = setTimeout(reset, 5000);
      } else {
        reset();
        onConfirm();
      }
    });
  }

  /* Auto-switch pitvd between UI mode (launcher/overlay focused) and Pointer mode */
  window.addEventListener("focus", () => setMode("ui"));
  window.addEventListener("pageshow", () => setMode("ui"));
  window.addEventListener("blur", () => setMode("pointer"));
  window.addEventListener("pagehide", () => setMode("pointer"));
  document.addEventListener("visibilitychange", () => {
    if (document.hidden) {
      setMode("pointer");
    } else {
      setMode("ui");
      refreshStatus();
    }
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
        reportOverlayState(false);
        setMode("pointer");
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
    el.textContent = d.toLocaleTimeString([], { hour: "numeric", minute: "2-digit" });
  }
  updateClock();
  setInterval(updateClock, 15000);

  let currentVol = 100;
  let lastAlertSource = "";
  function showAlert(msg, actionLabel, onAction, source) {
    const banner = document.getElementById("global-alert");
    const txt = document.getElementById("global-alert-text");
    const btn = document.getElementById("global-alert-action");
    if (!banner || !txt || !btn) return;
    if (!msg) {
      if (!source || source === lastAlertSource) {
        banner.hidden = true;
        lastAlertSource = "";
      }
      return;
    }
    lastAlertSource = source || "general";
    txt.textContent = msg;
    btn.textContent = actionLabel || "Diagnostics";
    btn.onclick = onAction || (() => openSettingsTab("diagnostics"));
    banner.hidden = false;
  }

  async function refreshStatus() {
    if (document.hidden) return;
    try {
      const s = await api("/api/status");
      if (!s || typeof s !== "object") return;
      showAlert("", null, null, "api");
      currentVol = typeof s.volume === "number" ? s.volume : 100;
      const tempStr = typeof s.temp_c === "number" ? s.temp_c.toFixed(0) + "°C" : "--°C";
      const net = document.getElementById("status-net");
      const vol = document.getElementById("status-vol");
      const tmp = document.getElementById("status-temp");
      const ovSt = document.getElementById("ov-status");
      const ovVol = document.getElementById("ov-vol-val");
      const setVol = document.getElementById("audio-vol-label");

      if (net) net.textContent = s.network || "Offline";
      if (vol) vol.textContent = s.muted ? "Muted" : "Vol " + currentVol + "%";
      if (tmp) tmp.textContent = tempStr;
      if (ovSt) ovSt.textContent = tempStr + " • " + (s.network || "Offline");
      if (ovVol) ovVol.textContent = s.muted ? "Muted" : currentVol + "%";
      if (setVol) setVol.textContent = s.muted ? "Muted" : currentVol + "%";
    } catch (err) {
      const net = document.getElementById("status-net");
      if (net) net.textContent = "API Error";
      if (PAGE === "launcher") {
        if (err.status === 401) {
          showAlert("Local API session expired (HTTP 401). Press Restart Brave or reboot Pi to refresh session cookie.", "Diagnostics", () => openSettingsTab("diagnostics"), "api");
        } else {
          showAlert("Unable to reach pitv-ctl (" + err.message + "). Run 'sudo pitv-doctor' over SSH.", "Diagnostics", () => openSettingsTab("diagnostics"), "api");
        }
      }
    }
  }

  function reportOverlayState(isOpen) {
    fetch("/api/overlay/state", {
      method: "POST",
      credentials: "same-origin",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ open: isOpen }),
      keepalive: true
    }).catch(() => {});
  }

  /* ==================== OVERLAY PAGE ==================== */
  if (PAGE === "overlay") {
    setMode("ui");
    reportOverlayState(true);
    refreshStatus();

    const closeOv = () => {
      reportOverlayState(false);
      setMode("pointer");
      window.close();
    };
    window.addEventListener("pagehide", () => reportOverlayState(false));

    setInterval(async () => {
      try {
        const res = await api("/api/overlay/poll");
        if (res && res.close) {
          closeOv();
        } else if (res && res.focus_power) {
          window.focus();
          document.getElementById("ov-reboot").focus();
        }
      } catch (_) {}
    }, 350);

    document.getElementById("ov-close").onclick = closeOv;
    document.getElementById("ov-vol-down").onclick = async () => {
      try {
        await api("/api/audio", { method: "POST", body: JSON.stringify({ volume: Math.max(0, currentVol - 5) }) });
        refreshStatus();
      } catch (_) {}
    };
    document.getElementById("ov-vol-up").onclick = async () => {
      try {
        await api("/api/audio", { method: "POST", body: JSON.stringify({ volume: Math.min(100, currentVol + 5) }) });
        refreshStatus();
      } catch (_) {}
    };
    document.getElementById("ov-vol-mute").onclick = async () => {
      try {
        await api("/api/audio", { method: "POST", body: JSON.stringify({ mute: "toggle" }) });
        refreshStatus();
      } catch (_) {}
    };
    document.getElementById("ov-osk").onclick = () => api("/api/osk", { method: "POST" }).catch(() => {});
    document.getElementById("ov-mode").onclick = () => api("/api/mode", { method: "POST", body: JSON.stringify({ mode: "toggle" }) }).catch(() => {});
    document.getElementById("ov-pair").onclick = () => {
      window.open("/#bluetooth", "pitv_launcher");
      closeOv();
    };
    document.getElementById("ov-home").onclick = () => {
      window.open("/", "pitv_launcher");
      closeOv();
    };
    document.getElementById("ov-ext").onclick = async () => {
      try {
        await api("/api/open", { method: "POST", body: JSON.stringify({ url: "brave://extensions" }) });
      } catch (_) {}
      closeOv();
    };
    document.getElementById("ov-settings").onclick = () => {
      window.open("/#settings", "pitv_launcher");
      closeOv();
    };
    bindConfirmedAction(document.getElementById("ov-reboot"), "Confirm Reboot?", () => {
      api("/api/power", { method: "POST", body: JSON.stringify({ action: "reboot" }) }).catch(() => {});
    });
    bindConfirmedAction(document.getElementById("ov-shutdown"), "Confirm Power Off?", () => {
      api("/api/power", { method: "POST", body: JSON.stringify({ action: "shutdown" }) }).catch(() => {});
    });

    if (window.location.hash === "#power") {
      document.getElementById("ov-reboot").focus();
    } else {
      document.getElementById("ov-home").focus();
    }
    return;
  }

  /* ==================== LAUNCHER PAGE ==================== */
  let tiles = [];
  let pairPollTimer = null;

  function updateSpotlight(opts) {
    const badge = document.getElementById("spot-badge");
    const glow = document.getElementById("spot-glow");
    const title = document.getElementById("spot-title");
    const sub = document.getElementById("spot-sub");
    const cta = document.getElementById("spot-cta");
    if (!badge || !title) return;

    const color = opts.color || "#7c3aed";
    badge.textContent = opts.badge || "TV";
    badge.style.background = color;
    if (glow) glow.style.background = color;
    title.textContent = opts.title || "PiTV";
    if (sub) sub.textContent = opts.sub || "";
    if (cta) cta.textContent = opts.cta || "Press A to Launch";
  }

  function wireSpotlight(el, opts) {
    el.addEventListener("focus", () => updateSpotlight(opts));
    el.addEventListener("mouseenter", () => updateSpotlight(opts));
  }

  function setActiveSidebar(id) {
    document.querySelectorAll(".side-btn").forEach((b) => {
      b.classList.toggle("active", b.dataset.side === id);
    });
  }

  async function loadTiles() {
    try {
      const data = await api("/tiles.json", { cache: "no-store" });
      tiles = Array.isArray(data) ? data.filter((t) => t && isSafeHttpUrl(t.url)) : [];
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
      if (!t || !isSafeHttpUrl(t.url)) return;
      const bg = t.color || "#7c3aed";
      const label = t.badge || (t.name || "?").slice(0, 2).toUpperCase();
      const btn = document.createElement("button");
      btn.className = "tile focusable";
      btn.style.background = "linear-gradient(145deg, " + bg + " 0%, #160a33 155%)";

      const badge = document.createElement("span");
      badge.className = "tile-badge";
      badge.textContent = label;

      const title = document.createElement("div");
      title.className = "tile-title";
      title.textContent = t.name;

      btn.append(badge, title);
      wireSpotlight(btn, {
        title: t.name,
        badge: label,
        color: bg,
        sub: t.url,
        cta: "Press A to Launch"
      });
      btn.onclick = () => {
        setMode("pointer");
        window.location.href = t.url;
      };
      grid.appendChild(btn);
    });

    /* Built-in Settings tile */
    const setTile = document.createElement("button");
    setTile.className = "tile focusable";
    setTile.style.background = "linear-gradient(145deg, #4c1d95 0%, #1e1b4b 100%)";
    const sBadge = document.createElement("span");
    sBadge.className = "tile-badge";
    sBadge.textContent = "SET";
    const sTitle = document.createElement("div");
    sTitle.className = "tile-title";
    sTitle.textContent = "Settings";
    setTile.append(sBadge, sTitle);
    wireSpotlight(setTile, {
      title: "Settings & Controller",
      badge: "SET",
      color: "#6d28d9",
      sub: "Xbox pairing guide, Wi-Fi, HDMI Audio, Display, Apps & Diagnostics",
      cta: "Press A to Open Settings"
    });
    setTile.onclick = () => openSettingsTab("bluetooth");
    grid.appendChild(setTile);

    const first = grid.querySelector(".tile");
    if (first && document.getElementById("view-settings").hidden) {
      first.focus();
    }
  }

  /* Wire Quick Action cards to spotlight */
  document.querySelectorAll(".pick-card").forEach((el) => {
    wireSpotlight(el, {
      title: el.dataset.spotTitle,
      badge: el.dataset.spotBadge,
      color: el.dataset.spotColor,
      sub: el.dataset.spotSub,
      cta: el.dataset.spotCta
    });
  });
  document.getElementById("qa-pair").onclick = () => openSettingsTab("bluetooth");
  document.getElementById("qa-osk").onclick = () => api("/api/osk", { method: "POST" }).catch(() => {});
  document.getElementById("qa-ext").onclick = () => {
    setMode("pointer");
    api("/api/open", { method: "POST", body: JSON.stringify({ url: "brave://extensions" }) }).catch(() => {});
  };

  /* Sidebar icons */
  document.querySelectorAll(".side-btn").forEach((btn) => {
    btn.onclick = () => {
      const s = btn.dataset.side;
      if (s === "home") showHome();
      else if (s === "controller") openSettingsTab("bluetooth");
      else if (s === "tiles") openSettingsTab("tiles");
      else if (s === "audio") openSettingsTab("audio");
      else if (s === "wifi") openSettingsTab("wifi");
      else openSettingsTab("diagnostics");
    };
  });

  function loadActiveTab() {
    const active = document.querySelector(".tab-btn.active");
    const tab = active ? active.dataset.tab : "bluetooth";
    if (tab === "wifi") loadWifi();
    else if (tab === "bluetooth") { loadBluetooth(); pollPairStatusOnce(); }
    else if (tab === "audio") loadAudio();
    else if (tab === "display") loadDisplay();
    else if (tab === "tiles") renderTilesEditor();
    else if (tab === "diagnostics") loadDiagnostics();
  }

  function showHome() {
    stopPairPolling();
    document.getElementById("view-settings").hidden = true;
    document.getElementById("view-home").hidden = false;
    document.getElementById("page-title").textContent = "Home";
    setActiveSidebar("home");
    const first = document.querySelector("#tiles-grid .tile");
    if (first) first.focus();
  }

  function openSettingsTab(tab) {
    document.getElementById("view-home").hidden = true;
    document.getElementById("view-settings").hidden = false;
    document.getElementById("page-title").textContent = tab === "bluetooth" ? "Controller" : "Settings";
    setActiveSidebar(tab === "bluetooth" ? "controller" : (tab === "wifi" ? "wifi" : (tab === "audio" ? "audio" : (tab === "tiles" ? "tiles" : "settings"))));

    document.querySelectorAll(".tab-btn").forEach((b) => b.classList.toggle("active", b.dataset.tab === tab));
    document.querySelectorAll(".panel").forEach((p) => { p.hidden = (p.id !== "panel-" + tab); });

    const activeBtn = document.querySelector(".tab-btn.active");
    if (activeBtn) activeBtn.focus();
    loadActiveTab();
  }

  document.getElementById("btn-back-home").onclick = showHome;
  document.querySelectorAll(".tab-btn").forEach((btn) => {
    btn.onclick = () => openSettingsTab(btn.dataset.tab);
  });

  /* ==================== DIAGNOSTICS ==================== */
  async function loadDiagnostics() {
    const list = document.getElementById("diag-list");
    const ctrlPill = document.getElementById("status-ctrl");
    const spotDot = document.getElementById("spot-health-dot");
    const spotText = document.getElementById("spot-health-text");

    try {
      const d = await api("/api/diagnostics");
      const pitvdOk = d.pitvd_state === "active" && d.pitvd_sock_ok && d.uinput_exists;
      const btOk = d.bt_powered && !d.bt_blocked;

      if (ctrlPill) {
        if (d.bt_connected_count > 0) {
          ctrlPill.textContent = "Controller: " + d.bt_connected_count + " connected";
          ctrlPill.className = "pill pill-ok";
        } else {
          ctrlPill.textContent = "Controller: Not paired";
          ctrlPill.className = "pill pill-warn";
        }
      }

      if (spotDot && spotText) {
        if (!pitvdOk) {
          spotDot.className = "health-dot err";
          spotText.textContent = "Mouse/controller daemon issue (" + d.pitvd_state + ")";
        } else if (d.bt_connected_count === 0) {
          spotDot.className = "health-dot warn";
          spotText.textContent = "System OK • No Bluetooth controller connected";
        } else {
          spotDot.className = "health-dot ok";
          spotText.textContent = "All systems OK • " + d.bt_connected_count + " BT device(s)";
        }
      }

      if (!pitvdOk) {
        showAlert(
          "Virtual mouse/controller service (pitvd) is '" + d.pitvd_state + "' (/dev/uinput=" + (d.uinput_exists ? d.uinput_mode : "missing") + "). Run 'sudo pitv-doctor' or re-run 'sudo ./install.sh'.",
          "Open Diagnostics",
          () => openSettingsTab("diagnostics"),
          "pitvd"
        );
      } else {
        showAlert("", null, null, "pitvd");
      }

      if (list) {
        const rows = [
          { ok: d.pitvd_state === "active", title: "Controller Daemon (pitvd)", val: d.pitvd_state },
          { ok: d.pitvd_sock_ok, title: "Mode Control Socket (/run/pitv/pitvd.sock)", val: d.pitvd_sock_ok ? "Present" : "Missing" },
          { ok: d.uinput_exists, title: "Virtual Mouse/Keyboard (/dev/uinput)", val: d.uinput_exists ? "Mode " + d.uinput_mode : "Missing (modprobe uinput)" },
          { ok: btOk, title: "Bluetooth Radio", val: d.bt_blocked ? "Soft/Hard BLOCKED (rfkill)" : (d.bt_powered ? "Powered ON" : "Powered OFF") },
          { ok: d.bt_connected_count > 0, title: "Connected Bluetooth Devices", val: String(d.bt_connected_count) },
          { ok: Boolean(d.wayland_display), title: "Wayland Display (labwc)", val: d.wayland_display || "Not detected" }
        ];
        list.innerHTML = "";
        rows.forEach((r) => {
          const row = document.createElement("div");
          row.className = "list-row " + (r.ok ? "diag-ok" : "diag-fail");
          const left = document.createElement("strong");
          left.textContent = (r.ok ? "✓ " : "✗ ") + r.title;
          const right = document.createElement("span");
          right.textContent = r.val;
          row.append(left, right);
          list.appendChild(row);
        });
      }
    } catch (e) {
      if (spotDot && spotText) {
        spotDot.className = "health-dot err";
        spotText.textContent = "Diagnostics unavailable (" + e.message + ")";
      }
    }
  }
  document.getElementById("btn-diag-refresh").onclick = loadDiagnostics;

  /* ==================== BLUETOOTH & LIVE PAIRING PROGRESS ==================== */
  function stopPairPolling() {
    if (pairPollTimer) {
      clearInterval(pairPollTimer);
      pairPollTimer = null;
    }
  }

  function renderPairStatus(st) {
    const box = document.getElementById("bt-progress-box");
    const step = document.getElementById("bt-progress-step");
    const pctEl = document.getElementById("bt-progress-pct");
    const fill = document.getElementById("bt-progress-fill");
    const detail = document.getElementById("bt-progress-detail");
    if (!box || !st || st.state === "idle") return false;

    box.hidden = false;
    step.textContent = st.step || st.state;
    detail.textContent = st.detail || (st.mac ? "MAC: " + st.mac : "");

    let pct = 10;
    if (st.state === "starting") pct = 12;
    else if (st.state === "scanning") pct = Math.min(72, 15 + ((st.elapsed || 0) * 3));
    else if (st.state === "pairing") pct = 80;
    else if (st.state === "trusting") pct = 88;
    else if (st.state === "connecting") pct = 95;
    else if (st.state === "connected") pct = 100;
    else if (st.state === "error") pct = 100;

    fill.style.width = pct + "%";
    fill.style.background = st.state === "error"
      ? "#ef4444"
      : (st.state === "connected" ? "#22c55e" : "linear-gradient(90deg, #a855f7, #ec4899, #f59e0b)");
    pctEl.textContent = st.state.toUpperCase();

    return st.state === "connected" || st.state === "error";
  }

  async function pollPairStatusOnce() {
    try {
      const st = await api("/api/bluetooth/pair-status");
      const done = renderPairStatus(st);
      if (done) {
        stopPairPolling();
        loadBluetooth();
        loadDiagnostics();
      }
      return done;
    } catch (_) {
      return false;
    }
  }

  async function loadBluetooth() {
    const list = document.getElementById("bt-list");
    const msg = document.getElementById("bt-msg");
    try {
      const devs = await api("/api/bluetooth");
      list.innerHTML = "";
      if (!Array.isArray(devs) || !devs.length) {
        list.innerHTML = "<div class='hint'>No paired Bluetooth devices yet. Follow steps 1–4 above!</div>";
        return;
      }
      devs.forEach((d) => {
        const row = document.createElement("div");
        row.className = "list-row";
        const label = document.createElement("div");
        label.textContent = (d.connected ? "● " : "") + d.name + " [" + d.mac + "]";
        const btns = document.createElement("div");
        btns.className = "btn-row";

        const act = document.createElement("button");
        act.className = "btn btn-sm focusable";
        act.textContent = d.connected ? "Disconnect" : "Connect";
        act.onclick = async () => {
          try {
            await api("/api/bluetooth/pair", {
              method: "POST",
              body: JSON.stringify({ action: d.connected ? "disconnect" : "connect", mac: d.mac })
            });
            loadBluetooth();
            loadDiagnostics();
          } catch (e) {
            msg.textContent = "Bluetooth error: " + e.message;
          }
        };

        const rem = document.createElement("button");
        rem.className = "btn btn-sm btn-danger focusable";
        rem.textContent = "Forget";
        rem.onclick = async () => {
          try {
            await api("/api/bluetooth/pair", {
              method: "POST",
              body: JSON.stringify({ action: "remove", mac: d.mac })
            });
            loadBluetooth();
            loadDiagnostics();
          } catch (e) {
            msg.textContent = "Bluetooth error: " + e.message;
          }
        };
        btns.append(act, rem);
        row.append(label, btns);
        list.appendChild(row);
      });
    } catch (e) {
      list.innerHTML = "";
      msg.textContent = "Failed to load Bluetooth: " + e.message;
    }
  }
  document.getElementById("btn-bt-refresh").onclick = loadBluetooth;
  document.getElementById("btn-bt-xbox").onclick = async () => {
    const msg = document.getElementById("bt-msg");
    msg.textContent = "";
    try {
      await api("/api/bluetooth/pair", {
        method: "POST",
        body: JSON.stringify({ action: "pair_xbox" })
      });
      renderPairStatus({
        state: "starting",
        step: "Starting Bluetooth scan...",
        detail: "Hold the small Pair button on TOP of your Xbox controller until the logo flashes FAST.",
        elapsed: 0
      });
      stopPairPolling();
      pairPollTimer = setInterval(pollPairStatusOnce, 1000);
    } catch (e) {
      msg.textContent = "Pairing failed: " + e.message;
    }
  };

  /* ==================== WI-FI ==================== */
  let selectedSsid = "";
  async function loadWifi() {
    const list = document.getElementById("wifi-list");
    const msg = document.getElementById("wifi-msg");
    list.innerHTML = "<div class='hint'>Scanning...</div>";
    try {
      const nets = await api("/api/wifi");
      list.innerHTML = "";
      if (!Array.isArray(nets) || !nets.length) {
        list.innerHTML = "<div class='hint'>No Wi-Fi networks found.</div>";
        return;
      }
      nets.forEach((n) => {
        const row = document.createElement("div");
        row.className = "list-row";
        const info = document.createElement("div");
        info.textContent = (n.active ? "● " : "") + n.ssid + " (" + n.signal + "% • " + (n.security || "Open") + ")";
        const btn = document.createElement("button");
        btn.className = "btn btn-sm focusable";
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
    } catch (e) {
      list.innerHTML = "";
      msg.textContent = "Failed to load Wi-Fi: " + e.message;
    }
  }
  document.getElementById("btn-wifi-scan").onclick = loadWifi;
  document.getElementById("btn-wifi-cancel").onclick = () => {
    document.getElementById("wifi-form").hidden = true;
  };
  document.getElementById("btn-wifi-connect").onclick = async () => {
    const msg = document.getElementById("wifi-msg");
    msg.textContent = "Connecting...";
    try {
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
    } catch (e) {
      msg.textContent = "Connection failed: " + e.message;
    }
  };

  /* ==================== AUDIO ==================== */
  async function loadAudio() {
    const list = document.getElementById("audio-sinks");
    try {
      const a = await api("/api/audio");
      currentVol = typeof a.volume === "number" ? a.volume : 100;
      document.getElementById("audio-vol-label").textContent = a.muted ? "Muted" : currentVol + "%";
      list.innerHTML = "";
      (a.sinks || []).forEach((s) => {
        const row = document.createElement("div");
        row.className = "list-row";
        const label = document.createElement("div");
        label.textContent = (s.default ? "● " : "") + s.name;
        const btn = document.createElement("button");
        btn.className = "btn btn-sm focusable";
        btn.textContent = s.default ? "Active" : "Use Output";
        btn.onclick = async () => {
          try {
            await api("/api/audio", { method: "POST", body: JSON.stringify({ sink: s.id }) });
            loadAudio();
          } catch (_) {}
        };
        row.append(label, btn);
        list.appendChild(row);
      });
    } catch (e) {
      list.innerHTML = "<div class='hint'>Audio error: " + e.message + "</div>";
    }
  }
  document.getElementById("btn-vol-down").onclick = async () => {
    try {
      await api("/api/audio", { method: "POST", body: JSON.stringify({ volume: Math.max(0, currentVol - 5) }) });
      loadAudio();
      refreshStatus();
    } catch (_) {}
  };
  document.getElementById("btn-vol-up").onclick = async () => {
    try {
      await api("/api/audio", { method: "POST", body: JSON.stringify({ volume: Math.min(100, currentVol + 5) }) });
      loadAudio();
      refreshStatus();
    } catch (_) {}
  };
  document.getElementById("btn-audio-mute").onclick = async () => {
    try {
      await api("/api/audio", { method: "POST", body: JSON.stringify({ mute: "toggle" }) });
      loadAudio();
      refreshStatus();
    } catch (_) {}
  };

  /* ==================== DISPLAY ==================== */
  async function loadDisplay() {
    const outLabel = document.getElementById("display-output-name");
    const list = document.getElementById("display-modes");
    try {
      const d = await api("/api/display");
      outLabel.textContent = d.output ? "Output: " + d.output : "No Wayland output detected";
      list.innerHTML = "";
      (d.modes || []).forEach((m) => {
        const row = document.createElement("div");
        row.className = "list-row";
        const label = document.createElement("div");
        label.textContent = (m.current ? "● " : "") + m.mode;
        const btn = document.createElement("button");
        btn.className = "btn btn-sm focusable";
        btn.textContent = m.current ? "Current" : "Apply";
        btn.onclick = async () => {
          try {
            await api("/api/display", {
              method: "POST",
              body: JSON.stringify({ output: d.output, mode: m.mode })
            });
            loadDisplay();
          } catch (e) {
            outLabel.textContent = "Display apply failed: " + e.message;
          }
        };
        row.append(label, btn);
        list.appendChild(row);
      });
    } catch (e) {
      outLabel.textContent = "Display query error: " + e.message;
    }
  }
  document.getElementById("btn-display-refresh").onclick = loadDisplay;

  /* ==================== TILES EDITOR ==================== */
  async function saveTiles(candidateTiles) {
    const msg = document.getElementById("tiles-edit-msg");
    try {
      const r = await api("/api/tiles", { method: "POST", body: JSON.stringify(candidateTiles) });
      if (!r || !r.ok) {
        msg.textContent = "Save failed";
        return false;
      }
      tiles = candidateTiles;
      msg.textContent = "Saved tiles.json";
      renderTiles();
      renderTilesEditor();
      return true;
    } catch (e) {
      msg.textContent = "Save failed: " + e.message;
      return false;
    }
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
      del.className = "btn btn-sm btn-danger focusable";
      del.textContent = "Remove";
      del.onclick = () => {
        const next = tiles.slice();
        next.splice(idx, 1);
        saveTiles(next);
      };
      row.append(info, del);
      list.appendChild(row);
    });
  }

  document.getElementById("btn-tile-add").onclick = async () => {
    const msg = document.getElementById("tiles-edit-msg");
    const name = document.getElementById("tile-new-name").value.trim();
    const url = document.getElementById("tile-new-url").value.trim();
    const badge = document.getElementById("tile-new-badge").value.trim() || name.slice(0, 2).toUpperCase();
    if (!name || !url) {
      msg.textContent = "Name and URL are required.";
      return;
    }
    if (!isSafeHttpUrl(url)) {
      msg.textContent = "URL must start with http:// or https://";
      return;
    }
    const next = tiles.concat([{ name, url, badge, color: "#7c3aed" }]);
    if (await saveTiles(next)) {
      document.getElementById("tile-new-name").value = "";
      document.getElementById("tile-new-url").value = "";
      document.getElementById("tile-new-badge").value = "";
    }
  };

  /* ==================== SYSTEM ACTIONS ==================== */
  document.querySelectorAll("[data-nav-url]").forEach((btn) => {
    btn.onclick = async () => {
      const msg = document.getElementById("sys-msg");
      try {
        setMode("pointer");
        await api("/api/open", {
          method: "POST",
          body: JSON.stringify({ url: btn.dataset.navUrl })
        });
      } catch (e) {
        msg.textContent = "Failed to open page: " + e.message;
      }
    };
  });
  document.getElementById("btn-restart-brave").onclick = () =>
    api("/api/power", { method: "POST", body: JSON.stringify({ action: "restart-brave" }) }).catch(() => {});
  document.getElementById("btn-sys-update").onclick = async () => {
    const msg = document.getElementById("sys-msg");
    msg.textContent = "Running system & Brave apt upgrade in background...";
    try {
      await api("/api/power", { method: "POST", body: JSON.stringify({ action: "update" }) });
    } catch (e) {
      msg.textContent = "Update failed: " + e.message;
    }
  };
  bindConfirmedAction(document.getElementById("btn-sys-reboot"), "Confirm Reboot?", () => {
    api("/api/power", { method: "POST", body: JSON.stringify({ action: "reboot" }) }).catch(() => {});
  });
  bindConfirmedAction(document.getElementById("btn-sys-shutdown"), "Confirm Power Off?", () => {
    api("/api/power", { method: "POST", body: JSON.stringify({ action: "shutdown" }) }).catch(() => {});
  });

  /* Boot init */
  setMode("ui");
  refreshStatus();
  loadDiagnostics();
  setInterval(refreshStatus, 10000);
  loadTiles().then(() => {
    if (window.location.hash === "#settings") {
      openSettingsTab("wifi");
    } else if (window.location.hash === "#bluetooth") {
      openSettingsTab("bluetooth");
    }
  });
})();
