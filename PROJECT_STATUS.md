# 项目状态台账

最后更新：2026-12-02

本台账以当前实现的实际完整流程测试结果为准。只有通过对应构建、集成测试和运行验证的项目才标记为“已完成”；尚未完成对应完整流程测试的项目统一标记为“待测试”。

| 项目 | 状态 | 当前验证情况 |
| --- | --- | --- |
| Windows 核心归档读取、校验与提取 | 已完成 | GitHub Actions `46911372378` 的 Windows 核心任务通过 |
| SquashFS、DwarFS、EROFS 创建与读取 | 已完成 | GitHub Actions `46911372378` 的实际镜像创建、读取、校验和提取测试通过 |
| WinFsp 盘符挂载 | 已完成 | GitHub Actions `46911372378` 的实际盘符挂载、并发随机读取、只读检查和弹出流程通过 |
| 统一 UNC 命名空间与混合读写权限 | 已完成 | Windows 集成测试已验证同一 WinFsp 命名空间中的只读与可读写连接 |
| WebDAV、S3、FTP、FTPS、SFTP、SCP | 已完成 | GitHub Actions `46911372378` 的协议服务器集成测试通过 |
| 远程缓存、恢复与服务器端复制 | 已完成 | GitHub Actions `46911372378` 的远程文件系统集成测试通过 |
| ADB 协议与 UNC 集成 | 已完成 | 无设备、模拟设备、Unicode、Root 路径、并发读取和嵌套镜像测试通过 |
| WinUI 中英文界面与常规 DPI | 已完成 | GitHub Actions `46911372378` 的 x64、x86、ARM64 中英文交互及截图检查通过 |
| Windows 11 资源管理器一级菜单 | 已完成 | GitHub Actions `46911372378` 的 ARM64 实际一级菜单点击、应用程序启动、挂载和文件读取通过 |
| NSIS 安装、升级、卸载与发行包 | 待测试 | v0.2.1 已通过；版本号已准备更新为 v0.2.2，需完成本次正式发行流程测试 |
| UNC 内核组件 | 已完成 | GitHub Actions `46911372378` 的托管 ARM64 内核集成测试通过 |
| Linux Sanitizer 与模糊测试 | 已完成 | GitHub Actions `46911372378` 的 Linux Sanitizer 与模糊测试任务通过 |
| CI 长期原生依赖缓存 | 待测试 | 已实现独立预发行依赖包及 SHA-256 校验恢复；需验证真实依赖包的生成、上传及缓存缺失时的恢复 |
| CI 开发快速验证与依赖缓存 | 待测试 | 已开始拆分普通 main 快速验证与正式发布完整流程，并改为按依赖版本复用 WinFsp、原生解码器等缓存；需完成一次完整发布流程和一次普通 main 快速流程后确认 |
| WinFsp 标准 ODX、缓存一致性与 S3 条件服务器端复制 | 已完成 | GitHub Actions `46899279386`：ARM64 实际驱动、标准 ODX 控制、盘符 CopyFileW ODX、S3 条件服务器端复制及 UNC 普通复制均通过 |
| Windows 实体 MTP/PTP、设备通知与多显示器混合 DPI | 待测试 | 需要带交互桌面、不同 DPI 显示器和真实便携设备的专用 Windows 测试机 |
| Android 实体设备与 Root 管理器 | 待测试 | 需要已授权 Android 实体设备以及 Magisk 或 KernelSU 环境 |
| Microsoft 签名 UNC 过滤驱动实机流程 | 待测试 | 需要安装 Microsoft 签名驱动的专用 Windows 测试机 |
| Authenticode 正式签名流程 | 待测试 | 需要项目正式代码签名证书和专用签名环境 |

## 当前主分支验证

- 已验证源代码提交：`6dde0bbdd53f221b0340d7d26e95d1a125516d34`
- GitHub Actions：`46911372378`
- 结果：14 个构建、集成、安装及发行候选任务通过；正式发布任务因本次运行未请求发布而跳过
- x86 远程连接界面的 S3 协议选择：通过
- ARM64 Windows 11 一级菜单的实际点击、应用程序启动、挂载及文件读取：通过
- 发行候选文件：x64、x86、ARM64 安装版和便携版及 SHA-256 校验文件已成功组装
- 本次发布准备：版本号更新为 v0.2.2；正式发行流程完成前，发行包项目保持“待测试”
- CI 性能优化：实现完成前保持“待测试”；普通开发提交将仅执行快速 Windows 核心与 WinUI 编译检查，发布提交和显式完整验证继续执行全部发行测试

## 最近一次正式发行验证

- 版本：v0.2.1
- 源代码提交：`eb27c1a8228fd20bb8174fa0cc8aa09b8c137d1f`
- GitHub Actions：`46890323101`
- 结果：15 个任务全部通过，7 个发行文件已发布

## WinFsp ODX 完整流程验证

- GitHub Actions：`46899279386`
- 测试架构：Windows ARM64
- 标准 `FSCTL_OFFLOAD_READ` / `FSCTL_OFFLOAD_WRITE`：通过
- 盘符 `CopyFileW`：触发 S3 条件服务器端复制，源文件数据读取次数为 0
- UNC `CopyFileW`：普通复制路径通过，文件内容正确
- 混合只读与可读写配置：通过
- 当前正式安装包继续使用已签名的 WinFsp 2.2 运行时；ODX 内核扩展在完成 Microsoft 生产驱动签名流程前仅作为独立源代码扩展和测试实现

## 待测试项目的执行条件

以上四项待测试工作均已有专用工作流。完成状态需要以对应专用环境的实际运行结果为准：

- Windows 实体设备流程需要带交互桌面、真实 MTP/PTP 设备和不同 DPI 显示器的 `archivefs-hardware` 测试机。
- Android 实体设备流程需要 `archivefs-android` 测试机及已授权、已启用 Root 管理器的 Android 设备。
- UNC 过滤驱动流程需要 `archivefs-kernel` 测试机及 Microsoft 签名驱动。
- Authenticode 正式签名流程需要 `archivefs-signing` 测试机及项目正式代码签名证书。
