# 贴图原位选字（Live Text）实施计划

> 状态：已实施，归入 `TEMP`，实机验收项见第六节
>
> 前置调研：[贴图原位选字调研](live-text-research.md)

目标是在 Mica 贴图窗口上直接拖选并复制文字，同时保留原图外观、空白处拖动、无选区复制图片及贴图原有窗口管理能力。本计划基于 C11 + Win32/GDI 原生路线，不引入外部运行时、Web UI 或 `line2para` 权重。

---

## 一、已确认的产品与交互规则

1. **全局开关默认开启**
   - 新增配置项 `pin_live_text`（INI 键 `pin_live_text`，默认 `true`），并在「首选项 → 贴图」与贴图右键菜单提供开关。
   - 开启时仅在本地 PP-OCR 或 Windows 系统 OCR 可用（`ocr_there`）时静默自动识别；无可用 OCR 引擎时静默跳过，绝不弹窗或拉起首选项下载页。
2. **双击规则（与开关状态绑定）**
   - `pin_live_text` **开启**时：双击识别到的文字选中当前词；双击其他位置关闭贴图。尚无识别结果时，双击任意位置关闭贴图。
   - `pin_live_text` **关闭**时：保持原有行为，双击任意位置关闭贴图。
3. **左键交互与光标优先级**
   - 按下优先级：**边缘缩放**（`pin_edge_hit`） > **按住 `Alt` 强制拖动窗口 / 拖入顶部贴图架** > **命中文字进入选字态** > **空白处拖动窗口 / 拖入顶部贴图架**。
   - 光标形态（`WM_SETCURSOR`）：边缘缩放光标 > 按住 `Alt` 显示 `IDC_SIZEALL` > 命中文字显示 `IDC_IBEAM` > 空白处 `IDC_SIZEALL`。
   - 进入选字态时确保贴图窗口获取键盘焦点（`SetForegroundWindow`），保证 `Ctrl+C` / `Ctrl+A` / `Esc` 立即可用。
4. **键盘操作**
   - `Esc`：存在选区时先清空选区并重绘（不关窗）；无选区时按原有 `esc_down` 逻辑关闭贴图。
   - `Ctrl+C`：存在选区时复制选中文字并闪现提示（`T(PIN_TEXT_COPIED)`）；无选区时保持原有 `pin_copy()` 复制图片。
   - `Ctrl+A`：贴图存在识别文字时全选并重绘。
5. **右键菜单**
   - 存在选区时，菜单顶部显示「复制选中文字」（`CM_COPY_TEXT`）与「复制图片」（`CM_COPY`）；无选区时保持「复制」（`CM_COPY`）。
   - 保留原有整图「复制文字」（`CM_OCR`），新增「原位选字」（`CM_LIVE_TEXT`）勾选开关，切换后同步 `pin_set_live_text()` 与 `config_set_pin_live_text()` 持久化。

---

## 二、架构与模块边界

1. **模块拆分**：新建 [pin_text.h](../src/shared/ocr/pin_text.h) / [pin_text.c](../src/shared/ocr/pin_text.c) 承载 `PinText` 数据模型、字符边界收紧、轻量多栏排序、命中与空白吸附、双击选词、选区多边形计算、文本拼接与 IPC 编解码校验；[pin.c](../src/pin/pin.c) 负责窗口消息与输入，[pin_internal.h](../src/pin/pin_internal.h) 共享贴图状态，[pin_paint.c](../src/pin/pin_paint.c) 负责缩放底图缓存与离屏合成绘制。
2. **后台调度隔离**：在 [ocr_helper.c](../src/ocr/ocr_helper.c) 辅助进程（`Mica.exe --ocr`）内新增独立低优先级 FIFO 后台队列处理贴图扫描，与前台单槽 `U.next` 严格隔离——禁止后台任务覆盖前台交互任务、触发 `TIMER_SLOW`「正在识别」浮窗、释放 `U.picture` 或调用 `notice_set_center()` 改变通知位置。
3. **无闪烁离屏合成**：无选区且无 HUD 胶囊时保持原有直绘路径；存在选区时按需建立当前窗口尺寸的缩放底图缓存 `scaled_cache`，在脏矩形内离屏绘制半透明选区高亮并统一补齐 `P.frame` 底部 1px 的 `0xFF000000u` alpha，再一次性 `BitBlt` 上屏。
4. **坐标来源统一**：
   - PP-OCR 为水平行（`OCR_HORIZONTAL`）同样填充 `OcrLine.quad`，下游不再对零值 `quad` 做特判。
   - Windows OCR 在 [ocr_system.c](../src/ocr/ocr_system.c) 中保留逐词 `WordRect` 直接生成 `out->centers` 并补齐同行 `row` 归并，无需按 GDI 字宽估算。
5. **轻量分栏排序**：仅在 `PinText` 构建阶段对水平行执行纯 C 几何投影空隙分栏排序，不引入 `line2para` 3MB 模型，不改变 `ocr.c` 既有识字面板、表格或 CLI 输出顺序。

---

### 实施细化

- PP-OCR 长图分段合并时平移所有行的四角坐标。两个引擎共享 `ocr_arrange` 行排序和水平四角构造，仅在贴图内按栏重排。Windows OCR 保留词框间的空格并过滤中日韩文字间的合成空格。
- 复用管道与共享内存。后台队列用固定 16 槽环形缓冲保存待执行请求，取消时释放映射。系统 OCR 异步探测成功时，为探测期间打开的贴图补扫。
- 按字素簇存储有效缝隙与 UTF-16 偏移，双击根据命中的实际字符选词，避免点在末字右半边时选到下一个词。西文按连续字母、数字和下划线扩展，汉字、假名和韩文音节按单个字素选择。分栏限制递归深度，跨栏标题按纵向分段处理。
- 直接复用 `Img.w/h` 判断缓存尺寸。缩放底图分配失败时按脏矩形拉伸原图。自动检查另覆盖真实 OCR 坐标、首选项外部同步，并同步托盘与 CLI 检查的源文件列表。

## 三、涉及文件清单

| 文件 | 变更类型 | 职责摘要 |
| --- | --- | --- |
| [pin_text.h](../src/shared/ocr/pin_text.h) / [pin_text.c](../src/shared/ocr/pin_text.c) | 新增 | `PinText` 模型、IPC 包校验、边界计算、多栏排序、命中/吸附、选区与复制拼接 |
| [ocr.c](../src/ocr/ocr.c) | 修改 | 为 `OCR_HORIZONTAL` 行填充 `OcrLine.quad` |
| [ocr_system.c](../src/ocr/ocr_system.c) | 修改 | 保留逐词 `WordRect` 生成归一化 `centers`，补齐 `quad` 与同行 `row` 归并 |
| [common.h](../src/core/common.h) | 修改 | 新增 `IPC_PIN_OCR` 消息常量 |
| [ocr.h](../src/ocr/ocr.h) / [ocr_internal.h](../src/ocr/ocr_internal.h) / [ocr_daemon.c](../src/ocr/ocr_daemon.c) / [ocr_helper.c](../src/ocr/ocr_helper.c) | 修改 | 新增 `OP_PIN_OCR` / `OP_PIN_CANCEL`、后台 FIFO 队列、`ocr_pin_scan` / `ocr_pin_cancel` / `ocr_pin_receive` |
| [pin.h](../src/pin/pin.h) / [pin.c](../src/pin/pin.c) | 修改 | 接入 `PinText` 生命周期、缩放底图缓存与离屏选区渲染、键鼠/双击/`Esc`/`Alt+拖动`/右键菜单 |
| [main.c](../src/app/main.c) / [daemon_ipc.c](../src/app/daemon_ipc.c) | 修改 | `WM_COPYDATA` 分发 `IPC_PIN_OCR`；配置加载与首选项切换同步 `pin_set_live_text()` |
| [config.h](../src/core/config.h) / [config.c](../src/core/config.c) | 修改 | 新增 `bool pin_live_text`（默认 `true`）及 `config_set_pin_live_text()` |
| [resource.h](../res/resource.h) / [settings_pages.c](../src/settings/settings_pages.c) / [settings.c](../src/settings/settings.c) | 修改 | 新增 `IDC_PIN_LIVE_TEXT` 并在「首选项 → 贴图」接入开关、默认值与热同步 |
| [lang_text.h](../src/core/lang_text.h) | 修改 | 新增 8 语言文案条目 |
| [build.bat](../build.bat) | 修改 | 将 `src\pin\pin_text.c` 和 `src\pin\pin_paint.c` 加入 `Mica.exe` 构建列表 |
| [check_pin_text.c](../tools/checks/check_pin_text.c) / [check_pin_text.ps1](../tools/checks/check_pin_text.ps1) | 新增 | 纯 C 自动化回归测试（边界、代理对/组合字符、正反向选区、空白吸附、多栏、畸形包） |
| [live-text-research.md](live-text-research.md) / [FEATURES.md](../FEATURES.md) / [CHANGELOG.md](../CHANGELOG.md) | 修改 | 清理调研文档中的本机绝对路径，同步功能清单与变更记录 |

---

## 四、分阶段详细实施步骤

### 阶段 1：补齐 OCR 坐标数据（PP-OCR + Windows OCR）

1. **[ocr.c](../src/ocr/ocr.c)**（`read_one` 约 L886-L888）
   - 当前仅在 `ln->direction != OCR_HORIZONTAL` 时写入 `ln->quad`。改为对 `OCR_HORIZONTAL` 同样写入顺时针四顶点：`{{b->l, b->t}, {b->r, b->t}, {b->r, b->b}, {b->l, b->b}}`。
2. **[ocr_system.c](../src/ocr/ocr_system.c)**（`WordVtbl` 与 `read_lines` L43-L45、L121-L168）
   - 按 Windows SDK `IOcrWord` ABI 在 `WordVtbl` 中补充 `HRESULT (WINAPI *text)(void *, HSTRING *);`（位于 `rect` 之后）。
   - 在 `read_lines` 遍历 `words` 时同时读取每个词的 `WordRect` 与词文本，应用现有 CJK 去合成空格过滤的同时，将保留的每个 UTF-16 单元线性映射到对应词框区间内，写入归一化 `out->centers`（`0..65535`）。
   - 填充水平 `l->quad`（`direction = OCR_HORIZONTAL`）。
   - 所有行读取完成后，复用纵向重叠 ≥50% 的同行归并规则计算 `l->row` 并按行内 `left` 排序（同时调整 `l->text` 对应顺序或保证索引一致），避免 Windows OCR 复制时同一行内多词被强制拆成多行。

### 阶段 2：辅助进程独立后台队列与 IPC 回传

1. **协议与负载结构**
   - [common.h](../src/core/common.h) 新增 `#define IPC_PIN_OCR 0x4C534E06u`。
   - [pin_text.h](../src/shared/ocr/pin_text.h) 定义紧凑二进制负载 `PinOcrWire`：
     - 头部：`int32_t pin_id; int32_t nlines; int32_t nchars; uint32_t flags;`（`flags` 预留标记系统 OCR 来源）。
     - 负载顺序：`PinOcrLine[nlines]`（`RECT rc; POINT quad[4]; int32_t text, len, row, direction;`）+ `WCHAR chars[nchars]` + `uint16_t centers[nchars]`。
     - 硬上限常量：`PIN_OCR_WIRE_LIMIT = 4 * 1024 * 1024`，`PIN_OCR_MAX_LINES = 4000`，`PIN_OCR_MAX_CHARS = 131072`。
2. **后台队列与执行（[ocr_helper.c](../src/ocr/ocr_helper.c)）**
   - [ocr_internal.h](../src/ocr/ocr_internal.h) 中的 `enum` 新增 `OP_PIN_OCR`、`OP_PIN_CANCEL`；`Wire` 结构新增 `int32_t pin_id`。
   - 维护辅助进程后台 FIFO 队列 `U.bg_head` / `U.bg_count`（最大深度 16，满时丢弃最旧未执行项）。
   - `job_take()`：
     - `OP_PIN_OCR`：直接入 `bg` 队列并调用 `job_pump()`；不释放 `U.picture`，不改变通知位置，不隐藏识字面板或译图卡片。
     - `OP_PIN_CANCEL`：遍历 `bg` 队列移除并销毁匹配 `pin_id` 的待执行项（若正在识别中，回传后主进程也会因 `pin_id` 已失效而丢弃）。
   - `job_pump()`：优先消费前台 `U.next`，仅当 `U.next == NULL` 时消费 `U.bg[U.bg_head]`；仅非 `OP_PIN_OCR` 任务才启动 `TIMER_SLOW`。
   - `read_thread()`：当 `w->op == OP_PIN_OCR` 时，PP-OCR 传入 `locate_chars = true`，系统 OCR 调用 `ocr_system_read()`；跳过 `ocr_table()`，直接在结果中打包 `PinOcrWire`。
   - `job_done()`：当 `r->wire.op == OP_PIN_OCR` 且 `r->good` 时，使用 `SendMessageTimeoutW(r->wire.reply, WM_COPYDATA, (WPARAM)U.hub, (LPARAM)&cd, SMTO_ABORTIFHUNG, 2000, &res)` 回传（若失败/超时或内容为空则静默结束，不弹任何失败提示）。`at_work()` 补充 `U.bg_count != 0`。
3. **主进程入口与安全校验（[ocr.h](../src/ocr/ocr.h)、[ocr_daemon.c](../src/ocr/ocr_daemon.c)、[daemon_ipc.c](../src/app/daemon_ipc.c)）**
   - `ocr_pin_scan(int pin_id, const uint32_t *px, int w, int h, float screen, HWND daemon)`：仅当 `ocr_there && w >= 8 && h >= 8` 时构造 `Pic` 并发送 `OP_PIN_OCR`，**不调用 `module_there()`**。
   - `ocr_pin_cancel(int pin_id)`：仅当 `H.proc` 存活时发送 `OP_PIN_CANCEL`。
   - `ocr_pin_receive(HWND sender, const COPYDATASTRUCT *cd)`：校验 `sender` PID 与 `GetProcessId(H.proc)` 一致；校验 `cbData` 与 `nlines`/`nchars`/每行 `[text, text + len)` 不越界且不超过硬上限；调用 `pin_text_apply(wire->pin_id, cd->lpData, cd->cbData)` 挂载到对应存活且 `hwnd != NULL` 的 `Pin`（找不到即丢弃）。
   - [daemon_ipc.c](../src/app/daemon_ipc.c) 在 `WM_COPYDATA` 分支处理 `IPC_PIN_OCR`，调用 `ocr_pin_receive(reply, cd)`。

### 阶段 3：实现 `src/pin/pin_text.h` / `src/pin/pin_text.c`

1. **接口设计（[pin_text.h](../src/shared/ocr/pin_text.h)）**
   - 结构体：`PinPos { int line; int ch; }`、`PinText`（不透明或公开只读查询状态：`has_sel`、`anchor`、`focus`、`nlines` 等）。
   - 核心 API：
     - `PinText *pin_text_from_wire(const void *data, size_t size);`
     - `void pin_text_free(PinText *t);`
     - `bool pin_text_hit(const PinText *t, float ix, float iy);`
     - `bool pin_text_locate(const PinText *t, float ix, float iy, bool snap, PinPos *out);`
     - `bool pin_text_word_range(const PinText *t, float x, float y, PinPos *start, PinPos *end);`
     - `void pin_text_select(PinText *t, PinPos anchor, PinPos focus);`
     - `void pin_text_extend(PinText *t, PinPos focus);`
     - `void pin_text_clear_sel(PinText *t);`
     - `void pin_text_select_all(PinText *t);`
     - `bool pin_text_has_sel(const PinText *t);`
     - `bool pin_text_copy_sel(const PinText *t, Str *out);`
     - `int pin_text_sel_quads(const PinText *t, const POINT (**quads)[4]);` 借用选区更新时计算好的四边形数组，`pin_text_sel_bounds()` 返回原图包围盒供局部刷新。
2. **字符缝隙与字素簇边界**
   - 将每行 `centers[len]`（`0..65535`）转换为 `len + 1` 个单调不减的归一化缝隙 `cuts[0..len]`：
     - 相邻缝隙取中点 `(centers[i - 1] + centers[i]) / 2`。
     - 代理对（`IS_HIGH_SURROGATE` + `IS_LOW_SURROGATE`）与组合附加字符（复用 `GetStringTypeW(CT_CTYPE3, ...)` 的 `C3_NONSPACING | C3_DIACRITIC` 判定）强制合并为同一字素簇，确保切分、光标定位与选区起止不落在字素簇中间。
     - **首尾收紧**：针对 PP-OCR 检测阶段 `BOX_GROW = 1.6f` 导致的行框外扩问题，用相邻字素簇中位步长的一半从首/尾中心向外推并夹紧在 `[0, 65535]`（单字行取 `[0, 65535]`），同时记录有效范围用于 `pin_text_hit` 与高亮绘制，避免选区拖出长段空白。
3. **轻量多栏阅读顺序重排与块间分隔符**
   - 在 `pin_text_from_wire` 构建 `PinText` 时，对水平行执行轻量 X 轴空白投影递归二分（空隙宽度阈值相对局部平均行高自适应）；若存在跨越分割线的长行（跨栏标题），先按纵坐标划分上下段再各自递归分栏，避免把左右栏正文串行。
   - 重排后预计算每行末尾分隔符 `end_sep`：相邻两行若同栏且纵向重叠 ≥50%、水平间距在合理范围内，两端均为 CJK 设 `SEP_NONE`，否则设 `SEP_SPACE`；跨行设 `SEP_CRLF`。
4. **局部仿射反算与空白吸附**
   - 对每行以 `quad[0] -> quad[1]` 为阅读主轴 `u`，`quad[0] -> quad[3]` 为法向 `v`，通过点积/叉积将原图浮点坐标 `(ix, iy)` 映射到局部归一化 `(u, v)`，水平、斜排、竖排统一处理。
   - `pin_text_hit` 要求 `(u, v)` 落在任意行的有效收紧范围内。
   - `pin_text_locate(..., snap = true)` 在拖选移出文字框时，优先吸附到光标所在行，在分栏间隙和行间空白按原图像素距离选择最近的文字框，将 `u` 夹紧并吸附到最近字素簇缝隙（行右空白吸附到 `len`，行左空白吸附到 `0`）。

### 阶段 4：`src/pin/pin.c` 交互集成与无闪烁离屏绘制

1. **`Pin` 结构与生命周期（[pin.h](../src/pin/pin.h)、[pin.c](../src/pin/pin.c)）**
   - `Pin` 新增：`PinText *text;`、`bool selecting;`、`Img scaled_cache;`、`bool cache_rough;`；全局 `P` 新增 `bool live_text;`。
   - 新增公开接口：`void pin_set_live_text(bool on);`、`bool pin_text_apply(int pin_id, const void *wire, size_t size);`。
   - `pin_add_id()` 末尾：若 `P.live_text && ocr_there`，调用 `ocr_pin_scan(p->id, p->img.px, p->img.w, p->img.h, pin_scale(p), P.daemon)`。
   - `pin_free()` 释放 `p->text` 与 `p->scaled_cache`；`WM_NCDESTROY` 调用 `ocr_pin_cancel(p->id)`。
2. **渲染管线**
   - 无选区（`!p->text || !pin_text_has_sel(p->text)`）且无 HUD 胶囊（`rect_empty(&p->label_rc)`）：维持原有 `paint_picture` + `paint_outline` 直绘路径，零额外开销。
   - 有选区时：
     - 窗口为 1:1 时直接复用 `p->img` 作底图；缩放状态下按需建立或更新 `p->scaled_cache`（仅在窗口客户区尺寸或 `p->rough` 改变时重绘缓存；当选区清空或 `TIMER_REST` 后不再有选区时及时销毁 `scaled_cache`，避免高倍放大贴图长期占内存）。
     - 在 `ps.rcPaint` 范围内创建/复用离屏 `Img` 缓冲区，拷贝底图切片 → 遍历 `pin_text_sel_quads()` 将原图多边形映射到客户区坐标，复用 `d_fill_alpha` 与 `d_convex` 填充半透明品牌蓝（`#2563EB`，alpha ≈ 88）混合 → 若存在 HUD 胶囊则叠绘胶囊 → 若 传入的 `frame` 为真且绘制区域覆盖底行，执行 `last[x] |= 0xFF000000u` 保护 DWM 阴影/边框 → 一次 `BitBlt` 上屏。
     - 拖选过程中 `WM_MOUSEMOVE` 仅对“旧选区客户区包围盒 ∪ 新选区客户区包围盒”（外扩 2px）调用 `InvalidateRect`。
3. **键鼠与菜单事件**
   - `WM_SETCURSOR`：优先 `pin_edge_hit` 缩放光标；其次若 `GetKeyState(VK_MENU) < 0` 或 `!P.live_text` 返回 `IDC_SIZEALL`；否则将鼠标位置反算至原图，命中 `pin_text_hit` 时返回 `IDC_IBEAM`，未命中返回 `IDC_SIZEALL`。
   - `WM_LBUTTONDOWN`：
     - `pin_edge_hit != 0` → 走原边缘缩放。
     - 否则若 `P.live_text && p->text && GetKeyState(VK_MENU) >= 0` 且反算后命中 `pin_text_hit` → 置 `p->selecting = true`，调用 `SetCapture(h)` 与 `SetForegroundWindow(h)`，定位 `anchor = focus` 并局部重绘清空旧选区。
     - 否则：若当前有选区先清空并局部重绘，再走原窗口拖动与贴图架拖入检测。
   - `WM_MOUSEMOVE`：`p->selecting` 时将客户区坐标反算到原图（不限制在客户区内，支持拖出窗外向边缘吸附），调用 `pin_text_locate(..., true, &focus)` 更新选区并局部重绘。
   - `WM_LBUTTONUP` / `WM_CAPTURECHANGED`：结束 `p->selecting = false` 并 `ReleaseCapture()`。
   - `WM_LBUTTONDBLCLK`：
     - 若 `!P.live_text`：直接 `DestroyWindow(h)`（保留关闭行为）。
     - 若 `P.live_text`：按原图坐标调用 `pin_text_word_range`，命中文字时选中当前词并局部重绘；未命中或尚无识别结果时 `DestroyWindow(h)`。
   - `WM_KEYDOWN` / `WM_KEYUP`：
     - `VK_ESCAPE`：按下时若有选区则清空选区并重绘，标记本次不触发 `esc_down` 关窗；无选区时按原逻辑关闭。
     - `Ctrl+C`：有选区时调 `pin_text_copy_sel` + `clip_put_text(P.daemon, ...)` 并 `flash_label(p, T(PIN_TEXT_COPIED))`；无选区时调 `pin_copy(p)`。
     - `Ctrl+A`：若 `P.live_text && p->text` 且有文字，调用 `pin_text_select_all(p->text)` 并全窗局部重绘。
   - `pin_menu()`：
     - 有选区时菜单顶部插入 `CM_COPY_TEXT`（`T(PM_COPY_TEXT)`）和 `CM_COPY`（`T(PM_COPY_IMAGE)`），无选区时保持 `CM_COPY`（`T(PM_COPY)`）。
     - 在 `CM_FRAME` 附近加入 `CM_LIVE_TEXT`（`T(G_PIN_LIVE_TEXT)`，`P.live_text ? MF_CHECKED : 0`），点击后经 `WM_APP_PREFERENCES` 同步常驻配置并调用 `pin_set_live_text()`，再由 `config_set_pin_live_text()` 持久化。
   - `pin_set_live_text(bool on)`：关闭时清空所有贴图选区、释放 `scaled_cache` 并为所有贴图调用 `ocr_pin_cancel(p->id)`；开启时若 `ocr_there` 为真，为尚无 `p->text` 的存活贴图补发 `ocr_pin_scan()`。

### 阶段 5：配置、首选项、8 语言文案与构建同步

1. **[config.h](../src/core/config.h) / [config.c](../src/core/config.c)**：
   - `Config` 新增 `bool pin_live_text;`。
   - `config_defaults()` 设 `c->pin_live_text = true;`。
   - `config_load()` 读取 `GetPrivateProfileIntW(L"Mica", L"pin_live_text", 1, path) != 0;`。
   - `config_save()` 写入 `pin_live_text=%d\r\n`。
   - 实现 `config_set_pin_live_text(bool on)`（沿用 `config_set_pin_frame` 模式）。
2. **[resource.h](../res/resource.h) / [settings_pages.c](../src/settings/settings_pages.c) / [settings.c](../src/settings/settings.c) / [main.c](../src/app/main.c)**：
   - [resource.h](../res/resource.h) 新增 `#define IDC_PIN_LIVE_TEXT 263`。
   - [settings_pages.c](../src/settings/settings_pages.c) 在 `PG_PIN` 卡片中 `IDC_PIN_TEXT` 后添加 `pref_flow_line_switch(f, IDC_PIN_LIVE_TEXT, T(G_PIN_LIVE_TEXT), 0);`。
   - [settings.c](../src/settings/settings.c) 与 [settings_commands.c](../src/settings/settings_commands.c) 补齐 `KEEP_EXTERNAL(pin_live_text)`、`settings_set_switch`（`case IDC_PIN_LIVE_TEXT: cfg->pin_live_text = on; break;`）、恢复默认与初始化勾选同步。
   - [main.c](../src/app/main.c) 在配置加载应用处调用 `pin_set_live_text(c->pin_live_text)`，在首选项开关回调处处理 `if (id == IDC_PIN_LIVE_TEXT) pin_set_live_text(on);`。
3. **[lang_text.h](../src/core/lang_text.h)**：
   - 为简中、繁中、英文、日文、韩文、法文、德文、西文 8 列新增：
     - `G_PIN_LIVE_TEXT`（贴图原位选字）
     - `PM_COPY_TEXT`（复制选中文字）
     - `PM_COPY_IMAGE`（复制图片）
     - `PIN_TEXT_COPIED`（已复制文字）
4. **[build.bat](../build.bat)**：在 `Mica.exe` 的 `gcc` 源文件列表加入 `src\pin\pin_text.c` 和 `src\pin\pin_paint.c`。
5. **文档维护**：
   - 将 [live-text-research.md](live-text-research.md) 第 17 行本机绝对路径改为相对路径 `build/live-text-research/`。
   - 更新 [FEATURES.md](../FEATURES.md) 贴图交互说明与 [CHANGELOG.md](../CHANGELOG.md) `TEMP` 条目。

---

## 五、关键实现陷阱与风险缓解

| 风险点 | 影响 | 缓解措施 |
| --- | --- | --- |
| Windows OCR `IOcrWord` 手写 vtable 偏移偏差 | 调用 `get_Text` 直接崩溃 | 严格依据 Windows SDK `windows.media.ocr.h` 核对槽位顺序（`IInspectable` 6 个基方法后，槽位 6 为 `get_BoundingRect`、槽位 7 为 `get_Text`），编译后立即实测系统 OCR 路径 |
| 后台回传阻塞或乱序污染 | 模态菜单期间卡死、过期或伪造包越界写内存 | 使用 `SendMessageTimeoutW(..., SMTO_ABORTIFHUNG, 2000, ...)`；主进程校验发送方 PID、载荷长度、`nlines`/`nchars` 边界与 `Pin.id` 存活状态；不引入多余图片版本号字段 |
| `BOX_GROW = 1.6f` 外扩与字素簇截断 | 首尾高亮拖出大片空白、emoji/组合字符复制乱码 | 用邻字步长收紧首尾边界并夹紧到 `[0, 65535]`；所有切分与位置映射强制对齐代理对与组合字符边界 |
| 高倍放大贴图缓存常驻内存 | 大图放大到 400% 后占数十 MB 内存 | `scaled_cache` 仅在有选区且非 1:1 缩放时按需创建，选区清空或缩放恢复 1:1 时及时释放 |
| 连续贴多张大图 CPU 峰值 | 同时贴多张 4K 图时后台连续满载推理 | FIFO 队列串行排队（深度上限 16），前台截屏识字/翻译/打码随时优先插队，贴图关闭即发 `OP_PIN_CANCEL` |

---

## 六、验证计划与验收清单

### 1. 新增自动化单元测试（`tools/checks/check_pin_text.c` + `tools/checks/check_pin_text.ps1`）
无 GUI 独立编译测试 `src/pin/pin_text.c`（复用仓库 `tools/checks/check_*.ps1` 规范）：
- `cuts[]` 首尾收紧、代理对（emoji）与组合字符不被切开；
- 正向/反向单块与跨块选区截取，验证 `SEP_NONE`（CJK 相邻）、`SEP_SPACE`（西文/混排）、`SEP_CRLF`（跨行）；
- 拖到行尾右侧、行首左侧及行间空白时的吸附结果；
- 三列三行卡片与跨栏大标题的几何分栏排序，验证垂直拖选不串栏；
- 斜排/竖排 `quad` 坐标反算命中与高亮多边形生成；
- `PinOcrWire` 截断、超限、`text + len` 越界等畸形包拒绝逻辑。

### 2. 仓库既有回归命令
```powershell
.\build.bat
.\tools\checks\check_pin_text.ps1
.\tools\checks\check_ocr_modes.ps1  # 需要 build/ocr/ 中已有 Tiny 模块
.\tools\checks\preferences\check_preferences.ps1
.\tools\checks\check_tray.ps1
.\tools\checks\check_clipboard.ps1
git diff --check
```

### 3. 手工实机验收清单
- **开关与双击规则**：
  - 默认开启状态：双击文字选中当前词，双击空白处或无识别结果的贴图立即关窗；
  - 关闭开关后：任意位置双击立即关闭贴图，已有选区全部清空。
- **冲突与逃生交互**：
  - 铺满文字的代码/终端贴图，按住 `Alt` 可正常拖动窗口并拖入顶部贴图架；
  - 边缘拖拽缩放仍优先于文字选中；
  - 有选区时 `Esc` 先清选区，再次 `Esc` 关闭贴图；有选区 `Ctrl+C` 复制文字、无选区 `Ctrl+C` 复制图片、`Ctrl+A` 全选文字。
- **队列隔离与静默降级**：
  - 连续贴出 4 张图的同时触发截屏识字面板/译图/隐私打码，确认前台响应无丢失、无误弹「正在识别」浮窗；
  - 卸载/移除本地 OCR 且系统无可用 OCR 时打开贴图，确认静默跳过、不弹出首选项。
- **缩放、DPI 与边框阴影**：
  - 在 50% / 100% / 200% 缩放及跨 DPI 显示器移动贴图后拖选文字，确认高亮位置精准、拖动不闪烁、`P.frame` 开启时底部 1px 阴影与边框不发黑透底。
