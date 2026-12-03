# WinArchiveFSPro

简体中文 | [English](README.md)

WinArchiveFSPro 是一款面向 Windows 的原生存档、文件系统镜像与远程文件系统管理器。程序可以浏览、创建、校验、提取和挂载受支持的存档与文件系统镜像，也可以通过 WinFsp 访问已配置的远程存储。

## 主要功能

- WinUI 3 中英文界面，支持文件预览、递归搜索、最近打开记录、外观切换、拖放及多文件选择。启动窗口以 1360 × 900 为目标尺寸，并根据 Windows 可用工作区自动调整。
- 八档压缩预设、各格式的高级压缩选项、批量创建及提取。
- 通过 WinFsp 原生接口挂载只读存档与文件系统镜像，同时提供可写或只读的远程文件系统访问。
- 支持 WebDAV、S3、FTP、FTPS、SFTP 和 SCP，可为每个连接分别配置身份验证、缓存、恢复和服务器端复制。
- 支持第三方 S3 兼容服务，可选择路径形式或虚拟主机形式的地址，签名区域可以留空，并显示详细的授权错误信息；S3 原生 Multipart Upload 参数也可以单独配置。
- 支持并发随机读取、共享镜像缓存，以及可配置的单镜像缓存和解压数据缓存总容量。
- 提供资源管理器打开、编辑、弹出、多选创建存档和远程服务器端复制命令。

| 格式 | 读取模块 | 创建工具 |
| --- | --- | --- |
| SquashFS | libsquashfs，并行读取上下文 | mksquashfs（x64）、tar2sqfs（x86/ARM64） |
| DwarFS | 官方 C++ DwarFS 0.15.10 | mkdwarfs |
| EROFS | liberofs，单设备原始镜像 | mkfs.erofs |

挂载后的卷会呈现普通文件和目录；符号链接与特殊文件会在浏览器中显示其类型。遇到 Windows 不支持的名称时，程序会生成可在 Windows 中使用的兼容名称。极限压缩模式使用各格式的高压缩率设置。

### 通用存档格式

支持 ZIP（含 ZIP64）、7z、RAR、TAR、CPIO、CAB、ISO9660、AR 和 LHA 的浏览、随机读取、提取、盘符挂载与 UNC 访问。TAR 支持 gzip、bzip2、xz、Zstandard、LZ4、LZMA、lzip 及 Unix compress 外层压缩；独立压缩流显示为一个文件。

普通 TAR 顺序解析元数据并记录数据偏移量，稀疏文件按数据区间读取。TAR.GZ 在内存中保存有限数量的解压状态检查点，支持串联 GZIP 成员，并能从接近目标位置的检查点继续解压。检查点与解压数据分页缓存共用配置的镜像缓存容量。TAR.XZ 利用 XZ 自带的块索引直接定位独立压缩块，小块使用有限容量的缓存，大块采用流式解压。采用可定位帧格式的 TAR.ZST 根据文件末尾的帧索引直接访问独立压缩帧，并校验存档中提供的帧校验和。其他压缩 TAR 和固实压缩存档通过复用解压状态及分页缓存提高重复读取效率，反向读取未缓存的数据时可能需要重新解码。读取过程不生成本地解压文件或中间 TAR 文件。

创建功能适用于 SquashFS、DwarFS 和 EROFS。读取功能支持带密码的 ZIP（包括 AES 加密）、`.7z.001`、`.zip.001` 等按字节分割的编号分卷，以及采用 2048 字节逻辑块的 UDF 光盘镜像。在图形界面打开、挂载加密存档，或通过 UNC 访问加密存档时，程序会自动请求密码。输入错误后可在同一对话框中重试。默认在 Windows 凭据管理器中保存当前登录会话的密码，勾选“注销后仍记住密码”可长期保存。“存档密码”菜单可删除已保存的密码。CLI 支持通过 `--password-stdin` 输入密码，使用 `password-session` 保存会话凭据，使用 `password-save` 长期保存凭据，使用 `password-forget` 删除凭据。密码校验检查加密文件头或体积最小的加密成员，完整存档校验仍可单独执行。批量提取遇到加密存档时会请求密码，解锁后从该存档继续。可通过 `WinArchiveFSPro.exe --batch-extract OUTPUT_DIRECTORY IMAGE...` 从命令行启动批量提取。CLI 使用 `--password-stdin mount IMAGE` 时，密码仅在该次挂载的进程内存中保留。编号分卷须位于同一目录，编号连续且文件完整。Windows 版可通过独立安装的同架构 7-Zip（建议 26.00）读取加密 7z/RAR 及采用专用跨卷格式的 ZIP/RAR。程序自动查找标准安装目录，也可通过环境变量 `ARCHIVEFS_7ZIP_DLL` 指定 DLL 的绝对路径。解压使用原生内存流接口；随机读取较大的固实压缩成员时可能需要重复解码。UDF 分区映射的支持范围与内置 libudfread 一致。安装程序添加资源管理器专用命令，并保留常见存档格式原有的默认应用。

## 安装

支持 Windows 10 1809 及更新版本，提供 x64、x86 和 ARM64 原生版本。请根据操作系统的架构选择安装包。挂载及 UNC 访问需要 WinFsp 2.2.26323 或兼容的更新 2.x 版本。安装程序可安装或升级 WinFsp，便携版的 prerequisites 目录包含驱动安装包。无需安装 .NET。

[版本下载](https://github.com/HSOS6Miyabi/WinSquashfs/releases) · [构建记录](https://github.com/HSOS6Miyabi/WinSquashfs/actions) · [项目状态台账](PROJECT_STATUS.md) · [持续集成与实体设备验证](docs/CI.md)

## UNC 访问

启动独立 UNC 后台进程后，可通过以下路径访问镜像：

    \\afr$\C\images\linux.squashfs\etc\os-release
    \\afr$\C\images\linux.squashfs
    \\afr$\path\archive.dwarfs
    \\afr$\UNC\NAS\backup\archive.erofs

只读命名空间 `\\afr$` 提供已启用的盘符映射、自定义目录和网络共享入口，并自动检测新增的本地及映射盘符。双击网络镜像，或执行 `archivefs unc-alias IMAGE`，即可使用 `\\afr.NAS.localhost\backup` 形式的主机及共享名称；首次访问其他主机或共享时可使用 `\\afr$\UNC` 通用入口。程序使用当前进程的 Windows 访问令牌和网络凭据。对于显式路径，程序根据文件内容识别格式。本地临时访问优先使用机会锁，其他源采用短时读取句柄及文件身份检查。源镜像发生变更后，相应缓存失效。显式盘符挂载期间会保护源镜像，弹出后解除保护。自 v0.2.3 起，程序停用原有的 `\\$sfs`、`\\sfs$` 和 `\\sfs.localhost` 入口；已有快捷方式和脚本应改用对应的 `\\afr$` 或 `\\afw$` 路径。后台进程可独立运行并设置为登录时启动，也可通过通知区域图标打开主窗口或停止 UNC 访问。

## 命令行与构建

执行 archivefs --help 查看命令，使用 --lang zh-CN 输出简体中文。构建及测试方法见[原生核心文档](native/cpp/README.md)。

本项目采用 GPL-3.0-only 许可证，依赖组件许可证见 [THIRD-PARTY.md](THIRD-PARTY.md)。


### 便携设备与 Android 文件访问

启动 UNC 后台程序后，可直接使用以下目录：

- `\\afr$\mtp`：枚举 Windows Portable Devices（MTP/PTP）设备。
- `\\afr$\adb`：枚举已连接至本地 ADB Server 的 Android 设备。
- `\\afr$\adb.r`：使用设备已授权的 su 权限访问 Android 文件。

在设备管理页面可启用或关闭各目录、指定 ADB 端口、刷新设备列表并打开资源管理器。ADB 客户端直接连接现有服务（默认 127.0.0.1:5037），不会启动或重启服务。支持 UTF-8 文件名、64 位文件大小和偏移量。Root 模式需要设备已有可用的 su，并完成设备上的授权。设备目录为只读。

慢速镜像打开时，后台程序显示 Windows 进度通知；百分比表示成功读取的最远文件偏移量相对于镜像大小的比例。程序可以通过外层镜像直接打开内层 SquashFS、DwarFS 和 EROFS 镜像，无需解压到本地临时文件。

挂载镜像时，符号链接在镜像内部解析，包括 POSIX 绝对路径。无有效目标的链接及特殊文件仍在目录中显示，但不能读取其数据流。可通过 `archivefs readlink IMAGE ENTRY` 查看符号链接目标。


### 远程连接

在“远程连接”页面选择“新建连接”，可以配置服务器地址、身份验证、缓存策略以及各协议专用参数，并在保存前测试目录访问。已保存连接会显示 UNC 路径、连接参数、缓存与恢复操作，以及可用的服务器端复制操作。编辑页面会提示未保存的修改，并拒绝同一协议下的重复连接名。如果仍有属于该连接的可恢复待上传数据，程序会阻止删除连接或修改连接身份信息。

可写连接位于 `\\afw$\协议\连接名`，只读连接位于 `\\afr$\协议\连接名`。两类连接分别汇总到 `\\afw$\root` 和 `\\afr$\root`。

    \\afw$\dav
    \\afw$\s3
    \\afw$\ftp
    \\afw$\ftps
    \\afw$\sftp
    \\afw$\scp

#### S3 兼容存储

S3 连接既可用于 AWS S3，也可用于第三方 S3 兼容服务。连接编辑页面会直接显示影响请求签名、URL 形式和大对象上传的参数。

| 设置 | 说明 |
| --- | --- |
| 服务器地址 | HTTP 或 HTTPS 服务地址。存储桶名称单独填写，不要附加在服务器地址中。 |
| 存储桶 | 必填的 S3 存储桶名称。 |
| 对象前缀 | 可选的存储桶内路径。程序会统一处理首尾斜杠。 |
| S3 地址形式 | **路径形式**使用 `endpoint/bucket/key`，并作为第三方兼容服务的默认选择；**虚拟主机形式**使用 `bucket.endpoint/key`。 |
| 签名区域 | 可选。服务端没有区域设置时直接留空。留空后使用 `us-east-1` 作为 SigV4 兼容签名范围。 |
| Access Key ID / Secret Access Key | SigV4 签名凭据。服务端使用临时凭据时还可以填写会话令牌。 |
| 分块上传阈值 | 对象达到该大小后使用 S3 原生 Multipart Upload。默认 64 MiB，可设置为 5–5120 MiB。 |
| 首选分块大小 | 每个上传 Part 的首选大小。默认 16 MiB，可设置为 5–5120 MiB。对象过大时，程序会自动增大 Part，以满足 S3 最多 10,000 个 Part 的限制。 |

路径形式的存储桶列目录请求使用标准的 `endpoint/bucket?list-type=2...` URL。S3 读取使用 HTTP Range。小于分块上传阈值的对象使用普通 PUT；达到阈值后，程序依次执行 `CreateMultipartUpload`、编号 Part 上传和 `CompleteMultipartUpload`。如果已经创建 Multipart Upload，而后续步骤失败，程序会执行 `AbortMultipartUpload`。较大的服务器端复制或需要独占写入条件的复制会在需要时使用 S3 分块复制协议。

S3 服务返回授权错误时，连接测试会保留服务端提供的详细信息，包括 `AccessDenied`、`SignatureDoesNotMatch`、错误消息以及服务端报告的存储桶区域。第三方服务没有区域设置时，应将“签名区域”留空；除非服务商明确要求虚拟主机形式，否则使用“路径形式”。

WebDAV 支持 HTTP Range 读取和服务器声明的 SabreDAV PATCH 部分更新扩展；服务器特有的部分 PUT 需要手动启用。FTP 和 FTPS 使用 MLSD 列目录、REST 定位读取和 APPE 追加写入。SFTP 使用偏移量读写，并优先采用协商得到的 `copy-data` 扩展执行服务器端复制。SCP 通过 SSH 命令进行偏移量访问，并通过 SCP 上传文件，也可使用服务器已授权的非交互式 `sudo`。

S3 通过键名以 `/` 结尾的零字节对象表示空目录。创建子项后，程序会删除不再需要的父目录占位对象；删除或移走最后一个子项时，会在需要时重新创建父目录占位对象，使空目录继续可见。S3 目录重命名和递归复制由多个对象操作组成，因此不具备原子性。

每个远程连接还可以设置只读模式、请求超时、元数据有效期、读取缓存、写入缓存和写入策略。“自动”模式会在协议支持时使用直接随机写入，必要时使用本地写回。S3 对象不能原地修改任意字节，因此随机写入会先保存到本地缓存，并在刷新文件时上传完整对象。程序只有在将写回数据和恢复记录刷新到本地存储之后，才向调用方返回缓存写入成功。

进程重新启动后，或者上传结果无法确定时，只要待上传文件仍然完整，就可以重新打开并重试。可以使用图形界面的恢复操作，也可以执行：

    archivefs remote-retry PROTOCOL CONNECTION /path
    archivefs remote-discard PROTOCOL CONNECTION /path --confirm

图形界面、资源管理器远程右键菜单和命令行都可以发起服务器端复制：

    archivefs remote-copy PROTOCOL CONNECTION /source /destination
    archivefs remote-copy PROTOCOL CONNECTION /source /destination --replace

WebDAV 使用集合 COPY，S3 在存储桶内复制对象，SSH 协议根据服务器能力使用相应的服务器端机制。递归复制未能完成时，源目录仍会保留。SFTP 和 SCP 支持修改访问时间和最后修改时间；FTP 和 FTPS 会读取 MLSD 修改时间，并在服务器接受 MFMT 时修改最后修改时间。远程卷显示的容量为虚拟值，不代表服务器的实际剩余配额。

可以通过 `\\afr$\archives\协议\连接名` 以只读方式浏览远程连接中的受支持存档。程序直接使用远程随机访问接口和内存缓存读取存档，无需在本地生成完整解压目录。对于 `.zip.001`、`.7z.001` 等编号分卷，只要完整分卷位于同一远程目录，即可从任意分卷打开。对于采用专用跨卷格式的 ZIP 和 RAR，程序使用 Windows 7-Zip 读取模块。

连接凭据使用 Windows DPAPI 保护。SSH 连接需要核验 SHA256 主机指纹。TLS 会校验证书和主机名，也可以指定私有 CA 证书文件。

### 资源管理器挂载菜单

安装时可选择为受支持的文件类型注册 **挂载（WinArchiveFSPro）** 菜单。升级时保留原有选择。在 **工具与关于 → 资源管理器集成** 中，可经管理员授权注册或删除此菜单。在 Windows 11 上，已签名的发行版还会安装原生资源管理器扩展包，使挂载命令显示在新版右键菜单中。未签名的发行版通过 **显示更多选项** 使用传统菜单。扩展包按系统原生架构（x64 或 ARM64）选择，并为所有用户预配，安装时使用的账户会立即注册。其他账户可能需要注销后重新登录。卸载时自动删除。静默安装可使用 `/MOUNTMENU=1` 或 `/MOUNTMENU=0`。
