# 构建、自动化检查与手工验证规范

源码、汇编、资源、配置或构建脚本改动后，必须先通过完整构建，再按改动影响执行对应的自动化与手工验证。所有检查都必须核对退出码，不能仅凭产物文件存在判断通过。

## 1. 完整构建与统一检查入口

从仓库根目录使用 PowerShell（要求 MinGW-w64 `gcc` 与 `windres` 在 `PATH` 中）：

```powershell
# 1. 完整构建 Mica.exe、Mica.com 与 Mica_win_setup_amd64.exe
.\build.bat

# 2. CLI 基础检查（显式指定 .com，避免误启动 GUI）
.\build\Mica.com help
.\build\Mica.com version

# 3. 统一回归运行器
.\tools\run_checks.ps1                    # 默认 fast 套件（无桌面录制/无 OCR 模型依赖的单元测试与 UI/托盘/首选项检查）
.\tools\run_checks.ps1 -Suite all         # 全部套件（含桌面录制回退与可用 OCR 检查）
.\tools\run_checks.ps1 -Suite ocr         # 仅 OCR / 隐私 / line2para 相关检查
.\tools\run_checks.ps1 -Suite desktop     # 仅涉及桌面捕获/录屏/CLI 端到端检查
.\tools\run_checks.ps1 -Filter tray       # 按名称筛选单项检查

# 4. 交付前检查空白错误（已有工作区改动与本次改动分别审阅）
git diff --check
```

## 2. 按改动范围选择专项检查

所有检查脚本位于 `tools/checks/`（共享源码清单解析位于 `tools/lib/build_sources.ps1`，直接读取 `build.bat` 的 `SRC_*` 分组，不维护重复源列表）：

| 改动领域 | 必跑检查脚本 | 覆盖内容与说明 |
| --- | --- | --- |
| `src/shared/` 共用代码、`draw.S`/`draw_aa.S` | `tools/checks/shared/check_shared.ps1` | 分别按 Windows 方式（汇编、SSE2）与其他平台方式（`MICA_PORTABLE`）编译，两者都须与 `shared_golden.txt` 逐行一致，并检查包含规则。有意改变结果时用 `-Update` 更新基准并说明原因。Mac 端命令见 [docs/mac-guide.md](../mac-guide.md) |
| 首选项 / 配置 / 主题 / 字体 | `tools/checks/preferences/check_preferences.ps1`、`tools/checks/check_font_list.ps1` | 模块化首选项套件（`check_preferences.c` + `pref_{annotation,daemon,pages,toolbar,translate}.c`）覆盖八语言、明暗主题、安装/便携模式、多页宽、工具栏/标注/翻译页与保存失败回滚，`check_font_list.ps1` 单独校验字体目录；隔离 INI，不碰真实配置 |
| 托盘菜单 / 覆盖层 / 录屏控制 / IPC / 二维码交互 | `tools/checks/check_tray.ps1` | 组合 `check_tray.c`、`check_tray_overlay.c`、`check_tray_live_text.c`、`check_tray_qr.c`、`check_tray_picture.c` 与 `check_tray_history.c`，覆盖隔离桌面上的译图按钮拖动、展开收起与状态更新，以及真实原生菜单、热键文案、鼠标穿透安全网托盘、覆盖层交互、选区原位选字、选区二维码胶囊、贴图二维码交接/翻转重扫/动态菜单、录屏暂停/恢复幂等性、`IPC_PIN` 像素校验与隔离桌面上的贴图连续滚轮缩放重绘与残留窗口区域清除，以及贴图继续标注的进入、写回、放弃、恢复显示和长图编辑器回退（GPU 与 GDI 两条路径，画面只在内存中使用），截图记录的保存、回放、损坏文件跳过、只留 10 条、不删用户文件与连续 200 次切换的资源占用（文件在 `build/tray-check` 下） |
| 自动更新调度 | `tools/checks/check_tray.ps1` | `check_tray_update.c` 模拟更新辅助进程消息，验证常驻检查、忙时延后、失败重试与安装前开关和版本校验；不联网、不执行安装、不接触真实常驻进程 |
| 剪贴板图片编码 / `image.S` | `tools/checks/check_clipboard.ps1` | PNG/DIB 兼容与失败路径；在独立窗口站运行，不操作用户剪贴板 |
| 截图美化与 32bpp PNG | `tools/checks/check_beautify.ps1` | 预设/留白解析、配置兼容、梯度渐变/透明/阴影/圆角渲染、32bpp RGBA PNG 与非 PNG 叠白底及预览绘制 |
| 翻译协议 / 并发 / 译图排版 | `tools/checks/check_translation.ps1` | 自定义 HTTP/HTTPS 地址校验、本地协议、并发顺序与译图布局样例 |
| 窗口、UIA 元素与截图面板探测 | `tools/checks/check_snap_point.ps1` | `check_snap_tree.c` 用模拟元素检查深层查找、每个元素只问一次、打断后继续、网页延迟生成、隐藏子窗口过滤与引用释放。`check_snap_point.c` 覆盖滚轮层级、多屏负坐标、嵌套面板、跨窗过滤、切过内容的容器、拖动与停止读图。`check_snap_controls.c` 用两种缩放的合成表单检查单个控件、相邻按钮组、对齐输入框、表单行及面板的滚轮顺序 |
| 滚动长截图拼接 / 位移跟踪 / 横向拼接 / 裁剪 / CLI | `tools/checks/check_scroll_stitch.ps1`、`check_scroll_track.ps1`、`check_scroll_axis.ps1`、`check_scroll_crop.ps1`、`check_scroll_cli.ps1` | 对齐、去重底栏、预览布局、大步滚动补行与自家窗口遮挡、横向滚动的方向判断与逐像素核对、只重绘了一半的画面、裁剪边界与无全局输入滚轮协议 |
| 长截图自动滚动 | `tools/checks/check_scroll_auto.ps1`；节奏控制另见 `shared/shared_scroll_auto.c` | 在桌面打开小窗口约 40 秒，用真实界面代码点击按钮、发送滚轮、读屏并逐像素核对：平滑滚动、固定标题、横向、超大步长、只响应真实滚轮（模拟鼠标）、窗口移动、往回滚和 `Esc`，以及八语言状态文字是否放得下（控制条图片输出到 `build/scroll-auto-check/bar.bmp`）。`-Title <窗口标题>` 改为滚动指定窗口；窗口被其他窗口遮挡时拒绝截图 |
| 贴图缩放、变换与原位选字 | `tools/checks/check_pin_text.ps1` | 缩放细笔画、局部重绘一致性、90° 旋转/翻转与工作区限位、字符边界、选区、多栏排序与 IPC 数据校验，无需 OCR 模型 |
| 贴图架进程启停 | `tools/checks/check_shelf_life.ps1`（`desktop` 套件） | 空架不启动进程、有图片时启动并保持、空架自动退出，图片存入图片保存目录的 `Shelf`、目录不可用时不改存别处；使用隔离的窗口类与缓存目录，会短暂启动一个隔离的常驻进程 |
| 辅助进程名称 / 硬链接 | `tools/checks/check_helper_names.ps1` | 各角色名称、单文件便携版不生成额外文件、系统显示的进程名，以及旧辅助进程仍在运行时的更新重建 |
| 二维码与条形码核心解码 | `tools/checks/check_qr.ps1` | 合成码矩阵回归（QR ASCII / UTF-8 ECI / URL / 裸域名白名单正反例 / Wi-Fi / 反色 / 旋转 / 镜像 / 残缺纠错 / 多码 / 透视缩放 / 取消中断 / 超大与畸形边界，及 Code 128 A/B/C、EAN-13 / UPC-A / EAN-8、Code 39、竖排 90°/180°/反色/缩放/混合多码与表格/文字条纹零误检），零 CRT 独立编译 |
| 隐私遮挡 / OCR 模式 / 分段模型 | `tools/checks/check_privacy.ps1`、`check_ocr_modes.ps1`、`check_line2para.ps1` | 隐私规则、OCR 模式探测；`check_line2para.ps1` 需 `build/ocr/` 中的本地模型 |
| GIF 编码 | `tools/checks/check_rec_gif.ps1` | 用合成画面编码并解码，核对差分矩形、透明像素、调色板切换、重复帧合并和长延时拆分，不采集桌面 |
| 录屏捕获 / GDI 回退 | `tools/checks/check_rec_fallback.ps1` | DXGI/D3D11 缺失回退与资源释放（链接 `render/draw.S` 与 `render/draw_aa.S`）；会在 `build/` 录制短桌面片段 |
| CLI & AI Agent 端到端 | `tools/checks/check_cli_agent.ps1` | CLI 命令参数、JSON 输出与退出码；可选 OCR 检查通过 `$env:MICA_TEST_OCR_DIR` 指定模型目录 |
| 安装程序 / 打包产物 / 包管理器清单 | `tools/checks/check_install_pkg.ps1` | 核对安装包解压出的两个程序与构建产物逐字节一致（需先完成构建）；隔离验证 HKCU ARP 卸载项写/读/删、便携 zip 压缩包、Scoop JSON 与 WinGet 清单（含 `winget validate`） |

### 首选项可视化辅助模式

构建完成后可直接运行隔离产物做人工视觉核验（不接触用户配置或正在运行的 Mica 实例）：

```powershell
.\build\preferences-check\check.exe --render   # 输出各页明暗主题 BMP 到同目录
.\build\preferences-check\check.exe --preview  # 打开隔离的首选项预览窗口
```

## 3. 隔离、仓库清洁与资源生命周期规则

- **严禁污染用户环境**：自动化检查不得覆盖用户真实 `Mica.ini`/`translate.ini`、不得改写用户剪贴板、不得抢占或关闭正在运行的常驻 Mica 实例；所有检查编译产物与临时文件必须落在 `build/` 下。
- **`tests/` 目录约定**：`tests/` 已被 `.gitignore` 忽略，属于本地历史检查目录，不得假设其在干净检出中存在。需要长期维护的回归检查统一放入已跟踪的 `tools/checks/`；除非显式修改忽略规则，否则不依赖 `tests/`。
- **不提交产物**：禁止提交 `build/`、本地 `.ini`、录屏文件、下载模型或临时二进制；更新已跟踪的生成文件（如 `src/shared/draw/icons_data.h`、`src/shared/text/char_tables.h`、`res/Mica.ico`、`pics/icon.png`）时，同步提交生成源与生成结果。
- **资源生命周期核查**：涉及句柄、GDI 对象、COM 接口、DXGI/D3D11 资源、内存映射或剪贴板的改动，须按实际获取顺序核查每条失败与取消路径，确保配对释放并遵守 `Img` 与接口所有权约定。

## 4. 人工验证矩阵（自动化未覆盖项）

当前无覆盖全部桌面交互的统一 UI 自动化入口，改动以下区域时须结合人工验证，并在交付说明中明确列出未覆盖项：

- **截图与绘图**：框选、标注编辑、撤销/重做、复制/保存/贴图、DXGI 与 GDI 回退、多显示器负坐标与混合 DPI 缩放切换。
- **贴图连续缩放、变换与穿透**：用带边缘标记的测试图快速往返滚动（如 91% ↔ 100%）并拖动边缘，检查桌面合成后的画面是否有蓝色宽边、旧帧或锚点跳动；验证 90° 旋转/水平垂直翻转、鼠标穿透琥珀色边框与全局热键/托盘恢复。仅检查窗口 DC 或更新区域不能验证 DWM 呈现时序。检查高精度滚轮、反向输入、动画中关闭贴图和禁用系统动画；停止后确认边框、阴影、透明度及选字正常。
- **无感二维码与条形码识别**：截屏框选含普通/反色/多二维码与一维条形码页面核验动作胶囊防遮挡避让、一键复制（严格复制原文并留在选区）与一键打开（含无协议头裸域名自动补全 `https://` 打开并关闭选区），以及贴图右键动态菜单（按二维码/条形码/混合多码区分文案）和镜像翻转重扫。
- **文案与界面**：八种界面语言切换、明暗/跟随系统主题切换、控件截断与不同显示器间拖动时的 DPI 重排。
- **录屏**：MP4/GIF 格式切换、倒计时、暂停/继续、停止保存及剪贴板复制、系统音/麦克风/光标与点击波纹开关。
- **辅助进程与热键**：真实托盘右键交互、无托盘后台热键监听、全屏避让与程序排除规则。
