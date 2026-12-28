<div align="center">

<img src="pics/logo.svg" width="84" alt="Mica 图标">

<h1>Mica</h1>

<p><strong>轻量、极速、零 CRT 依赖的 Windows 原生截图、贴图、录屏与 AI Agent 视觉工具</strong></p>

<p>
  <strong>简体中文</strong> ·
  <a href="docs/README.zh-TW.md">繁體中文</a> ·
  <a href="docs/README.en.md">English</a>
</p>

<p>
  <a href="https://github.com/dark-hxx/Mica/releases"><img src="https://img.shields.io/github/v/release/dark-hxx/Mica?style=flat-square&color=15AC70&label=Release" alt="Latest Release"></a>
  <img src="https://img.shields.io/badge/Windows-10%20%2F%2011%20x64-2563EB?style=flat-square" alt="Windows 10 / 11 x64">
  <img src="https://img.shields.io/badge/Stack-C11%20%2B%20x86--64%20ASM-0F172A?style=flat-square" alt="C11 + x86-64 ASM">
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
| **🎨 截图美化** | 内置 **10 套渐变换色**、**7 种边框**（含 macOS 窗口、浏览器、层叠卡片、MacBook Pro 深空黑 / 银色）与 3 档留白（默认紧凑），透明背景保留真实 32bpp Alpha 通道 |
| **📌 贴图、长截图与二维码** | 图片或文字置顶悬浮，滚轮围绕光标平滑缩放，支持 **继续标注 / 90° 旋转 / 翻转 / 鼠标穿透**、顶部贴图架、手动或自动滚动拼接长图；内置纯 C 本地二维码与一维条码解码 |
| **🔤 本地 OCR、隐私与翻译** | 默认开启**原位选字**；支持 Windows OCR 与可选 PP-OCRv6（表格、斜排 / 竖排译图、可折叠「文/A」悬浮面板）；隐私截图自动识别头像、IP 地址与敏感文本；支持在线 / 自定义 HTTP 与离线翻译 |
| **🎬 录屏与取色测量** | 框选录制 **MP4 (H.264)** 与差分压缩 **GIF**，支持系统音频、麦克风、光标与点击波纹；内置像素放大镜取色器、屏幕标尺与十字线 |
| **🤖 AI Agent 与 CLI** | `Mica.com` 提供显示器 / 窗口枚举、无交互采集、自动长截图、隐私打码、批量标注、录屏、无头本地 OCR（含坐标框）与剪贴板 / 贴图管理；设置内建 **AI Agent** 页一键配置 `PATH` 与 Skill |

> 使用 **C11 + x86-64 汇编** 与 Windows 原生 API（DXGI / D3D11 / GDI），**`-nostdlib` 零 C 运行库**。OCR、模型与离线翻译全部按需安装，不影响基础截图的极致启动速度；界面支持**八种语言**。

<br>

## 🖼️ 界面预览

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
  <img src="pics/zh/demo-record.png" width="49.2%" alt="区域录屏 MP4 与 GIF 演示">&nbsp;<img src="pics/zh/demo-settings.png" width="49.2%" alt="首选项与实时预览工具栏定制">
</p>
<p><sub><b>左：区域录屏</b>（MP4 / 差分压缩 GIF、系统声音与点击波纹） &nbsp;·&nbsp; <b>右：首选项与工具栏定制</b>（12 页原生界面、青翠主题与实时预览拖拽排序）</sub></p>

</div>

<br>

## 🚀 快速上手

从 [Releases](https://github.com/dark-hxx/Mica/releases) 下载安装版或便携版压缩包，启动后常驻系统托盘。

### 常用默认快捷键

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
<summary><b>🛠️ 从源码构建（MinGW-w64 · 无 CRT）</b></summary>

<br>

请在 `PATH` 中准备好 MinGW-w64 的 `gcc` 与 `windres`，然后执行：

```powershell
.\build.bat
.\build\Mica.com help
.\build\Mica.com version
```

</details>

<br>

## 🙏 来源与许可

Mica 基于 [MrTangLuyao/sniplite](https://github.com/MrTangLuyao/sniplite) 开发，由原分支 [dark-hxx/sniplite](https://github.com/dark-hxx/sniplite) 迁移，感谢原作者及所有贡献者。

当前仓库源码采用 [MIT 许可证](LICENSE)，保留原项目版权声明。OCR、离线翻译与段落模型等第三方组件遵循各自许可，详见 [OCR](res/ocr-notice.txt)、[离线翻译](res/translate-notice.txt) 与 [段落模型](res/line2para-license.txt) 声明。
