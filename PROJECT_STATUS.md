# 项目状态台账

最后更新：2026-12-03

本台账以当前实现的实际完整流程测试结果为准。只有通过对应构建、集成测试和运行验证的项目才标记为“已完成”；尚未完成对应完整流程测试的项目统一标记为“待测试”。

| 项目 | 状态 | 当前验证情况 |
| --- | --- | --- |
| Windows 核心归档读取、校验与提取 | 已完成 | GitHub Actions `46919123213` 的 Windows 核心任务通过 |
| SquashFS、DwarFS、EROFS 创建与读取 | 已完成 | GitHub Actions `46919123213` 的实际镜像创建、读取、校验和提取测试通过 |
| WinFsp 盘符挂载 | 已完成 | GitHub Actions `46919123213` 的实际盘符挂载、并发随机读取、只读检查和弹出流程通过 |
| 按卷类型拆分的 `afr$` / `afw$` UNC 命名空间 | 待测试 | 已实现只读卷自动使用 `afr$`、可写卷自动使用 `afw$`，仍需通过本次完整 Windows 与内核集成测试 |
| WebDAV、S3、FTP、FTPS、SFTP、SCP | 已完成 | GitHub Actions `46919123213` 的协议服务器集成测试通过 |
| 远程缓存、恢复与服务器端复制 | 已完成 | GitHub Actions `46919123213` 的远程文件系统集成测试通过 |
| ADB 协议与 UNC 集成 | 已完成 | 无设备、模拟设备、Unicode、Root 路径、并发读取和嵌套镜像测试通过 |
| WinUI 中英文界面与常规 DPI | 已完成 | GitHub Actions `46919123213` 的 x64、x86、ARM64 中英文交互及截图检查通过 |
| Windows 11 资源管理器一级菜单 | 已完成 | GitHub Actions `46919123213` 的 ARM64 实际一级菜单点击、应用程序启动、挂载和文件读取通过 |
| NSIS 安装、升级、卸载与发行包 | 已完成 | v0.2.2 的三架构发行包、全新安装、升级、卸载及 SHA-256 校验全部通过 |
| UNC 内核组件 | 已完成 | GitHub Actions `46919123213` 的托管 ARM64 内核集成测试通过 |
| Linux Sanitizer 与模糊测试 | 已完成 | GitHub Actions `46919123213` 的 Linux Sanitizer 与模糊测试任务通过 |
| CI 开发快速验证与依赖缓存 | 已完成 | 主分支快速验证 `46924104001` 与独立 ODX 集成 `46924104167` 已通过；普通开发提交不会触发三架构发行测试 |
| CI 三架构发行测试并行化 | 待测试 | 已拆分 x86、ARM64 构建、安装、便携版和资源管理器验证；仍需通过合并后的完整发行测试 |
| CI 最新 Release 构建缓存 | 待测试 | 已覆盖原生工具、EROFS、x86/ARM64 解码器及三架构 DwarFS/vcpkg；发布后会在 x64、x86、ARM64 上重新下载并执行实际存档和 WinFsp 文件系统测试 |
| WinFsp 标准 ODX、缓存一致性与 S3 条件服务器端复制 | 待测试 | `afr# 项目状态台账

最后更新：2026-12-03

本台账以当前实现的实际完整流程测试结果为准。只有通过对应构建、集成测试和运行验证的项目才标记为“已完成”；尚未完成对应完整流程测试的项目统一标记为“待测试”。

| 项目 | 状态 | 当前验证情况 |
| --- | --- | --- |
| Windows 核心归档读取、校验与提取 | 已完成 | GitHub Actions `46919123213` 的 Windows 核心任务通过 |
| SquashFS、DwarFS、EROFS 创建与读取 | 已完成 | GitHub Actions `46919123213` 的实际镜像创建、读取、校验和提取测试通过 |
| WinFsp 盘符挂载 | 已完成 | GitHub Actions `46919123213` 的实际盘符挂载、并发随机读取、只读检查和弹出流程通过 |
| 按卷类型拆分的 `afr$` / `afw$` UNC 命名空间 | 待测试 | 已实现只读卷自动使用 `afr$`、可写卷自动使用 `afw$`，仍需通过本次完整 Windows 与内核集成测试 |
| WebDAV、S3、FTP、FTPS、SFTP、SCP | 已完成 | GitHub Actions `46919123213` 的协议服务器集成测试通过 |
| 远程缓存、恢复与服务器端复制 | 已完成 | GitHub Actions `46919123213` 的远程文件系统集成测试通过 |
| ADB 协议与 UNC 集成 | 已完成 | 无设备、模拟设备、Unicode、Root 路径、并发读取和嵌套镜像测试通过 |
| WinUI 中英文界面与常规 DPI | 已完成 | GitHub Actions `46919123213` 的 x64、x86、ARM64 中英文交互及截图检查通过 |
| Windows 11 资源管理器一级菜单 | 已完成 | GitHub Actions `46919123213` 的 ARM64 实际一级菜单点击、应用程序启动、挂载和文件读取通过 |
| NSIS 安装、升级、卸载与发行包 | 已完成 | v0.2.2 的三架构发行包、全新安装、升级、卸载及 SHA-256 校验全部通过 |
| UNC 内核组件 | 已完成 | GitHub Actions `46919123213` 的托管 ARM64 内核集成测试通过 |
| Linux Sanitizer 与模糊测试 | 已完成 | GitHub Actions `46919123213` 的 Linux Sanitizer 与模糊测试任务通过 |
| CI 开发快速验证与依赖缓存 | 已完成 | 主分支快速验证 `46924104001` 与独立 ODX 集成 `46924104167` 已通过；普通开发提交不会触发三架构发行测试 |
| CI 三架构发行测试并行化 | 待测试 | 已拆分 x86、ARM64 构建、安装、便携版和资源管理器验证；仍需通过合并后的完整发行测试 |
| CI 最新 Release 构建缓存 | 待测试 | 已覆盖原生工具、EROFS、x86/ARM64 解码器及三架构 DwarFS/vcpkg；发布后会在 x64、x86、ARM64 上重新下载并执行实际存档和 WinFsp 文件系统测试 |
 / `afw# 项目状态台账

最后更新：2026-12-03

本台账以当前实现的实际完整流程测试结果为准。只有通过对应构建、集成测试和运行验证的项目才标记为“已完成”；尚未完成对应完整流程测试的项目统一标记为“待测试”。

| 项目 | 状态 | 当前验证情况 |
| --- | --- | --- |
| Windows 核心归档读取、校验与提取 | 已完成 | GitHub Actions `46919123213` 的 Windows 核心任务通过 |
| SquashFS、DwarFS、EROFS 创建与读取 | 已完成 | GitHub Actions `46919123213` 的实际镜像创建、读取、校验和提取测试通过 |
| WinFsp 盘符挂载 | 已完成 | GitHub Actions `46919123213` 的实际盘符挂载、并发随机读取、只读检查和弹出流程通过 |
| 按卷类型拆分的 `afr$` / `afw$` UNC 命名空间 | 待测试 | 已实现只读卷自动使用 `afr$`、可写卷自动使用 `afw$`，仍需通过本次完整 Windows 与内核集成测试 |
| WebDAV、S3、FTP、FTPS、SFTP、SCP | 已完成 | GitHub Actions `46919123213` 的协议服务器集成测试通过 |
| 远程缓存、恢复与服务器端复制 | 已完成 | GitHub Actions `46919123213` 的远程文件系统集成测试通过 |
| ADB 协议与 UNC 集成 | 已完成 | 无设备、模拟设备、Unicode、Root 路径、并发读取和嵌套镜像测试通过 |
| WinUI 中英文界面与常规 DPI | 已完成 | GitHub Actions `46919123213` 的 x64、x86、ARM64 中英文交互及截图检查通过 |
| Windows 11 资源管理器一级菜单 | 已完成 | GitHub Actions `46919123213` 的 ARM64 实际一级菜单点击、应用程序启动、挂载和文件读取通过 |
| NSIS 安装、升级、卸载与发行包 | 已完成 | v0.2.2 的三架构发行包、全新安装、升级、卸载及 SHA-256 校验全部通过 |
| UNC 内核组件 | 已完成 | GitHub Actions `46919123213` 的托管 ARM64 内核集成测试通过 |
| Linux Sanitizer 与模糊测试 | 已完成 | GitHub Actions `46919123213` 的 Linux Sanitizer 与模糊测试任务通过 |
| CI 开发快速验证与依赖缓存 | 已完成 | 主分支快速验证 `46924104001` 与独立 ODX 集成 `46924104167` 已通过；普通开发提交不会触发三架构发行测试 |
| CI 三架构发行测试并行化 | 待测试 | 已拆分 x86、ARM64 构建、安装、便携版和资源管理器验证；仍需通过合并后的完整发行测试 |
| CI 最新 Release 构建缓存 | 待测试 | 已覆盖原生工具、EROFS、x86/ARM64 解码器及三架构 DwarFS/vcpkg；发布后会在 x64、x86、ARM64 上重新下载并执行实际存档和 WinFsp 文件系统测试 |
 命名空间变更及 WinFsp Prefix 规范化后，ARM64 实际驱动、标准 ODX、S3 条件服务器端复制和 UNC 复制流程正在重新进行完整验证 |
| Windows 实体 MTP/PTP、设备通知与多显示器混合 DPI | 待测试 | 需要带交互桌面、不同 DPI 显示器和真实便携设备的专用 Windows 测试机 |
| Android 实体设备与 Root 管理器 | 待测试 | 需要已授权 Android 实体设备以及 Magisk 或 KernelSU 环境 |
| Microsoft 签名 UNC 过滤驱动实机流程 | 待测试 | 需要安装 Microsoft 签名驱动的专用 Windows 测试机 |
| Authenticode 正式签名流程 | 待测试 | 需要项目正式代码签名证书和专用签名环境 |

## 当前主分支验证

- 最近一次完整验证的源代码提交：`2591305e4d8cf5380b0d794796e2c4711894b6bd`
- GitHub Actions：[46919123213](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/46919123213)
- 结果：16 个任务全部通过，包括三架构发行包、实际挂载、中英文界面、安装与升级、远程协议、UNC 内核组件、Linux Sanitizer 与正式发布。
- 快速开发验证：独立分支的 GitHub Actions [46921682459](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/46921682459) 已通过；正式发行所需任务按预期跳过。
- WinFsp 依赖缓存按运行时版本及 SHA-256 区分；独立 ODX 工作流 [46921682619](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/46921682619) 已通过。
- 主分支快速验证：[46924104001](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/46924104001) 已通过。
- 既有四种原生依赖包的三架构 Release 恢复验证：[46926205442](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/46926205442)，x64、x86、ARM64 的实际存档及文件系统集成测试通过。
- 当前“最新正式 Release + DwarFS/vcpkg”缓存流程仍保持“待测试”，以本次修改后的完整流程结果更新状态。
- 并行发行测试保持“待测试”，需完成资源管理器交互及合并后的完整发行验证。
- 依赖包打包、SHA-256 校验和安全解压机制已在 [46925765262](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/46925765262) 中实际验证；当前最新正式 Release 恢复流程保持“待测试”。
- ARM64 安装与 Shell 集成验证：[46925248881](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/46925248881)，安装、COM 多选、WebDAV 服务端复制和卸载测试通过。

## 最近一次正式发行验证

- 版本：[v0.2.2](https://github.com/HSOS6Miyabi/WinSquashfs/releases/tag/v0.2.2)
- 源代码提交：`2591305e4d8cf5380b0d794796e2c4711894b6bd`
- GitHub Actions：`46919123213`
- 结果：16 个任务全部通过，7 个发行文件已发布。
- 发行文件：x64、x86、ARM64 安装版与便携版，以及 SHA256SUMS.txt。

## 最近一次已通过的 WinFsp ODX 完整流程验证

- GitHub Actions：`46899279386`
- 测试架构：Windows ARM64
- 标准 `FSCTL_OFFLOAD_READ` / `FSCTL_OFFLOAD_WRITE`：通过
- 盘符 `CopyFileW`：触发 S3 条件服务器端复制，源文件数据读取次数为 0
- UNC `CopyFileW`：普通复制路径通过，文件内容正确
- 混合只读与可读写配置：通过
- 当前正式安装包继续使用已签名的 WinFsp 2.2 运行时；ODX 内核扩展在完成 Microsoft 生产驱动签名流程前仅作为独立源代码扩展和测试实现

## 待测试项目的执行条件

以下四项实体设备和签名测试均已有专用工作流。完成状态需要以对应专用环境的实际运行结果为准：

- Windows 实体设备流程需要带交互桌面、真实 MTP/PTP 设备和不同 DPI 显示器的 `archivefs-hardware` 测试机。
- Android 实体设备流程需要 `archivefs-android` 测试机及已授权、已启用 Root 管理器的 Android 设备。
- UNC 过滤驱动流程需要 `archivefs-kernel` 测试机及 Microsoft 签名驱动。
- Authenticode 正式签名流程需要 `archivefs-signing` 测试机及项目正式代码签名证书。
