# Mica 迭代规划（Roadmap）

> 状态约定：`未开始` · `进行中` · `已完成` · `暂缓`
>
> 本文档作为 Mica 仓库级持续维护的活文档，用于追踪各阶段交付状态、已勾选子任务、待确认决策与归属版本（`TEMP` 或正式版）。

**项目双轮定位**：**极致轻量的原生 Windows 截图 / 贴图 / 录屏工具 × AI Agent 原生视觉底座**（C11 + x86-64 汇编，零 CRT，基础截图无外部运行时依赖）。所有实现需持续遵循 [架构与文件治理规范](rules/architecture.md) 与 [打包、发布与上游同步规范](rules/release-and-sync.md)。

---

## 一、总览看板

| 编号 | 主题 | 阶段 | 优先级 | 状态 | 归属版本 | 核心交付 |
| --- | --- | --- | --- | --- | --- | --- |
| `M0-1` | 便携压缩包产物（含 `Mica.exe` + `Mica.com`） | M0 分发基建 | P0 | 已完成 | `2.2.5` | `pack.bat` / `release.yml` 产出 `Mica_<V>_portable_x64.zip` |
| `M0-2` | Scoop 分发 | M0 分发基建 | P0 | 进行中 | `2.2.5` | 独立 bucket 清单生成与发版同步就绪，待建外部 bucket 仓库并实测 |
| `M0-3` | WinGet 分发 | M0 分发基建 | P0 | 进行中 | `2.2.5` | HKCU ARP 卸载项、WinGet 清单校验与自动 PR 流水线就绪，待首次发版提 PR |
| `M1-1` | 轻量截图美化预设 | M1 分享与录屏收尾 | P1 | 已完成 | `2.2.6` | 圆角/阴影/内边距/克制背景预设，GUI 与 CLI `--beautify` 同源 |
| `M1-2` | 录屏按键气泡 | M1 分享与录屏收尾 | P1 | 未开始 | — | 录屏期间轻量快捷键胶囊浮层（与点击波纹互补，默认防密码泄露） |
| `M1-3` | 录屏首尾快速裁剪与截帧 | M1 分享与录屏收尾 | P1 | 未开始 | — | 保存提示入口的极简起止点裁剪与单帧 PNG 导出（GIF / MP4） |
| `M2-1` | 隐私脱敏网关升级 | M2 AI Agent 壁垒 | P1 | 未开始 | — | 扩展 `chat` / `dev` / `all` 规则集（API Key/Token/IP/路径等）与 `--privacy-mode` |
| `M2-2` | 原生零依赖 MCP Server | M2 AI Agent 壁垒 | P1 | 未开始 | — | `Mica.com mcp` 纯 C stdio JSON-RPC 2.0 服务端 + 首选项一键配置 |
| `M2-3` | 结构化桌面感知（Set-of-Mark） | M2 AI Agent 壁垒 | P2 | 未开始 | — | `elements` / `capture --som` 输出控件树 JSON 与编号标注图 |
| `M2-4` | 视觉对比与拼图（`diff`） | M2 AI Agent 壁垒 | P2 | 未开始 | — | 两图差异区域检测 JSON、高亮差异图与前后拼图 |
| `B-1` | 贴图直接标注与轻量编辑 | Backlog 暂缓池 | — | 暂缓 | — | 接入 `config.h` 已预留的 `pin_remember_tool`（标注/打码/裁剪/旋转/穿透） |
| `B-2` | Win11 HDR 色调映射与异构 DPI 打磨 | Backlog 暂缓池 | — | 暂缓 | — | DXGI/D3D11 HDR→SDR 截图色彩适配与边缘场景稳定性 |
| `B-3` | 贴图架本地 OCR 瞬搜与历史回溯 | Backlog 暂缓池 | — | 暂缓 | — | 复用后台 OCR 缓存实现贴图架文字检索与历史重编辑 |

---

## 二、待确认决策清单（Open Decisions）

下列决策需在对应工作项开工前明确拍板，并在确定后于本表更新结论：

| 编号 | 关联项 | 待决策问题 | 备选方案 | 当前状态 |
| --- | --- | --- | --- | --- |
| `D-1` | `M0-3` | WinGet 分发路线选择 | **方案 A**：在 [setup.c](../src/app/setup.c) / [uninstall.c](../src/app/uninstall.c) 补齐当前用户 `HKCU\Software\Microsoft\Windows\CurrentVersion\Uninstall\Mica` ARP 卸载项，走标准安装版 `Mica_win_setup_amd64.exe`；<br>**方案 B**：坚持零注册表，走 `Mica_<V>_portable_x64.zip` 的 `InstallerType: zip` + `NestedInstallerType: portable` | 已确认（方案 A：标准安装版 + HKCU ARP 卸载项） |
| `D-2` | `M0-2` | Scoop 清单维护载体 | 独立建立 `dark-hxx/scoop-bucket` 仓库 / 主仓附带 manifest 模板 / 达标后直接向 `ScoopInstaller/Extras` 提 PR | 已确认（独立 Scoop bucket 仓库 + 主仓生成脚本与 CI 自动同步） |
| `D-3` | `M1-1` | 截图美化入口位置与预设数量 | 默认收入截图工具栏溢出菜单还是作为主栏可配置按钮；预设数量（如透明 / 纯白 / 深灰 / 3–4 套内置渐变）及自定义持久化范围 | 已确认（默认折叠进「更多」菜单且默认关闭，在首选项 → 截图配置与预览，7 套预设 + 3 档留白，CLI 同源接入） |
| `D-4` | `M1-2` | 录屏按键气泡捕获策略 | 默认仅展示组合快捷键与功能键（防密码与敏感文本泄露）还是提供可选的普通字符键展示开关 | 待确认 |
| `D-5` | `M2-2` | 原生 MCP Server 首批暴露的工具面 | 将 `Mica.com` 现有 CLI 子命令全量映射为 MCP tools，还是先推出高频精简子集（`windows`/`monitors`/`capture`/`ocr`/`privacy`/`annotate`/`record`/`pin`） | 待确认 |

---

## 三、分阶段任务清单、代码落点与验收标准

### M0：开发者包管理器与分发基建（P0，近期速胜）

> **现有基础**：[setup.c](../src/app/setup.c) 已支持静默安装 `/S`、升级模式 `/update` 与安装目录参数 `/D=`；[uninstall.c](../src/app/uninstall.c) 已支持静默卸载 `--uninstall /S`。当前主要缺口为“同时包含 `Mica.exe` 与 `Mica.com` 的便携压缩包产物”以及 WinGet 清单所需的卸载项或便携 zip 路线确认（见 `D-1`）。

- **`M0-1` 便携压缩包产物（含 `Mica.exe` + `Mica.com`）**
  - [x] 在 [pack.bat](../pack.bat) 中使用系统自带 `tar.exe` 新增打包 `Mica_<V>_portable_x64.zip`（包含 `Mica.exe` 与 `Mica.com`），保留现有单文件便携包及安装版命名兼容性。
  - [x] 同步更新 [release.yml](../.github/workflows/release.yml) 的产物校验列表与 Release 资产上传/下载说明表。
- **`M0-2` Scoop 分发**
  - [x] 已确认独立 Scoop bucket 载体（`D-2`），通过 [gen_pkg_manifests.ps1](../tools/pack/gen_pkg_manifests.ps1) 生成 `bucket/mica.json`：`env_add_path` 暴露 `Mica.exe` 与 `Mica.com`，`persist` 持久化 `Mica.ini`、`translate.ini`、`ocr` 与 `translate-offline`，`pre_install` 初始化无 BOM 配置并禁用内置自动更新，配置 `checkver` 与 `autoupdate` 指向 GitHub Releases。
  - [x] 在 [release.yml](../.github/workflows/release.yml) 接通发版后可选自动推送独立 Scoop bucket 仓库（`SCOOP_BUCKET_TOKEN` / `SCOOP_BUCKET_REPO`）。
  - [ ] 创建独立的 `dark-hxx/scoop-bucket` 仓库并配置 `SCOOP_BUCKET_TOKEN`，完成首次发版后实测通过 Scoop 安装与升级无损保留配置，并在 [README.md](../README.md)、[README.zh-TW.md](README.zh-TW.md)、[README.en.md](README.en.md) 补充安装命令。
- **`M0-3` WinGet 分发**
  - [x] 按 `D-1` 方案 A 在 [setup.c](../src/app/setup.c) 写入 `HKCU\Software\Microsoft\Windows\CurrentVersion\Uninstall\Mica`（含 `DisplayVersion`、`InstallLocation`、`UninstallString` 与 `QuietUninstallString` 等 14 项字段并在控制面板/已安装应用中可见），在 [uninstall.c](../src/app/uninstall.c) 同步动态加载清理，并通过隔离回归检查 [check_install_pkg.ps1](../tools/checks/check_install_pkg.ps1)。
  - [x] 在 [gen_pkg_manifests.ps1](../tools/pack/gen_pkg_manifests.ps1) 生成 WinGet 四文件清单并由 `winget validate` 校验通过。
  - [x] 在 [release.yml](../.github/workflows/release.yml) 接通发版后可选自动提交 WinGet PR 流程（`winget-releaser` + `WINGET_TOKEN`）。
  - [ ] 首次发布包含 HKCU 卸载项的正式版后向 `microsoft/winget-pkgs` 提交初始 PR 并配置 `WINGET_TOKEN`，上架后实测 `winget install / upgrade / uninstall` 全流程并同步三份 README。

**M0 阶段验收标准**：
- 安装版 `Mica_win_setup_amd64.exe` 原有路径与原地自动更新行为不变；
- `winget` 与 `scoop` 安装后终端可直接执行 `Mica.com status --json` 且无额外运行时依赖；
- 通过 `.\build.bat`、受影响检查及 [run_checks.ps1](../tools/run_checks.ps1)，同步 [CHANGELOG.md](../CHANGELOG.md)（不擅自升版或打 tag）。

---

### M1：分享感与录屏收尾体验（P1，高感知体验闭环）

- **`M1-1` 轻量截图美化预设**
  - [x] 基于现有 `src/render/` 抗锯齿圆角与 [blur.c](../src/render/blur.c) 等渲染能力，实现轻量的画布外框合成：圆角裁切、柔和投影、内边距与克制背景预设（透明 / 纯白 / 深灰 / 少量内置渐变）。
  - [x] 确定工具栏入口与默认布局（见 `D-3`），使美化功能作用于复制、保存与贴图导出链路，不影响普通截图零延迟默认路径。
  - [x] 在 [annotate.h](../src/overlay/annotate.h) 与 CLI `capture` / `annotate` 中同源接入 `--beautify <preset>`，使 GUI 与命令行共享同一渲染实现。
- **`M1-2` 录屏按键气泡**
  - [ ] 在 [rec_ui.c](../src/record/rec_ui.c) 录屏会话期间挂载轻量临时输入监听，并在选区角落绘制不抢焦点的圆角键帽胶囊，与现有点击波纹（`rec_click_fx`）互补。
  - [ ] 按 `D-4` 落实脱敏与折叠策略（默认优先展示组合快捷键与功能键，避免普通打字及密码框明文泄露；录屏结束即卸载监听，不常驻全局钩子）。
  - [ ] 在首选项录屏页与 CLI `record` 补充对应开关及八语言文案（[lang_text.h](../src/core/lang_text.h)）。
- **`M1-3` 录屏首尾快速裁剪与截帧**
  - [ ] 在 [notice.h](../src/ui/notice.h) 录屏保存通知卡片新增「裁剪」入口，打开极简起止点双推杆与预览帧界面（支持导出覆盖/另存及「导出当前帧为 PNG」）。
  - [ ] 在 [rec_encode.c](../src/record/rec_encode.c) 扩展 GIF 帧级首尾裁剪与单帧解码导出（复用差分帧结构与精确时长计算）。
  - [ ] 对接 Media Foundation 轻量 MP4 首尾裁剪（关键帧对齐流拷贝或轻转码），保持零 FFmpeg 等重型外部依赖。

**M1 阶段验收标准**：
- 默认基础截图与无美化/无按键气泡录屏路径零额外开销；
- GUI 与 CLI 共享美化及录屏配置/渲染核心，八语言文案在 [lang_text.h](../src/core/lang_text.h) 完整同步；
- 保持 `-nostdlib` / 零 CRT 约束，通过 `.\build.bat`、[run_checks.ps1](../tools/run_checks.ps1) 与编码/UI 回归验证，并更新 [FEATURES.md](../FEATURES.md) 与 [CHANGELOG.md](../CHANGELOG.md)。

---

### M2：AI Agent 视觉基础设施（P1–P2，核心差异化壁垒）

- **`M2-1` 隐私脱敏网关升级（P1）**
  - [ ] 重构 [privacy.c](../src/ocr/privacy.c) 规则集为可选模式：`chat`（保留现有微信/QQ 头像、昵称、手机号/邮箱等）、`dev`（识别常见 API Key、Bearer/JWT、PEM 私钥头、`.env` 敏感键值、IP 地址与本地用户路径）与 `all`。
  - [ ] 在 [cli.c](../src/app/cli.c) 为 `privacy` 与 `capture --privacy` 新增 `--privacy-mode <chat|dev|all>`，并同步在截图隐私设置中提供模式选择。
  - [ ] 扩充回归测试覆盖常见开发者密钥与脱敏边界，确保误伤率可控。
- **`M2-2` 原生零依赖 MCP Server（P1）**
  - [ ] 复用 [json.h](../src/net/json.h) 与 [cli.c](../src/app/cli.c) 现有子命令调度，在 `Mica.com` 新增 `mcp` 子命令，实现纯 C stdio JSON-RPC 2.0 最小闭环（`initialize`、`tools/list`、`tools/call`）。
  - [ ] 按 `D-5` 确定首批工具列表与结构化 Schema，严格复用现有 `cli_capture` 隐私开关与退出码/错误语义，保持单文件轻量无外部运行时依赖。
  - [ ] 在「首选项 → AI Agent」补充 MCP 配置一键复制或写入主流客户端配置，并同步 [agent-cli.md](agent-cli.md) 与 [SKILL.md](../skills/mica/SKILL.md)。
- **`M2-3` 结构化桌面感知：Set-of-Mark（P2）**
  - [ ] 复用 [snap.h](../src/overlay/snap.h) 的窗口/控件树探测逻辑与 `annotate` 编号渲染能力，新增无头控件枚举命令 `elements` 及 `capture --som`。
  - [ ] 输出带坐标与控件角色的 JSON 结构及对应编号标注图，便于多模态 Agent 精准定位 UI 元素（坚持只读感知，不越权接管全局输入）。
- **`M2-4` 视觉对比与拼图：`diff`（P2）**
  - [ ] 新增 `Mica.com diff` 子命令，输入改前/改后两张图片，通过原生像素差异检测与矩形聚类输出变更区域坐标 JSON。
  - [ ] 支持输出高亮差异标注图或左右对比拼图，服务 Coding Agent / QA 自动化验证与 PR 效果展示。

**M2 阶段验收标准**：
- `Mica.com` 保持纯原生单文件小体量与零 Node.js / Python 运行时依赖；
- `Mica.com mcp` 可直接被主流桌面端/CLI Agent 客户端通过 stdio 拉起并稳定往返调用；
- 所有新增 CLI/MCP 能力同步更新帮助文本、[agent-cli.md](agent-cli.md)、[SKILL.md](../skills/mica/SKILL.md)、[FEATURES.md](../FEATURES.md) 与 [CHANGELOG.md](../CHANGELOG.md)，并通过对应回归测试。

---

### Backlog：暂缓观察池（高价值但暂不抢占 M0–M2 排期）

- **`B-1` 贴图直接标注与轻量编辑**
  - [ ] 接入 [config.h](../src/core/config.h) 中已预留的 `pin_remember_tool`，结合 [pin.h](../src/pin/pin.h) 实现在贴图上直接画标注、打码、裁剪、旋转/翻转与鼠标穿透。
- **`B-2` Win11 HDR 色调映射与异构 DPI 打磨**
  - [ ] 基于 DXGI/D3D11 捕获路径实现原生 HDR → SDR 色调映射，修复高动态范围桌面截屏发白/过曝，并持续加固多屏异构 DPI 与部分 Electron/UWP 窗口边界。
- **`B-3` 贴图架本地 OCR 瞬搜与历史回溯**
  - [ ] 复用贴图后台静默 OCR 成果与 [shelf.h](../src/shelf/shelf.h) 缓存机制，为顶部贴图架增加轻量本地文本索引搜索、常用项置顶、关闭撤销与重新进入标注编辑能力。

---

## 四、明确红线（Non-Goals）

为守住 Mica 1.x MB 纯原生架构与低延迟体验，以下方向**明确不做**：

1. **不做重型多轨视频剪辑**：仅保留录制、首尾快速裁剪、单帧导出与高压缩 GIF，不引入多轨道时间线、转场特效或 FFmpeg 等巨型第三方解码库。
2. **不做账号体系、云存储与遥测**：坚持本地优先，凭据仅走 Windows DPAPI 本地加密，不建登录系统或云同步服务。
3. **不把主程序做成大模型聊天客户端 / 引入 Web UI**：坚持 C11 + x86-64 汇编 + 原生 Win32/DXGI 路线，定位为开发者与 AI Agent 的视觉基础设施，而非套壳聊天窗。
4. **不突破只读感知与标注边界**：AI Agent 接口仅提供屏幕感知、OCR、隐私脱敏与图像标注，**不提供越权全局鼠标点击/键盘注入等自动化控制能力**，继续受 `cli_capture` 本地隐私开关约束。
5. **严守性能与体量底线**：任何新功能不得拖慢冷启动时间、首帧截屏延迟、后台常驻内存或破坏基础截图无外部运行时依赖的前提。

---

## 五、文档维护约定

- **状态同步**：任一任务启动、完成或调整优先级时，同步更新本文件「一、总览看板」的状态与「三、分阶段任务清单」中的 `[ ]` / `[x]` 勾选框。
- **专项设计**：涉及跨模块协议、汇编布局或复杂 UI 状态机的项目（如 `M1-3`、`M2-2`），开工前按需在 `docs/` 下补充独立专项方案文档（格式可参考 [贴图原位选字实施计划](live-text-plan.md)），并在本文关联链接。
- **变更与发布衔接**：规划与文档更新及后续每一项实际代码交付，均照常先归入 [CHANGELOG.md](../CHANGELOG.md) 置顶 `TEMP`；正式发版时由用户指定版本号后再一并归档并更新本文「归属版本」列与 [FEATURES.md](../FEATURES.md)。
