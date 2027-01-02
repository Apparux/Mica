<div align="center">

<img src="pics/logo.svg" width="84" alt="Mica 图标">

<h1>Mica</h1>

<p><strong>轻量、快速的原生截图、贴图与录屏工具，支持 Windows 与 Apple Silicon Mac</strong></p>

<p>
  <strong>简体中文</strong> ·
  <a href="docs/README.zh-TW.md">繁體中文</a> ·
  <a href="docs/README.en.md">English</a>
</p>

<p>
  <a href="https://github.com/dark-hxx/Mica/releases"><img src="https://img.shields.io/github/v/release/dark-hxx/Mica?style=flat-square&color=15AC70&label=Release" alt="Latest Release"></a>
  <img src="https://img.shields.io/badge/Windows-10%20%2F%2011%20x64-2563EB?style=flat-square" alt="Windows 10 / 11 x64">
  <img src="https://img.shields.io/badge/macOS-14%2B%20Apple%20Silicon-555555?style=flat-square" alt="macOS 14+ Apple Silicon">
  <img src="https://img.shields.io/badge/Windows%20Stack-C11%20%2B%20x86--64%20ASM-0F172A?style=flat-square" alt="Windows C11 + x86-64 ASM">
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-MIT-15AC70?style=flat-square" alt="MIT License"></a>
  <a href="https://github.com/dark-hxx/Mica/stargazers"><img src="https://img.shields.io/github/stars/dark-hxx/Mica?style=flat-square&color=334155" alt="GitHub Stars"></a>
</p>

<p>
  <a href="#-核心亮点">核心亮点</a> ·
  <a href="#-界面预览">界面预览</a> ·
  <a href="#-快速上手">快速上手</a> ·
  <a href="#-ai-agent-与-cli">AI Agent &amp; CLI</a> ·
  <a href="FEATURES.md">功能清单</a> ·
  <a href="CHANGELOG.md">更新日志</a> ·
  <a href="https://github.com/dark-hxx/Mica/releases">下载</a>
</p>

<br>

<img src="pics/zh/hero.png" width="100%" alt="Mica 主视觉：截图、标注、取色、二维码识别与录屏一体化演示">

</div>

<br>

## ✨ 核心亮点

| 能力 | 亮点 |
| --- | --- |
| **📸 截图与精准标注** | 区域 / 窗口 / UI 控件自动吸附（支持深色界面与滚轮逐级切换）；曲线箭头、2× 超采样文字、透明序号说明框、荧光笔、画笔马赛克，完整撤销与重做 |
| **🌈 原生 HDR** | macOS 15+ 搭配兼容显示器可保留截图高光，保存为 16-bit BT.2020 PQ PNG。同一剪贴板项目同时提供 HDR PNG 和 SDR TIFF。贴图可保留 EDR 高光，支持 HDR 10-bit HEVC 录屏，默认仍为 SDR |
| **🎨 截图美化** | 内置 **10 套渐变换色**、**7 种边框**（含 macOS 窗口、浏览器、层叠卡片、MacBook Pro 深空黑 / 银色）与 3 档留白（默认紧凑），透明背景保留真实 32bpp Alpha 通道 |
| **📌 贴图、长截图与二维码** | 截图、剪贴板图片和文字均可置顶，支持 **继续标注 / 90° 旋转 / 翻转 / 鼠标穿透**与手动或自动滚动拼接长图；支持顶部贴图架 |
| **🔤 本地 OCR、隐私与翻译** | Windows 支持 PP-OCRv6、翻译和「文/A」面板；macOS 使用 Vision OCR 并支持隐私遮挡与翻译 |
| **🎬 录屏与取色测量** | 框选录制 **MP4 (H.264)** 与差分压缩 **GIF**，支持光标与点击波纹，MP4 还可录入系统音频和麦克风；内置像素放大镜取色器，屏幕标尺与十字线均可用 |
| **🤖 AI Agent 与 CLI** | `Mica.com` 和 `mica` 提供显示器 / 窗口枚举、无交互采集、自动长截图、隐私打码、批量标注、录屏、无头本地 OCR（含坐标框）与剪贴板 / 贴图管理；设置内建 **AI Agent** 页一键配置 `PATH` 与 Skill |

> Windows 版使用 **C11 + x86-64 汇编** 与原生 API（DXGI / D3D11 / GDI），并以 **`-nostdlib` 零 C 运行库**构建。macOS 版使用 Swift、AppKit 与 Vision。界面支持**八种语言**。

<br>

## 🖼️ 界面预览

以下图片展示 Windows 版。两个平台的功能差异见[功能清单](FEATURES.md)。

<div align="center">

<img src="pics/zh/demo-edit.png" width="100%" alt="截图与标注演示">
<p><sub><b>截图与标注</b> — 曲线箭头、椭圆聚焦、荧光笔、透明序号说明框与马赛克脱敏，双行工具栏直达全部高频动作</sub></p>

<br>

<img src="pics/zh/demo-beautify.png" width="100%" alt="截图美化演示">
<p><sub><b>截图美化</b> — 10 套渐变换色、7 种边框与 3 档留白，支持 <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>B</kbd> 一键切换与透明 PNG 输出</sub></p>

<br>

<p>
  <img src="pics/zh/demo-select.png" width="49.2%" alt="智能元素吸附与放大镜取色">&nbsp;<img src="pics/zh/demo-pin.png" width="49.2%" alt="桌面贴图、原位选字与二维码识别">
</p>
<p><sub><b>左：智能控件吸附与取色放大镜</b>（深色界面精准识别，按 <kbd>C</kbd> 复制色值） &nbsp;·&nbsp; <b>右：桌面贴图与原位选字</b>（直接拖选复制、纯 C 二维码识别与鼠标穿透）</sub></p>

<br>

<img src="pics/zh/demo-ocr.png" width="100%" alt="OCR 识字、隐私遮挡与译图面板演示">
<p><sub><b>OCR、隐私遮挡与译图</b> — 本地 PP-OCRv6 / Windows OCR 极速识字，隐私 IP / 头像遮挡，译图默认收起为可拖动「文/A」悬浮按钮</sub></p>

<br>

<img src="pics/zh/demo-long.png" width="100%" alt="滚动长截图拼接演示">
<p><sub><b>滚动长截图</b> — 右侧实时拼接缩略图预览，自动剔除重复悬浮按钮、固定顶栏与底部输入框</sub></p>

<br>

<p>
  <img src="pics/zh/demo-record.png" width="49.2%" alt="区域录屏 MP4 与 GIF 演示">&nbsp;<img src="pics/zh/demo-settings.png" width="49.2%" alt="Windows 首选项与实时预览工具栏定制">
</p>
<p><sub><b>左：区域录屏</b>（MP4 / 差分压缩 GIF、系统声音与点击波纹） &nbsp;·&nbsp; <b>右：Windows 首选项与工具栏定制</b>（12 页原生界面、青翠主题与实时预览拖拽排序）</sub></p>

</div>

<br>

## 🚀 快速上手

Windows 版可从 [Releases](https://github.com/dark-hxx/Mica/releases) 下载安装版或便携版；macOS 正式发布包会以 `Mica-macOS-arm64.dmg` 提供。Windows 版常驻系统托盘，macOS 版为 Apple Silicon 菜单栏应用。

### macOS 14+（Apple Silicon）

正式发布后，从 Releases 下载 `Mica-macOS-arm64.dmg`，将 Mica 拖入「应用程序」后启动。未公证构建首次打开时，前往「系统设置 → 隐私与安全性」并选择「仍要打开」。Mica 不在 Dock 显示，菜单栏相机图标提供截图、录屏与首选项入口。

首次使用截图或录屏时，按系统提示授予「屏幕录制」权限。自动滚动长截图和窗口控件吸附需要「辅助功能」权限；录制麦克风音频时再授予麦克风权限。Mica 不要求辅助功能权限来进行普通截图。

macOS 版支持截图、标注、美化、桌面贴图、二维码识别、长截图、Vision OCR 与隐私遮挡、MP4 / GIF 录屏、取色、八语言首选项和 GitHub 更新提示。支持贴图架、翻译、屏幕标尺、工具栏定制、原生 HDR 与 AI Agent。AI Agent 可通过 `mica mcp` 使用本地 MCP 工具，联网翻译需显式允许。临时签名版手动下载更新，正式签名版支持验签更新。

| macOS 快捷键 | 操作 | 选区内快捷键 | 操作 |
| --- | --- | --- | --- |
| ⌃⌥A | 截图 | ⌘C / ⌘S | 复制 / 保存 |
| ⌃⌥P | 贴出剪贴板图片 | ⌘T / ⌘L | 贴图 / 长截图 |
| ⌃Tab / ⌃⇧Tab | 切换首选项标签页 | ⌘O / ⇧⌘O | 识别文字 / 隐私截图 |
| ⌃⇧P | 暂停或继续录屏 | ⇧⌘R / ⇧⌘G | 录制 MP4 / GIF |

安装、权限和构建说明见 [macOS 指南](docs/mac-guide.md)。

### Windows 常用默认快捷键

| 快捷键 | 操作 | 快捷键 | 操作 |
| --- | --- | --- | --- |
| <kbd>F1</kbd> | 区域 / 窗口截图 | <kbd>Enter</kbd> / <kbd>Ctrl</kbd>+<kbd>C</kbd> | 复制截图 |
| <kbd>Shift</kbd>+<kbd>F1</kbd> / <kbd>Alt</kbd>+<kbd>F1</kbd> | 快速截屏 / 延时截图 | <kbd>Ctrl</kbd>+<kbd>S</kbd> / <kbd>Ctrl</kbd>+<kbd>T</kbd> | 保存 / 贴到桌面 |
| <kbd>F3</kbd> / <kbd>Shift</kbd>+<kbd>F3</kbd> | 贴图 / 显隐全部贴图 | <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>B</kbd> | 切换截图美化 |
| <kbd>F4</kbd> / <kbd>Ctrl</kbd>+<kbd>O</kbd> | 截图识字 / 选区 OCR | <kbd>Ctrl</kbd>+<kbd>L</kbd> | 滚动长截图 |
| <kbd>Alt</kbd>+<kbd>F3</kbd> / <kbd>Ctrl</kbd>+<kbd>Alt</kbd>+<kbd>F3</kbd> | 显隐贴图架 / 鼠标穿透 | <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>R</kbd> / <kbd>G</kbd> | 录制 MP4 / GIF |

> 更多功能与完整快捷键列表见 [功能清单](FEATURES.md)；翻译服务配置见 [翻译使用说明](docs/translation.md)。

<br>

## 🤖 AI Agent 与 CLI

**macOS** 在「首选项 → AI Agent」安装 `mica` 与 Skill。运行 `mica status --json` 查看状态，详见[命令行指南](docs/agent-cli.md)。

**Windows**

`Mica.com` 为脚本和 AI 编程助手（Claude Code、Cursor、Antigravity、Codex、Grok 等）提供原生结构化 JSON 接口，无需 Node.js 或 Python 运行时。可在 **首选项 → AI Agent** 中一键添加 `PATH` 并安装内建 Skill，或通过以下命令安装：

```powershell
# 安装标准 Agent Skill
npx skills add dark-hxx/Mica -g

# 常用 CLI 示例
Mica.com windows --json
Mica.com capture --window active --beautify ocean --beautify-frame macos --temp --json
Mica.com ocr --image shot.png --json
```

完整子命令、退出码与安全开关说明见 [Agent 与命令行指南](docs/agent-cli.md) 及 [skills/mica/SKILL.md](skills/mica/SKILL.md)。

<details>
<summary><b>🛠️ 从源码构建</b></summary>

<br>

请在 `PATH` 中准备好 MinGW-w64 的 `gcc` 与 `windres`，然后执行：

```powershell
.\build.bat
.\build\Mica.com help
.\build\Mica.com version
```

</details>

<details>
<summary><b>🛠️ 构建 macOS 版本（Apple Silicon）</b></summary>

安装 Apple Command Line Tools 后，在仓库根目录运行：

```sh
bash mac/scripts/build_app.sh
bash mac/scripts/package_dmg.sh
```

应用包和 DMG 位于 `build/mac/`。默认使用 ad-hoc 签名，Developer ID 签名与公证环境变量见 [macOS 指南](docs/mac-guide.md)。

</details>

<br>

## 🙏 来源与许可

Mica 基于 [MrTangLuyao/sniplite](https://github.com/MrTangLuyao/sniplite) 开发，由原分支 [dark-hxx/sniplite](https://github.com/dark-hxx/sniplite) 迁移，感谢原作者及所有贡献者。

当前仓库源码采用 [MIT 许可证](LICENSE)，保留原项目版权声明。OCR、离线翻译与段落模型等第三方组件遵循各自许可，详见 [OCR](res/ocr-notice.txt)、[离线翻译](res/translate-notice.txt) 与 [段落模型](res/line2para-license.txt) 声明。
