# 项目状态台账

最后更新：2026-12-05

本台账以当前实现的实际完整流程测试结果为准。只有通过对应构建、集成测试和运行验证的项目才标记为“已完成”；尚未完成对应完整流程测试的项目统一标记为“待测试”。

| 项目 | 状态 | 当前验证情况 |
| --- | --- | --- |
| Windows 核心归档读取、校验与提取 | 已完成 | GitHub Actions `47050606540`：Windows 核心单元测试、真实归档读取、校验、提取和异常归档测试通过 |
| SquashFS、DwarFS、EROFS 创建与读取 | 已完成 | GitHub Actions `47050606540` 的三格式实际镜像创建、读取、随机访问、提取和挂载测试通过；原生 SquashFS 创建器专项 `46934878104` 通过 |
| WinFsp 盘符挂载 | 已完成 | GitHub Actions `47050606540`：实际盘符挂载、并发随机读取、只读检查和弹出流程通过；三架构设备属性查询与归档内容访问测试通过 |
| 按卷类型拆分的 `afr$` / `afw$` UNC 命名空间 | 已完成 | GitHub Actions `47050606540`：只读与可写投影、UNC 访问、设备目录枚举及实际 WinFsp 操作通过；ODX 专项 `47050606595` 通过 |
| WebDAV、S3、FTP、FTPS、SFTP、SCP | 已完成 | GitHub Actions `47050606540`：六种协议服务器测试、Windows 挂载和三架构中英文远程连接界面自动测试通过；S3 严格 Path-style、区域留空的 SigV4 兼容签名、可配置 Multipart Upload 与详细授权错误测试通过 |
| 远程缓存、恢复与服务器端复制 | 已完成 | GitHub Actions `47050606540`：缓存策略、恢复、冲突处理、S3 Multipart Upload 和资源管理器服务器端复制通过；ODX/S3 条件服务器端复制专项 `47050606595` 通过 |
| ADB 协议与 UNC 集成 | 已完成 | GitHub Actions `47050606540`：ADB/Root UNC、Unicode、并发读取和嵌套镜像测试通过；Android adbd 模拟器专项 `47042996204` 的批量属性读取、2,000 项目录枚举和长路径测试通过 |
| WinUI 中英文界面与常规 DPI | 待测试 | 启动窗口按当前显示器 DPI 与工作区计算尺寸；中英文测试在保持初始窗口尺寸的情况下检查各页面的标题和双栏布局，并生成截图。此前三架构界面回归 `47413789289` 通过 |
| Windows 11 资源管理器一级菜单 | 已完成 | GitHub Actions `47050606540`：ARM64 Windows 11 原生一级菜单、实际挂载、读取和卸载测试通过 |
| NSIS 安装、升级、卸载与发行包 | 待测试 | `47391411352` 三架构首次安装、实际挂载、读取和弹出、UNC 生命周期测试均通过；当前覆盖安装和卸载复验见 `47392127545` |
| UNC 内核组件 | 已完成 | GitHub Actions `47050606540` 的托管 ARM64 内核集成通过；专项 `46935392351` 覆盖 x64、x86、ARM64 三架构驱动构建和别名解析 |
| Linux Sanitizer 与模糊测试 | 已完成 | GitHub Actions `47050606540`：AddressSanitizer/UndefinedBehaviorSanitizer、并发 I/O 重复测试和模糊测试通过 |
| CI 开发快速验证 | 已完成 | 快速验证 `46924104001` 已通过；`47050606540` 的调度策略、发布策略、PowerShell 语法和缓存策略检查通过 |
| CI 三架构发行测试并行化 | 已完成 | GitHub Actions `47050606540`：x86/ARM64 构建后并行执行便携版/UI、安装版和 ARM64 Explorer 测试，全部通过 |
| CI 最新正式 Release 构建缓存 | 已完成 | GitHub Actions `47050606540`：从 v0.2.3 Release 在 x64、x86、ARM64 上恢复七类依赖缓存，并执行真实归档与 WinFsp 文件系统测试，全部通过 |
| WinFsp 标准 ODX、缓存一致性与 S3 条件服务器端复制 | 已完成 | GitHub Actions `47050606595`：ARM64 实际驱动、标准 ODX、S3 条件服务器端复制、`afr$` / `afw$` 命名空间及 UNC 复制通过；本次产品提交中的对应实现与该专项测试提交一致 |
| MTP 批量属性与设备目录性能 | 已完成 | GitHub Actions `47050606540`：三架构 WPD COM 模拟测试、2,000 项设备目录属性测试和实际 WinFsp 挂载测试通过；覆盖分批属性合并、不完整属性补读、明确属性错误、持续进展、超时取消与原始文件访问 |
| Windows 实体 MTP/PTP、设备通知与多显示器混合 DPI | 待测试 | 需要带交互桌面、不同 DPI 显示器和真实便携设备的专用 Windows 测试机 |
| Android 实体设备与 Root 管理器 | 待测试 | 需要已授权 Android 实体设备以及 Magisk 或 KernelSU 环境 |
| Microsoft 签名 UNC 过滤驱动实机流程 | 待测试 | 需要安装 Microsoft 签名驱动的专用 Windows 测试机 |
| Authenticode 正式签名流程 | 待测试 | 需要项目正式代码签名证书和专用签名环境 |

## 当前主分支验证

- 主窗口的首选尺寸为 1440 × 940 个逻辑像素（DIP），按当前显示器 DPI 换算为物理像素，宽度和高度分别限制在工作区内，并在工作区居中。屏幕宽度充足时默认采用双栏布局，窄窗口保留纵向排列。启动尺寸计算的 C++ 编译期断言覆盖常见缩放比例和小尺寸工作区。中英文启动窗口截图及三架构交互测试状态为待测试。
- 启动窗口截图文件名以 `native-en-US-startup-` 或 `native-zh-CN-startup-` 开头。截图前保留窗口位置和尺寸，检查显示器工作区、DPI、实际内容宽度、页面标题和双栏排列。
- 远程连接编辑页面的两栏等宽排列，在常规桌面尺寸下，连接名称与协议、S3 存储桶与签名区域、分块上传阈值与首选分块大小分别并排显示；较窄的区域自动改为纵向排列。简体中文 S3 凭据字段使用“访问密钥 ID”和“秘密访问密钥”，并在启动测试中检查实际控件名称。
- 启动尺寸专项：[GitHub Actions 47473492832](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47473492832)，产品提交 `cb31bca7a9f0c98c7a70bb748247b1d9680b44c6` 的 x64 中英文远程连接与归档交互测试通过。实际工作区为 1600 × 852 像素（96 DPI），初始窗口为 1440 × 852 像素；已检查九个简体中文启动界面截图。
- 当前三架构验证：[GitHub Actions 47474688890](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47474688890)，产品提交 `d51652262e2a9648064db4bbf0a755b4ed399b71`，状态为待测试。

- 当前安装、升级与卸载专项尚待完成：[三架构安装验证](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47392127545)使用 #433 已构建的程序及主分支安装脚本 `d0b29b5c855c0b9da79e586b1edc952cb1cf89c4`。
- 最近一次完成三架构界面回归：[GitHub Actions #433](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47387185400)，产品提交 `afa2624f418fad18b68451bbf8392e7a6ee49a0f`。三架构中英文归档和远程连接界面交互测试全部通过。实际界面截图：[x64](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47387185400/artifacts/15868749114)、[x86](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47387185400/artifacts/15870472026)、[ARM64](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47387185400/artifacts/15871030542)。检查包括常规窗口、820 × 560 紧凑窗口、640 × 760 窄窗口及 1600 × 850 宽窗口，三架构共生成 332 张截图。托管测试桌面为 96 DPI；实体设备及混合 DPI 需要专用测试环境。
- 以下完整回归结果对应此前已测试的产品提交。

- 已完成完整回归的产品代码提交：`41f099eea7a4d148dacf9fd9142d5519effabc09`。
- 完整回归：[GitHub Actions #362 / 47050606540](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47050606540)，结果为成功。
- 回归范围包括 Windows 核心、Linux Sanitizer、远程协议、严格 Path-style S3 与授权错误诊断、可配置 Multipart Upload、x86/ARM64 架构兼容、三架构中英文界面自动测试、安装与升级、ARM64 Windows 11 Explorer、UNC 内核集成、发行候选组装，以及 x64/x86/ARM64 的正式 Release 缓存恢复和真实 WinFsp 文件系统操作。
- [发行候选文件](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47050606540/artifacts/15693770800)包含三种架构的安装版与便携版、`SHA256SUMS.txt` 和 `SOURCE_COMMIT.txt`；发行候选组装测试通过，`SOURCE_COMMIT.txt` 与本轮测试提交一致。
- 界面手工截图检查对应 [GitHub Actions #349 / 47030326696](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47030326696)。检查包括三架构中英文确认对话框、挂载列表、远程连接列表，以及浏览、创建、UNC、设备、设置和远程连接页面的默认窗口、820 × 560 紧凑窗口和恢复后的布局。
- UNC 过滤器三架构专项：[46935392351](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/46935392351)，结果为成功。
- ARM64 WinFsp ODX 专项：[47050606595](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47050606595)，结果为成功；测试提交为 `41f099eea7a4d148dacf9fd9142d5519effabc09`。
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

- 版本：[v0.2.3](https://github.com/HSOS6Miyabi/WinSquashfs/releases/tag/v0.2.3)
- 源代码提交：`cbdad6a379d13d0fdb42c8c973759e5fd7dec92e`
- 正式发布任务：GitHub Actions [46962660414](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/46962660414) 的 Release 发布任务成功。
- Release 状态：正式版，非草稿，非预发行版；版本标签指向上述源代码提交。
- 用户发行文件共 7 个：x64、x86、ARM64 安装版与便携版，以及 `SHA256SUMS.txt`。
- Release 另含 7 类经过完整性校验的内部构建缓存。GitHub Actions `47050606540` 已在 x64、x86、ARM64 上重新下载这些缓存，并完成真实归档和 WinFsp 文件系统验证。
- 三份便携版 ZIP 的压缩数据检查通过，`SHA256SUMS.txt` 对六个安装版与便携版文件的校验全部通过。

## WinFsp ODX 完整流程验证

- GitHub Actions：[47050606595](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47050606595)
- 测试提交：`41f099eea7a4d148dacf9fd9142d5519effabc09`。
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
