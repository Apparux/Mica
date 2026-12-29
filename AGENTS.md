# 仓库开发约定

面向全仓：保持 Mica 轻量、低延迟与 Windows 原生体验。改动前以源码、`build.bat` 与头文件为准；架构或流程变动同步更新本文及 `docs/rules/`。

## 规范索引（修改前按需阅读）

| 规则文档 | 何时必读 |
| --- | --- |
| [docs/rules/architecture.md](docs/rules/architecture.md) | 新增/移动/拆分文件，或改动模块边界、文案/i18n、配置、资源、图标、翻译、HTTP/IPC |
| [docs/rules/c-and-asm.md](docs/rules/c-and-asm.md) | 改动 `.S`、`.inc`、捕获/覆盖层/光栅化或 C/汇编共享结构与偏移 |
| [docs/rules/verification.md](docs/rules/verification.md) | 运行/新增回归检查、手工验证或调整资源生命周期 |
| [docs/mac-guide.md](docs/mac-guide.md)、[docs/mac-selection.md](docs/mac-selection.md)、[docs/mac-roadmap.md](docs/mac-roadmap.md) | 改动 `src/shared/`、`Package.swift` 或 Mac 端代码 |
| [docs/rules/release-and-sync.md](docs/rules/release-and-sync.md) | 打包、更新 OCR/模型清单、发布升版或选择性同步上游 |

## 技术栈与运行时红线

- **原生无 CRT**：Windows 应用代码仅用 **C11 + GNU as x86-64 汇编**（大写 `.S`、Intel 语法），直调 Win32/GDI/DXGI/D3D11；不引入 C++/Rust/托管运行时/Web UI；保留 MinGW-w64 `-nostdlib`、`-nostartfiles` 与入口 `start`，禁止链接 CRT 绕过问题。
- **Mac 端例外**：`mac/` 用 Swift 与 AppKit，不受本节 Windows 限制，但同样不引入第三方库与 Web UI；`src/shared/` 两端共用，仍须满足无 CRT 要求。仓内唯一允许被 Spotlight 索引的 `.app` 为 `build/mac/Mica.app`，临时/对照/探针 `.app` 须放入 `*.noindex/` 或系统临时目录，并在验证结束后删除且用 `lsregister -u` 注销。
- **库与内存**：仅用现有标准头及 `src/core/crt.c` 已实现函数；堆内存优先 `mem_alloc`/`mem_grow`/`mem_free`。
- **自动选区**在冻结帧像素就绪后检测面板和控件，按同一容器内的控件位置推断分组，移动鼠标时复用检测结果。释放像素或解除映射前须停止后台读图。
- **开发工具与可选模块**：Python/PowerShell/Batch 仅限开发构建打包，禁作运行时依赖；OCR（ONNX Runtime/模型）与离线翻译为可选辅助进程模块，不得成为基础截图前提。
- **编码与语言**：文本 UTF-8 并保留既有换行；Windows 路径/内部文本用 `WCHAR`/UTF-16 与 `W` API；CLI 控制台输出 Unicode、重定向保持 UTF-8；中文写规范，英文写标识符/API 及源码注释。

## 架构、布局与源码体量红线

- **分层与禁堆根**：`src/` 按 16 个域目录分层（`L0→L1→L2→L2.5→L3` 严格单向向下依赖），Windows 与 macOS 共用的算法放 `src/shared/`（最底层，不含系统界面头，内部用相对路径包含），`tools/` 分 `checks/`、`gen/`、`pack/`、`lib/`；**严禁向 `src/` 或 `tools/` 根目录堆放新文件**。进程边界：`Mica.exe` 常驻+辅助模式、`Mica.com` 经 `WM_COPYDATA` 通信、`setup` 嵌入前两者须最后构建。
- **内聚与边界**：一文件一领域；最小公有 `<module>.h` + 模块私有 `<module>_internal.h`（禁跨模块包含内部头，文件私有加 `static`）；新增 C 拆分必须用真实 `.c` 单元，禁增 C `.inc` 片段拼接。
- **源码体量区间（仅限 `src/**` 与 `tools/**` 源码/脚本，不适用于 `docs/**`、`README*`、`CHANGELOG.md`、`FEATURES.md`、`res/*.txt`、`skills/**` 等文档）**：`.c` 150–800 行（硬上限 1,200）、`.S` 300–1,500（上限 2,500）、公有 `.h` ≤150（250）、`*_internal.h` ≤200（350）、工具 `.c` 100–500（800）、脚本 ≤300（500）；历史超标文件执行**只减不增**棘轮规则。豁免与清单见 [docs/rules/architecture.md](docs/rules/architecture.md)。

## Windows 与 macOS 共用逻辑

- **先判归属**：新增或改动算法时，凡是给定数据就能算出结果、不依赖系统界面的部分（像素处理、几何与布局计算、命中检测、文字处理），放 `src/shared/` 供两端使用；窗口、输入、屏幕捕获、系统控件查询留在各端。`src/shared/` 已有的算法，不在 `src/` 其他目录或 `mac/` 另写一份；与当前任务无关的旧代码不顺带抽取。
- **改动共用代码须两端可用**：接口只用 `base.h` 的类型，不带只有一端才有的概念；系统能力经 `platform.h` 两端各实现一份。新算法须在 `tools/checks/shared/` 加用例，只在 Windows 检查里覆盖不算完成；运行 `check_shared.ps1`，原有基准不得变化，确需改变时说明原因再用 `-Update`。
- **只改一端也要交代**：Windows 端的行为变化若 Mac 端也应具备，在 [docs/mac-guide.md](docs/mac-guide.md) 写明参照和要点；`CHANGELOG.md` 中只影响一端的条目注明平台。没有在真正的 Mac 上构建运行过，收尾时如实说明。

## 复用、直接防御与代码风格

- **先复用再新增**：优先复用相邻模块实现；仅多调用点语义一致时提取共享，不为假设需求建通用框架；沿用 4 空格、`snake_case` 与周边风格，不顺带格式化无关代码。
- **适度防御**：校验集中在真实边界（输入、文件/网络、IPC、可失败 API），内部遵守契约不重复判空或堆叠兜底/开关；不变量破坏时修调用方或状态流转，不静默吞错。

## 版本、变更与文档约定

- **变更记录**：所有改动均须同步 `CHANGELOG.md`（用户指定版本号用该号，否则归入置顶 `TEMP`，不反复追问也不自行推定正式版；不写日期，简短中文合并同类项），收尾回复注明归属版本或 `TEMP`。
- **文档与发布**：功能/交互变动同步 `FEATURES.md`；README 仅维护 `README.md`、`docs/README.zh-TW.md`、`docs/README.en.md`（应用界面保留八语言）；`TEMP` 不写入版本或 tag，日常开发不自动升版、打 tag 或触发发布。

## 开发与验证流程

1. `git status --short` 确认工作区，不覆盖无关改动。
2. 追踪调用链与跨进程/C-ASM 边界；无索引时用 `rg`，不擅自建索引。
3. 最小完整修改，同步接口、布局、语言、配置、文档与 `build.bat` 对应分组。
4. 源码/汇编/资源/构建改动须完整构建并跑受影响检查，核对退出码；仅文档改动核对内容与路径。
5. `git diff --check` 查空白错误；如实报告验证项与未覆盖项。

```powershell
.\build.bat                                      # 完整构建 Mica.exe / Mica.com / setup
.\build\Mica.com help; .\build\Mica.com version  # CLI 基础检查（显式指定 .com）
.\tools\run_checks.ps1                           # 快速回归；完整矩阵见 docs/rules/verification.md
git diff --check
```

<!-- CODEGRAPH_START -->
## CodeGraph

In repositories indexed by CodeGraph (a `.codegraph/` directory exists at the repo root), reach for it BEFORE grep/find or reading files when you need to understand or locate code:

- **MCP tool** (when available): `codegraph_explore` answers most code questions in one call — the relevant symbols' verbatim source plus the call paths between them, including dynamic-dispatch hops grep can't follow. Name a file or symbol in the query to read its current line-numbered source. If it's listed but deferred, load it by name via tool search.
- **Shell** (always works): `codegraph explore "<symbol names or question>"` prints the same output.

If there is no `.codegraph/` directory, skip CodeGraph entirely — indexing is the user's decision.
<!-- CODEGRAPH_END -->
