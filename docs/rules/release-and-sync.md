# 打包、发布与上游同步规范

普通日常开发**不要**自动升级版本号、创建或推送 tag、或触发发布流程；仅在用户明确要求打包、更新可选模块或执行正式发布时遵循本规范。

## 1. 打包与可选模块校验

- **构建与打包入口**：`build.bat` 是唯一完整构建入口；`pack.bat` 在构建完成后生成 `build/dist/` 发布包（含安装版 `Mica_win_setup_amd64.exe`、单文件便携版 `Mica_<版本>_portable_x64.exe`、含 `Mica.exe` + `Mica.com` 的便携压缩包 `Mica_<版本>_portable_x64.zip` 与带 OCR 便携完整版 `Mica_<版本>_portable_with_OCR_x64.exe`）。
- **OCR 模块打包**：
  - 默认 `pack.bat` 需预先准备 `build/ocr/` 中的模块文件；`pack.bat /published-ocr` 复用 `build/Mica_ocr.zip` 与 `build/Mica_ocr_runtime.zip`，但仍会校验发布包体积（解析 `src/ocr/ocr_get.c` 中的 `MODULE_BYTES` / `RUNTIME_BYTES`）。
  - 带 OCR 的便携版额外调用 `tools/pack/pack_line2para.ps1`，将经 SHA-256 校验的 `line2para` 权重打包在原版 OCR ZIP 之前；其它构建按需下载，离线译图仅读取本地或包内权重。
- **模块清单与完整性**：任何 OCR 或离线翻译包变更，必须同步核对并更新 `src/ocr/ocr_get.c`（模块 tag、文件大小、文件白名单与哈希）、`src/translate/translate_engine.inc`、`src/translate/translate_models.inc` 及 `res/` 内对应的第三方许可声明；**严禁仅更换下载地址或跳过大小/SHA-256 校验**。

## 2. 正式发布与版本同步清单

> Windows 版从 GitHub 的“最新正式版”检查更新并下载安装包。只含 Mac 文件的版本必须标为 Pre-release 或取消“最新版本”标记，且不使用 `vX.Y.Z` 标签，见 [Mac 开发路线](../mac-roadmap.md#发布时必须注意)。

用户明确指定正式版本号 `MAJOR.MINOR.PATCH` 后，按以下顺序同步（`TEMP` 绝不写入任何版本字段或 tag）：

1. **`CHANGELOG.md`**：将置顶 `TEMP` 中属于本次发布的条目归入新版本 `## MAJOR.MINOR.PATCH`（不写日期），如仍有未发布项保留在 `TEMP`。
2. **代码与资源版本号**（必须全部一致，`.github/workflows/release.yml` 会在 tag 推送时强制校验）：
   - `src/core/common.h`：`MICA_VERSION`
   - `res/Mica.rc` 与 `res/setup.rc`：数字版本（`FILEVERSION` / `PRODUCTVERSION`）与字符串版本（`FileVersion` / `ProductVersion`）
   - `res/Mica.manifest` 与 `res/cli.manifest`：应用自身 `<assemblyIdentity version="...">`
3. **产物命名稳定**：安装包固定名称 `Mica_win_setup_amd64.exe` 被自动更新器依赖，不要随意更改。
4. **发布触发**：版本 tag 使用 `vMAJOR.MINOR.PATCH`；推送该 tag 后 `.github/workflows/release.yml` 自动完成版本一致性校验、构建、打包与 GitHub Release 发布。

## 3. 包管理器清单与发版同步（Scoop / WinGet）

- **本地生成清单**：打包完成后可运行 `tools/pack/gen_pkg_manifests.ps1`（缺省读取 `src/core/common.h` 版本号与 `build/dist/` 产物哈希），在 `build/pkg-manifests/` 生成独立 Scoop bucket 所需的 `scoop/bucket/mica.json` 与 WinGet 四文件清单 `winget/manifests/d/dark-hxx/Mica/<版本>/`。
- **发版可选自动同步**：`.github/workflows/release.yml` 在发布 GitHub Release 后以非阻塞方式生成清单并按密钥开关执行同步（未配置密钥时自动跳过）：
  - **Scoop 独立 bucket**：配置仓库 Secret `SCOOP_BUCKET_TOKEN`（及可选仓库 Variable `SCOOP_BUCKET_REPO`，默认 `dark-hxx/scoop-bucket`）后，自动将 `bucket/mica.json` 提交推送至目标 bucket 仓库。
  - **WinGet（`winget-pkgs`）**：首次需凭带 HKCU 卸载项的正式版手动向 `microsoft/winget-pkgs` 提交初始 PR；配置 Secret `WINGET_TOKEN` 后，后续发版由 `winget-releaser` 自动提交版本更新 PR。

## 4. 仓库远程与上游选择性同步

详细同步流程与历次集成记录见 [docs/upstream-sync.md](../upstream-sync.md)。核心约定：

- **远程配置**：`origin` 指向 `https://github.com/dark-hxx/Mica.git`。如需同步原项目 `MrTangLuyao/sniplite`，配置只读 `upstream` remote（`--no-tags` 禁用自动拉取 tag，push URL 设为 `no_push`）并维护严格跟踪 `upstream/main` 的 `upstream-main`（不在其上直接提交本地改动）。
- **分支角色**：`main` 为 Mica 主干与唯一发布源；`feat/*`、`fix/*` 与 `sync/upstream-*` 基于 `main` 切出；仅在向上游提交通用 PR 时从 `upstream-main` 切出 `pr/*` 并迁移对应修复。
- **选择性集成原则**：
  - 先确认问题在本分支确实存在，避免盲目导入不适用补丁。
  - 独立补丁且存在共同提交祖先时使用 `git cherry-pick -x`；实现存在差异或独立仓库无共同祖先时，手动适配并在提交信息中记录完整上游 commit ID。
  - 保留本分支已有的录屏、贴图架、图标、高级标注编辑、翻译、标尺与 AI Agent CLI 等功能，**严禁整文件覆盖或整分支合并代替适配**。
