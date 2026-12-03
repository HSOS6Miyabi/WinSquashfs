# 项目状态台账

最后更新：2026-12-03

本台账以当前实现的实际完整流程测试结果为准。只有通过对应构建、集成测试和运行验证的项目才标记为“已完成”；尚未完成对应完整流程测试的项目统一标记为“待测试”。

| 项目 | 状态 | 当前验证情况 |
| --- | --- | --- |
| Windows 核心归档读取、校验与提取 | 已完成 | GitHub Actions `47030326696`：Windows 核心单元测试、真实归档读取、校验、提取和异常归档测试通过 |
| SquashFS、DwarFS、EROFS 创建与读取 | 已完成 | GitHub Actions `47030326696` 的三格式实际镜像创建、读取、随机访问、提取和挂载测试通过；原生 SquashFS 创建器专项 `46934878104` 通过 |
| WinFsp 盘符挂载 | 待测试 | 正在验证设备属性查询优化； GitHub Actions `47030326696`：实际盘符挂载、并发随机读取、只读检查和弹出流程通过 |
| 按卷类型拆分的 `afr$` / `afw$` UNC 命名空间 | 待测试 | 正在验证设备目录与属性查询优化； GitHub Actions `47030326696`：只读与可写投影、UNC 访问及实际 WinFsp 操作通过；ODX 专项 `46930422549` 通过 |
| WebDAV、S3、FTP、FTPS、SFTP、SCP | 已完成 | GitHub Actions `47030326696`：六种协议服务器测试、Windows 挂载和中英文远程连接界面测试通过 |
| 远程缓存、恢复与服务器端复制 | 已完成 | GitHub Actions `47030326696`：缓存策略、恢复、冲突处理和资源管理器服务器端复制通过；ODX/S3 条件服务器端复制专项 `46930422549` 通过 |
| ADB 协议与 UNC 集成 | 待测试 | 正在验证批量属性读取与 2000 项目录枚举； GitHub Actions `47030326696`：ADB/Root UNC、Unicode、并发读取和嵌套镜像测试通过；真实 Android adbd 模拟器专项 `46934860713` 通过 |
| WinUI 中英文界面与常规 DPI | 已完成 | GitHub Actions `47030326696`：x64、x86、ARM64 中英文存档与远程连接交互测试通过；96 DPI 下的主要页面默认与紧凑窗口、两行列表、搜索状态、空列表和确认对话框检查通过，实际截图已检查 |
| Windows 11 资源管理器一级菜单 | 已完成 | GitHub Actions `47030326696`：ARM64 Windows 11 原生一级菜单、实际挂载、读取和卸载测试通过 |
| NSIS 安装、升级、卸载与发行包 | 已完成 | 正式发行 `46962660414` 与完整回归 `47030326696`：三架构安装包、便携版、全新安装、WinFsp 升级、v0.1.4/v0.2.2 产品升级和卸载测试通过 |
| UNC 内核组件 | 已完成 | GitHub Actions `47030326696` 的托管 ARM64 内核集成通过；专项 `46935392351` 覆盖 x64、x86、ARM64 三架构驱动构建和别名解析 |
| Linux Sanitizer 与模糊测试 | 已完成 | GitHub Actions `47030326696`：AddressSanitizer/UndefinedBehaviorSanitizer、并发 I/O 重复测试和模糊测试通过 |
| CI 开发快速验证 | 已完成 | 快速验证 `46924104001` 已通过；`47030326696` 的调度策略、发布策略、PowerShell 语法和缓存策略检查通过 |
| CI 三架构发行测试并行化 | 已完成 | GitHub Actions `47030326696`：x86/ARM64 构建后并行执行便携版/UI、安装版和 ARM64 Explorer 测试，全部通过 |
| CI 最新正式 Release 构建缓存 | 已完成 | GitHub Actions `47030326696`：从 v0.2.3 Release 在 x64、x86、ARM64 上恢复七类依赖缓存，并执行真实归档与 WinFsp 文件系统测试，全部通过 |
| WinFsp 标准 ODX、缓存一致性与 S3 条件服务器端复制 | 已完成 | GitHub Actions `46930422549`：ARM64 实际驱动、标准 ODX、S3 条件服务器端复制、`afr$` / `afw$` 命名空间及 UNC 复制通过 |
| MTP 批量属性与设备目录性能 | 待测试 | 已加入 2048 项假 WPD COM 测试、2000 项目录属性测试与实际 WinFsp 属性查询测试，等待 Windows 构建及完整回归结果 |
| Windows 实体 MTP/PTP、设备通知与多显示器混合 DPI | 待测试 | 需要带交互桌面、不同 DPI 显示器和真实便携设备的专用 Windows 测试机 |
| Android 实体设备与 Root 管理器 | 待测试 | 需要已授权 Android 实体设备以及 Magisk 或 KernelSU 环境 |
| Microsoft 签名 UNC 过滤驱动实机流程 | 待测试 | 需要安装 Microsoft 签名驱动的专用 Windows 测试机 |
| Authenticode 正式签名流程 | 待测试 | 需要项目正式代码签名证书和专用签名环境 |

## 当前主分支验证

- 当前正在验证 MTP/ADB 大目录枚举、批量属性读取、设备缓存和 WinFsp 属性查询修改。下列已完成结果对应上一轮产品代码。

- 最近一次完成完整回归的产品代码提交：`1a29bd353196d92fcb4bbe193641d86720774512`。
- 完整回归：[GitHub Actions 47030326696](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47030326696)，结果为成功。
- 回归范围包括 Windows 核心、Linux Sanitizer、远程协议、x86/ARM64 架构兼容、三架构发行构建、中英文界面、安装与升级、ARM64 Windows 11 Explorer、UNC 内核集成、发行候选组装，以及 x64/x86/ARM64 的正式 Release 缓存恢复和真实 WinFsp 文件系统操作。
- [本轮发行候选文件](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47030326696/artifacts/15684218549)包含三种架构的安装版与便携版、`SHA256SUMS.txt` 和 `SOURCE_COMMIT.txt`。六个安装版与便携版文件的 SHA-256 校验、三份便携 ZIP 的压缩数据检查均通过，源代码提交记录与本轮测试提交一致。
- 已复查三种架构的中英文确认对话框、挂载列表和远程连接列表截图，并检查浏览、创建、UNC、设备、设置及远程连接页面的默认窗口、820 × 560 紧凑窗口和恢复后的布局。
- UNC 过滤器三架构专项：[46935392351](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/46935392351)，结果为成功。
- ARM64 WinFsp ODX 专项：[46930422549](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/46930422549)，结果为成功。
- Android adbd 托管专项：[46934860713](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/46934860713)，结果为成功。
- 原生 SquashFS 创建器专项：[46934878104](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/46934878104)，结果为成功。

## 最近一次正式发行

- 版本：[v0.2.3](https://github.com/HSOS6Miyabi/WinSquashfs/releases/tag/v0.2.3)
- 源代码提交：`cbdad6a379d13d0fdb42c8c973759e5fd7dec92e`
- 正式发布任务：GitHub Actions [46962660414](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/46962660414) 的 Release 发布任务成功。
- Release 状态：正式版，非草稿，非预发行版；版本标签指向上述源代码提交。
- 用户发行文件共 7 个：x64、x86、ARM64 安装版与便携版，以及 `SHA256SUMS.txt`。
- Release 另含 7 类经过完整性校验的内部构建缓存。GitHub Actions `47030326696` 已在 x64、x86、ARM64 上重新下载这些缓存，并完成真实归档和 WinFsp 文件系统验证。
- 三份便携版 ZIP 的压缩数据检查通过，`SHA256SUMS.txt` 对六个安装版与便携版文件的校验全部通过。

## WinFsp ODX 完整流程验证

- GitHub Actions：[46930422549](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/46930422549)
- 测试架构：Windows ARM64
- 标准 `FSCTL_OFFLOAD_READ` / `FSCTL_OFFLOAD_WRITE`：通过
- 盘符 `CopyFileW`：触发 S3 条件服务器端复制，源文件数据读取次数为 0
- UNC `CopyFileW`：普通复制路径通过，文件内容正确
- `afr$` / `afw$` 分离命名空间、标准 ODX、S3 条件服务器端复制和 UNC 复制：通过
- 当前正式安装包继续使用已签名的 WinFsp 2.2 运行时；ODX 内核扩展在完成 Microsoft 生产驱动签名流程前作为独立源代码扩展和测试实现

## 待测试项目的执行条件

以下四项需要专用实体设备或正式签名环境，状态继续保持“待测试”：

- Windows 实体设备流程需要带交互桌面、真实 MTP/PTP 设备和不同 DPI 显示器的 `archivefs-hardware` 测试机。
- Android 实体设备流程需要 `archivefs-android` 测试机及已授权、已启用 Root 管理器的 Android 设备。
- UNC 过滤驱动流程需要 `archivefs-kernel` 测试机及 Microsoft 签名驱动。
- Authenticode 正式签名流程需要 `archivefs-signing` 测试机及项目正式代码签名证书。
