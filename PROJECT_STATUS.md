# 项目状态台账

最后更新：2026-12-03

本台账以当前实现的实际完整流程测试结果为准。只有通过对应构建、集成测试和运行验证的项目才标记为“已完成”；尚未完成对应完整流程测试的项目统一标记为“待测试”。

| 项目 | 状态 | 当前验证情况 |
| --- | --- | --- |
| Windows 核心归档读取、校验与提取 | 已完成 | GitHub Actions `46919123213` 的 Windows 核心任务通过 |
| SquashFS、DwarFS、EROFS 创建与读取 | 已完成 | GitHub Actions `46919123213` 的实际镜像创建、读取、校验和提取测试通过 |
| WinFsp 盘符挂载 | 已完成 | GitHub Actions `46919123213` 的实际盘符挂载、并发随机读取、只读检查和弹出流程通过 |
| 按卷类型拆分的 `afr$` / `afw$` UNC 命名空间 | 待测试 | 已实现只读卷自动使用 `afr$`、可写卷自动使用 `afw$`，仍需通过本次完整 Windows 与内核集成测试 |
| WebDAV、S3、FTP、FTPS、SFTP、SCP | 待测试 | 远程连接已接入 `afr$` / `afw$` 新命名空间，正在通过 v0.2.3 完整协议与 Windows 集成流程重新验证 |
| 远程缓存、恢复与服务器端复制 | 待测试 | 远程读写路径已切换至拆分命名空间，正在通过 v0.2.3 完整远程文件系统流程重新验证 |
| ADB 协议与 UNC 集成 | 待测试 | ADB、MTP/PTP 等只读入口已切换至 `afr$`，仍需完成当前主分支完整 UNC 集成验证 |
| WinUI 中英文界面与常规 DPI | 待测试 | 远程连接编辑器、UNC 路径预览及三架构界面测试正在按 v0.2.3 完整流程重新验证 |
| Windows 11 资源管理器一级菜单 | 待测试 | Explorer 自动化已完成独立复测，仍需完成当前 v0.2.3 三架构发行流程中的 ARM64 实际交互验证 |
| NSIS 安装、升级、卸载与发行包 | 待测试 | v0.2.3 已新增 v0.2.2→v0.2.3 实际升级、旧 UNC 入口停用、登录启动项清理及严格 7 文件发行清单验证，完整流程正在运行 |
| UNC 内核组件 | 待测试 | UNC 过滤策略已切换至 `afr$` / `afw$`，需要当前主分支托管 ARM64 内核集成流程通过后再标记完成 |
| Linux Sanitizer 与模糊测试 | 已完成 | GitHub Actions `46919123213` 的 Linux Sanitizer 与模糊测试任务通过 |
| CI 开发快速验证 | 已完成 | 主分支快速验证 `46924104001` 已通过；普通开发提交不会触发三架构发行测试，开发完整验证与正式发布使用独立调度组 |
| CI 三架构发行测试并行化 | 待测试 | 已拆分 x86、ARM64 构建、安装、便携版和资源管理器验证；仍需通过合并后的完整发行测试 |
| CI 最新正式 Release 构建缓存 | 待测试 | 从 GitHub 最新正式 Release 恢复原生工具、EROFS、x86/ARM64 解码器及三架构 DwarFS/vcpkg；正式发布后从新 Release 在 x64、x86、ARM64 上重新下载并执行实际存档和 WinFsp 文件系统测试 |
| WinFsp 标准 ODX、缓存一致性与 S3 条件服务器端复制 | 已完成 | GitHub Actions `46930422549`：`afr$` / `afw$` 命名空间及 WinFsp Prefix 规范化后的 ARM64 实际驱动、标准 ODX、S3 条件服务器端复制及 UNC 复制流程通过 |
| Windows 实体 MTP/PTP、设备通知与多显示器混合 DPI | 待测试 | 需要带交互桌面、不同 DPI 显示器和真实便携设备的专用 Windows 测试机 |
| Android 实体设备与 Root 管理器 | 待测试 | 需要已授权 Android 实体设备以及 Magisk 或 KernelSU 环境 |
| Microsoft 签名 UNC 过滤驱动实机流程 | 待测试 | 需要安装 Microsoft 签名驱动的专用 Windows 测试机 |
| Authenticode 正式签名流程 | 待测试 | 需要项目正式代码签名证书和专用签名环境 |

## 当前主分支验证

- 当前 v0.2.3 功能候选提交：`45bcaa1eddad3a99a0b7d43c4e4a685a88f5e9f5`；其后的 `c4fece45cddebef79c1eb607e8a86a15d45d816c` 仅删除未使用的 CI 触发桥接工作流。
- 上一轮完整验证 [46936667170](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/46936667170) 已完成 Windows 核心、Linux Sanitizer、六种远程协议、x86/ARM64 架构兼容、托管 ARM64 UNC、x86/ARM64 原生发行构建等流程；x64 安装后验证在资源管理器“在服务器上粘贴副本”上下文菜单初始化阶段失败，因此相关项目继续保持“待测试”。
- 已修复 WinFsp 网络目录背景菜单的 Shell PIDL 路径解析：现有文件系统路径和 Shell 解析名称失败时，再读取 `PKEY_ParsingPath` / `PKEY_ItemPathDisplay` 获取真实 UNC。修复后的完整验证：[46940326892](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/46940326892)，正在运行。
- 修复后的完整验证已经重新生成内容关联的依赖缓存；最终流程通过前，`afr$` / `afw$`、WinUI、Explorer、NSIS、远程文件系统、三架构发行测试和最新 Release 构建缓存仍保持“待测试”。
- UNC 过滤器专项复测：[46935392351](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/46935392351) 已通过，覆盖别名解析以及 x64、x86、ARM64 三架构驱动构建。
- ARM64 WinFsp ODX 专项复测：[46935392352](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/46935392352) 已通过。
- 正式发布运行 [46940328007](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/46940328007) 基于 Shell 修复前的提交 `b38ab476a4cbf00492f426167d61175c789fd1bb`，不得作为最终 v0.2.3 发行验证结果。完成状态以 Shell 修复后的完整验证和后续正式发布为准。
- 本项目的持久构建缓存从 GitHub 最新正式产品 Release 恢复；正式发布会先创建新 Release，再附加七类经校验的 `archivefs-dependency-*.zip` 缓存，并在 x64、x86、ARM64 上重新下载执行实际存档和 WinFsp 文件系统测试。
- 正式产品 Release 必须包含三架构安装版、三架构便携版和 `SHA256SUMS.txt` 共 7 个用户文件；只允许七类已定义的构建缓存作为附加资产。

## 最近一次正式发行验证

- 版本：[v0.2.2](https://github.com/HSOS6Miyabi/WinSquashfs/releases/tag/v0.2.2)
- 源代码提交：`2591305e4d8cf5380b0d794796e2c4711894b6bd`
- GitHub Actions：`46919123213`
- 结果：16 个任务全部通过，7 个发行文件已发布。
- 发行文件：x64、x86、ARM64 安装版与便携版，以及 SHA256SUMS.txt。

## WinFsp ODX 完整流程验证

- GitHub Actions：`46930422549`
- 测试架构：Windows ARM64
- 标准 `FSCTL_OFFLOAD_READ` / `FSCTL_OFFLOAD_WRITE`：通过
- 盘符 `CopyFileW`：触发 S3 条件服务器端复制，源文件数据读取次数为 0
- UNC `CopyFileW`：普通复制路径通过，文件内容正确
- `afr$` / `afw$` 分离命名空间、标准 ODX、S3 条件服务器端复制和 UNC 复制：通过
- 当前正式安装包继续使用已签名的 WinFsp 2.2 运行时；ODX 内核扩展在完成 Microsoft 生产驱动签名流程前仅作为独立源代码扩展和测试实现

## 待测试项目的执行条件

以下四项实体设备和签名测试均已有专用工作流。完成状态需要以对应专用环境的实际运行结果为准：

- Windows 实体设备流程需要带交互桌面、真实 MTP/PTP 设备和不同 DPI 显示器的 `archivefs-hardware` 测试机。
- Android 实体设备流程需要 `archivefs-android` 测试机及已授权、已启用 Root 管理器的 Android 设备。
- UNC 过滤驱动流程需要 `archivefs-kernel` 测试机及 Microsoft 签名驱动。
- Authenticode 正式签名流程需要 `archivefs-signing` 测试机及项目正式代码签名证书。
