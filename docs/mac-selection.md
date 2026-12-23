# Mica for macOS 技术选型

本文说明 Mac 版用什么做、为什么这样选。共用代码怎么接，见 [Mac 开发指南](mac-guide.md)；功能规划见 [Mac 开发路线](mac-roadmap.md)。

目标与 Windows 版相同：轻量、极速、内存占用极低、安装包小、界面优雅，并且两端都好维护。选型有分歧时，按这个顺序取舍。

## 结论

| 项目 | 选择 |
| --- | --- |
| 最低系统 | macOS 14 |
| 芯片 | 首版只发布 Apple 芯片版本。共用代码也能为 Intel 编译，需要时再加 |
| 语言 | 界面和系统接入用 Swift，算法用现有的 C11 共用代码 |
| 界面 | 全部用 AppKit，不混用 SwiftUI |
| 第三方库 | 不用 |
| 仓库 | 与 Windows 版同一个仓库：`src/shared/` 放共用代码，`mac/` 放 Mac 工程 |
| 接入方式 | 仓库根目录的 `Package.swift` 提供 Swift 包 `MicaCore`，Mac 工程以本地包引用 |
| 分发 | DMG 下载，不上 App Store。预览版用固定的自签名证书，正式版建议用 Developer ID 签名并公证 |

## 为什么这样分层

```text
mac/（Swift + AppKit）            src/（C11 + 汇编 + Win32）
窗口、捕获、录屏、文字、权限          窗口、捕获、录屏、文字、托盘
          \                          /
           src/shared/（C11，只此一份）
  拼接、标注、栅格化、二维码、识别后处理、分段……
```

- **算法只维护一份。** 修好一个拼接问题，两端同时受益。`check_shared` 用同一份基准核对两端结果，逐字节一致才算通过。
- **界面各写各的。** 跨平台界面框架会带来体积和内存负担，也做不出两边都地道的手感。
- **C 可以直接给 Swift 用。** 不需要桥接库，也不增加运行时。用 Swift 或 Rust 重写算法则要维护两份，或者改动已经稳定的 Windows 版。

放弃的方案：

| 方案 | 原因 |
| --- | --- |
| Electron、Tauri、Flutter、Qt | 要自带或启动额外的运行时，与体积和内存目标冲突 |
| 全部用 Objective-C | 能做到同样轻，但新接口以 Swift 为主，日常维护更费事。个别只适合 C 或 Objective-C 的接口仍可以写在小文件里 |
| 分成两个仓库 | 共用代码要靠子模块同步，容易漂移 |

## 为什么是 AppKit

Mica 的主要界面是覆盖全屏的选区、不抢焦点的浮窗、桌面贴图和逐像素绘制。这些都要直接控制窗口层级、焦点、鼠标事件和重绘区域，用 SwiftUI 仍然要回到 AppKit 实现。只剩首选项适合 SwiftUI，为一个页面同时引入两套界面体系不划算。

优雅来自系统材质、间距和动效，AppKit 都能直接用：

- 浮窗背景用 `NSVisualEffectView`，在 macOS 26 及以上改用 `NSGlassEffectView`。
- 图标优先用 SF Symbols。没有对应符号的标注工具用共用代码的 `d_icon`，两端图形一致。
- 动效用 Core Animation，时长短、可打断，并遵守“减弱动态效果”设置。
- 颜色用系统语义色，跟随明暗主题和强调色。

关于内存：没有找到可靠的 SwiftUI 与 AppKit 实测对比，本文不给出猜测的数字。想复核这项决定时，按下面的方法测：

1. 做两个只有菜单栏图标和一个设置窗口的最小应用，一个用 AppKit，一个用 `NSHostingView` 承载同样的内容。
2. 分别在启动后、首次打开窗口后、关闭窗口 30 秒后，用 `footprint <pid>` 和 `vmmap --summary <pid>` 记录内存。
3. 每个状态测 5 次取中位数。

如果 SwiftUI 在三个状态下都不比 AppKit 高，首选项可以改用 SwiftUI。截图、贴图和标注界面不改。

## 各项能力用什么实现

| 能力 | 选择 | 说明 |
| --- | --- | --- |
| 截图 | `SCScreenshotManager`（14.0） | 用 `SCContentFilter` 排除 Mica 自己的窗口，不依赖窗口的 `sharingType` |
| 录屏 | `SCStream` + `AVAssetWriter` | 系统声音用 `capturesAudio`（13.0）。`SCRecordingOutput` 和 `captureMicrophone` 要 15.0，首版不依赖，麦克风用 `AVCaptureSession` |
| GIF | 先用 ImageIO | 行为和体积以 `src/record/rec_encode.c` 为参照，不达标再移植它的调色板和差分矩形 |
| 选区与浮窗 | `NSPanel` | 无边框、不激活应用，能显示在全屏空间上方 |
| 合成与显示 | 共用栅格化 + `CALayer` | 标注画进 BGRA 缓冲区再显示，导出的就是看到的 |
| 动画节拍 | `NSView.displayLink(target:selector:)`（14.0） | 跟随所在显示器的刷新率，不用时停掉 |
| 文字标注 | Core Text | 编辑用 `NSTextView`，落到图上用 Core Text |
| 文字识别 | Vision `VNRecognizeTextRequest`（10.15） | 系统自带，不增加安装体积。PP-OCR 以后作为可选下载，后处理已在共用代码里 |
| 控件识别 | 辅助功能接口 `AXUIElement` | 读不到控件时用共用的 `panel_detect` 看像素 |
| 自动滚动 | `CGEvent` 滚轮事件 | 需要辅助功能权限 |
| 全局快捷键 | Carbon `RegisterEventHotKey` | 不需要权限，也不监听全部键盘输入 |
| 开机启动 | `SMAppService`（13.0） | |
| 密钥 | 钥匙串 | 对应 Windows 版的 DPAPI，密钥不写入配置和日志 |
| 网络 | `URLSession` | 带原文或密钥的请求禁止自动重定向 |
| 配置 | `UserDefaults` | 键名沿用 `Mica.ini`，便于对照 |
| 离线翻译 | 系统 `TranslationSession`，以后再做 | 15.0 起提供，不依赖 SwiftUI 视图的初始化方法要 26.0 |
| 哈希与解压 | CryptoKit、Compression | 系统已有，不搬 Windows 版的实现 |

括号里是最低 macOS 版本，取自 Apple 开发者文档。

旧接口 `CGWindowListCreateImage` 不使用，Apple 已要求迁移到 ScreenCaptureKit。

## 为什么是 macOS 14

`SCScreenshotManager`、视图级 `displayLink` 都从 14 开始提供。支持 13 就要为截图和动画各写一套旧路径，换来的用户有限。15 和 26 的新接口只用来锦上添花，用 `if #available` 判断，14 上必须有完整功能。

## 进程与权限

- **一个常驻应用**，只有菜单栏图标，不占 Dock（`LSUIElement`）。
- **先在进程内调用 Vision 和 AVFoundation。** 如果测得识别结束后内存不回落，再把识别移到按需启动的 XPC 服务，与 Windows 版的辅助进程同理。
- **不使用 App Sandbox。** 控件识别和向其他窗口发送滚轮事件都需要辅助功能权限。

| 权限 | 用途 | 何时请求 |
| --- | --- | --- |
| 屏幕录制 | 截图、录屏、长截图 | 首次截图时，必需 |
| 辅助功能 | 控件识别、自动滚动 | 首次使用这些功能时。拒绝后仍可手动框选和手动滚动 |
| 麦克风 | 录屏旁白 | 首次打开麦克风开关时 |

较新的系统可能会定期让用户重新确认屏幕录制权限。开发路线的 `S0` 要在 14、15、26 上实测并设计好提示。

## 分发与更新

- 预览版没有付费的开发者账号，用固定的自签名证书签名，用户首次打开时要在系统设置中放行。做法见[开发路线](mac-roadmap.md#预览版的签名与安装)。
- 正式版建议加入 Apple Developer Program（每年 99 美元），开启 Hardened Runtime，用 Developer ID 签名，经 `notarytool` 公证后做成 DMG。
- Bundle ID 为 `io.github.dark-hxx.Mica`，发布后不再改。
- 首版只检查 GitHub 正式版并提示下载。以后做应用内更新时，替换前必须验证新版本与当前应用的签名身份相同。
- 正式版的版本号与 Windows 版一致，避免同一功能对应两套编号。预览版的标签和发布注意事项见[开发路线](mac-roadmap.md#发布时必须注意)。

## 验收线

下面是目标值，不是实测值。`S1` 结束时用同一台机器校准一次，之后只能更严。

| 指标 | 目标 | 测法 |
| --- | --- | --- |
| 空闲内存 | 比只有菜单栏图标的空白 AppKit 应用多不超过 5 MB | `footprint <pid>` 的 phys_footprint |
| 用完回落 | 截图、识别或录屏结束 30 秒后，回到空闲值加 5 MB 以内 | 同上，连续操作 20 次后再测 |
| 空闲 CPU | 0%，没有常驻定时器和空转动画 | 活动监视器、Instruments |
| 快捷键到选区出现 | 150 ms 以内 | 用 `os_signpost` 标记两端 |
| 应用体积 | 5 MB 以内，不含可选模型 | `.app` 目录大小 |

超出目标时先找原因，不要为了达标砍掉功能，也不要悄悄放宽数字。
