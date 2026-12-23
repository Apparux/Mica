# C 与 x86-64 汇编协作规范

修改 `src/` 下任意 `.S`、`.inc` 文件，或调整 C 与汇编共享的数据结构、偏移与工具编号前，必须遵守本规范。

## 1. 预处理与文件命名硬规则

- **必须保持大写 `.S` 扩展名**：MinGW `gcc` 仅对大写 `.S` 先运行 C 预处理器（`cpp`），小写 `.s` 会跳过预处理导致 `#include`、`#define` 与 C 注释失效。
- **严禁使用 GNU `as` 的 `.include` / `.incbin`**：GNU `as` 不继承 `gcc -Isrc`，子目录搬迁时极易断链。所有 `.S` 与 `.inc` 必须统一使用 C 预处理器 `#include "..."`，路径以 `-Isrc` 锚定（例如 `#include "core/asm.inc"`、`#include "core/lang.inc"`、`#include "capture/shot_layout.inc"`、`#include "overlay/ov_layout.inc"`）。
- **语法风格**：所有 `.S` 采用 Intel 语法（由 `src/core/asm.inc` 统一设定），与 `build.bat` 编译选项一致。

## 2. Windows x64 ABI 与函数布局

- **调用约定**：严格遵守 `src/core/asm.inc` 的 Windows x64 ABI——调用前保证栈 16 字节对齐、预留 32 字节 shadow space、成对保存并恢复非易失寄存器（`rbx`、`rbp`、`rdi`、`rsi`、`r12`–`r15`、`xmm6`–`xmm15`），并正确处理结构体传参与隐藏返回指针。
- **展开信息与栈帧**：使用现有 `FUNC`、`SFUNC`、`HFUNC` 与序言宏及 `.seh_*` 展开指令；函数体内保持稳定栈帧，单帧必须小于 4 KB（避免跳过 `_chkstk` 探针），大缓冲区一律放堆上。
- **`HFUNC` 热点对齐保护**：`asm.inc` 为每个 `FUNC`/`HFUNC`/`SFUNC` 生成独立 `.section .text$\name,"x"`，由链接器按段名排序并用 `.balign 64` + `.skip` 对齐。已有 `HFUNC` 布局有实测依据，不要随意改动其符号名、偏移或打散热点函数。
- **入口保护**：`src/core/start.S` 中的 `_load_config_used` 必须紧邻 `FUNC start` 位于同一段内，避免 `--gc-sections` 裁剪 `LOAD_LIBRARY_SEARCH_SYSTEM32` 安全策略。
- **测试宏注入兼容**：`tools/checks/check_clipboard.ps1` 编译 `src/image/image.S` 时通过 `-DOpenClipboard=...` 等预处理宏替换 `API <Name>` 调用；若改动剪贴板相关汇编单元，须确保这些 `-D` 标志仍作用于剪贴板实现文件。

## 3. C/ASM 共享契约（单一事实源）

- **核心与捕获布局**：
  - `src/core/asm.inc`：x64 宏与通用基础结构偏移（`RECT`、`POINT`、`Surf`、`Img`、`Str`、`OvTiming`）。
  - `src/capture/shot_layout.inc`：`SHOT_MAX_TILES`、`TILE_*`、`SHOT_*`、`SHOW_*` 捕获布局常量，由 `shot.S`、`present.S` 与 `ov_layout.inc` 共享，彻底避免 `capture → overlay` 逆向依赖。
  - `src/shared/annotate/annotation_tools.h`：标注工具编号 `T_*` 单一定义，由 C 配置/设置与汇编覆盖层共享。
- **渲染与覆盖层内部契约**：
  - `src/render/draw_internal.inc`：`draw.S` 与 `draw_aa.S` 共享的 SIMD/像素宏及跨单元 ABI 约定（`draw_cpu`、`draw_cpu_probe`、`draw_mask_get`）。
  - `src/shared/draw/raster.c`：`draw.S` 与 `draw_aa.S` 的 C 版本，供其他平台使用。两者须逐像素一致，改动时一并修改，由 `check_shared.ps1` 核对。
  - `src/shared/annotate/anno.h`：标注结构 `OvAnno`，与 `ov_layout.inc` 的 `AN_*` 偏移对应，由 `ov_style.h` 的断言核对。
  - `src/overlay/ov_layout.inc`：覆盖层状态 `O`、标注 `Anno`、撤销操作 `Op`、工具栏项 `Item` 与窗口结构偏移的单一事实源。变更 `Shot`、`Tile`、标注或覆盖层状态时，必须同步更新对应 C 结构体、汇编偏移/大小常量及全部读写位置。
  - `src/overlay/ov_paint_internal.inc`：`ov_paint.S`、`ov_paint_layout.S` 与 `ov_paint_widgets.S` 共享的 `ovp_st` 缩放表布局、跨单元自定义寄存器 ABI 契约及 `TFUNC` 宏。
  - 覆盖层内部 C↔ASM `extern` 声明集中维护于 `src/overlay/ov_internal.h`，禁止在多个 `.c` 文件中重复手写零散 `extern`。
  - 对 C 可见的共享结构必须保留或补充有意义的 `_Static_assert(sizeof(...) == ...)` / `_Static_assert(offsetof(...) == ...)`，在编译期阻断偏移漂移。
- **工具栏与标注一致性**：不在多处定义同义偏移或工具编号；每次截图开始时按配置生成工具栏，绘制与命中检测共用同一顺序，快捷键按工具编号与启用状态处理。修改标注工具、按钮或状态时须同步检查布局、输入、命中检测、绘制、撤销/重做与输出路径。

## 4. 坐标空间与渲染时序

- **坐标与步长**：严格区分屏幕坐标、虚拟桌面相对坐标、窗口坐标与像素坐标，遵循半开矩形 `[l, r) × [t, b)` 约定；严格区分以像素计的 `stride` 与以字节计的 `pitch`，正确处理多显示器负坐标与混合 DPI。
- **捕获与呈现顺序**：保持捕获、合成与窗口显示的先后顺序，避免覆盖层自身进入截图、首帧闪烁或 GDI 回退路径失效；修改鼠标移动、重绘与截图启动热路径时，避免引入额外堆分配、全屏重绘或启动耗时退化。

## 5. 汇编单元拆分现状与统一保留约定

全仓 4 个历史超 2,500 行的汇编单文件均已沿冷路径/UI 接缝拆分至 2,500 行硬上限以内（`HFUNC` 对齐与展开表零回归）：

| 拆分后的汇编模块 | 职责边界 |
| --- | --- |
| `src/overlay/ov_paint.S` + `ov_paint_layout.S` + `ov_paint_widgets.S`（共用 `ov_paint_internal.inc`） | 主重绘/DComp 同步、工具栏与 HUD 布局命中、SIMD 合成与控件绘制 |
| `src/render/draw.S` + `draw_aa.S`（共用 `draw_internal.inc`） | CPU 探测与基础光栅原语（填充/边框/马赛克/聚光灯/放大镜）、抗锯齿曲线/椭圆/多边形/箭头图元 |
| `src/overlay/ov_show.S` + `ov_action.S` | 覆盖层生命周期/输出呈现、状态切换/边缘命中/拖拽与按钮分派 |
| `src/overlay/ov_edit.S` + `ov_text_edit.S` | 标注列表/撤销重做/命中编辑、内联文本输入编辑 |

其余 6 个汇编单元均在 2,500 行上限以内且内聚清晰，受热路径局部性、共享静态状态、DXGI 时序或上游同步成本约束，**保持单文件统一**：

| 保持统一的 `.S` 文件 | 原因 |
| --- | --- |
| `src/core/start.S` | 极小入口文件，与 `_load_config_used` 同段绑定 |
| `src/capture/shot.S` | `g_shot` 被 18 个函数共享且存在双向 `SFUNC` 与关键 DWM/DXGI 时序，保持与上游对齐 |
| `src/image/image.S` | 剪贴板/保存共用 SSE2 行核与 `com_init`，且受 `check_clipboard.ps1` 宏注入约束 |
| `src/overlay/present.S` | < 1,500 行，`g_pr` 被几乎全部函数高频访问，含自定义寄存器传参的 `SFUNC` |
| `src/overlay/ov_base.S` | 持有中心状态 `O` 与调色板；仅当未来明显超过 2,500 行时再考虑拆出独立标注渲染段 |
| `src/overlay/ov_input.S` | 位于 2,500 行上限以内，核心为 `ov_proc` 消息分发跳转表与输入状态机 |

后续若任一 `.S` 文件增长超过 2,500 行，须继续沿清晰的冷路径/UI 接缝拆分，并验证 `HFUNC` 对齐、`.xdata` 展开信息与完整构建零回归。
