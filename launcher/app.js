(function () {
  "use strict";

  const PAGE = document.body.dataset.page || "launcher";
  if (PAGE === "launcher") {
    /* Give the primary launcher tab a stable name so overlay Home/Settings
     * reuse this tab instead of spawning duplicate blank/home tabs. */
    window.name = "pitv_launcher";
  }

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

  function escSvg(s) {
    return String(s || "")
      .replace(/&/g, "&amp;")
      .replace(/</g, "&lt;")
      .replace(/>/g, "&gt;")
      .replace(/"/g, "&quot;");
  }

  /* Authentic Roku-TV-style inline SVG brand logos (zero external requests, instant 1080p crispness) */
  let svgSeq = 0;
  function buildAppTileSvg(t) {
    const key = ((t.name || "") + " " + (t.url || "")).toLowerCase();
    const gid = "pitvG" + (++svgSeq);

    if (key.indexOf("web browser") !== -1 || key.indexOf("google.com") !== -1) {
      return '<svg class="tile-art" viewBox="0 0 320 200" xmlns="http://www.w3.org/2000/svg">' +
        '<defs><linearGradient id="' + gid + '" x1="0" y1="0" x2="1" y2="1"><stop offset="0%" stop-color="#2563eb"/><stop offset="100%" stop-color="#1e1b4b"/></linearGradient></defs>' +
        '<rect width="320" height="200" fill="url(#' + gid + ')"/>' +
        '<circle cx="160" cy="82" r="42" fill="none" stroke="#ffffff" stroke-width="6"/>' +
        '<ellipse cx="160" cy="82" rx="19" ry="42" fill="none" stroke="#ffffff" stroke-width="4.5"/>' +
        '<path d="M120,69 H200 M120,95 H200" stroke="#ffffff" stroke-width="4.5"/>' +
        '<text x="160" y="164" text-anchor="middle" font-family="DejaVu Sans,Arial,sans-serif" font-weight="800" font-size="25" fill="#ffffff">Web Browser</text>' +
        '</svg>';
    }
    if (key.indexOf("youtube.com/tv") !== -1 || key.indexOf("youtube tv") !== -1) {
      return '<svg class="tile-art" viewBox="0 0 320 200" xmlns="http://www.w3.org/2000/svg">' +
        '<rect width="320" height="200" fill="#ffffff"/>' +
        '<rect x="28" y="66" width="84" height="58" rx="15" fill="#ff0000"/>' +
        '<polygon points="62,82 62,108 86,95" fill="#ffffff"/>' +
        '<text x="124" y="106" font-family="DejaVu Sans,Arial,sans-serif" font-weight="900" font-size="36" fill="#18181b" letter-spacing="-1.2">YouTube</text>' +
        '<rect x="242" y="116" width="44" height="22" rx="6" fill="#ff0000"/>' +
        '<text x="264" y="132" text-anchor="middle" font-family="DejaVu Sans,Arial,sans-serif" font-weight="900" font-size="14" fill="#ffffff">TV</text>' +
        '</svg>';
    }
    if (key.indexOf("youtube") !== -1) {
      return '<svg class="tile-art" viewBox="0 0 320 200" xmlns="http://www.w3.org/2000/svg">' +
        '<rect width="320" height="200" fill="#ff0000"/>' +
        '<rect x="104" y="46" width="112" height="76" rx="20" fill="#ffffff"/>' +
        '<polygon points="148,66 148,102 180,84" fill="#ff0000"/>' +
        '<text x="160" y="158" text-anchor="middle" font-family="DejaVu Sans,Arial,sans-serif" font-weight="900" font-size="30" fill="#ffffff" letter-spacing="-1">YouTube</text>' +
        '</svg>';
    }
    if (key.indexOf("netflix") !== -1) {
      return '<svg class="tile-art" viewBox="0 0 320 200" xmlns="http://www.w3.org/2000/svg">' +
        '<rect width="320" height="200" fill="#ffffff"/>' +
        '<text x="160" y="118" text-anchor="middle" font-family="DejaVu Sans,Arial Black,sans-serif" font-weight="900" font-size="54" fill="#e50914" letter-spacing="1.5">NETFLIX</text>' +
        '</svg>';
    }
    if (key.indexOf("prime") !== -1 || key.indexOf("amazon") !== -1) {
      return '<svg class="tile-art" viewBox="0 0 320 200" xmlns="http://www.w3.org/2000/svg">' +
        '<rect width="320" height="200" fill="#0089d1"/>' +
        '<text x="160" y="88" text-anchor="middle" font-family="DejaVu Sans,Arial,sans-serif" font-weight="900" font-size="44" fill="#ffffff" letter-spacing="-1">prime</text>' +
        '<text x="160" y="128" text-anchor="middle" font-family="DejaVu Sans,Arial,sans-serif" font-weight="700" font-size="34" fill="#ffffff" letter-spacing="-0.5">video</text>' +
        '<path d="M98,144 Q160,174 222,144" fill="none" stroke="#ffffff" stroke-width="6" stroke-linecap="round"/>' +
        '<path d="M210,140 L226,143 L218,157" fill="none" stroke="#ffffff" stroke-width="5.5" stroke-linecap="round" stroke-linejoin="round"/>' +
        '</svg>';
    }
    if (key.indexOf("twitch") !== -1) {
      return '<svg class="tile-art" viewBox="0 0 320 200" xmlns="http://www.w3.org/2000/svg">' +
        '<rect width="320" height="200" fill="#9146ff"/>' +
        '<path d="M122,42 L106,58 V136 H134 V156 L154,136 H178 L214,100 V42 Z" fill="#ffffff"/>' +
        '<path d="M128,50 H206 V96 L186,116 H158 L142,132 V116 H128 Z" fill="#9146ff"/>' +
        '<rect x="150" y="68" width="11" height="29" fill="#ffffff"/>' +
        '<rect x="178" y="68" width="11" height="29" fill="#ffffff"/>' +
        '<text x="160" y="182" text-anchor="middle" font-family="DejaVu Sans,Arial,sans-serif" font-weight="900" font-size="24" fill="#ffffff">twitch</text>' +
        '</svg>';
    }
    if (key.indexOf("plex") !== -1) {
      return '<svg class="tile-art" viewBox="0 0 320 200" xmlns="http://www.w3.org/2000/svg">' +
        '<rect width="320" height="200" fill="#1c1c1e"/>' +
        '<text x="136" y="119" text-anchor="middle" font-family="DejaVu Sans,Arial,sans-serif" font-weight="900" font-size="56" fill="#ffffff" letter-spacing="-2">plex</text>' +
        '<polygon points="204,74 226,74 252,100 226,126 204,126 230,100" fill="#e5a00d"/>' +
        '</svg>';
    }
    if (key.indexOf("jellyfin") !== -1) {
      return '<svg class="tile-art" viewBox="0 0 320 200" xmlns="http://www.w3.org/2000/svg">' +
        '<defs><linearGradient id="' + gid + '" x1="0" y1="0" x2="1" y2="1"><stop offset="0%" stop-color="#aa5cc3"/><stop offset="100%" stop-color="#00a4dc"/></linearGradient></defs>' +
        '<rect width="320" height="200" fill="#0b1026"/>' +
        '<path d="M160,36 C132,36 96,104 108,128 C119,150 201,150 212,128 C224,104 188,36 160,36 Z" fill="url(#' + gid + ')"/>' +
        '<path d="M160,68 C144,68 128,105 135,118 C141,128 179,128 185,118 C192,105 176,68 160,68 Z" fill="#0b1026"/>' +
        '<path d="M160,82 C151,82 142,102 146,110 C149,115 171,115 174,110 C178,102 169,82 160,82 Z" fill="url(#' + gid + ')"/>' +
        '<text x="160" y="176" text-anchor="middle" font-family="DejaVu Sans,Arial,sans-serif" font-weight="700" font-size="25" fill="#e2e8f0">Jellyfin</text>' +
        '</svg>';
    }
    if (key.indexOf("spotify") !== -1) {
      return '<svg class="tile-art" viewBox="0 0 320 200" xmlns="http://www.w3.org/2000/svg">' +
        '<rect width="320" height="200" fill="#121212"/>' +
        '<circle cx="160" cy="84" r="46" fill="#1db954"/>' +
        '<path d="M134,70 Q162,60 188,73" fill="none" stroke="#121212" stroke-width="8" stroke-linecap="round"/>' +
        '<path d="M138,87 Q161,79 183,90" fill="none" stroke="#121212" stroke-width="6.5" stroke-linecap="round"/>' +
        '<path d="M142,103 Q160,97 177,106" fill="none" stroke="#121212" stroke-width="5.5" stroke-linecap="round"/>' +
        '<text x="160" y="166" text-anchor="middle" font-family="DejaVu Sans,Arial,sans-serif" font-weight="800" font-size="28" fill="#ffffff" letter-spacing="-0.5">Spotify</text>' +
        '</svg>';
    }
    if (key.indexOf("disney") !== -1) {
      return '<svg class="tile-art" viewBox="0 0 320 200" xmlns="http://www.w3.org/2000/svg">' +
        '<defs><linearGradient id="' + gid + '" x1="0" y1="0" x2="0" y2="1"><stop offset="0%" stop-color="#041533"/><stop offset="100%" stop-color="#0a5b73"/></linearGradient></defs>' +
        '<rect width="320" height="200" fill="url(#' + gid + ')"/>' +
        '<path d="M68,94 Q158,18 238,76" fill="none" stroke="#67e8f9" stroke-width="5" stroke-linecap="round"/>' +
        '<text x="158" y="132" text-anchor="middle" font-family="DejaVu Sans,Georgia,serif" font-weight="900" font-size="44" fill="#ffffff">Disney+</text>' +
        '</svg>';
    }
    if (key.indexOf("hulu") !== -1) {
      return '<svg class="tile-art" viewBox="0 0 320 200" xmlns="http://www.w3.org/2000/svg">' +
        '<rect width="320" height="200" fill="#0b0e12"/>' +
        '<text x="160" y="122" text-anchor="middle" font-family="DejaVu Sans,Arial Black,sans-serif" font-weight="900" font-size="68" fill="#1ce783" letter-spacing="-2">hulu</text>' +
        '</svg>';
    }
    if (key.indexOf("apple") !== -1) {
      return '<svg class="tile-art" viewBox="0 0 320 200" xmlns="http://www.w3.org/2000/svg">' +
        '<rect width="320" height="200" fill="#000000"/>' +
        '<text x="160" y="118" text-anchor="middle" font-family="DejaVu Sans,Arial,sans-serif" font-weight="800" font-size="50" fill="#ffffff" letter-spacing="-1.5">Apple TV</text>' +
        '</svg>';
    }
    if (key.indexOf("paramount") !== -1) {
      return '<svg class="tile-art" viewBox="0 0 320 200" xmlns="http://www.w3.org/2000/svg">' +
        '<rect width="320" height="200" fill="#0064ff"/>' +
        '<polygon points="160,38 110,122 210,122" fill="none" stroke="#ffffff" stroke-width="5"/>' +
        '<text x="160" y="164" text-anchor="middle" font-family="DejaVu Sans,Arial,sans-serif" font-weight="800" font-size="28" fill="#ffffff">Paramount+</text>' +
        '</svg>';
    }
    if (key.indexOf("espn") !== -1) {
      return '<svg class="tile-art" viewBox="0 0 320 200" xmlns="http://www.w3.org/2000/svg">' +
        '<rect width="320" height="200" fill="#ffffff"/>' +
        '<text x="160" y="122" text-anchor="middle" font-family="DejaVu Sans,Arial Black,sans-serif" font-style="italic" font-weight="900" font-size="66" fill="#d00000" letter-spacing="-2">ESPN</text>' +
        '</svg>';
    }
    if (key.indexOf("max.com") !== -1 || key.indexOf("hbo") !== -1 || (t.name || "").toLowerCase() === "max") {
      return '<svg class="tile-art" viewBox="0 0 320 200" xmlns="http://www.w3.org/2000/svg">' +
        '<rect width="320" height="200" fill="#002be7"/>' +
        '<text x="160" y="124" text-anchor="middle" font-family="DejaVu Sans,Arial Black,sans-serif" font-weight="900" font-size="72" fill="#ffffff" letter-spacing="-2">max</text>' +
        '</svg>';
    }
    if (key.indexOf("crunchyroll") !== -1) {
      return '<svg class="tile-art" viewBox="0 0 320 200" xmlns="http://www.w3.org/2000/svg">' +
        '<rect width="320" height="200" fill="#f47521"/>' +
        '<circle cx="154" cy="92" r="40" fill="#ffffff"/>' +
        '<circle cx="164" cy="92" r="28" fill="#f47521"/>' +
        '<circle cx="174" cy="84" r="9" fill="#ffffff"/>' +
        '<text x="160" y="168" text-anchor="middle" font-family="DejaVu Sans,Arial,sans-serif" font-weight="800" font-size="24" fill="#ffffff">Crunchyroll</text>' +
        '</svg>';
    }
    if (key.indexOf("tubi") !== -1) {
      return '<svg class="tile-art" viewBox="0 0 320 200" xmlns="http://www.w3.org/2000/svg">' +
        '<rect width="320" height="200" fill="#4600b4"/>' +
        '<text x="160" y="122" text-anchor="middle" font-family="DejaVu Sans,Arial Black,sans-serif" font-weight="900" font-size="70" fill="#ffff13" letter-spacing="-2">tubi</text>' +
        '</svg>';
    }
    if (key.indexOf("pluto") !== -1) {
      return '<svg class="tile-art" viewBox="0 0 320 200" xmlns="http://www.w3.org/2000/svg">' +
        '<rect width="320" height="200" fill="#111111"/>' +
        '<text x="160" y="102" text-anchor="middle" font-family="DejaVu Sans,Arial Black,sans-serif" font-weight="900" font-size="48" fill="#fff200">pluto</text>' +
        '<rect x="128" y="114" width="64" height="24" rx="12" fill="#fff200"/>' +
        '<text x="160" y="132" text-anchor="middle" font-family="DejaVu Sans,Arial,sans-serif" font-weight="900" font-size="16" fill="#111111">TV</text>' +
        '</svg>';
    }
    if (key.indexOf("peacock") !== -1) {
      return '<svg class="tile-art" viewBox="0 0 320 200" xmlns="http://www.w3.org/2000/svg">' +
        '<rect width="320" height="200" fill="#000000"/>' +
        '<text x="136" y="114" text-anchor="middle" font-family="DejaVu Sans,Arial,sans-serif" font-weight="800" font-size="40" fill="#ffffff" letter-spacing="-1">peacock</text>' +
        '<circle cx="248" cy="64" r="6.5" fill="#f5c518"/>' +
        '<circle cx="248" cy="80" r="6.5" fill="#f47521"/>' +
        '<circle cx="248" cy="96" r="6.5" fill="#e50914"/>' +
        '<circle cx="248" cy="112" r="6.5" fill="#9146ff"/>' +
        '<circle cx="248" cy="128" r="6.5" fill="#0064ff"/>' +
        '<circle cx="248" cy="144" r="6.5" fill="#1ce783"/>' +
        '</svg>';
    }

    /* Clean branded fallback card for custom URLs */
    const bg = t.color || "#662d91";
    const nm = escSvg((t.name || "App").slice(0, 18));
    const badge = escSvg((t.badge || (t.name || "TV").slice(0, 2)).toUpperCase());
    return '<svg class="tile-art" viewBox="0 0 320 200" xmlns="http://www.w3.org/2000/svg">' +
      '<defs><linearGradient id="' + gid + '" x1="0" y1="0" x2="1" y2="1"><stop offset="0%" stop-color="' + escSvg(bg) + '"/><stop offset="100%" stop-color="#14071d"/></linearGradient></defs>' +
      '<rect width="320" height="200" fill="url(#' + gid + ')"/>' +
      '<rect x="120" y="34" width="80" height="62" rx="14" fill="rgba(255,255,255,0.18)" stroke="rgba(255,255,255,0.55)" stroke-width="3"/>' +
      '<text x="160" y="75" text-anchor="middle" font-family="DejaVu Sans,Arial,sans-serif" font-weight="900" font-size="30" fill="#ffffff">' + badge + '</text>' +
      '<text x="160" y="148" text-anchor="middle" font-family="DejaVu Sans,Arial,sans-serif" font-weight="800" font-size="26" fill="#ffffff">' + nm + '</text>' +
      '</svg>';
  }

  function utilityTileSvg(kind) {
    if (kind === "controller") {
      return '<svg class="tile-art" viewBox="0 0 320 200" xmlns="http://www.w3.org/2000/svg">' +
        '<rect width="320" height="200" fill="#3f1d2e"/>' +
        '<rect x="86" y="44" width="148" height="82" rx="41" fill="none" stroke="#ffffff" stroke-width="7"/>' +
        '<path d="M118,85 H146 M132,71 V99" stroke="#ffffff" stroke-width="7" stroke-linecap="round"/>' +
        '<circle cx="188" cy="76" r="6" fill="#ffffff"/><circle cx="204" cy="92" r="6" fill="#ffffff"/>' +
        '<text x="160" y="168" text-anchor="middle" font-family="DejaVu Sans,Arial,sans-serif" font-weight="700" font-size="22" fill="#f8e8ec">Pair Controller</text>' +
        '</svg>';
    }
    if (kind === "display") {
      return '<svg class="tile-art" viewBox="0 0 320 200" xmlns="http://www.w3.org/2000/svg">' +
        '<rect width="320" height="200" fill="#421d24"/>' +
        '<rect x="96" y="40" width="128" height="84" rx="10" fill="none" stroke="#ffffff" stroke-width="7"/>' +
        '<path d="M160,124 V142 M132,142 H188" stroke="#ffffff" stroke-width="7" stroke-linecap="round"/>' +
        '<text x="160" y="176" text-anchor="middle" font-family="DejaVu Sans,Arial,sans-serif" font-weight="700" font-size="22" fill="#f8e8ec">Display &amp; Audio</text>' +
        '</svg>';
    }
    const gid = "pitvSt" + (++svgSeq);
    return '<svg class="tile-art" viewBox="0 0 320 200" xmlns="http://www.w3.org/2000/svg">' +
      '<defs><linearGradient id="' + gid + '" x1="0" y1="0" x2="1" y2="1"><stop offset="0%" stop-color="#8b5cf6"/><stop offset="100%" stop-color="#4c1d95"/></linearGradient></defs>' +
      '<rect width="320" height="200" fill="url(#' + gid + ')"/>' +
      '<circle cx="160" cy="82" r="24" fill="none" stroke="#ffffff" stroke-width="8"/>' +
      '<path d="M160,40 V54 M160,110 V124 M118,82 H132 M188,82 H202 M130,52 L140,62 M180,102 L190,112 M190,52 L180,62 M140,102 L130,112" stroke="#ffffff" stroke-width="8" stroke-linecap="round"/>' +
      '<text x="160" y="168" text-anchor="middle" font-family="DejaVu Sans,Arial,sans-serif" font-weight="800" font-size="24" fill="#ffffff">Settings</text>' +
      '</svg>';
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
    const active = document.activeElement;
    const typing = active && (active.tagName === "INPUT" || active.tagName === "TEXTAREA");
    if (["ArrowUp", "ArrowDown", "ArrowLeft", "ArrowRight"].includes(ev.key)) {
      if (typing && (ev.key === "ArrowLeft" || ev.key === "ArrowRight")) {
        return;
      }
      ev.preventDefault();
      moveFocus(ev.key);
    } else if (ev.key === "Escape" || (ev.key === "Backspace" && !typing)) {
      if (PAGE === "overlay") {
        ev.preventDefault();
        reportOverlayState(false);
        setMode("pointer");
        window.close();
      } else {
        const settingsView = document.getElementById("view-settings");
        if (settingsView && !settingsView.hidden) {
          ev.preventDefault();
          showHome();
        }
      }
    }
  });

  /* Clock + live status */
  function formatClockNow() {
    const d = new Date();
    return d.toLocaleTimeString("en-US", {
      hour: "numeric",
      minute: "2-digit",
      hour12: true
    });
  }

  function formatUptime(sec) {
    if (typeof sec !== "number" || sec < 0) return "--";
    const d = Math.floor(sec / 86400);
    const h = Math.floor((sec % 86400) / 3600);
    const m = Math.floor((sec % 3600) / 60);
    if (d > 0) return d + "d " + h + "h";
    if (h > 0) return h + "h " + m + "m";
    return m + "m";
  }

  function updateClock() {
    const txt = formatClockNow();
    const el = document.getElementById("clock");
    if (el) el.textContent = txt;
    const dimEl = document.getElementById("idle-dim-clock");
    if (dimEl) dimEl.textContent = txt;
  }
  updateClock();
  setInterval(updateClock, 15000);

  let currentVol = 100;
  let lastAlertSource = "";
  let lowBatDismissed = false;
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

      const isOnline = s.network && s.network !== "Offline";
      if (net) {
        net.textContent = isOnline ? "✓" : "Offline";
        if (net.parentElement) net.parentElement.className = "st-item " + (isOnline ? "is-ok" : "is-off");
      }
      const batWrap = document.getElementById("status-ctrl-bat-wrap");
      const batVal = document.getElementById("status-ctrl-bat");
      const batFill = document.getElementById("status-bat-fill");
      const batBolt = document.getElementById("status-bat-bolt");
      const hasBat = typeof s.controller_battery === "number" && s.controller_battery >= 0;
      if (batWrap && batVal) {
        if (hasBat) {
          const pct = Math.max(0, Math.min(100, Math.round(s.controller_battery)));
          const charging = Boolean(s.controller_battery_charging);
          const batStatus = s.controller_battery_status || (charging ? "Charging" : "Discharging");
          batVal.textContent = pct + "%";
          batWrap.title = "Controller Battery: " + pct + "% (" + batStatus + ")";
          if (charging) {
            batWrap.className = "st-item is-charging";
          } else if (batStatus === "Full") {
            batWrap.className = "st-item is-charging";
          } else if (pct <= 20) {
            batWrap.className = "st-item is-low";
          } else if (pct <= 40) {
            batWrap.className = "st-item is-warn";
          } else {
            batWrap.className = "st-item is-ok";
          }
          if (batFill) {
            batFill.setAttribute("width", String(Math.round((pct / 100) * 13)));
            batFill.hidden = charging;
          }
          if (batBolt) {
            batBolt.hidden = !charging;
          }
          const ctrlEl = document.getElementById("status-ctrl");
          if (ctrlEl && (ctrlEl.textContent === "--" || ctrlEl.textContent === "None")) {
            ctrlEl.textContent = "Connected";
            if (ctrlEl.parentElement) ctrlEl.parentElement.className = "st-item is-ok";
          }
          if (PAGE === "launcher") {
            if (!charging && pct <= 15) {
              if (!lowBatDismissed) {
                showAlert(
                  "Xbox controller battery is low (" + pct + "%). Charge or swap batteries soon.",
                  "Dismiss",
                  () => { lowBatDismissed = true; showAlert("", null, null, "battery"); },
                  "battery"
                );
              }
            } else {
              lowBatDismissed = false;
              showAlert("", null, null, "battery");
            }
          }
        } else {
          lowBatDismissed = false;
          if (PAGE === "launcher") showAlert("", null, null, "battery");
          batVal.textContent = "--";
          batWrap.className = "st-item is-off";
          batWrap.title = "Controller Battery: Unavailable";
          if (batFill) {
            batFill.setAttribute("width", "0");
            batFill.hidden = false;
          }
          if (batBolt) {
            batBolt.hidden = true;
          }
        }
      }
      if (vol) vol.textContent = s.muted ? "Muted" : currentVol + "%";
      if (tmp) tmp.textContent = tempStr;
      if (ovSt) {
        let ovText = tempStr + (isOnline ? " | Wi-Fi" : " | Offline");
        if (hasBat) ovText += " | Pad " + Math.round(s.controller_battery) + "%";
        ovSt.textContent = ovText;
      }
      if (ovVol) ovVol.textContent = s.muted ? "Muted" : currentVol + "%";
      if (setVol) setVol.textContent = s.muted ? "Muted" : currentVol + "%";
    } catch (err) {
      const net = document.getElementById("status-net");
      if (net) {
        net.textContent = "Offline";
        if (net.parentElement) net.parentElement.className = "st-item is-off";
      }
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
    document.getElementById("ov-ext").onclick = () => {
      window.open("/#extensions", "pitv_launcher");
      closeOv();
    };
    document.getElementById("ov-settings").onclick = () => {
      window.open("/#settings", "pitv_launcher");
      closeOv();
    };
    const ovMsg = document.getElementById("ov-msg");
    const runOvPower = async (action, label) => {
      try {
        await api("/api/power", { method: "POST", body: JSON.stringify({ action }) });
        if (ovMsg && label) ovMsg.textContent = label;
      } catch (e) {
        if (ovMsg) ovMsg.textContent = "Action failed: " + e.message;
      }
    };
    bindConfirmedAction(document.getElementById("ov-tv-pi-off"), "Confirm Sleep TV & Pi?", () => {
      runOvPower("tv-and-pi-off", "Sending TV standby and shutting down Pi...");
    });
    document.getElementById("ov-tv-off").onclick = () => runOvPower("tv-off", "Sent TV Off (HDMI-CEC).");
    document.getElementById("ov-tv-on").onclick = () => runOvPower("tv-on", "Sent TV On (HDMI-CEC).");
    bindConfirmedAction(document.getElementById("ov-reboot"), "Confirm Reboot?", () => {
      runOvPower("reboot", "Rebooting Pi...");
    });
    bindConfirmedAction(document.getElementById("ov-shutdown"), "Confirm Pi Off?", () => {
      runOvPower("shutdown", "Shutting down Pi...");
    });

    if (window.location.hash === "#power") {
      document.getElementById("ov-tv-pi-off").focus();
    } else {
      document.getElementById("ov-home").focus();
    }
    return;
  }

  /* ==================== LAUNCHER PAGE ==================== */
  let tiles = [];
  let pairPollTimer = null;

  function setActiveSidebar(id) {
    document.querySelectorAll(".side-item").forEach((b) => {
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
      const btn = document.createElement("button");
      btn.className = "app-tile focusable";
      btn.title = t.name + " — " + t.url;
      btn.setAttribute("aria-label", t.name);
      btn.innerHTML = buildAppTileSvg(t);
      btn.onclick = () => {
        /* Navigate in the SAME tab so closing/going Home immediately stops
         * audio/video playback and frees RAM (zero background tabs). */
        setMode("pointer");
        window.location.href = t.url;
      };
      grid.appendChild(btn);
    });

    /* Roku-style utility tiles on bottom row (like Game Console / Cable Box / Cameras) */
    const ctrlTile = document.createElement("button");
    ctrlTile.className = "app-tile focusable";
    ctrlTile.setAttribute("aria-label", "Pair Xbox Controller");
    ctrlTile.innerHTML = utilityTileSvg("controller");
    ctrlTile.onclick = () => openSettingsTab("bluetooth");
    grid.appendChild(ctrlTile);

    const dispTile = document.createElement("button");
    dispTile.className = "app-tile focusable";
    dispTile.setAttribute("aria-label", "Display and Audio");
    dispTile.innerHTML = utilityTileSvg("display");
    dispTile.onclick = () => openSettingsTab("display");
    grid.appendChild(dispTile);

    const setTile = document.createElement("button");
    setTile.className = "app-tile focusable";
    setTile.setAttribute("aria-label", "Settings");
    setTile.innerHTML = utilityTileSvg("settings");
    setTile.onclick = () => openSettingsTab("diagnostics");
    grid.appendChild(setTile);

    const first = grid.querySelector(".app-tile");
    if (first && document.getElementById("view-settings").hidden) {
      first.focus();
    }
  }

  /* Quick action cards */
  document.getElementById("qa-pair").onclick = () => openSettingsTab("bluetooth");
  document.getElementById("qa-osk").onclick = () => api("/api/osk", { method: "POST" }).catch(() => {});
  document.getElementById("qa-ext").onclick = () => openSettingsTab("extensions");

  /* Sidebar items (single unified sidebar — no second tab bar!) */
  let currentTab = "home";
  document.querySelectorAll(".side-item").forEach((btn) => {
    btn.onclick = () => {
      const s = btn.dataset.side;
      if (s === "home") showHome();
      else if (s === "keyboard") api("/api/osk", { method: "POST" }).catch(() => {});
      else openSettingsTab(s);
    };
  });

  function loadActiveTab(tab) {
    if (tab === "wifi") loadWifi();
    else if (tab === "bluetooth") { loadBluetooth(); pollPairStatusOnce(); }
    else if (tab === "audio") loadAudio();
    else if (tab === "display") loadDisplay();
    else if (tab === "tiles") renderTilesEditor();
    else if (tab === "extensions") loadExtensions();
    else if (tab === "diagnostics") loadDiagnostics();
    else if (tab === "system") { loadDiagnostics(); pollUpdateStatusOnce(); }
  }

  function showHome() {
    stopPairPolling();
    currentTab = "home";
    document.getElementById("view-settings").hidden = true;
    document.getElementById("view-home").hidden = false;
    document.getElementById("page-title").textContent = "Home";
    setActiveSidebar("home");
    const first = document.querySelector("#tiles-grid .app-tile");
    if (first) first.focus();
  }

  function openSettingsTab(tab) {
    if (tab !== "bluetooth") stopPairPolling();
    currentTab = tab;
    document.getElementById("view-home").hidden = true;
    document.getElementById("view-settings").hidden = false;
    const titleMap = {
      bluetooth: "Pair Controller",
      wifi: "Wi-Fi",
      audio: "Audio",
      display: "Display",
      tiles: "Edit Apps",
      extensions: "Extensions",
      diagnostics: "Diagnostics",
      system: "System"
    };
    document.getElementById("page-title").textContent = titleMap[tab] || "System";
    setActiveSidebar(tab);

    document.querySelectorAll(".panel").forEach((p) => { p.hidden = (p.id !== "panel-" + tab); });

    const focusEl = document.querySelector("#panel-" + tab + " .focusable");
    if (focusEl) focusEl.focus();
    loadActiveTab(tab);
  }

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
          ctrlPill.textContent = d.bt_connected_count + " connected";
          if (ctrlPill.parentElement) ctrlPill.parentElement.className = "st-item is-ok";
        } else {
          ctrlPill.textContent = "None";
          if (ctrlPill.parentElement) ctrlPill.parentElement.className = "st-item is-off";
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

      const memUsedMb = (d.mem_total_mb && d.mem_avail_mb >= 0) ? Math.max(0, d.mem_total_mb - d.mem_avail_mb) : 0;
      const memStr = d.mem_total_mb ? (memUsedMb / 1024).toFixed(1) + " / " + (d.mem_total_mb / 1024).toFixed(1) + " GB" : "--";
      const diskStr = d.disk_total_gb ? d.disk_avail_gb.toFixed(1) + " GB free (" + d.disk_used_pct + "% used)" : "--";
      const upStr = formatUptime(d.uptime_sec);
      const ipStr = d.ip_addr || "Offline";
      const verStr = d.pitv_commit || "unknown";
      const cecStr = d.cec_available ? "Ready" : "Unavailable";

      const setText = (id, v) => { const el = document.getElementById(id); if (el) el.textContent = v; };
      setText("sys-ip", ipStr);
      setText("sys-mem", memStr);
      setText("sys-disk", diskStr);
      setText("sys-uptime", upStr);
      setText("sys-version", verStr);
      setText("sys-cec", cecStr);

      if (list) {
        const hasDiagBat = typeof d.controller_battery === "number" && d.controller_battery >= 0;
        const diagBatPct = hasDiagBat ? Math.round(d.controller_battery) : -1;
        const diagBatOk = hasDiagBat ? (Boolean(d.controller_battery_charging) || diagBatPct > 20) : false;
        const diagBatVal = hasDiagBat
          ? diagBatPct + "%" + (d.controller_battery_status ? " (" + d.controller_battery_status + ")" : "")
          : "Not reported";
        const rows = [
          { ok: d.pitvd_state === "active", title: "Controller Daemon (pitvd)", val: d.pitvd_state },
          { ok: d.pitvd_sock_ok, title: "Mode Control Socket (/run/pitv/pitvd.sock)", val: d.pitvd_sock_ok ? "Present" : "Missing" },
          { ok: d.uinput_exists, title: "Virtual Mouse/Keyboard (/dev/uinput)", val: d.uinput_exists ? "Mode " + d.uinput_mode : "Missing (modprobe uinput)" },
          { ok: btOk, title: "Bluetooth Radio", val: d.bt_blocked ? "Soft/Hard BLOCKED (rfkill)" : (d.bt_powered ? "Powered ON" : "Powered OFF") },
          { ok: d.bt_connected_count > 0, title: "Connected Bluetooth Devices", val: String(d.bt_connected_count) },
          { ok: diagBatOk, title: "Controller Battery", val: diagBatVal },
          { ok: Boolean(d.ip_addr), title: "IP Address", val: ipStr },
          { ok: d.mem_total_mb > 0, title: "Memory (RAM)", val: memStr },
          { ok: d.disk_total_gb > 0 && d.disk_used_pct < 90, title: "Storage (Disk)", val: diskStr },
          { ok: d.uptime_sec >= 0, title: "Uptime", val: upStr },
          { ok: Boolean(d.cec_available), title: "HDMI-CEC TV Control", val: cecStr },
          { ok: Boolean(d.terminal_available), title: "Recovery Terminal (foot)", val: d.terminal_available ? "Installed (Win+T / Ctrl+Alt+T)" : "Not installed" },
          { ok: Boolean(d.pitv_commit), title: "PiTV Version", val: verStr },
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

  /* ==================== EXTENSIONS ==================== */
  async function loadExtensions() {
    const list = document.getElementById("ext-list");
    if (!list) return;
    list.innerHTML = "<div class='hint'>Loading installed extensions...</div>";
    try {
      const exts = await api("/api/extensions");
      list.innerHTML = "";
      if (!Array.isArray(exts) || !exts.length) {
        list.innerHTML = "<div class='hint'>No extensions found yet. Click Browse Chrome Web Store to add one.</div>";
        return;
      }
      exts.sort((a, b) => (a.name || "").localeCompare(b.name || ""));
      exts.forEach((ext) => {
        const row = document.createElement("div");
        row.className = "list-row diag-ok";
        const left = document.createElement("div");
        const title = document.createElement("strong");
        title.textContent = ext.name + " ";
        const ver = document.createElement("span");
        ver.className = "hint";
        ver.textContent = "v" + (ext.version || "?");
        left.append(title, ver);
        const badge = document.createElement("span");
        badge.className = ext.managed ? "status-tag ok" : "status-tag";
        badge.textContent = ext.managed ? "Managed" : "Installed";
        row.append(left, badge);
        list.appendChild(row);
      });
    } catch (e) {
      list.innerHTML = "<div class='hint'>Could not read extensions: " + e.message + "</div>";
    }
  }
  document.getElementById("btn-ext-refresh").onclick = loadExtensions;
  document.getElementById("btn-ext-store").onclick = () => {
    setMode("pointer");
    window.location.href = "https://chromewebstore.google.com/category/extensions";
  };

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
      : (st.state === "connected" ? "#22c55e" : "linear-gradient(90deg, #662d91, #e11d48, #f59e0b)");
    pctEl.textContent = st.state.toUpperCase();

    return st.state === "connected" || st.state === "error";
  }

  async function loadBtScanResults() {
    const sec = document.getElementById("bt-scan-section");
    const list = document.getElementById("bt-scan-list");
    const msg = document.getElementById("bt-msg");
    if (!sec || !list) return;
    try {
      const devs = await api("/api/bluetooth/scan");
      if (!Array.isArray(devs) || !devs.length) {
        sec.hidden = false;
        list.innerHTML = "<div class='hint'>No named Bluetooth devices found. Put your device in pairing mode and try again.</div>";
        return;
      }
      sec.hidden = false;
      list.innerHTML = "";
      devs.forEach((d) => {
        const row = document.createElement("div");
        row.className = "list-row";
        const label = document.createElement("div");
        label.textContent = (d.connected ? "● " : "") + d.name + " [" + d.mac + "]" + (d.paired ? " • Paired" : "");
        const btn = document.createElement("button");
        btn.className = "btn btn-sm focusable" + (d.paired ? "" : " btn-primary");
        btn.textContent = d.connected ? "Connected" : (d.paired ? "Connect" : "Pair");
        btn.disabled = Boolean(d.connected);
        btn.onclick = async () => {
          try {
            await api("/api/bluetooth/pair", {
              method: "POST",
              body: JSON.stringify({ action: d.paired ? "connect" : "pair_mac", mac: d.mac })
            });
            if (!d.paired) {
              renderPairStatus({ state: "pairing", step: "Pairing with " + d.name + "...", detail: "MAC: " + d.mac, elapsed: 0 });
              stopPairPolling();
              pairPollTimer = setInterval(pollPairStatusOnce, 1000);
            } else {
              loadBluetooth();
              loadDiagnostics();
            }
          } catch (e) {
            msg.textContent = "Bluetooth error: " + e.message;
          }
        };
        row.append(label, btn);
        list.appendChild(row);
      });
    } catch (_) {}
  }

  let btScanningAll = false;
  async function pollPairStatusOnce() {
    try {
      const st = await api("/api/bluetooth/pair-status");
      const done = renderPairStatus(st);
      if (btScanningAll && st && st.state === "idle") {
        btScanningAll = false;
        stopPairPolling();
        loadBtScanResults();
        loadBluetooth();
        return true;
      }
      if (done) {
        btScanningAll = false;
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
      const raw = await api("/api/bluetooth");
      const macOnlyRe = /^[0-9A-Fa-f]{2}(-[0-9A-Fa-f]{2}){5}$/;
      const devs = Array.isArray(raw) ? raw.filter((d) => d && !macOnlyRe.test((d.name || "").trim())) : [];
      list.innerHTML = "";
      if (!devs.length) {
        list.innerHTML = "<div class='hint'>No paired controllers yet. Hold the small top Pair button on your Xbox controller until it flashes fast, then click Scan &amp; Pair Xbox Controller above.</div>";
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
    btScanningAll = false;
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
  document.getElementById("btn-bt-scan-any").onclick = async () => {
    const msg = document.getElementById("bt-msg");
    msg.textContent = "";
    btScanningAll = true;
    try {
      await api("/api/bluetooth/pair", {
        method: "POST",
        body: JSON.stringify({ action: "scan_any" })
      });
      renderPairStatus({
        state: "scanning",
        step: "Scanning for nearby Bluetooth devices...",
        detail: "Put your headphones, speaker, keyboard, or controller in pairing mode.",
        elapsed: 0
      });
      stopPairPolling();
      pairPollTimer = setInterval(pollPairStatusOnce, 1000);
    } catch (e) {
      btScanningAll = false;
      msg.textContent = "Scan failed: " + e.message;
    }
  };

  /* ==================== WI-FI ==================== */
  let selectedSsid = "";
  let bookmarkedSsid = "";

  function makeBookmarkBtn(isBookmarked, onClick) {
    const btn = document.createElement("button");
    btn.className = "btn btn-sm btn-bookmark focusable" + (isBookmarked ? " active" : "");
    btn.title = isBookmarked ? "Remove home network bookmark" : "Bookmark as home network";
    btn.innerHTML = isBookmarked
      ? '<svg class="btn-icon" viewBox="0 0 24 24" fill="currentColor" stroke="currentColor" stroke-width="1.8" stroke-linejoin="round" aria-hidden="true"><polygon points="12 2 15.09 8.26 22 9.27 17 14.14 18.18 21.02 12 17.77 5.82 21.02 7 14.14 2 9.27 8.91 8.26 12 2"/></svg>'
      : '<svg class="btn-icon" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linejoin="round" aria-hidden="true"><polygon points="12 2 15.09 8.26 22 9.27 17 14.14 18.18 21.02 12 17.77 5.82 21.02 7 14.14 2 9.27 8.91 8.26 12 2"/></svg>';
    const txt = document.createElement("span");
    txt.textContent = isBookmarked ? "Bookmarked" : "Bookmark";
    btn.appendChild(txt);
    btn.onclick = onClick;
    return btn;
  }

  async function setWifiBookmark(ssid, msgEl) {
    try {
      const r = await api("/api/wifi/bookmark", {
        method: "POST",
        body: JSON.stringify({ ssid })
      });
      bookmarkedSsid = (r && typeof r.ssid === "string") ? r.ssid : "";
      if (msgEl) {
        msgEl.textContent = bookmarkedSsid
          ? "Bookmarked " + bookmarkedSsid + " as home network."
          : "Removed home network bookmark.";
      }
      loadWifi();
    } catch (e) {
      if (msgEl) msgEl.textContent = "Could not update bookmark: " + e.message;
    }
  }

  function renderWifiHomeBox(nets, msgEl) {
    const box = document.getElementById("wifi-home-box");
    const ssidEl = document.getElementById("wifi-home-ssid");
    const stateEl = document.getElementById("wifi-home-state");
    const connBtn = document.getElementById("btn-wifi-home-connect");
    const clearBtn = document.getElementById("btn-wifi-home-clear");
    if (!box || !ssidEl || !stateEl || !connBtn || !clearBtn) return;

    if (!bookmarkedSsid) {
      box.hidden = true;
      return;
    }

    box.hidden = false;
    ssidEl.textContent = bookmarkedSsid;
    const match = Array.isArray(nets) ? nets.find((x) => x && x.ssid === bookmarkedSsid) : null;
    if (match && match.active) {
      stateEl.textContent = "• Connected";
      connBtn.hidden = true;
    } else if (match) {
      stateEl.textContent = "• In range (" + match.signal + "%)";
      connBtn.hidden = false;
      connBtn.onclick = async () => {
        if (match.saved) {
          if (msgEl) msgEl.textContent = "Connecting to home network " + match.ssid + "...";
          try {
            const r = await api("/api/wifi/connect", {
              method: "POST",
              body: JSON.stringify({ ssid: match.ssid, password: "" })
            });
            if (msgEl) msgEl.textContent = r.ok ? "Connected to " + match.ssid : (r.message || "Connection failed");
            loadWifi();
            refreshStatus();
          } catch (e) {
            if (msgEl) msgEl.textContent = "Connection failed: " + e.message;
          }
        } else {
          selectedSsid = match.ssid;
          document.getElementById("wifi-target-label").textContent = "Connect to " + match.ssid + ":";
          document.getElementById("wifi-pass").value = "";
          document.getElementById("wifi-form").hidden = false;
          document.getElementById("wifi-pass").focus();
        }
      };
    } else {
      stateEl.textContent = "• Not in range";
      connBtn.hidden = true;
    }
    clearBtn.onclick = () => setWifiBookmark("", msgEl);
  }

  async function loadWifi() {
    const list = document.getElementById("wifi-list");
    const msg = document.getElementById("wifi-msg");
    list.innerHTML = "<div class='hint'>Scanning...</div>";
    try {
      const [nets, bm] = await Promise.all([
        api("/api/wifi"),
        api("/api/wifi/bookmark").catch(() => ({ ssid: "" }))
      ]);
      bookmarkedSsid = (bm && typeof bm.ssid === "string") ? bm.ssid : "";
      renderWifiHomeBox(nets, msg);
      list.innerHTML = "";
      if (!Array.isArray(nets) || !nets.length) {
        list.innerHTML = "<div class='hint'>No Wi-Fi networks found.</div>";
        return;
      }
      nets.forEach((n) => {
        const isHome = Boolean(n.bookmarked) || (bookmarkedSsid && n.ssid === bookmarkedSsid);
        const row = document.createElement("div");
        row.className = "list-row" + (n.active ? " diag-ok" : "") + (isHome ? " is-home" : "");
        const info = document.createElement("div");
        const title = document.createElement("strong");
        title.textContent = n.ssid + " ";
        info.appendChild(title);
        if (isHome) {
          const homeTag = document.createElement("span");
          homeTag.className = "hint wifi-home-tag";
          homeTag.textContent = "★ Home • ";
          info.appendChild(homeTag);
        }
        const meta = document.createElement("span");
        meta.className = "hint";
        const tags = [];
        if (n.active) tags.push("Connected");
        else if (n.saved) tags.push("Saved");
        tags.push(n.signal + "%");
        if (n.security) tags.push(n.security);
        meta.textContent = tags.join(" • ");
        info.appendChild(meta);

        const btns = document.createElement("div");
        btns.className = "btn-row";
        btns.appendChild(makeBookmarkBtn(isHome, () => setWifiBookmark(isHome ? "" : n.ssid, msg)));

        if (n.active) {
          const forget = document.createElement("button");
          forget.className = "btn btn-sm btn-danger focusable";
          forget.textContent = "Forget";
          forget.onclick = async () => {
            try {
              await api("/api/wifi/forget", { method: "POST", body: JSON.stringify({ ssid: n.ssid }) });
              msg.textContent = "Forgot " + n.ssid;
              loadWifi();
              refreshStatus();
            } catch (e) {
              msg.textContent = "Could not forget: " + e.message;
            }
          };
          btns.appendChild(forget);
        } else if (n.saved) {
          const conn = document.createElement("button");
          conn.className = "btn btn-sm btn-primary focusable";
          conn.textContent = "Connect";
          conn.onclick = async () => {
            msg.textContent = "Connecting to saved network " + n.ssid + "...";
            try {
              const r = await api("/api/wifi/connect", {
                method: "POST",
                body: JSON.stringify({ ssid: n.ssid, password: "" })
              });
              msg.textContent = r.ok ? "Connected to " + n.ssid : (r.message || "Connection failed");
              loadWifi();
              refreshStatus();
            } catch (e) {
              msg.textContent = "Connection failed: " + e.message;
            }
          };
          const editPw = document.createElement("button");
          editPw.className = "btn btn-sm focusable";
          editPw.textContent = "Password";
          editPw.onclick = () => {
            selectedSsid = n.ssid;
            document.getElementById("wifi-target-label").textContent = "New password for " + n.ssid + ":";
            document.getElementById("wifi-pass").value = "";
            document.getElementById("wifi-form").hidden = false;
            document.getElementById("wifi-pass").focus();
          };
          const forget = document.createElement("button");
          forget.className = "btn btn-sm btn-danger focusable";
          forget.textContent = "Forget";
          forget.onclick = async () => {
            try {
              await api("/api/wifi/forget", { method: "POST", body: JSON.stringify({ ssid: n.ssid }) });
              msg.textContent = "Forgot " + n.ssid;
              loadWifi();
            } catch (e) {
              msg.textContent = "Could not forget: " + e.message;
            }
          };
          btns.append(conn, editPw, forget);
        } else {
          const btn = document.createElement("button");
          btn.className = "btn btn-sm focusable";
          btn.textContent = "Connect";
          btn.onclick = () => {
            selectedSsid = n.ssid;
            document.getElementById("wifi-target-label").textContent = "Connect to " + n.ssid + ":";
            document.getElementById("wifi-pass").value = "";
            document.getElementById("wifi-form").hidden = false;
            document.getElementById("wifi-pass").focus();
          };
          btns.appendChild(btn);
        }
        row.append(info, btns);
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
  let editingTileIdx = -1;

  function resetTileForm() {
    editingTileIdx = -1;
    document.getElementById("tile-new-name").value = "";
    document.getElementById("tile-new-url").value = "";
    document.getElementById("tile-new-badge").value = "";
    document.getElementById("tile-new-color").value = "#662d91";
    document.getElementById("btn-tile-add").textContent = "Add App";
    document.getElementById("btn-tile-cancel").hidden = true;
  }

  async function saveTiles(candidateTiles) {
    const msg = document.getElementById("tiles-edit-msg");
    try {
      const r = await api("/api/tiles", { method: "POST", body: JSON.stringify(candidateTiles) });
      if (!r || !r.ok) {
        msg.textContent = "Save failed";
        return false;
      }
      tiles = candidateTiles;
      msg.textContent = "Saved app list";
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
      const sw = document.createElement("span");
      sw.className = "tile-swatch";
      sw.style.background = t.color || "#662d91";
      const nm = document.createElement("strong");
      nm.textContent = t.name + " ";
      const ur = document.createElement("span");
      ur.className = "hint";
      ur.textContent = t.url;
      info.append(sw, nm, ur);

      const btns = document.createElement("div");
      btns.className = "btn-row";

      const up = document.createElement("button");
      up.className = "btn btn-sm focusable";
      up.textContent = "↑";
      up.title = "Move Up";
      up.disabled = idx === 0;
      up.onclick = () => {
        if (idx === 0) return;
        const next = tiles.slice();
        const tmp = next[idx - 1];
        next[idx - 1] = next[idx];
        next[idx] = tmp;
        resetTileForm();
        saveTiles(next);
      };

      const dn = document.createElement("button");
      dn.className = "btn btn-sm focusable";
      dn.textContent = "↓";
      dn.title = "Move Down";
      dn.disabled = idx === tiles.length - 1;
      dn.onclick = () => {
        if (idx >= tiles.length - 1) return;
        const next = tiles.slice();
        const tmp = next[idx + 1];
        next[idx + 1] = next[idx];
        next[idx] = tmp;
        resetTileForm();
        saveTiles(next);
      };

      const ed = document.createElement("button");
      ed.className = "btn btn-sm focusable";
      ed.textContent = "Edit";
      ed.onclick = () => {
        editingTileIdx = idx;
        document.getElementById("tile-new-name").value = t.name || "";
        document.getElementById("tile-new-url").value = t.url || "";
        document.getElementById("tile-new-badge").value = t.badge || "";
        document.getElementById("tile-new-color").value = (t.color && /^#[0-9a-fA-F]{6}$/.test(t.color)) ? t.color : "#662d91";
        document.getElementById("btn-tile-add").textContent = "Save Changes";
        document.getElementById("btn-tile-cancel").hidden = false;
        document.getElementById("tile-new-name").focus();
      };

      const del = document.createElement("button");
      del.className = "btn btn-sm btn-danger focusable";
      del.textContent = "Remove";
      del.onclick = () => {
        const next = tiles.slice();
        next.splice(idx, 1);
        resetTileForm();
        saveTiles(next);
      };
      btns.append(up, dn, ed, del);
      row.append(info, btns);
      list.appendChild(row);
    });
  }

  document.getElementById("btn-tile-cancel").onclick = resetTileForm;
  document.getElementById("btn-tile-add").onclick = async () => {
    const msg = document.getElementById("tiles-edit-msg");
    const name = document.getElementById("tile-new-name").value.trim();
    const url = document.getElementById("tile-new-url").value.trim();
    const badge = document.getElementById("tile-new-badge").value.trim() || name.slice(0, 2).toUpperCase();
    const color = document.getElementById("tile-new-color").value || "#662d91";
    if (!name || !url) {
      msg.textContent = "Name and URL are required.";
      return;
    }
    if (!isSafeHttpUrl(url)) {
      msg.textContent = "URL must start with http:// or https://";
      return;
    }
    const entry = { name, url, badge, color };
    const next = tiles.slice();
    if (editingTileIdx >= 0 && editingTileIdx < next.length) {
      next[editingTileIdx] = entry;
    } else {
      next.push(entry);
    }
    if (await saveTiles(next)) {
      resetTileForm();
    }
  };
  bindConfirmedAction(document.getElementById("btn-tiles-reset"), "Confirm Reset?", async () => {
    const msg = document.getElementById("tiles-edit-msg");
    try {
      await api("/api/tiles/reset", { method: "POST" });
      resetTileForm();
      msg.textContent = "Reset apps to defaults.";
      loadTiles();
    } catch (e) {
      msg.textContent = "Reset failed: " + e.message;
    }
  });

  /* ==================== SYSTEM ACTIONS ==================== */
  let updatePollTimer = null;
  function stopUpdatePolling() {
    if (updatePollTimer) {
      clearInterval(updatePollTimer);
      updatePollTimer = null;
    }
  }

  async function pollUpdateStatusOnce() {
    const msg = document.getElementById("sys-msg");
    if (!msg) return;
    try {
      const st = await api("/api/update/status");
      if (!st || st.state === "idle") return;
      msg.textContent = st.message || st.state;
      if (st.state === "ok" || st.state === "error") {
        stopUpdatePolling();
        if (st.state === "ok") loadDiagnostics();
      }
    } catch (_) {}
  }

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
  document.getElementById("btn-sys-terminal").onclick = async () => {
    const msg = document.getElementById("sys-msg");
    try {
      await api("/api/terminal", { method: "POST" });
      msg.textContent = "Opened recovery terminal (foot).";
    } catch (e) {
      msg.textContent = "Could not open terminal: " + e.message;
    }
  };
  document.getElementById("btn-sys-self-update").onclick = async () => {
    const msg = document.getElementById("sys-msg");
    msg.textContent = "Starting PiTV update from GitHub...";
    try {
      await api("/api/power", { method: "POST", body: JSON.stringify({ action: "self-update" }) });
      stopUpdatePolling();
      updatePollTimer = setInterval(pollUpdateStatusOnce, 1500);
    } catch (e) {
      msg.textContent = "PiTV update failed: " + e.message;
    }
  };
  document.getElementById("btn-sys-update").onclick = async () => {
    const msg = document.getElementById("sys-msg");
    msg.textContent = "Running system & Brave apt upgrade in background...";
    try {
      await api("/api/power", { method: "POST", body: JSON.stringify({ action: "update" }) });
      stopUpdatePolling();
      updatePollTimer = setInterval(pollUpdateStatusOnce, 1500);
    } catch (e) {
      msg.textContent = "Update failed: " + e.message;
    }
  };
  document.getElementById("btn-sys-tv-off").onclick = async () => {
    const msg = document.getElementById("sys-msg");
    try {
      await api("/api/power", { method: "POST", body: JSON.stringify({ action: "tv-off" }) });
      msg.textContent = "Sent TV Off (HDMI-CEC).";
    } catch (e) {
      msg.textContent = "TV Off failed: " + e.message;
    }
  };
  document.getElementById("btn-sys-tv-on").onclick = async () => {
    const msg = document.getElementById("sys-msg");
    try {
      await api("/api/power", { method: "POST", body: JSON.stringify({ action: "tv-on" }) });
      msg.textContent = "Sent TV On (HDMI-CEC).";
    } catch (e) {
      msg.textContent = "TV On failed: " + e.message;
    }
  };
  bindConfirmedAction(document.getElementById("btn-sys-tv-pi-off"), "Confirm Sleep TV & Pi?", () => {
    const msg = document.getElementById("sys-msg");
    if (msg) msg.textContent = "Turning off TV and shutting down Pi...";
    api("/api/power", { method: "POST", body: JSON.stringify({ action: "tv-and-pi-off" }) }).catch(() => {});
  });
  bindConfirmedAction(document.getElementById("btn-sys-reboot"), "Confirm Reboot?", () => {
    api("/api/power", { method: "POST", body: JSON.stringify({ action: "reboot" }) }).catch(() => {});
  });
  bindConfirmedAction(document.getElementById("btn-sys-shutdown"), "Confirm Power Off?", () => {
    api("/api/power", { method: "POST", body: JSON.stringify({ action: "shutdown" }) }).catch(() => {});
  });

  /* ==================== IDLE SCREEN DIM ==================== */
  let idleDimMin = Number(localStorage.getItem("pitv_idle_dim_min") || "0");
  if (![0, 5, 15, 30].includes(idleDimMin)) idleDimMin = 0;
  let idleTimer = null;
  const idleOverlay = document.getElementById("idle-dim-overlay");

  function renderIdleDimButtons() {
    document.querySelectorAll("[data-idle-min]").forEach((btn) => {
      btn.classList.toggle("is-selected", Number(btn.dataset.idleMin) === idleDimMin);
    });
  }

  function wakeIdleDim() {
    if (idleOverlay && !idleOverlay.hidden) {
      idleOverlay.hidden = true;
    }
    if (idleTimer) clearTimeout(idleTimer);
    if (idleDimMin > 0) {
      idleTimer = setTimeout(() => {
        if (!document.hidden && idleOverlay) {
          updateClock();
          idleOverlay.hidden = false;
        }
      }, idleDimMin * 60 * 1000);
    }
  }

  document.querySelectorAll("[data-idle-min]").forEach((btn) => {
    btn.onclick = () => {
      idleDimMin = Number(btn.dataset.idleMin) || 0;
      localStorage.setItem("pitv_idle_dim_min", String(idleDimMin));
      renderIdleDimButtons();
      wakeIdleDim();
    };
  });
  ["keydown", "mousedown", "mousemove", "touchstart"].forEach((evt) => {
    document.addEventListener(evt, (ev) => {
      if (idleOverlay && !idleOverlay.hidden && evt === "keydown") {
        ev.preventDefault();
        ev.stopPropagation();
      }
      wakeIdleDim();
    }, true);
  });
  renderIdleDimButtons();
  wakeIdleDim();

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
    } else if (window.location.hash === "#extensions") {
      openSettingsTab("extensions");
    }
  });
})();
