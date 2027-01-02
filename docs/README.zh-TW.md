<div align="center">

<img src="../pics/logo.svg" width="84" alt="Mica 圖示">

<h1>Mica</h1>

<p><strong>輕量、快速的原生截圖、貼圖與錄影工具，支援 Windows 與 Apple Silicon Mac</strong></p>

<p>
  <a href="../README.md">简体中文</a> ·
  <strong>繁體中文</strong> ·
  <a href="README.en.md">English</a>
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
  <a href="#-核心亮點">核心亮點</a> ·
  <a href="#-介面預覽">介面預覽</a> ·
  <a href="#-快速上手">快速上手</a> ·
  <a href="#-ai-agent-與-cli">AI Agent &amp; CLI</a> ·
  <a href="../FEATURES.md">功能清單</a> ·
  <a href="../CHANGELOG.md">更新日誌</a> ·
  <a href="https://github.com/dark-hxx/Mica/releases">下載</a>
</p>

<br>

<img src="../pics/zh/hero.png" width="100%" alt="Mica 主視覺：截圖、標註、取色、QR 碼辨識與錄影一體化示範">

</div>

<br>

## ✨ 核心亮點

| 能力 | 亮點 |
| --- | --- |
| **📸 截圖與精準標註** | 區域 / 視窗 / UI 控制項自動吸附（支援深色介面與滾輪逐級切換）；曲線箭頭、2× 超取樣文字、透明序號說明框、螢光筆、畫筆馬賽克，完整復原與重做 |
| **🎨 截圖美化** | 內建 **10 套漸層背景**、**7 種邊框**（含 macOS 視窗、瀏覽器、層疊卡片、MacBook Pro 太空黑 / 銀色）與 3 檔留白（預設緊湊），透明背景保留真實 32bpp Alpha 通道 |
| **📌 貼圖、長截圖與 QR 碼** | 截圖、剪貼簿圖片和文字均可置頂，滾輪圍繞游標平滑縮放，支援 **繼續標註 / 90° 旋轉 / 翻轉 / 滑鼠穿透**、手動或自動捲動拼接長圖；內建純 C 本機 QR 碼與一維條碼解碼。支援頂部貼圖架 |
| **🔤 本機 OCR、隱私與翻譯** | Windows 支援 PP-OCRv6、隱私截圖與翻譯；macOS 使用 Vision OCR，並支援隱私遮擋與翻譯 |
| **🌈 原生 HDR** | macOS 15+ 搭配相容螢幕可保留截圖高光並輸出 BT.2020 PQ 16 位元 PNG。剪貼簿同時提供 HDR PNG 與 SDR TIFF。貼圖可保留 EDR 高光，支援 HDR 10 位元 HEVC 錄影，預設仍使用 SDR |
| **🎬 錄影與取色測量** | 框選錄製 **MP4 (H.264)** 與差分壓縮 **GIF**，支援游標與點擊波紋，MP4 還可錄製系統音訊與麥克風；內建像素放大鏡取色器，螢幕尺規與十字線皆可用 |
| **🤖 AI Agent 與 CLI** | `Mica.com` 與 `mica` 提供顯示器 / 視窗列舉、無互動採集、自動長截圖、隱私打碼、批次標註、錄影、無頭本機 OCR（含座標框）與剪貼簿 / 貼圖管理；設定內建 **AI Agent** 分頁一鍵設定 `PATH` 與 Skill |

> Windows 版使用 **C11 + x86-64 組合語言** 與原生 API（DXGI / D3D11 / GDI），**`-nostdlib` 零 C 執行階段**。macOS 版使用 Swift 與 AppKit。介面支援**八種語言**。

<br>

## 🖼️ 介面預覽

下圖為 Windows 版。兩個平台的功能差異見[功能清單](../FEATURES.md)。

<div align="center">

<img src="../pics/zh/demo-edit.png" width="100%" alt="截圖與標註示範">
<p><sub><b>截圖與標註</b> — 曲線箭頭、橢圓聚焦、螢光筆、透明序號說明框與馬賽克遮蔽，雙列工具列直達所有常用動作</sub></p>

<br>

<img src="../pics/zh/demo-beautify.png" width="100%" alt="截圖美化示範">
<p><sub><b>截圖美化</b> — 10 套漸層背景、7 種邊框與 3 檔留白，支援 <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>B</kbd> 一鍵切換與透明 PNG 輸出</sub></p>

<br>

<p>
  <img src="../pics/zh/demo-select.png" width="49.2%" alt="智慧控制項吸附與放大鏡取色">&nbsp;<img src="../pics/zh/demo-pin.png" width="49.2%" alt="桌面貼圖、原位選字與 QR 碼辨識">
</p>
<p><sub><b>左：智慧控制項吸附與取色放大鏡</b>（深色介面精準辨識，按 <kbd>C</kbd> 複製色碼） &nbsp;·&nbsp; <b>右：桌面貼圖與原位選字</b>（直接拖曳複製、純 C QR 碼辨識與滑鼠穿透）</sub></p>

<br>

<img src="../pics/zh/demo-ocr.png" width="100%" alt="OCR 辨識、隱私遮擋與譯圖面板示範">
<p><sub><b>OCR、隱私遮擋與譯圖</b> — 本機 PP-OCRv6 / Windows OCR 快速辨識，自動遮蔽 IP / 頭像，譯圖預設收合為可拖曳「文/A」懸浮按鈕</sub></p>

<br>

<img src="../pics/zh/demo-long.png" width="100%" alt="捲動長截圖拼接示範">
<p><sub><b>捲動長截圖</b> — 右側即時拼接縮圖預覽，自動剔除重複懸浮按鈕、固定頂列與底部輸入框</sub></p>

<br>

<p>
  <img src="../pics/zh/demo-record.png" width="49.2%" alt="區域錄影 MP4 與 GIF 示範">&nbsp;<img src="../pics/zh/demo-settings.png" width="49.2%" alt="Windows 偏好設定與即時預覽工具列自訂">
</p>
<p><sub><b>左：區域錄影</b>（MP4 / 差分壓縮 GIF、系統音訊與點擊波紋） &nbsp;·&nbsp; <b>右：Windows 偏好設定與工具列自訂</b>（12 頁原生介面、青翠主題與即時預覽拖曳排序）</sub></p>

</div>

<br>

## 🚀 快速上手

Windows 版可從 [Releases](https://github.com/dark-hxx/Mica/releases) 下載安裝版或免安裝版；macOS 正式發布包將以 `Mica-macOS-arm64.dmg` 提供。Windows 版常駐系統匣，macOS 版為 Apple Silicon 選單列應用程式。

### macOS 14+（Apple Silicon）

macOS 正式版發布後，從 Releases 下載 `Mica-macOS-arm64.dmg`，將 Mica 拖入「應用程式」後啟動。未公證版本首次開啟時，前往「系統設定 → 隱私權與安全性」並選擇「仍要打開」。Mica 不會顯示在 Dock，選單列相機圖示提供截圖、錄影與偏好設定入口。

首次截圖或錄影時，依系統提示授予「螢幕錄製」權限。自動捲動長截圖與視窗控制項吸附需要「輔助使用」權限；錄製麥克風音訊時再授予麥克風權限。一般截圖不需要輔助使用權限。

macOS 版支援截圖、標註、美化、桌面貼圖、QR 碼辨識、長截圖、Vision OCR 與隱私遮擋、MP4 / GIF 錄影、取色、八種語言的偏好設定及 GitHub 更新提示。支援貼圖架、翻譯、螢幕尺規、工具列自訂、原生 HDR 及 AI Agent。AI Agent 可透過 `mica mcp` 使用本機 MCP 工具，線上翻譯須明確允許。臨時簽署版本採手動下載，正式版本可驗證簽章後更新。

| macOS 快速鍵 | 操作 | 選取範圍內的快速鍵 | 操作 |
| --- | --- | --- | --- |
| ⌃⌥A | 截圖 | ⌘C / ⌘S | 複製 / 儲存 |
| ⌃⌥P | 貼出剪貼簿圖片 | ⌘T / ⌘L | 貼圖 / 長截圖 |
| ⌃Tab / ⌃⇧Tab | 切換偏好設定分頁 | ⌘O / ⇧⌘O | 辨識文字 / 隱私截圖 |
| ⌃⇧P | 暫停或繼續錄影 | ⇧⌘R / ⇧⌘G | 錄製 MP4 / GIF |

安裝、權限與建置方式見 [macOS 指南](mac-guide.md)。

### Windows 常用預設快速鍵

| 快速鍵 | 操作 | 快速鍵 | 操作 |
| --- | --- | --- | --- |
| <kbd>F1</kbd> | 區域 / 視窗截圖 | <kbd>Enter</kbd> / <kbd>Ctrl</kbd>+<kbd>C</kbd> | 複製截圖 |
| <kbd>Shift</kbd>+<kbd>F1</kbd> / <kbd>Alt</kbd>+<kbd>F1</kbd> | 快速截圖 / 延時截圖 | <kbd>Ctrl</kbd>+<kbd>S</kbd> / <kbd>Ctrl</kbd>+<kbd>T</kbd> | 儲存 / 貼到桌面 |
| <kbd>F3</kbd> / <kbd>Shift</kbd>+<kbd>F3</kbd> | 貼圖 / 顯隱全部貼圖 | <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>B</kbd> | 切換截圖美化 |
| <kbd>F4</kbd> / <kbd>Ctrl</kbd>+<kbd>O</kbd> | 截圖辨識 / 選取 OCR | <kbd>Ctrl</kbd>+<kbd>L</kbd> | 捲動長截圖 |
| <kbd>Alt</kbd>+<kbd>F3</kbd> / <kbd>Ctrl</kbd>+<kbd>Alt</kbd>+<kbd>F3</kbd> | 顯隱貼圖架 / 滑鼠穿透 | <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>R</kbd> / <kbd>G</kbd> | 錄製 MP4 / GIF |

> Windows 功能與完整快速鍵列表見 [功能清單（簡中）](../FEATURES.md)；翻譯設定見 [使用說明](translation.md)。

<br>

## 🤖 AI Agent 與 CLI

**macOS** 在「偏好設定 → AI Agent」安裝 `mica` 與 Skill。執行 `mica status --json` 查看狀態，詳見[命令列指南](agent-cli.md)。

**Windows**

`Mica.com` 為腳本與 AI 開發助手（Claude Code、Cursor、Antigravity、Codex、Grok 等）提供原生結構化 JSON 介面，不需 Node.js 或 Python 執行階段。可於 **偏好設定 → AI Agent** 一鍵加入 `PATH` 並安裝內建 Skill，或透過以下命令安裝：

```powershell
# 安裝標準 Agent Skill
npx skills add dark-hxx/Mica -g

# 常用 CLI 範例
Mica.com windows --json
Mica.com capture --window active --beautify ocean --beautify-frame macos --temp --json
Mica.com ocr --image shot.png --json
```

完整子命令與安全開關說明見 [Agent 與命令列指南（簡中）](agent-cli.md) 及 [skills/mica/SKILL.md](../skills/mica/SKILL.md)。

<details>
<summary><b>🛠️ 從原始碼建置（MinGW-w64 · 無 CRT）</b></summary>

<br>

請先將 MinGW-w64 的 `gcc` 與 `windres` 加入 `PATH`，然後執行：

```powershell
.\build.bat
.\build\Mica.com help
.\build\Mica.com version
```

</details>

<details>
<summary><b>🛠️ 建置 macOS 版本（Apple Silicon）</b></summary>

安裝 Apple Command Line Tools 後，在倉庫根目錄執行：

```sh
bash mac/scripts/build_app.sh
bash mac/scripts/package_dmg.sh
```

應用程式與 DMG 位於 `build/mac/`。預設使用 ad-hoc 簽章；Developer ID 簽章與公證環境變數說明見 [macOS 使用與開發指南](mac-guide.md)。

</details>

<br>

## 🙏 來源與授權

Mica 基於 [MrTangLuyao/sniplite](https://github.com/MrTangLuyao/sniplite) 開發，由原分支 [dark-hxx/sniplite](https://github.com/dark-hxx/sniplite) 遷移，感謝原作者與所有貢獻者。

目前原始碼採用 [MIT 授權](../LICENSE)，保留原專案著作權聲明。OCR、離線翻譯與段落模型等第三方元件遵循各自授權，詳見 [OCR](../res/ocr-notice.txt)、[離線翻譯](../res/translate-notice.txt) 與 [段落模型](../res/line2para-license.txt) 聲明。
