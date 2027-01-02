# Mac 开发指南

给 Mac 版开发者。本文说明共用代码里有什么、怎么接，哪些要在 Mac 端重新实现，以及两端一起维护时的规则。为什么选这些技术，见 [Mac 技术选型](mac-selection.md)；先做什么、做到什么程度，见 [Mac 开发路线](mac-roadmap.md)。

产品功能以 [FEATURES.md](../FEATURES.md) 为准，仓库约定见 [AGENTS.md](../AGENTS.md)。

## 现在的状态

- `src/shared/` 的算法由 Windows 与 macOS 共用，S9-B M1 新增画笔图形识别、贴图合并和长截图空白瓦片保护；Release 与 Debug 的 60 项基准已在 Apple Silicon Mac 上核对。
- macOS 版使用 Swift 5、AppKit 与 Vision，部署目标为 macOS 14+、Apple Silicon。命令行构建使用 Apple Command Line Tools，`mac/Mica.xcodeproj` 与 scheme 仍待安装 `Xcode.app` 后补齐。
- S1–S8-C 的自动化回归和 DMG 打包脚本已在 macOS 27.3.1 实测。跨 macOS 版本、固定签名、公证和真实应用的人工复核见[开发路线](mac-roadmap.md)。

## 安装与权限

从项目 [Releases](https://github.com/dark-hxx/Mica/releases) 中选择带有 `Mica-macOS-arm64.dmg` 的发布版本，核对发布页列出的 SHA-256。打开 DMG，将 Mica 拖入“应用程序”。首次启动未公证的构建若被拦截，先关闭提示，再到“系统设置 → 隐私与安全性”选择“仍要打开”并确认。启动后从菜单栏相机图标打开首选项。

截图与录屏使用屏幕录制权限。辅助功能权限用于查询系统控件和自动滚动，未授权时仍可手动截图、滚动拼接。只有选择麦克风音轨时才需要允许麦克风访问。默认用 ⌃⌥A 截图、⌃⌥P 贴图，在“快捷键”页可以改键和查看内置快捷键。

“常规”页底部显示版本与更新状态。默认在启动 15 秒后检查一次 GitHub 正式版，失败时保持静默。全屏或忙碌时只更新菜单。可关闭自动检查，也可从菜单栏手动检查，发现新版后前往发布页下载。

## 核对共用代码

安装 Apple Command Line Tools 后，在仓库根目录运行：

```sh
set -o pipefail
swift run -c release check_shared | diff -u tools/checks/shared/shared_golden.txt -
swift run -c debug check_shared | diff -u tools/checks/shared/shared_golden.txt -
```

两次 diff 均无差异且退出码为 0 即通过。它用固定输入跑 60 个用例，并核对每个结果的哈希。S9-B M1 保留原有前 57 项基准，只在末尾增加新算法用例。

- 编译失败：多半是工具链差异，请直接修 `Package.swift`、`module.modulemap` 或 `platform_posix.c`。
- 某几行不同：运行 `swift run -c release check_shared <用例名>` 单独看。先找出两端为什么不同；新算法的基准只能追加到文件末尾。
- 只有编码相关的二维码用例不同时，先检查 `platform_posix.c` 里的 `iconv`。只有 `history_file` 不同时，检查同一文件里的 `mem_pack` 和 `mem_unpack`（系统的 Compression 库）。

S9-B M1 已在 Apple Silicon Mac 上完成该验证。后续修改共用算法时仍须按此流程核对两端基准。

## 构建 Mac 应用

```text
Package.swift          Swift 包 MicaCore，必须留在根目录
src/shared/            共用代码
tools/checks/shared/   核对程序和基准
mac/Package.swift      主程序、OCR 服务、进程间协议与独立探针
mac/Mica/              Swift 代码、应用资源
mac/scripts/           规则检查、构建、打包与验收
```

在仓库根目录运行以下命令。打包脚本包含构建步骤，只需要 DMG 时可直接运行最后一行。

```sh
bash mac/scripts/check_mac_rules.sh
bash mac/scripts/build_app.sh
bash mac/scripts/package_dmg.sh
```

应用标识为 `io.github.dark-hxx.Mica`，`LSUIElement` 为 `YES`。主程序只通过内嵌的 `MicaOCRService` 调用 Vision。构建输出位于 `build/mac/`，不包含 `MicaProbes`。在具备屏幕录制权限的双屏 Mac 上，可继续运行 `bash mac/scripts/measure_s9.sh`，结果写入 `build/s9-metrics/summary.txt`。

默认构建和 DMG 均使用不含自检的正式版。打包时检查二进制符号与字符串，并确认正式版拒绝自检参数。自检用独立 SwiftPM 构建目录和 `MICA_SELF_TEST` 编译条件。以下命令在隔离偏好下运行自检，退出时注销并删除临时应用。

```sh
(
    set -eu
    suite="io.github.dark-hxx.Mica.s9.$$"
    app=build/mac/selftest.noindex/Mica.app
    cleanup() {
        /System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister -u "$app" >/dev/null 2>&1 || true
        rm -rf build/mac/selftest.noindex
        defaults delete "$suite" >/dev/null 2>&1 || true
        rm -f "$HOME/Library/Preferences/$suite.plist"
    }
    trap cleanup EXIT
    bash mac/scripts/build_app.sh --selftest
    "$app/Contents/MacOS/Mica" --defaults-suite "$suite" --self-test s9
)
```

现有 Swift 包按 `Capture`、`Overlay`、`Annotate`、`Pin`、`OCR`、`Scroll`、`Record`、`Hotkeys`、`Settings`、`Ruler`、`Shelf`、`Translate`、`CLI` 十三个平级功能目录组织。各目录通过 `Core/` 约定接口，由 `App/` 组装，功能目录之间不互相引用。

在上面的 `--self-test s9` 后追加 `--desktop` 可验证双屏定格、录屏平移、真实 SCStream 和 MCP 内联截图，需要屏幕录制权限。自检使用隔离偏好和临时剪贴板。

macOS 15+ 在屏幕已有扩展亮度、或启用 HDR 输出且屏幕具备扩展亮度时请求 HDR 截图。先裁选区再计算峰值，超过 1.005 才按参考白映射。标注和多贴图在半精度线性画布上合成。只有含高光的内容开启 EDR，停放、关闭或换回 SDR 时复位。`hdr_output` 和 `rec_hdr` 默认关闭，录制器只把通过色彩附件检查的 10 位帧交给 HEVC 编码器，启动失败后重试 SDR。

`mica mcp` 使用标准输入输出，复用 CLI 解析和同用户 IPC。AI Agent 页可关闭默认开启的 `mcp_enabled` 或复制配置。采集和翻译门禁见[命令行指南](agent-cli.md#本地-mcp-服务)。

项目使用 Swift 5 语言模式。共用代码有一个全局的 `scroll_state`，Swift 6 模式可能把直接访问它判为并发错误。

构建与验证产物约定：仓内唯一允许被 Spotlight 索引的 `.app` 是 `build/mac/Mica.app`。任何回归对照基线、探针或临时测试 `.app` 都必须放在带 `.noindex` 后缀的目录（如 `build/tmp.noindex/`）或系统临时目录下，验证结束后删除并用 `lsregister -u` 注销，避免 Spotlight 出现重复图标。`mac/scripts/build_app.sh` 与 `mac/scripts/check_mac_rules.sh` 会自动拦截仓内多余的可索引 `.app`。

## 签名、公证与 DMG

默认构建使用 ad-hoc 签名。设置 `MICA_SIGN_IDENTITY` 可选择钥匙串里的固定自签名身份或 Developer ID Application 身份。脚本先签 XPC 再签主程序。Developer ID Application 自动开启 Hardened Runtime 和时间戳，主程序保留麦克风输入权限。

```sh
MICA_SIGN_IDENTITY='Developer ID Application: …' bash mac/scripts/package_dmg.sh
MICA_SIGN_IDENTITY='Developer ID Application: …' MICA_NOTARIZE=1 \
  MICA_NOTARY_PROFILE='profile-name' bash mac/scripts/package_dmg.sh
```

`MICA_HARDENED_RUNTIME=1` 可显式启用 Hardened Runtime。设置 `MICA_NOTARIZE=1` 时需要 Developer ID Application 身份，脚本优先使用钥匙串配置 `MICA_NOTARY_PROFILE`，也可通过环境变量提供 `APPLE_ID`、`APPLE_TEAM_ID` 与 `APPLE_APP_PASSWORD`。脚本提交 DMG 并等待结果，随后用 `stapler` 附加并验证公证票据，再用 `spctl` 检查。未开启公证时只执行常规签名和 DMG 校验。`.github/workflows/release.yml` 尚未接入 macOS 产物。

## 共用代码的约定

先读 `src/shared/base.h` 和 `platform.h`，这两个文件加起来不到 200 行。

| 约定 | 内容 |
| --- | --- |
| 像素 | 32 位 `0xAARRGGBB`，小端内存顺序是 B、G、R、A，对应 `kCVPixelFormatType_32BGRA` |
| 行方向 | 第一行在最上面 |
| 行距 | `stride` 以像素计。`CVPixelBuffer` 给的是字节数，要除以 4。`PanelTile.pitch` 和 `PanelPixels.pitch` 例外，以字节计 |
| `Img` | 行距必须等于宽度。`CVPixelBuffer` 常有行尾填充，放进 `Img` 时要逐行复制 |
| 坐标 | 像素坐标，原点在左上。AppKit 的点坐标和左下原点在边界处换算一次 |
| `RECT` | 半开区间，不包含 `right` 和 `bottom` |
| 缩放 | 参数 `s`、`scale`、`screen` 中 1 表示 100%，Retina 屏传 2 |
| 文字 | UTF-16，`WCHAR` 在 Swift 中是 `UInt16`。大多数接口要求以 0 结尾 |
| 内存 | 共用代码返回的内存用 `mem_free` 或对应的 `*_free` 释放，不能用 `free` |
| 失败 | 返回 `false`、`NULL` 或 -1，具体含义写在各头文件里 |

线程：

- 长截图（`scroll_*`）同一时间只有一个，全程在同一条线程上调用。
- 绘制（`d_*`、`ov_*` 的绘制函数、`d_icon`、`ruler_draw`）共用一块缓存，只在一条线程上调用。用完可调 `draw_release` 归还。
- 二维码扫描可以放到任意后台线程。PP-OCR 的逐行识别可以并行，每条线程用自己的 `PpScratch`。

Swift 里的几个小坑：

- C 的定长数组会变成很长的元组，例如 `PanelList.boxes`、`PrivacyMasks.rect`。用 `withUnsafeBytes` 转成缓冲区再读。
- `PrivacyMasks` 有 16 KB，放在堆上。
- `PinText` 是不透明类型，在 Swift 里是 `OpaquePointer`。用一个小类包住它，在 `deinit` 里调用 `pin_text_free`。
- 取消标志是 `volatile LONG *`，要指向一块地址不变的内存，不能用 `&变量` 临时取址。

## 共用代码有什么

以下路径都在 `src/shared/` 下，头文件里有完整说明。

| 模块 | 头文件 | 主要入口 |
| --- | --- | --- |
| 栅格化与图标 | `draw/draw.h` | `d_fill`、`d_line`、`d_polyline`、`d_ellipse`、`d_arrow`、`d_mosaic`、`d_gaussian_blur`、`d_lens`、`d_spot`、`d_icon` |
| 标注 | `annotate/anno.h`、`annotation_tools.h` | 矩形、椭圆、箭头、荧光笔和序号的绘制、命中检测和手柄，都以 `OvAnno` 为输入 |
| 画笔图形识别 | `annotate/shape_recognize.h` | `anno_recognize_stroke` 识别直线、矩形、椭圆、内切正圆、三角和正反向单笔箭头；`anno_matches_arrow_head` 检查接在直线后的双笔箭头 |
| 标尺 | `annotate/ruler.h` | `ruler_move`、`ruler_label`、`ruler_draw`、`ruler_tick_step` |
| 截图美化 | `beautify/beautify.h` | `beautify_apply`，以及设置页用的预览和色卡 |
| 面板检测 | `detect/panels.h` | `panel_detect` 从像素找面板和控件，`panel_cuts` 判断一个框的边缘是否切过内容 |
| 截图记录 | `history/history.h` | `history_add_layout`、`history_add_scene`、`history_add_anno`、`history_pack` 写，`history_unpack`、`history_take_scene`、`history_take_anno` 读，`history_name`、`history_name_id`、`history_newest` 管文件名与先后 |
| 缩放与旋转 | `image/pin_scale.h`、`pin_xform.h`、`zoom.h` | `pin_resample`、`pin_resample_fast`、`pin_img_rotate_90`、`zoom_wheel`、`zoom_step` |
| 贴图合并 | `image/pin_merge.h` | `pin_merge_arrange` 按屏幕位置排列横向、纵向或网格布局；`pin_merge_render` 在白底画布上复制像素 |
| 长截图 | `scroll/scroll_stitch.h`、`scroll_layout.h`、`scroll_auto.h` | `scroll_stitch_frame` 修补遮挡时跳过尚未刷出文字的纯色瓦片 |
| 二维码与条形码 | `qr/qr.h` | `qr_gray_snap_bgra`、`qr_scan_gray`、`qr_format_open_url` |
| 识别结果 | `ocr/ocr_lines.h` | `ocr_arrange`、`ocr_text`、`ocr_table`、`ocr_bands` |
| 原位选字 | `ocr/pin_text.h` | 见下文 |
| 隐私遮挡 | `ocr/privacy.h` | `privacy_detect` |
| PP-OCR 前后处理 | `ocr/pp_ocr.h` | 以后接 PP-OCR 时用，不含推理 |
| 段落划分 | `text/para.h` | 以后接 line2para 时用，不含推理 |
| 语种判断 | `text/lang_detect.h` | `lang_detect`、`lang_resolve` |
| JSON | `text/json.h` | 自定义翻译服务的模板和取值。Mac 端自己的数据用 `Codable` |

系统相关的函数已在 `platform_posix.c` 和 `text/char_class.c` 中实现。如果想让 `Img` 直接使用 `IOSurface`，可以改写 `img_create`，`Img.owner` 就是为此留的。

### 长截图

```text
scroll_state.rc = 选区（屏幕像素）    scroll_state.s = 缩放
scroll_stitch_start(w, h)
scroll_track_open(区域)             可选，小选区更稳
循环：
    im = scroll_frame(&at)          要把屏幕的 at 区域读进 im
    读屏
    scroll_frame_done()
    scroll_stitch_frame()           返回 false 表示没有新内容
scroll_stitch_finish()
px = scroll_picture(&w, &h)        结果，已经转正
scroll_stitch_free()                无论是否成功都要调用
```

修补重叠区的遮挡时，拼接器在内部比较新旧瓦片。若新瓦片只剩背景色，旧瓦片仍有文字等细节，就先保留原像素，等含有内容的新帧再修补。浅色和深色背景都适用。

- 传给 `scroll_track_open` 的区域，由 `scroll_track_area()` 裁到当前显示器和被滚动的窗口内。做法参照 `src/scroll/scroll_grab.c`。
- 它返回 `true` 时会读取选区之外的画面。用 `SCContentFilter` 排除 Mica 的窗口即可，不需要填 `cover`。
- `scroll_state.lost` 为真时提示用户往回滚一点。
- 需要实时缩略图时，设置 `thumb`、`tw`、`tcap`，每帧后调用 `scroll_thumb_update()`。
- 调用过 `scroll_track_open` 才会识别横向滚动，`scroll_state.across` 为真表示正在往右拼。此时引擎内部的行列互换：`w` 是选区高度，`h` 是选区宽度，`rows` 是图片宽度，`thumb` 也是转过的。`rc` 和 `cover` 始终是屏幕坐标。
- 事先知道是横向时，在 `scroll_track_open` 之后、读第一帧之前调用 `scroll_stitch_across()`，方向从一开始就固定为往右。Windows 版命令行的 `scroll --horizontal` 用的就是它，参照 `src/scroll/scroll_cli.c`。
- `scroll_picture` 竖向时返回 `canvas` 本身，横向时返回一份新的图片，用完以 `mem_release(px, w * h * 4)` 释放；内存不足时返回 `NULL`。
- `across` 只在还没有拼出新内容时变化，变化后 `tw` 为 0，需要按新方向重新设置缩略图。预览位置用 `scroll_view_layout` 和 `scroll_view_layout_across` 计算，界面参照 `src/scroll/scroll_ui.c` 的 `view_refit`。
- 横向跟丢时提示「正在横向拼接，往回滚一点」。长图编辑器中只有宽度超出时，普通滚轮应左右移动，参照 `src/scroll/scroll_edit.c`。

#### 自动滚动

`scroll/scroll_auto.h` 决定什么时候滚、滚多远、往哪边滚，何时停下；程序只负责发滚轮。参照 `src/scroll/scroll_drive.c`：

```text
ScrollAuto a = {0}                       每次换选区或目标窗口时清零
scroll_auto_start(&a, 1, 是否指定横向)
每帧，在 scroll_stitch_frame() 之后：
    t = scroll_auto_step(&a, 毫秒时间, scroll_stitch_frame 的返回值)
    t.delta 不为 0 时发送滚轮，发出后调用 scroll_auto_sent(&a, 毫秒时间, t)
    a.on 变为假时停止，原因在 a.stop
```

- `t.delta` 以 120 为一格，正数表示继续往后，负数表示往回；`t.across` 为真时发横向滚轮。`CGEvent` 用像素单位时，把一格换算成固定的像素数即可，实际移动距离由它自己测量。
- 暂时不能发送时不要调用 `scroll_auto_sent`，下一帧会再次给出。第二个参数是程序有几种发送方式；Mac 只有 `CGEvent` 一种，填 1。
- 自动滚动期间 `scroll_state.lost` 可能短暂为真，它会自己退回，界面不要提示。
- 按钮、`Esc` 先暂停再退出、到底后不自动完成、往回滚即暂停等行为与 Windows 版一致，说明见 `FEATURES.md`。

### 把 Vision 的结果接进来

原位选字、表格、隐私遮挡和段落划分都只认 `OcrOut`，不关心是哪个引擎识别的。

1. Vision 的框是 0 到 1 的归一化坐标，原点在左下。换算成左上原点的像素坐标。
2. 每行填一个 `OcrLine`：`rc`、`score`、`text` 和 `len`。水平行调用 `ocr_horizontal_quad` 填好 `quad` 和 `direction`，斜行自己填四个角。
3. 所有文字依次写进 `chars`，用 `ocr_take_text` 可以一并写入 `centers`。
4. `centers` 是每个 UTF-16 单元沿行方向的中心位置，范围 0 到 65535。可以从 `VNRecognizedText.boundingBox(for:)` 算出。没有它，选字的字符边界会不准。
5. 调用 `ocr_arrange` 排成阅读顺序。

`line` 数组由 `ocr_free` 释放，所以要用 `mem_alloc` 或 `mem_grow` 分配。

原位选字接着这样用：`pin_text_pack` 打包，`pin_text_from_wire` 生成 `PinText`，再用 `pin_text_locate`、`pin_text_select`、`pin_text_copy_sel` 处理鼠标和复制，`pin_text_sel_quads` 给出要高亮的四边形。

### 标注

把一次标注存成 `OvAnno`，画在选区图像的副本上，再交给 `CALayer` 显示。这样屏幕上看到的、复制的和保存的是同一份像素，也与 Windows 版一致。

下列几种不在 `ov_*` 函数里，直接用栅格化函数：画笔 `d_polyline`，马赛克 `d_mosaic`、`d_mosaic_brush`、`d_gaussian_blur`，聚光灯 `d_spot`，放大镜 `d_lens`。文字由 Core Text 绘制，编号的圆和文本框尺寸来自 `ov_num_*`。

Mac 画笔识别通过 `anno_recognize_stroke` 将单笔转换为线条、闭合图形或箭头；按住 Option 可跳过本次识别。紧接着直线绘制的箭头头部由 `anno_matches_arrow_head` 检查，并单独记录升级操作，因此一次撤销会恢复原直线。

### 翻译

`TranslateClient` 通过 MicaCore 调用 `lang_detect`、`lang_resolve` 和 `json_*`，用 CryptoKit 签名。每次请求使用独立的临时 URLSession，禁用缓存、Cookie、凭据存储和重定向。响应体上限为 2 MiB，单次原文上限为 16,000 个 UTF-16 单元。Google 限 4,000 个单元，百度限 6,000 个 UTF-8 字节。图片翻译时 Index 同时发送至多两段，Azure 每批最多 25 段、5,000 个 UTF-16 单元。

首选项“翻译”页将非密钥配置原子写入 `~/Library/Application Support/io.github.dark-hxx.Mica/translate.json`。密钥仅存入钥匙串的 `io.github.dark-hxx.Mica.translate` 服务，账户名为 `service-<id>`。密钥留空会保留旧值，勾选清除后保存才会移除。自定义服务的认证头留空表示免认证，填 `Authorization` 使用 Bearer，其他头名直接发送密钥。测试服务只发 `Hello, world!`，从英语译到简体中文。`--defaults-suite` 将配置目录切到进程独享的临时路径，密钥只在内存中保存。

图片翻译经 `OcrEngineProvider` 取得识别行，由 `ParagraphGrouper` 按列和行距合并。超过 256 行提示缩小选区。排版在 `DrawQueue` 上按原色彩空间和像素尺寸绘制，字号缩至 7 像素仍放不下时返回 `TR_LAYOUT`，保留文本并禁止导出残缺译图。

## 平台相关实现与 Windows 参照

右列是 Windows 版的对应代码，用来查交互细节和边界情况。macOS 已实现贴图架、标尺、边缘刻度、十字线、文本与图片翻译。`App/main.swift` 在初始化 AppKit 之前识别命令。`CLI/` 与其余 12 个功能目录互相隔离，`App/` 调用各模块。终端与菜单栏使用同一可执行文件。Unix socket 位于用户临时目录，权限 0600，服务端验证同 UID，隔离偏好套件使用独立路径。命令行关闭贴图不触发自动入架。

应用内更新只从 GitHub 的 HTTPS 资产地址下载，DMG 上限 32 MiB。临时签名包引导手动下载，固定自签名包核对叶证书指纹，Developer ID 包核对 Apple 签名要求、团队与公证。检查主包和 OCR XPC 后，在原目录暂存新版，待主程序退出再替换，失败时恢复旧包。自动安装需启用检查与安装、无活跃会话且键鼠空闲至少 10 秒。

运行 `bash mac/scripts/package_dmg.sh` 后用 `python3 tools/pack/gen_homebrew_cask.py --check` 生成 `build/mac/mica.rb`。配方绑定该 DMG 的 SHA-256，正式公证前仅用于个人 Tap 评估。终局回归用 `bash mac/scripts/measure_s9.sh`，原始采样与摘要位于 `build/s9-metrics/`。

| 功能 | 参照 |
| --- | --- |
| 多屏截图、显示器排列、DPI | `src/capture/shot.S` |
| 选区覆盖层、工具栏、属性栏、撤销重做 | `src/overlay/` |
| 窗口与控件识别 | `src/overlay/snap.c`，控件查询见 `snap_tree.c`，像素检测的调用见 `snap_panels.c` |
| 贴图窗口 | `src/pin/` |
| 贴图继续标注 | `src/pin/pin_edit.c`、`src/overlay/ov_picture.c` |
| 截图记录回放 | `src/overlay/ov_history.c`，目录与后台写入见 `ov_history_file.c`，记录的内容用 `history/history.h` |
| 贴图架 | `src/shelf/` |
| 长截图界面、自动滚动与裁剪编辑 | `src/scroll/scroll_ui.c`、`scroll_drive.c`、`scroll_edit.c` |
| 录屏与音频 | `src/record/` |
| 屏幕标尺、边缘刻度和十字线 | `src/ruler/ruler_win.c` |
| 剪贴板与图片编码 | `src/image/` |
| 翻译服务的请求格式 | `src/translate/translate_providers.c`、[translation.md](translation.md) |
| 首选项 | `src/settings/`，默认值见 `src/core/config.c` |
| 命令行 | `src/app/cli*.c`、[agent-cli.md](agent-cli.md)，命令、JSON 字段和退出码保持一致 |

控件识别在 Windows 端踩过的几个坑，用 `AXUIElement` 时同样要留意：

- 查询放在单独的线程，已查到的元素留到截图结束。每次移动鼠标都从窗口重新查，在浏览器里往往到不了按钮。
- 截图层盖在最上面，按坐标查元素可能查到截图层自己，应从目标窗口逐层向下找。
- 网页的元素可能在首次查询之后才生成，得到空结果时稍后再查。
- 只起容纳作用的元素（如 `AXGroup`）可能看不见边界，选中前用 `panel_cuts` 对照冻结的画面，切过内容的不选。

贴图继续标注的行为两端一致：空格或右键菜单进入；`Enter` 写回贴图，复制和保存同时写回，`Esc` 放弃，已有标注时先询问；写回后标注合入图片，贴图的位置、缩放和不透明度不变；标注期间贴图被关闭，画好的内容另存为一张新贴图。进入方式可以不同：Windows 版借用截图覆盖层，所以要按 100% 摆放图片（`pin_edit_place`）；Mac 版直接在贴图窗口里编辑，不需要这一步。

贴图架默认开启，两个快捷键默认未绑定。已有图片时，在菜单栏与刘海下方的安全区悬停可展开贴图架。空架不创建触发窗口，仍可拖入第一张贴图。开启自动放入后，复制或保存的截图与用户主动关闭的贴图（双击、`Esc`、菜单）静默入架。复制贴图、另存贴图和退出应用不会自动入架。切换截图目录后，贴图架从新目录的 `Shelf` 子目录恢复图片。

截图记录在 Windows 与 Mac 上均可用。Mac 默认关闭，在首选项「截屏」页启用；复制、保存或贴图成功后才记录，`Esc` 取消、命令行截图和贴图标注不记录，保留最近 10 次。截图时按 `,` 换成更早一次的整屏画面、选区和标注，按 `.` 往回，到头回到当前屏幕并恢复原来的选区和编辑状态；输入文字时照常输入。原样回看再输出不重复记录，修改后输出则成为新记录。显示器布局、分辨率或缩放不匹配及损坏的记录会跳过，回看时停用长截图和录屏。记录放在图片保存目录的 `History` 里，目录不可写时不记录，不写入系统盘的应用数据目录，只删除自己命名的普通文件。

记录的内容、无损压缩前的像素处理、完整性校验、命名与先后次序都在 `src/shared/history/`，直接使用；Mac 端只需实现换画面、按键、目录和后台写入。`history_unpack` 会拒绝损坏、版本不同或显示器布局不同的文件，返回 `false` 时跳到下一条即可。标注里的字体用名称保存，写入前要清掉 `style` 中的字体编号，读出后再换成本次运行的编号。压缩用各自系统自带的算法（Windows 为 ntdll，macOS 为 Compression 库的 LZFSE），所以记录文件两端不能互相打开。

贴图历史是当前进程内的独立会话记录，默认开启，可在「贴图」首选项中关闭或清空。最多保存 24 张图，截图成品与手动关闭的贴图分组编号。贴图图像、原文、色彩空间、缩放和位置一起保留，使用带 `FD_CLOEXEC` 的 `tmpfile()` 在串行后台队列写盘，文件创建后即解除目录链接；待写入内存最多 64 MiB，临时文件最多 1 GiB，满额后淘汰较早记录。关闭贴图不包含命令行关闭和应用退出。悬停或聚焦贴图时按 `⌥↑` / `⌥↓` 翻页，聚焦时也可用 `Page Up` / `Page Down`；按 `Esc` 返回原图、位置和倍率。菜单栏「恢复关闭的贴图」会原位恢复最近一次用户关闭的贴图。

工具栏右侧功能按钮包含「退出」（`close`）与「复制」（`copy`）：默认排在右侧动作末尾且在主栏显示，开启折叠时「…」按钮紧邻末尾连续的退出/复制按钮之前；两者的快捷键（`Esc` 与 `Enter / Ctrl+C`）保持只读不可改绑。在贴图继续标注模式下，即使平时停用或折叠了这两项，也始终在主栏保留「退出」与「写回贴图」。

Mac 在开始截图或编辑贴图时读取一次 `ToolbarConfig`，保留本次会话的布局和按键。工具栏默认折叠，⌘1–⌘9 跳过自定义按键所用的数字。⌘C 复制、回车确认、Esc 退出。首选项左栏用方向键选择，⌃Tab 和 ⌃⇧Tab 切页。“快捷键”页的 `block_apps` 用 `|` 分隔应用名、可执行名或 Bundle ID。前台应用变化时重新判断是否让出 Carbon 热键，有穿透贴图时保留恢复键。

八种语言的共用文案集中在 `src/core/lang_text.h`。构建时 `tools/gen/gen_mac_strings.py` 将其与 `mac/Mica/Resources/mac_strings.json` 中的 Mac 专属文案合并。可用 `python3 tools/gen/gen_mac_strings.py --check` 核对。

快捷键不要照搬 F1、F3：Mac 键盘默认把它们用作媒体键。也不要占用系统的 ⇧⌘3、⇧⌘4、⇧⌘5。默认截图 ⌃⌥A，贴图 ⌃⌥P，都可修改。

## 修改共用代码

欢迎两端都改，规则如下：

1. `src/shared/` 只能包含自己和标准 C 头文件。需要系统能力时，由调用方把数据传进来。实在需要新的系统函数，就在 `platform.h` 声明，并在 `src/core/platform_win.c` 和 `platform_posix.c` 各实现一份。
2. 目录内部用相对路径包含，如 `#include "../base.h"`。文字写 `u"..."`，字符串函数用 `u16_*`，不用 `L"..."` 和 `wcs*`。
3. Windows 版不链接 C 运行库。只能使用 `src/core/crt.c` 中已有的标准函数，否则 Windows 链接会失败。
4. Windows 的绘制用汇编（`src/render/draw.S`、`draw_aa.S`），其他平台用 `draw/raster.c`。两者必须逐像素一致，改一个就要改另一个。你不熟悉汇编时，先提出来，由 Windows 端配合。
5. 新增 `.c` 文件要加到 `build.bat` 的对应分组，Swift 包会自动收录。新增公有头文件要加到 `module.modulemap`。
6. 结果没有变化的改动，基准必须原样通过。有意改变结果时，说明原因，再由 Windows 端运行 `check_shared.ps1 -Update` 更新基准，两端都重新核对。
7. 新算法要在 `tools/checks/shared/` 加用例。

提交前，Mac 端运行本文开头的核对命令，Windows 端运行：

```powershell
.\build.bat
.\tools\run_checks.ps1 -Filter shared
```

`src/shared/` 之外的 Windows 代码和 `mac/` 互不依赖，可以各自提交。用户可见的改动写进 `CHANGELOG.md` 的 `TEMP`，只影响一端时注明平台。

## 已知事项

- `ch_mark` 判断一个字符是否附着在前一个字符上。Windows 的系统表把 “é” 这类预组合字母也算在内，所以在 Windows 版的法文、德文识别结果中，这类字母不能与前一个字母分开选中。Mac 用的表只含真正的组合字符，没有这个问题。
- `pp_ocr` 和 `para` 只有前后处理。以后要接模型时，推理可选 ONNX Runtime 或 Core ML，但都应作为可选下载，不进基础安装包。
- `annotate.c`（命令行标注）、`translate_providers.c` 和 `translate_layout.c` 仍含 Windows 代码，暂未抽取。做到对应功能时再决定是否抽取。
