<div align="center">

<img src="../pics/logo.svg" width="84" alt="Mica icon">

<h1>Mica</h1>

<p><strong>A lightweight native screenshot, pin and recording tool for Windows and Apple Silicon Mac</strong></p>

<p>
  <a href="../README.md">简体中文</a> ·
  <a href="README.zh-TW.md">繁體中文</a> ·
  <strong>English</strong>
</p>

<p>
  <a href="https://github.com/dark-hxx/Mica/releases"><img src="https://img.shields.io/github/v/release/dark-hxx/Mica?style=flat-square&color=15AC70&label=Release" alt="Latest Release"></a>
  <img src="https://img.shields.io/badge/Windows-10%20%2F%2011%20x64-2563EB?style=flat-square" alt="Windows 10 / 11 x64">
  <img src="https://img.shields.io/badge/macOS-14%2B%20Apple%20Silicon-555555?style=flat-square" alt="macOS 14+ Apple Silicon">
  <img src="https://img.shields.io/badge/Windows%20Stack-C11%20%2B%20x86--64%20ASM-0F172A?style=flat-square" alt="Windows C11 + x86-64 ASM">
  <a href="../LICENSE"><img src="https://img.shields.io/badge/License-MIT-15AC70?style=flat-square" alt="MIT License"></a>
  <a href="https://github.com/dark-hxx/Mica/stargazers"><img src="https://img.shields.io/github/stars/dark-hxx/Mica?style=flat-square&color=334155" alt="GitHub Stars"></a>
</p>

<p>
  <a href="#-highlights">Highlights</a> ·
  <a href="#-showcase">Showcase</a> ·
  <a href="#-get-started">Get Started</a> ·
  <a href="#-ai-agent--cli">AI Agent &amp; CLI</a> ·
  <a href="../FEATURES.md">Features</a> ·
  <a href="../CHANGELOG.md">Changelog</a> ·
  <a href="https://github.com/dark-hxx/Mica/releases">Download</a>
</p>

<br>

<img src="../pics/hero.png" width="100%" alt="Mica hero showcase: capture, annotations, color picker, QR detection, and recording">

</div>

<br>

## ✨ Highlights

| Area | What you get |
| --- | --- |
| **📸 Capture &amp; Annotate** | Smart region, window &amp; UI control snapping (including dark-mode panels and wheel nesting); curved arrows, 2× supersampled text, transparent numbered callouts, highlighters, brush mosaic, and full undo / redo |
| **🎨 Screenshot Beautify** | **10 mesh backdrops**, **7 frame styles** (macOS window, browser, stacked cards, MacBook Pro Space Black / Silver) and 3 padding presets (compact by default), with true 32bpp alpha PNG output |
| **📌 Pins, Scroll &amp; QR** | Always-on-top image and text pins with **in-place annotation / 90° rotation / flips / click-through**, manual or automatic long-scroll stitching and QR decoding; both platforms support the top-edge pin shelf |
| **🔤 Local OCR &amp; Privacy** | Windows supports PP-OCRv6 and translation. macOS uses Vision OCR and supports privacy masking and translation. |
| **🌈 Native HDR** | On macOS 15+ with a compatible HDR display, screenshots can preserve highlights in 16-bit BT.2020 PQ PNG. The clipboard offers HDR PNG and SDR TIFF together. Pins retain EDR highlights, and HDR recording uses 10-bit HEVC when enabled. SDR remains the default |
| **🎬 Recording &amp; Measurement** | Region **MP4 (H.264)** &amp; delta-compressed **GIF** recording with cursor and click ripples. MP4 supports system audio and mic input. Both platforms have a color picker. Both include a screen ruler and crosshairs. |
| **🤖 AI Agent &amp; CLI** | `Mica.com` and `mica` expose monitor/window listing, targeted capture, auto-scroll, privacy redaction, batch annotation, recording, headless local OCR with bounding boxes, and clipboard/pin control — plus one-click `PATH` &amp; Skill setup in **Settings → AI Agent** |

> The Windows build uses **C11 + x86-64 assembly** and native APIs (DXGI / D3D11 / GDI), with **zero C runtime**. The macOS build uses Swift and AppKit. The UI ships in **8 languages**.

<br>

## 🖼️ Showcase

These screenshots show the Windows build. See the [feature list](../FEATURES.md) for platform differences.

<div align="center">

<img src="../pics/demo-edit.png" width="100%" alt="Capture and annotate showcase">
<p><sub><b>Capture &amp; annotate</b> — Curved arrows, focus rings, highlighters, transparent numbered callouts, and mosaic redaction in a sleek dual-row toolbar</sub></p>

<br>

<img src="../pics/demo-beautify.png" width="100%" alt="Screenshot beautify showcase">
<p><sub><b>Screenshot beautify</b> — 10 mesh backdrops, 7 frame styles &amp; 3 paddings; toggle with <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>B</kbd> and export true-alpha PNGs</sub></p>

<br>

<p>
  <img src="../pics/demo-select.png" width="49.2%" alt="Smart control snap and color picker">&nbsp;<img src="../pics/demo-pin.png" width="49.2%" alt="Desktop pins, live text and QR decoding">
</p>
<p><sub><b>Left: Smart control snap &amp; magnifier</b> (dark-UI aware; press <kbd>C</kbd> to copy color) &nbsp;·&nbsp; <b>Right: Pins &amp; live text</b> (drag-select copy, pure-C QR decoding &amp; click-through)</sub></p>

<br>

<img src="../pics/demo-ocr.png" width="100%" alt="OCR, privacy masking and collapsible translation showcase">
<p><sub><b>OCR, privacy &amp; translation</b> — Local PP-OCRv6 / Windows OCR, automatic IP &amp; avatar masking, and a collapsible A/文 floating button</sub></p>

<br>

<img src="../pics/demo-long.png" width="100%" alt="Scrolling long capture showcase">
<p><sub><b>Scrolling capture</b> — Live stitched minimap strip that strips duplicate floating buttons, sticky headers &amp; bottom bars</sub></p>

<br>

<p>
  <img src="../pics/demo-record.png" width="49.2%" alt="Region recording MP4 and GIF showcase">&nbsp;<img src="../pics/demo-settings.png" width="49.2%" alt="Windows preferences and live-preview toolbar customization">
</p>
<p><sub><b>Left: Region recording</b> (MP4 / delta GIF, system audio &amp; click ripples) &nbsp;·&nbsp; <b>Right: Windows preferences &amp; toolbar editor</b> (12 native pages, emerald theme &amp; drag-and-drop live preview)</sub></p>

</div>

<br>

## 🚀 Get started

Download the Windows installer or portable archive from [Releases](https://github.com/dark-hxx/Mica/releases). The macOS release will provide `Mica-macOS-arm64.dmg`. Windows runs in the system tray. The macOS build is a menu bar app for Apple Silicon.

### macOS 14+ (Apple Silicon)

When the macOS release is published, download `Mica-macOS-arm64.dmg` from Releases, drag Mica to Applications, then open it. For a non-notarized build, use **System Settings → Privacy & Security → Open Anyway** on the first launch. Mica stays out of the Dock and provides capture, recording and preferences from its camera icon in the menu bar.

Grant **Screen Recording** when macOS prompts during the first capture or recording. Automatic scrolling and window-control snapping need **Accessibility** access. Grant microphone access only when recording microphone audio. Ordinary screenshots do not require Accessibility access.

macOS supports capture, annotation, beautification, desktop pins, QR decoding, long capture, Vision OCR and privacy masking, MP4 / GIF recording, color picking, eight-language preferences and GitHub update notifications. It also includes the pin shelf, translation, a screen ruler, toolbar customization, native HDR and AI Agent settings. `mica mcp` provides local MCP tools, and online translation requires explicit permission. Ad-hoc builds offer manual downloads. Signed builds can verify and install updates.

| macOS shortcut | Action | With a selection | Action |
| --- | --- | --- | --- |
| ⌃⌥A | Capture | ⌘C / ⌘S | Copy / save |
| ⌃⌥P | Pin a clipboard image | ⌘T / ⌘L | Pin / scrolling capture |
| ⌃Tab / ⌃⇧Tab | Switch preferences tabs | ⌘O / ⇧⌘O | OCR / privacy masking |
| ⌃⇧P | Pause or resume recording | ⇧⌘R / ⇧⌘G | Record MP4 / GIF |

See the [macOS guide](mac-guide.md) for installation, permissions and build steps.

### Windows default hotkeys

| Shortcut | Action | Shortcut | Action |
| --- | --- | --- | --- |
| <kbd>F1</kbd> | Region / window capture | <kbd>Enter</kbd> / <kbd>Ctrl</kbd>+<kbd>C</kbd> | Copy capture |
| <kbd>Shift</kbd>+<kbd>F1</kbd> / <kbd>Alt</kbd>+<kbd>F1</kbd> | Quick / delayed capture | <kbd>Ctrl</kbd>+<kbd>S</kbd> / <kbd>Ctrl</kbd>+<kbd>T</kbd> | Save / pin to screen |
| <kbd>F3</kbd> / <kbd>Shift</kbd>+<kbd>F3</kbd> | Pin / toggle all pins | <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>B</kbd> | Toggle beautify |
| <kbd>F4</kbd> / <kbd>Ctrl</kbd>+<kbd>O</kbd> | OCR capture / selection OCR | <kbd>Ctrl</kbd>+<kbd>L</kbd> | Scrolling capture |
| <kbd>Alt</kbd>+<kbd>F3</kbd> / <kbd>Ctrl</kbd>+<kbd>Alt</kbd>+<kbd>F3</kbd> | Pin shelf / click-through | <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>R</kbd> / <kbd>G</kbd> | Record MP4 / GIF |

> Full reference in [Features (Simplified Chinese)](../FEATURES.md) and the [translation guide](translation.md).

<br>

## 🤖 AI Agent &amp; CLI

**macOS** Install `mica` and the Skill in Settings → AI Agent. Run `mica status --json` to check the app status. See the [CLI guide](agent-cli.md).

**Windows**

`Mica.com` gives scripts and AI coding agents (Claude Code, Cursor, Antigravity, Codex, Grok, etc.) a native JSON CLI with zero Node.js or Python runtime dependency. Open **Settings → AI Agent** for one-click `PATH` &amp; Skill setup, or run:

```powershell
# Install the standard Agent Skill
npx skills add dark-hxx/Mica -g

# Quick CLI examples
Mica.com windows --json
Mica.com capture --window active --beautify ocean --beautify-frame macos --temp --json
Mica.com ocr --image shot.png --json
```

See the [Agent &amp; CLI guide (Simplified Chinese)](agent-cli.md) and [skills/mica/SKILL.md](../skills/mica/SKILL.md) for every command, exit code, and safety toggle.

<details>
<summary><b>🛠️ Build from source (MinGW-w64 · zero CRT)</b></summary>

<br>

Put MinGW-w64 `gcc` and `windres` on `PATH` and run:

```powershell
.\build.bat
.\build\Mica.com help
.\build\Mica.com version
```

</details>

<details>
<summary><b>🛠️ Build the macOS app (Apple Silicon)</b></summary>

With Apple Command Line Tools installed, run from the repository root:

```sh
bash mac/scripts/build_app.sh
bash mac/scripts/package_dmg.sh
```

The app and DMG are written to `build/mac/`. The default is ad-hoc signing. See the [macOS guide](mac-guide.md) for Developer ID signing and notarization environment variables.

</details>

<br>

## 🙏 Credits &amp; license

Mica is based on [MrTangLuyao/sniplite](https://github.com/MrTangLuyao/sniplite), migrated from [dark-hxx/sniplite](https://github.com/dark-hxx/sniplite). Thanks to the original author and contributors.

The current source code is licensed under [MIT](../LICENSE), retaining original copyright notices. Third-party OCR, offline translation and model components carry their own licenses: see the [OCR](../res/ocr-notice.txt), [offline translation](../res/translate-notice.txt) and [paragraph model](../res/line2para-license.txt) notices.
