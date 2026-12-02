# WinArchiveFSPro 0.2.3

- Splits UNC access into the read-only `\\afr$` namespace and the writable `\\afw$` namespace. Local archives, portable devices and read-only remote connections use `\\afr$`; writable remote connections use `\\afw$`.
- Retires the former `\\$sfs`, `\\sfs$` and `\\sfs.localhost` entry points. Shortcuts, scripts and mapped locations using those names should be updated to the corresponding `\\afr$` or `\\afw$` path.
- Normalizes WinFsp network prefixes at the native mount boundary so the split namespaces work consistently across x64, x86 and ARM64, including the tested ODX and S3 server-side copy paths.
- Preserves existing WinArchiveFSPro settings during upgrade from v0.2.2 while switching UNC access to the new namespace names.
- Improves release validation with parallel architecture tests, isolated full-validation runs, early PowerShell syntax checks and verified dependency bundles restored from the latest published product Release. Formal publication attaches the verified cache bundles to the newly published latest Release and re-validates them on x64, x86 and ARM64.

## 简体中文

- UNC 访问拆分为只读命名空间 `\\afr$` 和可写命名空间 `\\afw$`。本地存档、便携设备及只读远程连接使用 `\\afr$`，可写远程连接使用 `\\afw$`。
- 停用原有的 `\\$sfs`、`\\sfs$` 和 `\\sfs.localhost` 入口。已有快捷方式、脚本和映射位置应改用对应的 `\\afr$` 或 `\\afw$` 路径。
- 在 WinFsp 原生挂载入口统一规范网络前缀，使 x64、x86 和 ARM64 的拆分命名空间行为一致，并覆盖 ODX 与 S3 服务器端复制测试。
- 从 v0.2.2 升级时保留现有 WinArchiveFSPro 设置，同时切换至新的 UNC 命名空间。
- 改进发行验证流程，包括三架构并行测试、互不受快速验证影响的完整验证、PowerShell 语法预检，以及从最新正式产品 Release 恢复并验证依赖缓存。正式发布后会把经验证的缓存包附加到新的最新 Release，并在 x64、x86、ARM64 上重新验证。
