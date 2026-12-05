# 项目状态台账

最后更新：2026-12-05

本台账以当前实现的实际完整流程测试结果为准。只有通过对应构建、集成测试和运行验证的项目才标记为“已完成”；尚未完成对应完整流程测试的项目统一标记为“待测试”。

| 项目 | 状态 | 当前验证情况 |
| --- | --- | --- |
| Windows 核心归档读取、校验与提取 | 已完成 | GitHub Actions `47474688890`：Windows 核心单元测试、真实归档读取、校验、提取和异常归档测试通过 |
| SquashFS、DwarFS、EROFS 创建与读取 | 已完成 | GitHub Actions `47474688890` 的三格式实际镜像创建、读取、随机访问、提取和挂载测试通过；原生 SquashFS 创建器专项 `46934878104` 通过 |
| WinFsp 盘符挂载 | 已完成 | GitHub Actions `47474688890`：实际盘符挂载、并发随机读取、只读检查和弹出流程通过；三架构设备属性查询与归档内容访问测试通过 |
| 按卷类型拆分的 `afr$` / `afw$` UNC 命名空间 | 已完成 | GitHub Actions `47474688890`：只读与可写投影、UNC 访问、设备目录枚举及实际 WinFsp 操作通过；ODX 专项 `47387185579` 通过 |
| WebDAV、S3、FTP、FTPS、SFTP、SCP | 已完成 | GitHub Actions `47474688890`：六种协议服务器测试、Windows 挂载和三架构中英文远程连接界面自动测试通过；S3 严格 Path-style、区域留空的 SigV4 兼容签名、可配置 Multipart Upload 与详细授权错误测试通过 |
| 远程缓存、恢复与服务器端复制 | 已完成 | GitHub Actions `47474688890`：缓存策略、恢复、冲突处理、S3 Multipart Upload 和资源管理器服务器端复制通过；ODX/S3 条件服务器端复制专项 `47387185579` 通过 |
| ADB 协议与 UNC 集成 | 已完成 | GitHub Actions `47474688890`：ADB/Root UNC、Unicode、并发读取和嵌套镜像测试通过；Android adbd 模拟器专项 `47042996204` 的批量属性读取、2,000 项目录枚举和长路径测试通过 |
| WinUI 中英文界面与常规 DPI | 已完成 | GitHub Actions `47474688890`：x64、x86、ARM64 中英文启动尺寸、工作区居中、响应式双栏、S3 凭据名称、归档及远程连接交互测试通过；托管桌面 DPI 为 96 |
| Windows 11 资源管理器一级菜单 | 待测试 | GitHub Actions `47474688890` 的实际菜单、挂载和卸载测试通过；v0.2.5 发行流程 `47478544537` 尚需通过 ARM64 桌面交互回归 |
| NSIS 安装、升级、卸载与发行包 | 已完成 | GitHub Actions `47474688890`：三架构安装、实际挂载、运行中重新安装、锁定 DLL 更新、卸载、旧版本升级和发行候选文件组装通过 |
| UNC 内核组件 | 已完成 | GitHub Actions `47474688890` 的托管 ARM64 内核集成通过；专项 `46935392351` 覆盖 x64、x86、ARM64 三架构驱动构建和别名解析 |
| Linux Sanitizer 与模糊测试 | 已完成 | GitHub Actions `47474688890`：AddressSanitizer/UndefinedBehaviorSanitizer、并发 I/O 重复测试和模糊测试通过 |
| CI 开发快速验证 | 已完成 | 快速验证 `46924104001` 已通过；`47474688890` 的调度策略、发布策略、PowerShell 语法和缓存策略检查通过 |
| CI 三架构发行测试并行化 | 已完成 | GitHub Actions `47474688890`：x86/ARM64 构建后并行执行便携版/UI、安装版和 ARM64 Explorer 测试，全部通过 |
| CI 最新正式 Release 构建缓存 | 已完成 | GitHub Actions `47474688890`：三架构从正式 Release 恢复原生工具、解码器及构建依赖，并通过真实归档和 WinFsp 文件系统测试 |
| WinFsp 标准 ODX、缓存一致性与 S3 条件服务器端复制 | 已完成 | GitHub Actions `47478544462`：ARM64 实际测试驱动、标准 ODX 控制、盘符 CopyFileW 服务器端复制、UNC 普通复制与访问权限检查通过 |
| MTP 批量属性与设备目录性能 | 已完成 | GitHub Actions `47474688890`：三架构 WPD COM 模拟测试、2,000 项设备目录属性测试和实际 WinFsp 挂载测试通过；覆盖分批属性合并、不完整属性补读、明确属性错误、持续进展、超时取消与原始文件访问 |
| Windows 实体 MTP/PTP、设备通知与多显示器混合 DPI | 待测试 | 需要带交互桌面、不同 DPI 显示器和真实便携设备的专用 Windows 测试机 |
| Android 实体设备与 Root 管理器 | 待测试 | 需要已授权 Android 实体设备以及 Magisk 或 KernelSU 环境 |
| Microsoft 签名 UNC 过滤驱动实机流程 | 待测试 | 需要安装 Microsoft 签名驱动的专用 Windows 测试机 |
| Authenticode 正式签名流程 | 待测试 | 需要项目正式代码签名证书和专用签名环境 |
| WinFsp ODX 三架构无诊断代码构建 | 待测试 | 专项流程 `47496608688`：x64、ARM64 构建及 PE 检查通过，ARM64 实际测试驱动通过；x86 构建待验证 |
| WinFsp ODX 生产驱动签名及发行 | 待测试 | 需要 Microsoft 生产驱动签名、兼容性验证及正式驱动包安装测试；现有 ARM64 流程使用独立测试驱动 |
| v0.2.5 正式发行 | 待测试 | 需通过 ARM64 资源管理器交互回归，并确认正式 Release、标签与发行文件完整性 |

## 当前主分支验证

- 最近一次完成完整产品回归的提交：`d51652262e2a9648064db4bbf0a755b4ed399b71`。
- 完整回归：[GitHub Actions 47474688890](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47474688890)，24 个任务通过，正式发布任务按配置跳过。
- 三架构均通过 Windows 核心、真实归档读取及创建、WinFsp 挂载、远程协议集成、Linux Sanitizer、安装和升级、Windows 11 Explorer、UNC 内核集成及依赖缓存恢复测试。
- 主窗口首选尺寸为 1440 × 940 DIP，按显示器 DPI 换算并限制在工作区内。测试桌面的工作区为 1600 × 852 像素（96 DPI），三架构中英文启动窗口尺寸均为 1440 × 852 像素。初始窗口尺寸、居中、实际内容宽度、页面标题和响应式双栏排列均通过自动测试。
- 远程连接编辑页采用等宽双栏，窄窗口采用纵向布局。S3 的连接名称与协议、存储桶与签名区域、分块上传阈值与首选分块大小均经过布局检查；简体中文凭据名称为“访问密钥 ID”和“秘密访问密钥”。
- 三架构中英文界面回归包括归档浏览、创建、挂载、UNC、设备、设置和远程连接页面，以及常规、紧凑、窄窗口和宽窗口布局。运行截图：[x64](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47474688890/artifacts/15914286823)、[x86](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47474688890/artifacts/15913817994)、[ARM64](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47474688890/artifacts/15913119429)。
- 三架构均通过运行中重新安装及卸载回归：关闭已安装程序、UNC 后台进程和挂载卷，处理占用中的资源管理器扩展 DLL，保留内容相同的运行库 DLL。旧版本 v0.1.4、v0.2.2 的升级测试通过。独立安装专项：[GitHub Actions 47392127545](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47392127545)。
- [发行候选文件](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47474688890/artifacts/15913833989)包含三架构安装版、便携版、`SHA256SUMS.txt` 和 `SOURCE_COMMIT.txt`；发行候选文件组装与检查任务通过。
- UNC 过滤器三架构专项：[46935392351](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/46935392351)，结果为成功。
- ARM64 WinFsp ODX 专项：[47387185579](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47387185579)，结果为成功；测试提交为 `afa2624f418fad18b68451bbf8392e7a6ee49a0f`。
- Android adbd 模拟器专项：[47042996204](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47042996204)，结果为成功。
- 原生 SquashFS 创建器专项：[46934878104](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/46934878104)，结果为成功。

## 设备目录与属性读取性能

设备层测试使用模拟设备，MTP 测试使用模拟 WPD COM 接口；WinFsp 测试在 Windows 上实际挂载文件系统。以下数据均来自产品提交 `64f6f38f55a2b4a7a1244a22d5ee4647cd4f747e` 的 [x64](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47042996230/job/144035848069)、[x86](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47042996230/job/144035848237) 和 [ARM64](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47042996230/job/144035848183) 核心测试日志；三个架构均通过全部 19 项测试。

| 测试项目 | x64 | x86 | ARM64 | 调用计数或结果 |
| --- | ---: | ---: | ---: | --- |
| 完成目录枚举后查询 2,000 个条目的属性 | 9 ms | 12 ms | 9 ms | `stat`、`read`、`decode` 调用次数均为 0 |
| MTP 2,048 项目录属性读取 | 73 ms | 294 ms | 130 ms | 5 次 `Next`、1 次批量请求、0 次逐项 `GetValues` |
| WinFsp 设备属性与内容访问完整测试 | 0.03 s | 0.03 s | 0.04 s | 32 项归档属性、属性句柄和安全信息查询均未读取设备文件或解码归档；目录内容与原始文件访问通过 |

MTP 测试还确认：批量请求失败时保留 8 个完整对象，仅补读 2 个缺失对象；只收到 ID、类型和大小的对象通过 1 次 `GetValues` 补齐文件名、修改日期和 `revision`；全部 7 个属性均已返回且可选属性明确为 `VT_ERROR` 时保留备用名称，不再逐项读取。持续 12 秒返回数据的批量请求正常完成，停滞请求取消后仍保留完整结果，后续目录在重试间隔内直接读取属性。

Android 数据来自[模拟器中的真实 adbd 测试](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47042996204)：

| 测试项目 | 耗时 | 结果 |
| --- | ---: | --- |
| LIS2 枚举 2,000 个文件（路径 69 字节） | 71.7247 ms | 通过 |
| shell 模式枚举 2,000 个文件（路径 1,136 字节） | 3,656.49 ms | 通过 |

## 最近一次正式发行

- 版本：[v0.2.4](https://github.com/HSOS6Miyabi/WinSquashfs/releases/tag/v0.2.4)。
- 源代码提交：`c2b0b56672c04b7e21495f2d7155fdc492d75c5f`。
- 正式发布时间：2026-12-03 07:17:38 UTC。
- Release 为正式版，版本标签指向上述源代码提交。
- 七个用户发行文件已上传，分别为 x64、x86、ARM64 安装版与便携版，以及 `SHA256SUMS.txt`。GitHub API 返回的文件 SHA-256 摘要均有效。
- Release 同时包含七类内部构建缓存；三架构最新完整回归已通过依赖恢复、真实归档及 WinFsp 文件系统测试。
- v0.2.5：待正式发行测试；当前发行流程 [47496341894](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47496341894)。

## WinFsp ODX 完整流程验证

- GitHub Actions：[47478544462](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47478544462)
- 测试提交：`c640aefc3fcce335bb33f24e42d5a1f48cde05b3`。
- 测试架构：Windows ARM64
- 标准 `FSCTL_OFFLOAD_READ` / `FSCTL_OFFLOAD_WRITE`：通过
- 盘符 `CopyFileW`：触发 S3 条件服务器端复制，源文件数据读取次数为 0
- UNC `CopyFileW`：普通复制路径通过，文件内容正确
- `afr$` / `afw$` 分离命名空间、标准 ODX、S3 条件服务器端复制和 UNC 复制：通过
- 当前正式安装包继续使用已签名的 WinFsp 2.2 运行时；ODX 内核扩展在完成 Microsoft 生产驱动签名流程前作为独立源代码扩展和测试实现

## ODX 三架构构建

- 专项流程：[47496608688](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47496608688)，测试提交 `aee0433bf0e87c37a5449dfeb1cf662d08041f35`。
- x64、ARM64 无测试诊断代码的驱动构建及 PE 架构检查通过，ARM64 实际测试驱动的 ODX 控制和复制集成通过。
- x86 构建待验证；三个架构均仍需完成正式驱动签名及生产环境验证。

## 待测试项目的执行条件

以下五项需要专用实体设备或正式签名环境，状态保持“待测试”：

- Windows 实体设备流程需要带交互桌面、真实 MTP/PTP 设备和不同 DPI 显示器的 `archivefs-hardware` 测试机。
- Android 实体设备流程需要 `archivefs-android` 测试机及已授权、已启用 Root 管理器的 Android 设备。
- UNC 过滤驱动流程需要 `archivefs-kernel` 测试机及 Microsoft 签名驱动。
- Authenticode 正式签名流程需要 `archivefs-signing` 测试机及项目正式代码签名证书。
- ODX 生产驱动需要 Microsoft 生产驱动签名、兼容性验证及实际安装与卸载测试。
