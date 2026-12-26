(() => {
  "use strict";

  const REPO = "ZiadSenior/Prism";
  const reducedMotion = window.matchMedia("(prefers-reduced-motion: reduce)").matches;

  // --- Toast helper ---
  const toastEl = document.getElementById("toast");
  let toastTimer = null;
  function showToast(msg) {
    if (!toastEl) return;
    toastEl.textContent = msg;
    toastEl.classList.add("show");
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => toastEl.classList.remove("show"), 2200);
  }

  // --- Copy buttons ---
  document.querySelectorAll("[data-copy]").forEach((btn) => {
    btn.addEventListener("click", async () => {
      const text = btn.getAttribute("data-copy");
      if (!text) return;
      try {
        await navigator.clipboard.writeText(text);
      } catch {
        const ta = document.createElement("textarea");
        ta.value = text;
        ta.style.position = "fixed";
        ta.style.opacity = "0";
        document.body.appendChild(ta);
        ta.select();
        document.execCommand("copy");
        document.body.removeChild(ta);
      }
      const label = btn.querySelector(".copy-text");
      if (label) {
        const prev = label.textContent;
        label.textContent = "Copied!";
        setTimeout(() => { label.textContent = prev; }, 1800);
      }
      showToast("Homebrew repository URL copied!");
    });
  });

  // --- Hero TV Switcher & subtle pointer tilt ---
  const tvTabs = document.querySelectorAll("[data-tv-target]");
  const tvImgs = document.querySelectorAll("[data-screen]");
  const tvGlow = document.getElementById("tvGlow");
  const tvTilt = document.getElementById("tvTilt");

  tvTabs.forEach((tab) => {
    tab.addEventListener("click", () => {
      const target = tab.getAttribute("data-tv-target");
      tvTabs.forEach((t) => {
        const active = t === tab;
        t.classList.toggle("active", active);
        t.setAttribute("aria-selected", String(active));
      });
      tvImgs.forEach((img) => {
        img.classList.toggle("active", img.getAttribute("data-screen") === target);
      });
      if (tvGlow) tvGlow.classList.toggle("profiles-glow", target === "profiles");
    });
  });

  if (tvTilt && !reducedMotion && window.matchMedia("(pointer: fine)").matches) {
    const stage = tvTilt.parentElement;
    stage.addEventListener("mousemove", (e) => {
      const rect = stage.getBoundingClientRect();
      const x = (e.clientX - rect.left) / rect.width - 0.5;
      const y = (e.clientY - rect.top) / rect.height - 0.5;
      tvTilt.style.transform = `rotateY(${(x * 7).toFixed(2)}deg) rotateX(${(-y * 5).toFixed(2)}deg)`;
    });
    stage.addEventListener("mouseleave", () => {
      tvTilt.style.transform = "";
    });
  }

  // --- Cursor-reactive spotlight on glass cards ---
  if (!reducedMotion && window.matchMedia("(pointer: fine)").matches) {
    document.querySelectorAll(".glass-card").forEach((card) => {
      card.addEventListener("mousemove", (e) => {
        const r = card.getBoundingClientRect();
        card.style.setProperty("--mx", `${e.clientX - r.left}px`);
        card.style.setProperty("--my", `${e.clientY - r.top}px`);
      });
    });
  }

  // --- Playground top-level tabs ---
  const pgTabs = document.querySelectorAll("[data-pg-tab]");
  const pgPanels = document.querySelectorAll("[data-pg-panel]");
  pgTabs.forEach((tab) => {
    tab.addEventListener("click", () => {
      const target = tab.getAttribute("data-pg-tab");
      pgTabs.forEach((t) => {
        const active = t === tab;
        t.classList.toggle("active", active);
        t.setAttribute("aria-selected", String(active));
      });
      pgPanels.forEach((p) => {
        p.classList.toggle("active", p.getAttribute("data-pg-panel") === target);
      });
    });
  });

  // --- Subtitle Studio ---
  const SUB_PRESETS = {
    default: {
      name: "Default",
      color: "#FFFFFF",
      bg: "transparent",
      edge: "medium",
      bold: false,
      font: "'Inter', system-ui, sans-serif",
      size: 100
    },
    netflix: {
      name: "Netflix",
      color: "#FFFFFF",
      bg: "transparent",
      edge: "shadow",
      bold: true,
      font: "'Roboto', system-ui, sans-serif",
      size: 104
    },
    crunchyroll: {
      name: "Crunchyroll",
      color: "#FFFFFF",
      bg: "transparent",
      edge: "thick",
      bold: true,
      font: "'Plus Jakarta Sans', system-ui, sans-serif",
      size: 106
    },
    cinema: {
      name: "Cinema",
      color: "#F5EAD6",
      bg: "transparent",
      edge: "shadow",
      bold: false,
      font: "'Playfair Display', Georgia, serif",
      size: 108
    },
    softbox: {
      name: "Soft Box",
      color: "#F4F4F5",
      bg: "rgba(12, 14, 20, 0.58)",
      edge: "none",
      bold: false,
      font: "'Inter', system-ui, sans-serif",
      size: 98
    },
    broadcast: {
      name: "Broadcast",
      color: "#FFE066",
      bg: "rgba(0, 0, 0, 0.78)",
      edge: "thin",
      bold: true,
      font: "'Roboto', system-ui, sans-serif",
      size: 100
    },
    retro: {
      name: "Retro",
      color: "#FDE047",
      bg: "transparent",
      edge: "thick",
      bold: true,
      font: "'JetBrains Mono', monospace",
      size: 96
    },
    crisp: {
      name: "Crisp",
      color: "#FFFFFF",
      bg: "transparent",
      edge: "raised",
      bold: true,
      font: "'Space Grotesk', system-ui, sans-serif",
      size: 102
    }
  };

  const EDGE_SHADOWS = {
    none: "none",
    shadow: "0 2px 6px rgba(0,0,0,0.92), 0 4px 16px rgba(0,0,0,0.65)",
    raised: "-1px -1px 0 rgba(255,255,255,0.45), 1px 1px 0 rgba(0,0,0,0.95), 2px 2px 4px rgba(0,0,0,0.85)",
    depressed: "1px 1px 0 rgba(255,255,255,0.35), -1px -1px 0 rgba(0,0,0,0.95)",
    thin: "-1px -1px 0 #141418, 1px -1px 0 #141418, -1px 1px 0 #141418, 1px 1px 0 #141418",
    medium: "-1.5px -1.5px 0 #0e0e12, 1.5px -1.5px 0 #0e0e12, -1.5px 1.5px 0 #0e0e12, 1.5px 1.5px 0 #0e0e12, 0 2px 6px rgba(0,0,0,0.7)",
    thick: "-2px -2px 0 #09090d, 2px -2px 0 #09090d, -2px 2px 0 #09090d, 2px 2px 0 #09090d, 0 -2px 0 #09090d, 0 2px 0 #09090d, -2px 0 0 #09090d, 2px 0 0 #09090d, 0 4px 10px rgba(0,0,0,0.75)"
  };

  const subCue = document.getElementById("subCue");
  const subCueLine2 = document.getElementById("subCueLine2");
  const subHudPreset = document.getElementById("subHudPreset");
  const subFont = document.getElementById("subFont");
  const subEdge = document.getElementById("subEdge");
  const subSize = document.getElementById("subSize");
  const subSizeVal = document.getElementById("subSizeVal");
  const subBoldBtn = document.getElementById("subBoldBtn");
  const subItalicBtn = document.getElementById("subItalicBtn");
  const presetBtns = document.querySelectorAll("[data-preset]");

  const subState = {
    preset: "crunchyroll",
    bold: true,
    italic: true,
    edge: "thick",
    font: "'Plus Jakarta Sans', system-ui, sans-serif",
    size: 106,
    color: "#FFFFFF",
    bg: "transparent"
  };

  function renderSub() {
    if (!subCue) return;
    subCue.style.color = subState.color;
    subCue.style.background = subState.bg;
    subCue.style.textShadow = EDGE_SHADOWS[subState.edge] || "none";
    subCue.style.fontFamily = subState.font;
    subCue.style.fontWeight = subState.bold ? "700" : "400";
    subCue.style.fontSize = `clamp(0.95rem, ${(subState.size / 100 * 1.65).toFixed(2)}vw + 0.45rem, ${(subState.size / 100 * 1.95).toFixed(2)}rem)`;
    if (subCueLine2) {
      subCueLine2.innerHTML = subState.italic
        ? "<i>— Even italic SRT &amp; WebVTT cues.</i>"
        : "— Even italic SRT &amp; WebVTT cues.";
    }
    if (subSizeVal) subSizeVal.textContent = `${subState.size}%`;
    if (subBoldBtn) {
      subBoldBtn.classList.toggle("active", subState.bold);
      subBoldBtn.setAttribute("aria-pressed", String(subState.bold));
    }
    if (subItalicBtn) {
      subItalicBtn.classList.toggle("active", subState.italic);
      subItalicBtn.setAttribute("aria-pressed", String(subState.italic));
    }
    if (subHudPreset) {
      const label = SUB_PRESETS[subState.preset]?.name || "Custom";
      subHudPreset.textContent = `Preset: ${label}`;
    }
  }

  presetBtns.forEach((btn) => {
    btn.addEventListener("click", () => {
      const key = btn.getAttribute("data-preset");
      const p = SUB_PRESETS[key];
      if (!p) return;
      presetBtns.forEach((b) => b.classList.toggle("active", b === btn));
      subState.preset = key;
      subState.color = p.color;
      subState.bg = p.bg;
      subState.edge = p.edge;
      subState.bold = p.bold;
      subState.font = p.font;
      subState.size = p.size;
      if (subFont) subFont.value = p.font;
      if (subEdge) subEdge.value = p.edge;
      if (subSize) subSize.value = String(p.size);
      renderSub();
    });
  });

  if (subFont) subFont.addEventListener("change", () => { subState.font = subFont.value; subState.preset = "custom"; renderSub(); });
  if (subEdge) subEdge.addEventListener("change", () => { subState.edge = subEdge.value; subState.preset = "custom"; renderSub(); });
  if (subSize) subSize.addEventListener("input", () => { subState.size = Number(subSize.value); renderSub(); });
  if (subBoldBtn) subBoldBtn.addEventListener("click", () => { subState.bold = !subState.bold; renderSub(); });
  if (subItalicBtn) subItalicBtn.addEventListener("click", () => { subState.italic = !subState.italic; renderSub(); });
  if (subFont) subFont.value = subState.font;
  if (subEdge) subEdge.value = subState.edge;
  if (subSize) subSize.value = String(subState.size);
  renderSub();

  // --- Stream Picker ---
  const STREAMS = {
    direct: {
      mode: "Direct Play · Zero Server Load",
      color: "#34d399",
      title: "Original codecs straight to webOS hardware",
      desc: "Prism plays original MKV/MP4 streams directly whenever the TV supports them. If a high-track-count MKV container is rejected by webOS, Prism automatically falls back to lossless Remux (HLS).",
      video: "Copy (HEVC 10-bit)",
      audio: "Direct / Passthrough",
      container: "MKV (Original)",
      bitrate: "42.6 Mbps"
    },
    remux: {
      mode: "Remux (HLS) · Lossless DirectStream",
      color: "#22d3ee",
      title: "Same original video, TV-safe HLS container",
      desc: "Remuxes the exact original video stream into HLS without re-encoding video quality, unlocking reliable playback and smooth multi-track audio switching during playback.",
      video: "Copy (Lossless)",
      audio: "HLS Audio Switch",
      container: "HLS (fMP4 / TS)",
      bitrate: "42.6 Mbps"
    },
    t20: {
      mode: "Transcode · 20 Mbps HLS",
      color: "#a855f7",
      title: "High-bitrate server transcode ceiling",
      desc: "Keeps crisp 1080p/4K detail while capping bandwidth over local Wi-Fi or fast remote connections.",
      video: "Transcode (H.264/HEVC)",
      audio: "AAC / AC3 Stereo or 5.1",
      container: "HLS",
      bitrate: "20 Mbps"
    },
    t10: {
      mode: "Transcode · 10 Mbps HLS",
      color: "#a855f7",
      title: "Balanced 1080p streaming",
      desc: "Ideal everyday cap when streaming high-bitrate remuxes to another room or over typical broadband.",
      video: "Transcode (1080p)",
      audio: "AAC / AC3",
      container: "HLS",
      bitrate: "10 Mbps"
    },
    t8: {
      mode: "Transcode · 8 Mbps HLS",
      color: "#a855f7",
      title: "Remote-friendly 1080p",
      desc: "Smooth playback on congested Wi-Fi or remote Jellyfin servers with limited upload bandwidth.",
      video: "Transcode (1080p)",
      audio: "AAC",
      container: "HLS",
      bitrate: "8 Mbps"
    },
    t4: {
      mode: "Transcode · 4 Mbps HLS",
      color: "#f5b96b",
      title: "Low-bandwidth 720p stream",
      desc: "Prioritizes uninterrupted playback when network throughput drops below HD thresholds.",
      video: "Transcode (720p)",
      audio: "AAC",
      container: "HLS",
      bitrate: "4 Mbps"
    },
    t2: {
      mode: "Transcode · 2 Mbps HLS",
      color: "#f5b96b",
      title: "Ultra-light fallback stream",
      desc: "Minimal bandwidth tier for slow connections, keeping audio and subtitles cleanly synced.",
      video: "Transcode (480p/720p)",
      audio: "AAC",
      container: "HLS",
      bitrate: "2 Mbps"
    }
  };

  const streamBtns = document.querySelectorAll("[data-stream]");
  const pipeDot = document.getElementById("pipeDot");
  const pipeMode = document.getElementById("pipeMode");
  const pipeTitle = document.getElementById("pipeTitle");
  const pipeDesc = document.getElementById("pipeDesc");
  const pipeVideo = document.getElementById("pipeVideo");
  const pipeAudio = document.getElementById("pipeAudio");
  const pipeContainer = document.getElementById("pipeContainer");
  const pipeBitrate = document.getElementById("pipeBitrate");

  streamBtns.forEach((btn) => {
    btn.addEventListener("click", () => {
      const s = STREAMS[btn.getAttribute("data-stream")];
      if (!s) return;
      streamBtns.forEach((b) => b.classList.toggle("active", b === btn));
      if (pipeDot) {
        pipeDot.style.background = s.color;
        pipeDot.style.boxShadow = `0 0 10px ${s.color}`;
      }
      if (pipeMode) {
        pipeMode.textContent = s.mode;
        pipeMode.style.color = s.color;
      }
      if (pipeTitle) pipeTitle.textContent = s.title;
      if (pipeDesc) pipeDesc.textContent = s.desc;
      if (pipeVideo) pipeVideo.textContent = s.video;
      if (pipeAudio) pipeAudio.textContent = s.audio;
      if (pipeContainer) pipeContainer.textContent = s.container;
      if (pipeBitrate) pipeBitrate.textContent = s.bitrate;
    });
  });

  // --- Watch Paths Explorer (real entries from assets/watch_paths/) ---
  const FRANCHISES = {
    mcu: {
      name: "Marvel Cinematic Universe",
      total: 62,
      release: [
        ["Iron Man", "2008 · Movie · Phase One"],
        ["The Incredible Hulk", "2008 · Movie · Phase One"],
        ["Iron Man 2", "2010 · Movie · Phase One"],
        ["Thor", "2011 · Movie · Phase One"],
        ["Captain America: The First Avenger", "2011 · Movie · Phase One"],
        ["The Avengers", "2012 · Movie · Phase One"]
      ],
      chronological: [
        ["Eyes of Wakanda", "2025 · Series · Phase Six"],
        ["Captain America: The First Avenger", "2011 · Movie · Phase One"],
        ["Captain Marvel", "2019 · Movie · Phase Three"],
        ["Iron Man", "2008 · Movie · Phase One"],
        ["Iron Man 2", "2010 · Movie · Phase One"],
        ["The Incredible Hulk", "2008 · Movie · Phase One"]
      ]
    },
    starwars: {
      name: "Star Wars",
      total: 31,
      release: [
        ["Episode IV — A New Hope", "1977 · Movie · Age of Rebellion"],
        ["Episode V — The Empire Strikes Back", "1980 · Movie · Age of Rebellion"],
        ["Episode VI — Return of the Jedi", "1983 · Movie · Age of Rebellion"],
        ["Episode I — The Phantom Menace", "1999 · Movie · Fall of the Jedi"],
        ["Episode II — Attack of the Clones", "2002 · Movie · Fall of the Jedi"],
        ["Episode III — Revenge of the Sith", "2005 · Movie · Fall of the Jedi"]
      ],
      chronological: [
        ["The Acolyte", "2024 · Series · The High Republic"],
        ["Episode I — The Phantom Menace", "1999 · Movie · Fall of the Jedi"],
        ["Episode II — Attack of the Clones", "2002 · Movie · Fall of the Jedi"],
        ["Star Wars: The Clone Wars", "2008 · Movie · Fall of the Jedi"],
        ["The Clone Wars (Seasons 1–6)", "2008 · Series · Fall of the Jedi"],
        ["Tales of the Jedi", "2022 · Series · Fall of the Jedi"]
      ]
    },
    "middle-earth": {
      name: "Middle-earth",
      total: 10,
      release: [
        ["The Fellowship of the Ring", "2001 · Movie · War of the Ring"],
        ["The Two Towers", "2002 · Movie · War of the Ring"],
        ["The Return of the King", "2003 · Movie · War of the Ring"],
        ["The Hobbit: An Unexpected Journey", "2012 · Movie · The Hobbit"],
        ["The Hobbit: The Desolation of Smaug", "2013 · Movie · The Hobbit"],
        ["The Hobbit: Battle of the Five Armies", "2014 · Movie · The Hobbit"]
      ],
      chronological: [
        ["The Rings of Power (Season 1)", "2022 · Series · The Second Age"],
        ["The Rings of Power (Season 2)", "2024 · Series · The Second Age"],
        ["The Rings of Power (Season 3)", "2026 · Series · The Second Age"],
        ["The War of the Rohirrim", "2024 · Movie · War of the Rohirrim"],
        ["The Hobbit: An Unexpected Journey", "2012 · Movie · The Hobbit"],
        ["The Hobbit: The Desolation of Smaug", "2013 · Movie · The Hobbit"]
      ]
    },
    "harry-potter": {
      name: "Harry Potter / Wizarding World",
      total: 11,
      release: [
        ["Harry Potter and the Sorcerer's Stone", "2001 · Movie · Hogwarts Years"],
        ["Harry Potter and the Chamber of Secrets", "2002 · Movie · Hogwarts Years"],
        ["Harry Potter and the Prisoner of Azkaban", "2004 · Movie · Hogwarts Years"],
        ["Harry Potter and the Goblet of Fire", "2005 · Movie · Hogwarts Years"],
        ["Harry Potter and the Order of the Phoenix", "2007 · Movie · Second Wizarding War"],
        ["Harry Potter and the Half-Blood Prince", "2009 · Movie · Second Wizarding War"]
      ],
      chronological: [
        ["Fantastic Beasts and Where to Find Them", "2016 · Movie · Fantastic Beasts"],
        ["The Crimes of Grindelwald", "2018 · Movie · Fantastic Beasts"],
        ["The Secrets of Dumbledore", "2022 · Movie · Fantastic Beasts"],
        ["Harry Potter and the Sorcerer's Stone", "2001 · Movie · Hogwarts Years"],
        ["Harry Potter and the Chamber of Secrets", "2002 · Movie · Hogwarts Years"],
        ["Harry Potter and the Prisoner of Azkaban", "2004 · Movie · Hogwarts Years"]
      ]
    },
    dcau: {
      name: "DC Animated Universe (DCAU)",
      total: 13,
      release: [
        ["Batman: The Animated Series", "1992 · Series · Gotham"],
        ["Batman: Mask of the Phantasm", "1993 · Movie · Gotham"],
        ["Superman: The Animated Series", "1996 · Series · Metropolis"],
        ["The New Batman Adventures", "1997 · Series · Gotham"],
        ["Batman & Mr. Freeze: SubZero", "1998 · Movie · Gotham"],
        ["Batman Beyond", "1999 · Series · Neo-Gotham"]
      ],
      chronological: [
        ["Batman: The Animated Series", "1992 · Series · Gotham"],
        ["Batman: Mask of the Phantasm", "1993 · Movie · Gotham"],
        ["Batman & Mr. Freeze: SubZero", "1998 · Movie · Gotham"],
        ["Superman: The Animated Series", "1996 · Series · Metropolis"],
        ["The New Batman Adventures", "1997 · Series · Gotham"],
        ["Batman: Mystery of the Batwoman", "2003 · Movie · Gotham"]
      ]
    }
  };

  let curFranchise = "mcu";
  let curOrder = "release";
  const pathsTitle = document.getElementById("pathsTitle");
  const pathsCount = document.getElementById("pathsCount");
  const pathsList = document.getElementById("pathsList");
  const franchiseBtns = document.querySelectorAll("[data-franchise]");
  const orderBtns = document.querySelectorAll("[data-order]");

  function renderPaths() {
    const f = FRANCHISES[curFranchise];
    if (!f || !pathsList) return;
    if (pathsTitle) pathsTitle.textContent = f.name;
    if (pathsCount) pathsCount.textContent = `${f.total} entries · showing first 6`;
    pathsList.innerHTML = "";
    f[curOrder].forEach(([title, sub], i) => {
      const li = document.createElement("li");
      li.className = "path-node";
      li.style.animationDelay = `${i * 35}ms`;
      const num = document.createElement("span");
      num.className = "path-num";
      num.textContent = String(i + 1).padStart(2, "0");
      const info = document.createElement("div");
      info.className = "path-info";
      const t = document.createElement("span");
      t.className = "path-title";
      t.textContent = title;
      const s = document.createElement("span");
      s.className = "path-sub";
      s.textContent = sub;
      info.append(t, s);
      li.append(num, info);
      pathsList.appendChild(li);
    });
  }

  franchiseBtns.forEach((btn) => {
    btn.addEventListener("click", () => {
      curFranchise = btn.getAttribute("data-franchise");
      franchiseBtns.forEach((b) => b.classList.toggle("active", b === btn));
      renderPaths();
    });
  });

  orderBtns.forEach((btn) => {
    btn.addEventListener("click", () => {
      curOrder = btn.getAttribute("data-order");
      orderBtns.forEach((b) => {
        const active = b === btn;
        b.classList.toggle("active", active);
        b.setAttribute("aria-selected", String(active));
      });
      renderPaths();
    });
  });
  renderPaths();

  // --- Install Method Tabs ---
  const instTabs = document.querySelectorAll("[data-inst-tab]");
  const instPanels = document.querySelectorAll("[data-inst-panel]");
  instTabs.forEach((tab) => {
    tab.addEventListener("click", () => {
      const target = tab.getAttribute("data-inst-tab");
      instTabs.forEach((t) => {
        const active = t === tab;
        t.classList.toggle("active", active);
        t.setAttribute("aria-selected", String(active));
      });
      instPanels.forEach((p) => {
        p.classList.toggle("active", p.getAttribute("data-inst-panel") === target);
      });
    });
  });

  // --- Lightbox ---
  const lightbox = document.getElementById("lightbox");
  const lightboxImg = document.getElementById("lightboxImg");
  const lightboxCaption = document.getElementById("lightboxCaption");

  function openLightbox(src, caption) {
    if (!lightbox || !lightboxImg) return;
    lightboxImg.src = src;
    lightboxImg.alt = caption || "Prism screenshot";
    if (lightboxCaption) lightboxCaption.textContent = caption || "";
    lightbox.hidden = false;
    document.body.style.overflow = "hidden";
  }

  function closeLightbox() {
    if (!lightbox) return;
    lightbox.hidden = true;
    document.body.style.overflow = "";
  }

  document.querySelectorAll("[data-lightbox]").forEach((btn) => {
    btn.addEventListener("click", () => {
      openLightbox(btn.getAttribute("data-lightbox"), btn.getAttribute("data-caption"));
    });
  });

  document.querySelectorAll("[data-close-lightbox]").forEach((el) => {
    el.addEventListener("click", closeLightbox);
  });

  document.addEventListener("keydown", (e) => {
    if (e.key === "Escape" && lightbox && !lightbox.hidden) {
      closeLightbox();
    }
  });

  // --- Live GitHub API Hydration (repo stars + latest release .ipk) ---
  async function hydrateGitHub() {
    try {
      const [repoRes, relRes] = await Promise.allSettled([
        fetch(`https://api.github.com/repos/${REPO}`, { headers: { Accept: "application/vnd.github+json" } }),
        fetch(`https://api.github.com/repos/${REPO}/releases/latest`, { headers: { Accept: "application/vnd.github+json" } })
      ]);

      if (repoRes.status === "fulfilled" && repoRes.value.ok) {
        const repoData = await repoRes.value.json();
        const starsEl = document.getElementById("navStars");
        if (starsEl && typeof repoData.stargazers_count === "number") {
          starsEl.textContent = `★ ${repoData.stargazers_count}`;
          starsEl.hidden = false;
        }
      }

      if (relRes.status === "fulfilled" && relRes.value.ok) {
        const rel = await relRes.value.json();
        const tag = rel.tag_name || "v0.8.0";
        const ipkAsset = (rel.assets || []).find((a) => typeof a.name === "string" && a.name.endsWith(".ipk"));
        const downloadUrl = ipkAsset?.browser_download_url || rel.html_url || `https://github.com/${REPO}/releases/latest`;

        const navVer = document.getElementById("navVersion");
        const navBtn = document.getElementById("navReleaseBtn");
        const heroBtn = document.getElementById("heroDownloadBtn");
        const heroLbl = document.getElementById("heroDownloadLabel");
        const relTag = document.getElementById("releaseTag");
        const relName = document.getElementById("releaseName");
        const relMeta = document.getElementById("releaseMeta");
        const relBtn = document.getElementById("releaseDownloadBtn");
        const relLbl = document.getElementById("releaseDownloadLabel");
        const manualIpk = document.getElementById("manualIpkName");

        if (navVer) navVer.textContent = tag;
        if (navBtn) navBtn.href = rel.html_url || downloadUrl;
        if (heroBtn) heroBtn.href = downloadUrl;
        if (heroLbl) heroLbl.textContent = `Download ${tag} (.ipk)`;
        if (relTag) relTag.textContent = tag;
        if (relName) relName.textContent = rel.name || `Prism ${tag}`;
        if (relBtn) relBtn.href = downloadUrl;
        if (relLbl) relLbl.textContent = ipkAsset ? `Download ${ipkAsset.name}` : `Download ${tag}`;
        if (manualIpk && ipkAsset?.name) manualIpk.textContent = ipkAsset.name;

        if (relMeta && rel.published_at) {
          const dt = new Date(rel.published_at);
          const dateStr = isNaN(dt) ? "" : dt.toLocaleDateString(undefined, { year: "numeric", month: "short", day: "numeric" });
          const sizeStr = ipkAsset?.size ? ` · ${(ipkAsset.size / (1024 * 1024)).toFixed(1)} MB` : "";
          relMeta.textContent = `${dateStr ? `Released ${dateStr}` : "Latest Release"}${sizeStr} · LG webOS 3+ ARMv7`;
        }

        if (rel.body) {
          const bullets = rel.body
            .split(/\r?\n/)
            .map((l) => l.trim())
            .filter((l) => /^[-*]\s+/.test(l))
            .slice(0, 4)
            .map((l) => l.replace(/^[-*]\s+/, "").replace(/\*\*/g, "").replace(/`/g, ""));
          const ul = document.getElementById("releaseHighlights");
          if (ul && bullets.length) {
            ul.innerHTML = "";
            bullets.forEach((b) => {
              const li = document.createElement("li");
              li.textContent = b;
              ul.appendChild(li);
            });
          }
        }
      }
    } catch {
      // Silent fallback to static v0.8.0 content
    }
  }

  hydrateGitHub();
})();
