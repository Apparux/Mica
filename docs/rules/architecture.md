# 架构、目录布局与文件治理规范

本规范细化 Mica 的进程边界、目录分层、头文件约束、源码体量红线以及跨模块领域不变量。

## 1. 进程入口与边界

- `src/core/start.S`：三个目标共享的自定义入口 `start`，按编译宏分发至 `wWinMain` 或 `wmain`。
- `src/app/main.c` → `build/Mica.exe`：托盘常驻进程，负责热键、截图、贴图、命令分发与生命周期；同一可执行文件也承载设置、保存对话框、OCR、翻译、贴图架、录屏、更新与卸载等辅助进程模式。
- `src/core/role_exe.c`：辅助进程的名称。安装目录（`Mica.exe` 旁有 `Mica.com`）内按角色创建 `Mica.exe` 的硬链接 `Mica.Shelf.exe`、`Mica.Settings.exe`、`Mica.OCR.exe`、`Mica.Translate.exe`、`Mica.Record.exe`，更新后自动重建；无法创建时回退到 `Mica.exe`。启动这些角色用 `helper_exe`；需要主程序自身路径（自启动项、安装目录、卸载等）用 `app_exe`，不要直接用 `GetModuleFileNameW`，因为当前进程可能运行在链接名下。新增角色时，卸载按同一张表清理。
- 贴图架进程按需运行：常驻进程仅在缓存目录有图片、用户打开贴图架或收入图片时启动它；架子为空且收起 `SHELF_IDLE_MS` 后自行退出。向它发送消息须使用 `shelf_send`，返回失败表示进程正在退出，应重新启动后再发。
- 由 Mica 自己保管的图片（贴图架的 `Shelf`、截图记录的 `History`）放在图片保存目录的子文件夹里，统一用 `config_keep_dir` 取得；目录不可用时不保存，**不得改存到 `%LOCALAPPDATA%`**，也只能删除自己命名的文件。
- `src/app/cli.c` → `build/Mica.com`：控制台前端，按需启动常驻进程，通过 `src/core/ipc.c` 的 `WM_COPYDATA` 协议收发命令与结果；协议与退出码定义见 `src/core/common.h`。
- `src/app/setup.c` → `build/Mica_win_setup_amd64.exe`：安装程序，将 `Mica.exe` 与 `Mica.com` 压缩后作为资源嵌入（`tools/pack/pack_setup.ps1` 压缩，安装时由 `module_inflate` 解压），因此必须最后构建。

## 2. 目录分层与依赖方向

`src/` 划分为 16 个域目录和一个跨平台共用目录 `shared/`，遵循 **`L0 → L1 → L2 → L2.5 → L3` 严格单向向下依赖**（高层可包含低层公有头，低层禁止逆向依赖高层；同层模块原则上彼此解耦，确需协作时仅通过最小公有头）：

| 层级 | 目录 | 主要文件与职责 |
| --- | --- | --- |
| L0 共用代码 | `src/shared/` | Windows 与 macOS 共用的算法，只依赖自身与标准头：`base.h`/`.c`（类型、几何、UTF-16、`Img`）、`platform.h`（需由系统回答的函数）、`simd.h`；`annotate/`（`annotation_tools.h`、`anno.h`、图形、箭头、荧光笔、序号与标尺的绘制和命中）、`beautify/`（截图美化）、`detect/`（面板与控件的像素检测）、`draw/`（`draw.h`、模糊、图标）、`history/`（截图记录的内容、像素编解码、校验与命名）、`image/`（重采样、旋转、缩放动画）、`ocr/`（识别结果、表格、PP-OCR 前后处理、隐私、选字）、`qr/`（二维码与条形码）、`scroll/`（长图拼接、位移跟踪、横向拼接的行列转换与自动滚动的节奏）、`text/`（JSON、语种、分段）。`draw/raster.c`、`text/char_class.c`、`platform_posix.c` 只用于 Windows 以外的平台，不进 `build.bat` |
| L0 核心基础 | `src/core/` | `start.S`、`asm.inc`、`lang.inc`、`common.h`、`crt.c`、`util.c`、`platform_win.c`（回答 `shared/platform.h`）、`role_exe.c`（辅助进程名称）、`ipc.c`、`lang.h`/`lang.c`/`lang_text.h`、`config.h`/`config_internal.h`/`config.c`/`config_keys.c`、`install.h` |
| L1 基础能力 | `src/net/` | `http.h`/`.c`（按需 WinHTTP）、`module_archive.h`/`.c`（SHA-256/DEFLATE）、`update.h`/`.c` |
| L1 基础能力 | `src/render/` | `draw_internal.inc`/`draw.S`/`draw_aa.S`（软件光栅与抗锯齿图元的汇编实现，接口为 `shared/draw/draw.h`） |
| L1 基础能力 | `src/image/` | `image.h`/`image.S`（编解码、剪贴板、保存对话框）、`image_clip.c`（剪贴板 PNG 编码） |
| L1 基础能力 | `src/ui/` | `ui_palette.h`（各控制条共用的色表下标 `P_*`，汇编也读取）、`ui_chrome.h`/`.c`（统一圆角浮窗与控制条按钮配色 `ui_btn_look`）、`ui_dropdown.h`/`.c`（圆角下拉浮层）、`notice.h`/`.c`（更新/保存等通用通知卡片）、`font_list.h`/`.c`（系统字体目录与标注字体表）、`ripple.h`/`.c` |
| L1 基础能力 | `src/capture/` | `shot.h`/`shot.S`（DXGI/GDI 多屏捕获）、`shot_layout.inc`（捕获共享偏移）、`delay.h`/`.c`（延时倒计时） |
| L2 业务域 | `src/overlay/` | `ov_base.S`/`ov_edit.S`/`ov_text_edit.S`/`ov_input.S`/`ov_paint.S`/`ov_paint_layout.S`/`ov_paint_widgets.S`/`ov_show.S`/`ov_action.S`/`present.S`、`ov_layout.inc`/`ov_paint_internal.inc`、`overlay.h`/`ov_internal.h`/`ov_popup_internal.h`/`ov_number_internal.h`、`ov_style.h`/`.c`/`ov_style_popup.c`/`ov_font_popup.c`、`ov_toolbar.c`/`ov_dialogs.c`/`ov_shapes.c`/`ov_preview.c`/`ov_quickmark.c`、`ov_number.c`/`ov_number_edit.c`、`ov_marker.c`、`ov_text.h`/`.c`、`ov_cursor.h`/`.c`、`ov_more.h`/`.c`、`ov_beautify.c`、`ov_picture.c`（在覆盖层中标注给定图片，供贴图使用）、`ov_history.h`/`ov_history_internal.h`/`ov_history.c`（截图记录：换画面、选区与标注的存取）/`ov_history_file.c`（记录文件夹、后台写入与清理，首选项和卸载也用；文件内容见 `shared/history/`）、`ov_live_text.c`、`ov_qr.c`、`snap.h`/`.c`/`snap_internal.h`/`snap_panels.c`/`snap_tree.c`、`annotate.h`/`.c` |
| L2 业务域 | `src/scroll/` | `scroll.h`、`scroll_internal.h`、`scroll_grab.c`（为共用拼接引擎读屏）、`scroll_drive.c`（自动滚动：找到选区下的窗口并发送滚轮）、`scroll_render.c`、`scroll_ui.c`、`scroll_cli.c`、`scroll_edit.c`/`scroll_edit_render.c`/`scroll_edit_internal.h`（长图编辑器，也标注屏幕放不下的贴图） |
| L2 业务域 | `src/record/` | `rec.h`、`rec_internal.h`、`rec.c`/`rec_ui.c`/`rec_cli.c`（准备、控制条与 CLI）、`rec_av.c`/`rec_av_internal.h`/`rec_capture.c`/`rec_audio.c`/`rec_encode.c`（DXGI/GDI 捕获、WASAPI 音频与 MP4/GIF 编码） |
| L2 业务域 | `src/ruler/` | `ruler_win.h`/`.c`（屏幕标尺、边缘刻度尺与十字线） |
| L2 业务域 | `src/pin/` | `pin.h`/`.c`（桌面贴图窗口与输入）、`pin_internal.h`（共享状态）、`pin_ops.c`（右键菜单、旋转/翻转与鼠标穿透命令）、`pin_edit.c`（贴图继续标注）、`pin_qr.c`（贴图后台二维码识别与动态菜单）、`pin_paint.c`（缩放缓存与高亮绘制）、`pin_zoom.c`（缩放动画调度） |
| L2 业务域 | `src/shelf/` | `shelf.h`、`shelf_internal.h`、`shelf.c`、`shelf_daemon.c`、`shelf_cache.c`、`shelf_edge.c`、`shelf_ui.c`、`ole_drag.c`（顶部贴图架、边缘悬停、缓存与拖出） |
| L2 业务域 | `src/ocr/` | `ocr.h`、`ocr_internal.h`、`ocr.c`（PP-OCRv6 Tiny/Small）、`ocr_system.c`（Windows OCR）、`ocr_daemon.c`/`ocr_panel.c`/`ocr_helper.c`（宿主、结果面板与辅助进程，贴图扫描使用独立后台队列，前台任务优先）、`ocr_get.c`、`ort.h` |
| L2 业务域 | `src/translate/` | `translate.h`/`.c`、`translate_lang.c`、`translate_providers.c`、`translate_config.c`、`translate_cli.c`、`translate_offline.h`/`.c`、`translate_engine.inc`、`translate_models.inc`、`translate_picture.h`/`.c`/`translate_picture_ui.c`/`translate_picture_internal.h`、`translate_layout.c`、`translate_ui.c`、`line2para.h`/`.c`（运行分段模型，前后处理在 `shared/text/para.c`） |
| L2.5 设置界面 | `src/settings/` | `settings.h`、3 个内部头（`settings_internal.h`、`settings_layout_internal.h`、`settings_ui_internal.h`）与 13 个独立 `.c` 单元（`settings.c`、`settings_commands.c`、`settings_controls.c`、`settings_dialogs.c`、`settings_fields.c`、`settings_layout.c`、`settings_pages.c`、`settings_palette.c`、`settings_style.c`、`settings_toolbar.c`、`settings_toolbar_ui.c`、`settings_translate.c`、`settings_workers.c`） |
| L3 应用入口 | `src/app/` | `main.c`、`daemon_internal.h`、`daemon_tray.c`/`daemon_ipc.c`/`daemon_ipc_parse.c`/`daemon_capture.c`（常驻进程）、`cli.c`/`cli_internal.h`/`cli_inspect.c`/`cli_ops.c`（控制台前端）、`setup.c`（安装程序）、`uninstall.c`（卸载逻辑） |

`tools/` 与其它顶层目录分工：
- `tools/run_checks.ps1`：统一回归检查入口；`tools/lib/build_sources.ps1`：从 `build.bat` 解析源码分组的共享辅助库。
- `tools/checks/`：所有已跟踪的 C 检查框架与 `.ps1` 运行脚本（含 `check_font_list.{c,ps1}`、`check_tray_overlay.c` 以及模块化的 `tools/checks/preferences/` 套件：`check_preferences.{c,ps1}`、`pref_test.h` 与 `pref_{annotation,daemon,pages,toolbar,translate}.c`）。`tools/checks/shared/` 核对共用代码在各平台的结果，也由根目录的 `Package.swift` 编译。
- `tools/gen/`：开发期资源生成脚本（`gen_icons.py`、`gen_app_icon.py`、`gen_char_tables.py`）。
- `tools/pack/`：打包辅助脚本（`pack_setup.ps1`、`pack_line2para.ps1`）。
- `res/`：资源脚本、图标、manifest 与第三方许可声明；`docs/`：说明文档与 `docs/rules/` 规范；`pics/`：展示图片与 `logo.svg`；`skills/`：内置 Agent Skill；`build/`：构建、打包与检查临时目录（已忽略）；`Package.swift`：把 `src/shared/` 提供给 Mac 工程的 Swift 包清单。

### 布局硬规则

1. **禁止向根目录堆放新文件**：任何新功能源码必须进入对应 `src/<domain>/` 目录，新脚本/检查必须进入 `tools/{checks,gen,pack,lib}/`，不得直接放到 `src/` 或 `tools/` 根目录。
2. **禁止用 `.inc` 拼接拆分 C 代码**：全仓已清除 C 源码 `.inc` 片段拼接；新增 C 模块拆分必须创建独立 `.c` 编译单元并共享 `<module>_internal.h`。`.inc` 仅限 ASM 宏/布局与内部契约文件（`asm.inc`、`lang.inc`、`shot_layout.inc`、`ov_layout.inc`、`ov_paint_internal.inc`、`draw_internal.inc`）及纯声明式数据/版本清单（`translate_engine.inc`、`translate_models.inc`）。
3. **统一 `-Isrc` 域路径包含**：跨目录与本目录 `#include` 统一使用相对 `src/` 的域路径（例如 `#include "core/common.h"`、`#include "shared/draw/draw.h"`），资源头使用 `#include "resource.h"`（由 `-Ires` 解析，禁止 `../res/resource.h`）。例外：`src/shared/` 内部互相包含用相对路径（如 `#include "../base.h"`），因为 Swift 包不提供 `-Isrc`；目录外仍写 `#include "shared/draw/draw.h"`。
4. **共用代码保持独立**：`src/shared/` 不包含系统界面头和目录外的文件，文字用 `u"..."` 与 `u16_*`，系统能力只经 `platform.h` 或由调用方以数据传入。新增 `.c` 同步加入 `build.bat`，新增公有头同步加入 `module.modulemap`。两端协作规则见 [docs/mac-guide.md](../mac-guide.md)。

## 3. 单一职责与头文件边界

- **一文件一领域关注点**：将（1）核心状态/算法/编解码、（2）Win32 窗口/界面绘制、（3）IPC/CLI/辅助进程宿主、（4）平台/COM/音频编码适配清晰分离，不将互不相关的页面、命令或窗口塞入同一超大文件。
- **两层头文件边界**（以 `src/shelf/` 为标准范式）：
  - `<module>.h`：最小公有接口，仅暴露跨模块实际调用的类型与函数，避免不必要地引入重量级系统头。
  - `<module>_internal.h`：仅限同一模块目录内多个 `.c` 共享的私有结构体、常量与内部函数声明；**严禁跨模块 `#include` 其它模块的 `*_internal.h`**。
  - 文件内私有函数与全局状态一律使用 `static`。
- **`src/core/common.h` 防膨胀**：只存放真正跨模块共享的基础设施（内存、`Str`、`Img`、几何、IPC 协议与退出码、通用 Win32/参数工具），禁止变成各业务功能的入口集合。
- **GUI / 热键 / CLI 同源入口**：同一用户动作应复用同一核心入口；CLI 命令变更须同步检查 `src/app/cli*.c`、`src/app/daemon_*.c`、`src/app/main.c`、IPC 协议、帮助文本、`docs/agent-cli.md` 与 `skills/mica/SKILL.md`，保持退出码、JSON 输出与等待/取消语义兼容。

## 4. 源码体量红线（仅限源码与工具代码）

> **适用范围声明**：以下行数区间与上限**仅适用于 `src/**` 与 `tools/**` 下的源码及工具脚本**，**绝不适用于文档与说明文本**（`docs/**`、`README.md`、`CHANGELOG.md`、`FEATURES.md`、`res/*.txt`、`skills/**`）。`AGENTS.md` 自身通过“索引 + 按需拆分规则文档”控制上下文篇幅，而非套用源码行数限制。

| 文件类型 | 建议区间 | 软预警（规划拆分） | 硬上限（须拆分或明确豁免） | 备注 |
| --- | --- | ---: | ---: | --- |
| C 源码（`.c`） | 150–800 行 | > 800 行 | **1,200 行** | 同时避免无意义的 < 100 行过度碎片化包装 |
| x86-64 汇编（`.S`） | 300–1,500 行 | > 1,500 行 | **2,500 行** | 仅沿冷路径/UI 接缝拆分，严禁打散 `HFUNC` 热路径 |
| 公有头文件（`.h`） | ≤ 150 行 | > 150 行 | **250 行** | 保持最小跨模块契约 |
| 模块内部头（`*_internal.h`） | ≤ 200 行 | > 200 行 | **350 行** | 仅服务同目录编译单元 |
| 工具 C 检查框架（`tools/**/*.c`） | 100–500 行 | > 500 行 | **800 行** | 按测试场景拆为独立检查或辅助文件 |
| 工具脚本（`tools/**/*.{ps1,py}`） | ≤ 300 行 | > 300 行 | **500 行** | 共享逻辑提取至 `tools/lib/` |

### 明确豁免与棘轮规则

1. **生成文件与纯声明式数据/清单表**：`src/core/lang_text.h`（八语言文案表）、`src/shared/draw/icons_data.h`（生成矢量路径）、`src/shared/text/char_tables.h`（生成字符表）、`src/translate/translate_models.inc`、`src/translate/translate_engine.inc`，以及 `tools/gen/gen_icons.py` 中的 SVG 图标数据表不受行数上限限制。
2. **热路径 / DXGI / 上游对齐汇编单元**：详见 [docs/rules/c-and-asm.md](c-and-asm.md) 所列保持统一的 `.S` 文件。
3. **历史超标文件棘轮规则（只减不增）**：对当前已超过硬上限的历史大文件，**严禁继续在原文件内追加新功能、新设置页或新子命令**；凡涉及新增行为，必须将新职责（或相邻清晰子职责）提取到同目录的新 `.c` 文件中。

## 5. 新增功能与模块重构架构检查清单

提交任何新功能或模块改动前，逐项核对：

1. **目录归位**：新文件位于正确的 `src/<domain>/` 或 `tools/{checks,gen,pack,lib}/`，且未引入跨层逆向依赖。
2. **接口收敛**：公有头 `<module>.h` 最小化，内部跨文件状态放入 `<module>_internal.h`，文件私有一律 `static`，无跨模块包含 `*_internal.h`。
3. **体量合规**：新文件与改动文件处于建议区间内；修改历史大文件时遵守只减不增棘轮规则，未新增 C `.inc` 拼接碎片。
4. **运行边界**：保持 `-nostdlib`、零 CRT、系统能力按需加载、OCR/离线模块可选且不阻塞常驻进程。
5. **契约同步**：若触及共享结构体/工具编号/偏移，已同步 `ov_layout.inc`、`shot_layout.inc`、`annotation_tools.h` 及 `_Static_assert`。
6. **周边同步**：已更新 `build.bat` 对应分组、受影响的 `tools/checks/`、`.gitattributes`（若新增生成文件或规则变化）、`lang_text.h` 八语言文案、`CHANGELOG.md`（`TEMP` 或指定版本）以及受影响的 `FEATURES.md`/README。

## 6. 文案、资源、配置与关键域不变量

- **八语言文案**：面向用户的新增文本集中放入 `src/core/lang_text.h`，按既有顺序提供简中、繁中、英、日、韩、法、德、西八列，且各语言格式占位符的类型与顺序必须一致。C 代码用 `T(name)`，汇编用 `src/core/lang.inc` 的 `TR` 宏；不硬编码可翻译文案，不长期缓存语言切换前的文本指针；注意 `CONSOLE`、`SETUP` 与主程序的条件编译分区。
- **配置兼容**：新配置项须同步更新默认值、读取、写入（`src/core/config.c`/`.h`）、设置界面（`src/settings/`）及必要说明，保持旧 `Mica.ini` 兼容；测试与检查绝不可覆盖用户真实配置。
- **资源与图标生成**：
  - 资源 ID 统一维护于 `res/resource.h` 并与 `res/Mica.rc`、`res/setup.rc` 一致（注意 `res/Mica.rc` 相对嵌入 `../skills/mica/SKILL.md`）。
  - SVG 矢量图标由 `tools/gen/gen_icons.py` 生成 `src/shared/draw/icons_data.h`，枚举定义见 `src/shared/draw/draw.h`；修改图标应更新生成源并重新生成，保持枚举顺序与许可证说明，不只手改生成结果。
  - 应用 Logo 源为 `pics/logo.svg`，运行 `python tools/gen/gen_app_icon.py` 生成 `pics/icon.png` 与 `res/Mica.ico`（开发期需 Pillow 与 resvg-py）；README 引用 SVG，窗口、托盘与安装程序共用 ICO，修改时同步保留源文件与生成结果。
- **自动选区**在「窗口和界面元素」模式下由 `snap.c` 合并 UI Automation 控件、子窗口和 `src/shared/detect/panels.c` 检出的区域（`snap_panels.c` 负责按屏调度后台线程）。`snap_tree.c` 在单独线程查询 UI Automation：每个元素的子项只问一次，结果保留到截图结束；换位置只打断、不丢弃已有结果，鼠标停下后继续向下查找；网页元素尚未生成时稍后重问。隐藏的子窗口不计入，也不用 `ElementFromPoint`（命中的是截图层自身）。只起容纳作用的元素（分组、窗格、自定义、文档）还须经 `panel_cuts` 对照冻结像素，边缘切过内容的不选。先检测面板和小控件，再根据同一容器内的对齐关系推断控件组，结合贯穿面板的分隔线识别表单行。控件组与所在行共用一个滚轮层级，保留面板、窗口和显示器层级。检测仅用于截图选区，优先扫描光标所在屏，按屏缓存物理坐标。GDI 像素就绪或 DXGI 完成 `shot_map` 后，后台线程才能分段读取冻结帧。`snap_end` 在 `shot_free` 前停止后台读图。
- **隐私截图边界**：隐私截图由 OCR 辅助进程返回当前选区矩形，覆盖层将其作为可撤销马赛克标注写入历史。
- **翻译、凭据、IPC 与 HTTP 安全不变量**：
  - 翻译服务保存在独立 `translate.ini`，密钥使用当前 Windows 用户 DPAPI 加密，绝不写入命令行或日志。
  - GUI 翻译请求仅在辅助进程执行，CLI 数据请求仅在控制台进程执行，均不阻塞常驻进程；服务失败绝不自动跨服务回退。
  - 离线引擎仅在专用子进程加载，原文/译文经继承共享内存传递；引擎与模型固定版本、大小与 SHA-256（清单见 `src/translate/translate_engine.inc`、`src/translate/translate_models.inc`），存放在可选 `translate-offline/`，不随基础安装包发布。
  - 译图贴图通过 `IPC_PIN` 的受限像素消息交由主进程管理，不写剪贴板或临时图片文件，须校验尺寸、字节数与 256 MiB 消息上限；图片翻译保留 OCR 坐标与原图快照，无法完整排版时禁止导出截断译图。
  - 修改 `src/net/http.c` 共性传输时，必须同步检查更新与 OCR/模型下载的重定向、状态码与超时语义，且含用户原文或凭据的在线翻译请求始终禁止自动重定向。
