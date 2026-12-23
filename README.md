<div align="center">

# OBS Multistream

<img src="https://count.getloli.com/@marek-codex.obs-multistream?theme=booru-lewd" alt="README image loads — anime counter" width="480" />

<br />

[![Latest Release](https://img.shields.io/github/v/release/Marek-Codex/obs-multistream?style=flat-square&color=3CA0FF&label=Release)](https://github.com/Marek-Codex/obs-multistream/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/Marek-Codex/obs-multistream/total?style=flat-square&color=A03CFF&label=Downloads)](https://github.com/Marek-Codex/obs-multistream/releases)
[![Stars](https://img.shields.io/github/stars/Marek-Codex/obs-multistream?style=flat-square&color=F0B35A&label=Stars)](https://github.com/Marek-Codex/obs-multistream/stargazers)
![OBS Studio 33+](https://img.shields.io/badge/OBS%20Studio-33%2B-3CA0FF?style=flat-square&logo=obsstudio&logoColor=white)
![Rust + C++17](https://img.shields.io/badge/Rust%20%2B%20C%2B%2B17-Core-A03CFF?style=flat-square&logo=rust&logoColor=white)
![36 Platforms](https://img.shields.io/badge/Platforms-36%20Built--In-4ED6A7?style=flat-square)
![Windows x64](https://img.shields.io/badge/Windows-x64-07111C?style=flat-square&logo=windows&logoColor=white)
[![License: MIT](https://img.shields.io/badge/license-MIT-4ED6A7?style=flat-square)](LICENSE)
[![Twitch](https://img.shields.io/badge/Twitch-marekcodex-A03CFF?style=flat-square&logo=twitch&logoColor=white)](https://twitch.tv/marekcodex)
[![Ko-fi](https://img.shields.io/badge/Ko--fi-Support%20Plexus%20Forge-3CA0FF?style=flat-square&logo=kofi&logoColor=white)](https://ko-fi.com/marekcodex)

</div>

Lightweight, zero-copy multistreaming for **OBS Studio 33+** over **RTMP/RTMPS, WebRTC (WHIP), SRT, and RIST** — built in Rust + C++17 by **Plexus Forge** (**MarekCodex**).

> Multistreaming shouldn't double your GPU encode load, eat half your system RAM, or drop you into a cluttered wall of sliders. Pick a platform, paste your key, and hit your normal **Start Streaming** button — if the codec matches, it piggybacks straight off OBS's existing encoder for **0% extra GPU/CPU**.

---

## What It Does

Plug-and-play out of the box, with the levers tucked cleanly behind collapsible sections if you actually need them:

- **Zero-copy encoder sharing & sibling pooling** — Borrows OBS's main stream encoder (or recording encoder) by default. When two destinations need identical dedicated settings (bitrate, resolution, FPS, scene), they automatically share a single pooled encoder instead of spinning up duplicates.
- **Smart GPU H.264 auto-fallback** — Streaming AV1 or HEVC to YouTube while pushing to an H.264-only site like Twitch, Kick, or Razo? It probes **NVENC → QSV → AMF → x264** automatically instead of dumping you onto CPU encoding.
- **Follow OBS VOD Track (strict safety)** — Reads your configured Twitch VOD track directly from OBS so DMCA music stays off secondary feeds and VODs. If the VOD track isn't available, it refuses to launch instead of silently leaking Track 1.
- **OBS Stream Delay & Auto-Reconnect mirroring** — Extra outputs automatically match your OBS profile's Stream Delay and Auto-Reconnect settings so every platform stays in sync.
- **Optional per-destination controls** — Start delay (`0–60 s`), dedicated scene override (refcounted `obs_view_t` lease pool), custom resolution/FPS divisor, custom encoder properties, RTMP auth, and non-destructive SRT query editing (`streamid`, `passphrase`, `latency`, `mode`).
- **Live pre-flight & telemetry** — Shows zero-copy vs. dedicated encode status before you save, plus aggregate live bitrate (`● 2 LIVE · 12.1 Mbps`), dropped frames, congestion warnings, and uptime on every card.
- **Hotkeys & safe config** — Per-destination and global Start/Stop All hotkeys, one-click **Duplicate**, **shareable template export** (strips stream keys, auth passwords, and SRT passphrases), and atomic `.tmp` + `.bak` saves with a read-only lock if a config file is ever corrupted.
- **Plexus Forge Signature UI & zero DLL soup** — Consistent Plexus Forge cards, pills, and vector icons tuned for OBS 33 `Yami` dark and light themes. Under **1 MB** total with **zero `Qt6Svg.dll`** (all brand icons are compiled single-path vectors rendered via `QPainterPath`).

---

## 36 Built-In Platforms & 4 Protocols

Supports **RTMP/RTMPS**, **WebRTC (WHIP)**, **SRT**, and **RIST** (auto-detected from URL scheme) with a searchable, category-filtered picker:

| Category | Built-In Platforms |
| :--- | :--- |
| **Popular (8)** | Twitch, YouTube, Kick, TikTok, X (Twitter), Rumble, Facebook, Instagram |
| **Creator & Gaming (13)** | Razo, Parti, Velora *(WHIP)*, CHZZK, SOOP, Bilibili, Niconico, Nimo TV, Steam, VK Video Live, DLive, Vaughn Live, AngelThump |
| **Art & Social (6)** | Picarto, Piczel.tv, Mixcloud, LinkedIn, Vimeo, Telegram Live |
| **Open & Indie (3)** | Odysee, Owncast, PeerTube |
| **Pro & Custom (6)** | Restream, Cloudflare Stream *(WHIP)*, Mux, Livepeer Studio, Amazon IVS, Custom (RTMP / WHIP / SRT / RIST) |

*(Portrait canvas is intentionally left out — this stays focused on fast, rock-solid multi-output streaming.)*

---

## Installation

### Option A: Windows Installer (Recommended)
1. Download **`obs-multistream-1.0.4-windows-x64-installer.exe`** from [Releases](https://github.com/Marek-Codex/obs-multistream/releases).
2. Close OBS Studio and run the installer.
   - Checks if OBS is running, detects existing installs cleanly, and registers in Windows **Installed Apps** for easy updates/uninstall.

### Option B: Portable ZIP
1. Download **`obs-multistream-1.0.4-windows-x64.zip`** from [Releases](https://github.com/Marek-Codex/obs-multistream/releases).
2. Close OBS Studio and extract the `obs-multistream` folder into:
   - **Standard Windows OBS:** `C:\ProgramData\obs-studio\plugins\` → `C:\ProgramData\obs-studio\plugins\obs-multistream\obs-multistream.dll` + `data\`
   - **Portable OBS (`portable_mode` / `--portable`):** `<OBS root>\plugins\` *(portable OBS ignores `ProgramData`)*
3. If upgrading via ZIP from an older release, delete any legacy `obs-multistream\bin\64bit\` folder after extracting so OBS loads only the new flattened DLL without a legacy warning.
4. Reopen OBS Studio.

---

## Quick 3-Step Setup

1. Open **`Docks → Multistream`**.
2. Click **`Add`**, pick your platform (or search across all 36), paste your server URL / stream key, and check the green pre-flight bar at the bottom.
3. Click **`Add Destination`**, then just hit OBS's normal **Start Streaming** button (or use the card's inline **Start** button / **Start All**).

> **Tip:** Leaving **Connection, delay & SRT options** and **Output overrides** closed gives you automatic zero-copy streaming. Double-click any card to edit, or right-click / click **`⋯`** to duplicate, open its dashboard, reorder, or remove.

---

## Under the Hood

- **Pure-Rust core (`crates/multistream-core`)**: 36-platform catalog with compile-time perceptual luminance ink selection, full W3C SVG path compiler (including arcs → cubics), URL protocol inference & non-destructive SRT query updater/stripper, encoder-sharing & VOD-track launch planner, stop-code formatter, and atomic `.tmp` + `.bak` JSON store with legacy export import.
- **C ABI staticlib (`crates/obs-multistream-ffi`)**: thin JSON boundary linked statically into the plugin DLL.
- **Thin C++17 / Qt6 shell (`ui/`)**: refcounted `SceneViewLease` (`obs_view_t` destroyed strictly after `obs_encoder_release`), generation-guarded queued signal callbacks, hotkey manager, OBS `Yami`-aware `PlexusUi` tokens, and `2×` HiDPI `QPainterPath` icon rendering.
- **Zero extra runtime DLLs**: links only against `obs.dll`, `obs-frontend-api.dll`, `Qt6Core`/`Gui`/`Widgets`, and stock Windows/MSVC runtimes — no `Qt6Svg.dll`, no `libcurl.dll`, no `onnxruntime.dll`.

### Workspace Layout

```text
crates/
  multistream-core/     # Pure-Rust planner, 36 platforms, SVG compiler, URL/SRT, atomic config store
  obs-multistream-ffi/  # Static C ABI bridge
include/                # C ABI header (multistream_ffi.h)
ui/                     # Native OBS 33 Qt6 dock, cards, add/edit dialog, controller, hotkeys, PlexusUi
data/locale/            # OBS locale strings (en-US.ini)
installer/              # Inno Setup 6 Windows installer script
scripts/                # bootstrap-deps.ps1 and build.ps1
```

---

## Building & Packaging from Source

Requires Windows x64, Visual Studio 2022 Build Tools (C++ + CMake + Ninja), Rust (`x86_64-pc-windows-msvc`), and optionally [Inno Setup 6](https://jrsoftware.org/isinfo.php) for the `.exe` installer.

```powershell
# 1. Bootstrap OBS 33 headers/libs & Qt 6.11.1 into .deps\
.\scripts\bootstrap-deps.ps1

# 2. Lint, test & build obs-multistream.dll
cargo fmt --all -- --check
cargo clippy --workspace --all-targets -- -D warnings
.\scripts\build.ps1

# 3. Package portable ZIP + installer + SHA256SUMS.txt in dist\
.\package.ps1 -SkipBuild

# 4. Optional local install (close OBS first)
.\install.ps1 -SkipBuild
```

---

## Credits & Inspiration

- Original multi-output workflow inspiration: [sorayuki/obs-multi-rtmp](https://github.com/sorayuki/obs-multi-rtmp)
- Brand vector icon inspiration: [theSVG](https://thesvg.org/)

---

## Stats & Star History

<div align="center">
<a href="https://star-history.com/#Marek-Codex/obs-multistream&Date">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="https://api.star-history.com/svg?repos=Marek-Codex/obs-multistream&type=Date&theme=dark" />
    <source media="(prefers-color-scheme: light)" srcset="https://api.star-history.com/svg?repos=Marek-Codex/obs-multistream&type=Date" />
    <img alt="OBS Multistream Star History Chart" src="https://api.star-history.com/svg?repos=Marek-Codex/obs-multistream&type=Date" width="600" />
  </picture>
</a>

<br />

![Last Commit](https://img.shields.io/github/last-commit/Marek-Codex/obs-multistream?style=flat-square&color=3CA0FF&label=Last%20Commit)
![Repo Size](https://img.shields.io/github/repo-size/Marek-Codex/obs-multistream?style=flat-square&color=A03CFF&label=Repo%20Size)
![Commit Activity](https://img.shields.io/github/commit-activity/m/Marek-Codex/obs-multistream?style=flat-square&color=4ED6A7&label=Commits%2Fmo)

</div>

> The README badges and anime counter are external images served by Shields.io and Moe Counter; the counter tracks image loads, not unique installs.

---

## Community & Support

Built by **MarekCodex** under **Plexus Forge** for the **Codex Plexus** community (*Guardians of Codex*).

- **Twitch:** [twitch.tv/marekcodex](https://twitch.tv/marekcodex)
- **Hub:** [marekcodex.tv](https://marekcodex.tv)
- **Ko-fi:** [ko-fi.com/marekcodex](https://ko-fi.com/marekcodex)

Licensed under the [MIT License](LICENSE).
