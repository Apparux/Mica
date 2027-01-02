---
name: mica
description: Capture macOS and Windows screenshots, auto-scroll long captures, mask sensitive PII, annotate/draw/add text on screenshots, record MP4/GIF video, inspect or save clipboard images/text, run offline local OCR with bounding boxes, pin reference images, and pick colors via Mica CLI. Use when the user asks to inspect their screen or an app window, capture scrolling content, redact sensitive text/avatars, mark up a screenshot with arrows/boxes/labels, record a bug repro GIF/MP4, read text from a screen area or image, save/inspect clipboard content, pin a diagram, or pick a color on macOS, Windows or WSL2.
---

# Mica

## macOS

In Mica → Settings → AI Agent, install the `mica` link. If the terminal cannot find it, use
`~/.local/bin/mica` or `/Applications/Mica.app/Contents/MacOS/Mica`. Replace `Mica.com` below with `mica`.
Run `mica status --json` first. Exit 3 means the app is installed and stopped.
Use `mica monitors --json` and `mica windows --json` for Quartz coordinates in points, with the main display's top left at (0,0).
Use `mica capture --wait --temp --json` for user selection. If headless capture is disabled (8), respect that preference.
Screen capture needs Screen Recording permission. Automated scrolling also needs Accessibility permission.
On `scroll_input_failed` ask the user to grant access in System Settings or use a single screenshot.
For automated scrolling, place the pointer inside the visible target window and use `--scroll-at` for a scrollable point in that same window.
File OCR uses the bundled Vision service. `mica update --json` checks the macOS release.
On macOS 15+ use `--hdr` with `mica capture` for a PQ PNG or `mica record` for a 10-bit HEVC MP4. Check the recording reply’s `hdr` flag for SDR fallback. Merge visible pins with `mica pin --merge grid`.
Use `mica mcp config` to configure the built-in stdio MCP server. MCP capture follows the same `cli_capture` preference. Only pass `allow_network: true` when the user authorizes online translation. Inline capture images are limited to 32 MiB Base64.

## Windows

Use `Mica.com` (Windows console front end; always invoke `.com` rather than `.exe` so stdout, JSON, and exit codes return synchronously). Always pass `--json` when parsing output programmatically.

## 1. Environment Check

Run a status check first:

```powershell
Mica.com status --json
```

- Exit `0` (`"running": true`) or exit `3` (`"running": false`) both confirm `Mica.com` is installed and emit JSON with `version`, `ocr_installed`, `cli_capture`, and `exe`.
- If `Mica.com` is not found on `PATH`: tell the user to add the Mica installation folder to Windows `PATH` (or download a release from `https://github.com/dark-hxx/Mica/releases`).
- Prefer `--once` when Mica is not already running (`"running": false`) and you only need a one-shot capture, OCR, clipboard export, or color pick so no background tray process is left behind unless desired.

## 2. Privacy & Selection Rules

Choose the narrowest capture scope that solves the user's request:

1. **Interactive user selection (default when target is ambiguous)** — e.g. *"look at this error"* or *"check what I'm pointing at"*:
   ```powershell
   Mica.com capture --wait --temp --timeout 120 --once --json
   ```
   The user selects the exact region and confirms; read the returned `"file"` path.
2. **Specific app window** — when the user names a window or asks to check an open app:
   ```powershell
   Mica.com windows --json
   Mica.com capture --window <hwnd|title|active> --temp --max-width 1600 --once --json
   ```
   Prefer `hwnd` (e.g. `0x001A0B2C`) when multiple windows match, or `active` for the foreground window.
3. **Specific coordinates or monitor**:
   - Known rectangle: `Mica.com capture --rect X,Y,W,H --temp --once --json`
   - Specific monitor: `Mica.com monitors --json` then `Mica.com capture --full --monitor 1 --temp --max-width 1920 --once --json`
4. **Full desktop (`--full`)**: only capture the entire virtual desktop when the user explicitly asks for the full screen.
5. **Do not invoke** `quit`, `settings`, or `update` unless the user explicitly requests them.
6. **Existing attachments first**: when the user provides an image path, read that file directly; do not capture the desktop or open an interactive overlay just to inspect it.
7. **Do not take over input**: ordinary inspection should use headless `capture` / `ocr` with a fixed window handle or rectangle. Do not activate windows, move the real pointer, click, or send global wheel/keyboard events to make a capture work. Interactive selection / color picking requires the user's participation; `scroll` requires an explicit request for automatic scrolling and the precautions below.

## 3. Command Reference (P0 + P1)

### Discover Monitors & Windows (no daemon required)

```powershell
Mica.com monitors --json
Mica.com windows --json
Mica.com windows --filter Code --json
```

- `monitors` returns `{index, name, x, y, width, height, work, scale, primary}`.
- `windows` returns `{hwnd, title, process, pid, x, y, width, height, active, minimized}` in Z-order.

### Capture Screen / Window / Region

```powershell
# Interactive box selection saved to a temp PNG
Mica.com capture --wait --temp --timeout 120 --once --json

# Headless window / monitor / region capture, scaled down for vision models
Mica.com capture --window active --temp --max-width 1600 --once --json
Mica.com capture --full --monitor 1 --temp --max-width 1920 --once --json
Mica.com capture --rect 0,0,800,600 --out shot.png --once --json
# Delayed headless capture (waits silently N seconds; resolves --window active when the timer fires)
Mica.com capture --delay 3 --window active --temp --once --json

# Capture & auto-redact sensitive PII (email, phone, avatars) before saving
Mica.com capture --window active --privacy --temp --once --json
Mica.com capture --wait --privacy --privacy-line --blur --temp --once --json

# Beautify capture with rounded frame, soft shadow, and restrained backdrop (transparent writes 32bpp RGBA PNG)
Mica.com capture --window active --beautify ocean --beautify-pad standard --beautify-frame glass --temp --once --json
```

Success JSON: `{"ok":true,"x":...,"y":...,"width":...,"height":...,"grab_ms":...,"file":"C:\\...\\cap_....png","saved":true,"clipboard":false,"pinned":false}`. Read `"file"` with your image/file inspection tool. Delete temp files when finished if appropriate.

### Local Offline OCR (requires Mica OCR module)

Check `ocr_installed` in `status --json` first. Supports full text + line bounding boxes (`blocks`) without calling a cloud VLM:

```powershell
# OCR an existing image file (no daemon started)
Mica.com ocr --image path\to\shot.png --json
Mica.com ocr --image table.png --tab --json

# Capture & OCR in one step (temp image is cleaned up automatically)
Mica.com ocr --window active --once --json
Mica.com ocr --rect 100,100,600,400 --once --json
Mica.com ocr --full --monitor 1 --once --json
Mica.com ocr --wait --timeout 120 --once --json
```

Success JSON: `{"ok":true,"text":"...","blocks":[{"text":"...","score":0.98,"row":0,"x":10,"y":20,"width":100,"height":24},...],"width":...,"height":...,"find_ms":...,"read_ms":...}`.

### Clipboard Inspection & Export

```powershell
# Inspect clipboard type ("image" | "text" | "empty")
Mica.com clipboard --once --json

# Save clipboard image to a temp PNG and inspect it
Mica.com clipboard --temp --once --json

# Read clipboard text
Mica.com clipboard --text --once --json
```

### Pin Images on Screen

Pin diagrams, screenshots, or reference notes on top of the user's screen, and manage them by `id`:

```powershell
Mica.com pin path\to\image.png --json
Mica.com pin path\to\image.png --pos 100,100 --json
Mica.com pin --list --json
Mica.com pin --close <id|all> --json
```

Note: pinning starts/uses the Mica background window (`--once` keeps the process alive until all pinned windows are closed). `--list --json` includes `"click_through": true|false` per pin.

On macOS, run `mica pin --merge horizontal|vertical|grid --json` to combine pins. If at least two pins are marked for merging, only those pins are included. Otherwise, all visible pins are combined. The originals remain open.

### Pick a Screen Color

```powershell
Mica.com pick --wait --timeout 60 --once --json
```

Waits for the user to click a pixel on screen and returns `{"ok":true,"hex":"#RRGGBB","r":...,"g":...,"b":...,"rgb":"r, g, b","x":...,"y":...}`.

### Auto-Redact Sensitive Information (`privacy`)

Detect and redact emails, phones, keys, secrets, and chat avatars (requires Mica OCR module):

```powershell
Mica.com privacy --image path\to\chat.png --out redacted.png --json
Mica.com privacy --image chat.png --whole-line --blur --temp --json
Mica.com privacy --window active --temp --once --json
```

Returns `{"ok":true,"path":"...","masks":<n>,"blur":false,"whole_line":false,"width":...,"height":...,"boxes":[{"x":...,"y":...,"width":...,"height":...},...]}`.

### Batch Annotate & Add Text (`annotate`)

Draw shapes, spotlights, blur/mosaic, step badges, or text callouts onto an image (always allowed offline, even if `cli_capture=0`):

```powershell
Mica.com annotate --image shot.png --ops '[{"type":"rect","x":20,"y":30,"width":200,"height":80,"color":"#FF3B30","stroke":4},{"type":"arrow","x1":260,"y1":120,"x2":150,"y2":75,"color":"#FF3B30"},{"type":"number","x":265,"y":125,"value":1},{"type":"text","x":285,"y":115,"text":"Click here","color":"#FFFFFF","bg":"#111111","font_size":18}]' --out annotated.png --json
Mica.com annotate --image shot.png --spec ops.json --temp --json
Get-Content ops.json -Raw | Mica.com annotate --image shot.png --stdin --temp --json
Mica.com annotate --image shot.png --beautify ocean --beautify-pad wide --beautify-frame browser --out pretty.png --json
```

Both `capture` and `annotate` support `--beautify <transparent|white|slate|ocean|emerald|sunset|violet|dawn|aurora|mist>` with optional `--beautify-pad <compact|standard|wide>` and `--beautify-frame <none|glass|macos|browser|stack|mbp_black|mbp_silver>`. For `annotate`, you can use `--beautify` without `--ops` or set `preset`, `padding` and `frame` in the JSON `beautify` object.

Supported `type` values: `rect`, `ellipse`, `line`, `arrow`, `highlight` (`marker` / `pen`), `mosaic`, `blur`, `spot` (`holes`), `number` (supports optional `text`, `callout_color`, `bold`/`italic`/`underline`, `tx`/`ty`/`text_x`/`text_y`, `font_size`, `max_width`, `card`, `bg`/`background`, `bg_alpha` callout box), `text` (supports `font_size`, `color`, `bold`/`italic`/`underline`, `bg`/`bg_alpha`, `max_width`). Returns `{"ok":true,"path":"...","applied":<n>,"width":...,"height":...}`.

### Screen Recording & GIF (`record`)

Audio defaults to `off`. Supports synchronous fixed-duration recording or asynchronous background sessions:

```powershell
# Synchronous fixed duration (1..300s)
Mica.com record --window active --duration 5 --format mp4 --temp --json
Mica.com record --rect 0,0,800,600 --duration 4 --format gif --fps 12 --out repro.gif --json

# Asynchronous session around UI/automation steps
Mica.com record --start --window active --format mp4 --temp --json
Mica.com record --status --json
Mica.com record --stop --json
```

### Auto-Scroll Long Screenshot (`scroll`)

**Opt-in, not passive inspection.** Only use this when the user explicitly requests automatic scrolling / a long screenshot. It changes the target app's scroll position. Do not silently substitute `scroll` for a normal capture.

- Older installed builds use `SetCursorPos` + `SendInput` and can take over the real pointer / scroll the wrong app. If the installed build's non-global-input implementation has not been verified, do not run `scroll`; use a normal capture or ask the user to update first.
- The current implementation sends bounded `WM_MOUSEWHEEL` (`WM_MOUSEHWHEEL` with `--horizontal`) messages to a fixed target window, without moving the pointer or activating a window. It never falls back to global input. Some UWP / custom controls do not support these messages; report failure instead of trying clicks, focus changes, or `SendInput`.
- Enumerate windows first and use the intended `hwnd`, not `active` across a multi-step workflow:
  - `--window` uses `PrintWindow` off-screen window capture and internal child targeting (`ChildWindowFromPointEx`), so the target window does **not** need to stay in the foreground or unobstructed — the user can keep working in other windows. Boundaries: the target cannot be minimized, moving/resizing/closing it aborts with `scroll_target_changed`, and some Chromium/Electron apps pause redrawing when 100% covered (returning `scroll_no_progress`; exposing a corner of the window resolves it). Chromium also ignores wheel messages while another window covers the scroll point; pick an uncovered `--scroll-at`. Keep in mind `--window` can capture occluded non-minimized windows.
  - `--rect` and `--full` still sample from the screen: switching foreground windows is allowed, as long as the scroll point stays uncovered and the target window stays stationary (`scroll_target_changed` if covered, moved, minimized, or closed).

```powershell
Mica.com windows --json
# Substitute the chosen HWND and a point inside its scrollable content (screen coordinates).
Mica.com scroll --window 0x001A0B2C --scroll-at 500,400 --steps 20 --delay 250 --temp --json
# Sideways: a wide table or timeline, starting at its left end. Frame only the part that moves.
Mica.com scroll --rect 200,200,900,500 --horizontal --steps 20 --temp --json
```

With `--horizontal` the picture grows to the right, a negative `--wheel` still means onward, and the size options trade places: `--max-width` stops the scrolling, `--max-height` scales the result. In a narrow region use a smaller step such as `--wheel -1`; a step wider than the region ends in `scroll_lost`. An unknown-argument error means the installed build predates `--horizontal`.

Success returns `{"ok":true,"path":"...","width":...,"height":...,"steps":<n>,"stop_reason":"max_steps|bottom_reached|max_height|right_reached|max_width|timeout","lost":false}`. A limit / timeout is not proof that the whole page was captured; describe it as a bounded capture. Alignment loss (`scroll_lost`), no growth beyond the initial viewport (`scroll_no_progress`), changed target (`scroll_target_changed`), or message failure (`scroll_input_failed`) returns exit `1`, `ok:false`, and does not save an incomplete long image. Do not retry automatically. For legacy responses, treat `lost:true` or an unscaled height (width with `--horizontal`) no greater than the viewport as failure even when `ok:true`; do not claim success based only on the output file's existence.

## 4. Exit Codes & Fallbacks

All failures with `--json` emit `{"ok":false,"code":<n>,"error":"<slug>","message":"..."}`:

| Code | Meaning | How to handle |
|---|---|---|
| `0` | Success | Parse JSON and proceed. |
| `1` | Failure (e.g. `window_not_found`, `window_minimized`, `ocr_missing`) | Report cleanly; for `ocr_missing`, ask user to install OCR in Mica Settings -> OCR (or read the image directly with vision). |
| `2` | Invalid arguments | Fix command flags and retry. |
| `3` | Not running (`status` / `quit`) | Normal when checking `status` before start. |
| `4` | Nothing / empty (`no_image`, `no_text`, `pin_not_found`) | Inform user the clipboard/target is empty. |
| `6` | Cancelled by user (`Esc` or closed) | Stop cleanly. Do **not** retry automatically. |
| `7` | Timed out (`--timeout`) | Inform user waiting timed out; ask if they want to retry. |
| `8` | Forbidden (`cli_capture` disabled in Settings) | Respect user privacy: fall back to `capture --wait --temp --json` for interactive selection, or inform the user they can enable *Allow headless CLI capture* in Mica Settings -> Capture. |

## 5. WSL2 Usage

When running inside WSL2 with Windows `PATH` interop enabled:

- Invoke `Mica.com` with the `.com` suffix explicitly.
- Convert Windows paths returned in `"file"` before reading them in Linux tools:
  ```bash
  WIN_PATH=$(Mica.com capture --wait --temp --once --json | jq -r '.file')
  LINUX_PATH=$(wslpath -u "$WIN_PATH")
  ```
- Convert Linux file paths before passing them to `--image`, `--out`, or `pin`:
  ```bash
  Mica.com ocr --image "$(wslpath -w ./shot.png)" --json
  ```
