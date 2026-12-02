# WinArchiveFSPro

简体中文 | [English](README.md)

适用于 Windows 的原生只读存档文件系统管理器，支持浏览、创建、校验、提取和挂载 SquashFS、DwarFS、EROFS 镜像。

## 主要功能

- WinUI 3 中英文界面，支持文件预览、递归搜索、最近打开记录、外观切换、拖放及多文件选择。
- 八档压缩预设、各格式的高级压缩选项、批量创建及提取。
- 通过 WinFsp 原生接口挂载只读盘符或直接访问 UNC 路径，无需将镜像内容提取到磁盘。
- 并发随机读取、共享镜像缓存、可配置的单镜像及解压数据缓存总容量。
- 资源管理器打开、编辑、弹出及多选创建存档命令。

| 格式 | 读取模块 | 创建工具 |
| --- | --- | --- |
| SquashFS | libsquashfs，并行读取上下文 | mksquashfs（x64）、tar2sqfs（x86/ARM64） |
| DwarFS | 官方 C++ DwarFS 0.15.10 | mkdwarfs |
| EROFS | liberofs，单设备原始镜像 | mkfs.erofs |

挂载卷映射普通文件及目录，符号链接和特殊文件在浏览器中显示其类型。对 Windows 不支持的名称生成兼容名称。极限压缩采用各格式的高压缩率设置。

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

只读命名空间 `\\afr# WinArchiveFSPro

简体中文 | [English](README.md)

适用于 Windows 的原生只读存档文件系统管理器，支持浏览、创建、校验、提取和挂载 SquashFS、DwarFS、EROFS 镜像。

## 主要功能

- WinUI 3 中英文界面，支持文件预览、递归搜索、最近打开记录、外观切换、拖放及多文件选择。
- 八档压缩预设、各格式的高级压缩选项、批量创建及提取。
- 通过 WinFsp 原生接口挂载只读盘符或直接访问 UNC 路径，无需将镜像内容提取到磁盘。
- 并发随机读取、共享镜像缓存、可配置的单镜像及解压数据缓存总容量。
- 资源管理器打开、编辑、弹出及多选创建存档命令。

| 格式 | 读取模块 | 创建工具 |
| --- | --- | --- |
| SquashFS | libsquashfs，并行读取上下文 | mksquashfs（x64）、tar2sqfs（x86/ARM64） |
| DwarFS | 官方 C++ DwarFS 0.15.10 | mkdwarfs |
| EROFS | liberofs，单设备原始镜像 | mkfs.erofs |

挂载卷映射普通文件及目录，符号链接和特殊文件在浏览器中显示其类型。对 Windows 不支持的名称生成兼容名称。极限压缩采用各格式的高压缩率设置。

### 通用存档格式

支持 ZIP（含 ZIP64）、7z、RAR、TAR、CPIO、CAB、ISO9660、AR 和 LHA 的浏览、随机读取、提取、盘符挂载与 UNC 访问。TAR 支持 gzip、bzip2、xz、Zstandard、LZ4、LZMA、lzip 及 Unix compress 外层压缩；独立压缩流显示为一个文件。

普通 TAR 顺序解析元数据并记录数据偏移量，稀疏文件按数据区间读取。TAR.GZ 在内存中保存有限数量的解压状态检查点，支持串联 GZIP 成员，并能从接近目标位置的检查点继续解压。检查点与解压数据分页缓存共用配置的镜像缓存容量。TAR.XZ 利用 XZ 自带的块索引直接定位独立压缩块，小块使用有限容量的缓存，大块采用流式解压。采用可定位帧格式的 TAR.ZST 根据文件末尾的帧索引直接访问独立压缩帧，并校验存档中提供的帧校验和。其他压缩 TAR 和固实压缩存档通过复用解压状态及分页缓存提高重复读取效率，反向读取未缓存的数据时可能需要重新解码。读取过程不生成本地解压文件或中间 TAR 文件。

创建功能适用于 SquashFS、DwarFS 和 EROFS。读取功能支持带密码的 ZIP（包括 AES 加密）、`.7z.001`、`.zip.001` 等按字节分割的编号分卷，以及采用 2048 字节逻辑块的 UDF 光盘镜像。在图形界面打开、挂载加密存档，或通过 UNC 访问加密存档时，程序会自动请求密码。输入错误后可在同一对话框中重试。默认在 Windows 凭据管理器中保存当前登录会话的密码，勾选“注销后仍记住密码”可长期保存。“存档密码”菜单可删除已保存的密码。CLI 支持通过 `--password-stdin` 输入密码，使用 `password-session` 保存会话凭据，使用 `password-save` 长期保存凭据，使用 `password-forget` 删除凭据。密码校验检查加密文件头或体积最小的加密成员，完整存档校验仍可单独执行。批量提取遇到加密存档时会请求密码，解锁后从该存档继续。可通过 `WinArchiveFSPro.exe --batch-extract OUTPUT_DIRECTORY IMAGE...` 从命令行启动批量提取。CLI 使用 `--password-stdin mount IMAGE` 时，密码仅在该次挂载的进程内存中保留。编号分卷须位于同一目录，编号连续且文件完整。Windows 版可通过独立安装的同架构 7-Zip（建议 26.00）读取加密 7z/RAR 及采用专用跨卷格式的 ZIP/RAR。程序自动查找标准安装目录，也可通过环境变量 `ARCHIVEFS_7ZIP_DLL` 指定 DLL 的绝对路径。解压使用原生内存流接口；随机读取较大的固实压缩成员时可能需要重复解码。UDF 分区映射的支持范围与内置 libudfread 一致。安装程序添加资源管理器专用命令，并保留常见存档格式原有的默认应用。

## 安装

支持 Windows 10 1809 及更新版本，提供 x64、x86 和 ARM64 原生版本。请根据操作系统的架构选择安装包。挂载及 UNC 访问需要 WinFsp 2.2.26323 或兼容的更新 2.x 版本。安装程序可安装或升级 WinFsp，便携版的 prerequisites 目录包含驱动安装包。无需安装 .NET。

[版本下载](https://github.com/HSOS6Miyabi/WinSquashfs/releases) · [构建记录](https://github.com/HSOS6Miyabi/WinSquashfs/actions) · [项目状态台账](PROJECT_STATUS.md)

## UNC 访问

启动独立 UNC 后台进程后，可通过以下路径访问镜像：

    \\afr$\C\images\linux.squashfs\etc\os-release
    \\afr$\C\images\linux.squashfs
    \\afr$\path\archive.dwarfs
    \\afr$\UNC\NAS\backup\archive.erofs

 提供已启用的盘符映射、自定义目录和网络共享入口，并自动检测新增的本地及映射盘符。双击网络镜像，或执行 `archivefs unc-alias IMAGE`，即可使用 `\\afr.NAS.localhost\backup` 形式的主机及共享名称；首次访问其他主机或共享时可使用 `\\afr$\UNC` 通用入口。程序使用实际运行进程的 Windows 访问令牌和网络凭据，显式路径按文件内容识别格式。本地临时访问优先使用机会锁，其他源采用短时读取句柄及文件身份检查。源镜像发生变更后，相应缓存失效。显式盘符挂载期间保护源镜像，弹出后解除保护。后台进程可独立运行并设置为登录时启动，也可通过通知区域图标打开主窗口或停止 UNC 访问。

## 命令行与构建

执行 archivefs --help 查看命令，使用 --lang zh-CN 输出简体中文。构建及测试方法见[原生核心文档](native/cpp/README.md)。

本项目采用 GPL-3.0-only 许可证，依赖组件许可证见 [THIRD-PARTY.md](THIRD-PARTY.md)。


### 便携设备与 Android 文件访问

启动 UNC 后台程序后，可直接使用以下目录：

- `\\afr$\mtp`：枚举 Windows Portable Devices（MTP/PTP）设备。
- `\\afr$\adb`：枚举已连接至本地 ADB Server 的 Android 设备。
- `\\afr$\adb.r`：使用设备已授权的 su 权限访问 Android 文件。

在设备管理页面可启用或关闭各目录、指定 ADB 端口、刷新设备列表并打开资源管理器。ADB 客户端直接连接现有服务（默认 127.0.0.1:5037），不会启动或重启服务。支持 UTF-8 文件名、64 位文件大小和偏移量。Root 模式需要设备已有可用的 su，并完成设备上的授权。设备目录为只读。

慢速镜像打开时，后台程序显示 Windows 进度通知；百分比表示成功读取的最远文件偏移量相对于镜像大小的比例。支持通过外层镜像直接打开内层 SquashFS、DwarFS、EROFS 镜像，无需解压到本地临时文件。

挂载镜像时，符号链接在镜像内部解析，包括 POSIX 绝对路径。无有效目标的链接及特殊文件仍在目录中显示，但不能读取其数据流。可通过 `archivefs readlink IMAGE ENTRY` 查看符号链接目标。


### 远程连接

在“远程连接”页面选择“新建连接”，配置服务器地址、身份验证及缓存，测试目录访问后保存。选中已保存的连接即可打开或复制 UNC 路径、编辑缓存配置，或使用维护与恢复工具。编辑页面会在离开前确认未保存的修改，检查同名连接；存在待上传缓存时，须先处理相关文件才能删除连接或修改连接身份。S3 对象前缀可省略首尾斜杠，也可按区域自动填写 AWS 服务地址。各协议目录为：

    \\afw$\dav
    \\afw$\s3
    \\afw$\ftp
    \\afw$\ftps
    \\afw$\sftp
    \\afw$\scp

可写远程连接使用 `\\afw$\\协议\\连接名`，配置为只读的连接使用 `\\afr$\\协议\\连接名`；两类连接分别汇总到 `\\afw$\\root` 和 `\\afr$\\root`。安装经过签名的可选 UNC 过滤驱动后，可直接浏览对应的服务器根目录。

WebDAV 支持 HTTP Range 读取以及服务器声明的 SabreDAV PATCH 部分更新扩展。服务器特有的部分 PUT 需要手动启用。FTP 和 FTPS 使用 MLSD 列目录、REST 定位读取及 APPE 追加写入。S3 使用 Signature V4、路径形式的存储桶地址、ListObjectsV2、Range 读取、PUT 和 CopyObject。S3 对不小于 64 MiB 的对象采用分段上传，独占复制及大对象复制采用服务器端分段复制，并在完成时检查目标对象的写入条件。目录重命名先复制全部对象，再检查源对象版本并按条件删除原对象；此操作不具备原子性。 空目录通过键名以 `/` 结尾的零字节对象表示。文件或子目录写入成功后，自动删除父目录的冗余占位对象；删除或移走最后一个子项前，重新创建父目录占位对象，使空目录仍可访问。清理占位对象时按对象 ETag 执行条件删除，并保留含有数据的同类对象。其他客户端并发操作时受 S3 多对象操作的非原子性限制。

SFTP 使用原生偏移量读写，服务器本机复制优先使用协商得到的 copy-data 扩展，必要时使用可配置的 SSH 命令。SCP 通过 SSH 命令进行偏移量读写，通过 SCP 上传文件，并可启用服务器已授权的非交互式 sudo。SSH 命令根目录可与 SFTP 可见根目录分别配置。

每个连接可配置只读模式、超时、读取缓存容量、元数据缓存有效期和写入缓存容量。自动模式优先直接写入；写回模式在本地保存完整文件，在刷新时上传；直接模式拒绝需要缓存的操作。写回缓存的数据及恢复记录在返回写入成功前刷新至本地存储。进程重启或上传响应异常时，可重新读取完整的待上传文件，使用 GUI 的“重试待上传文件”或 archivefs remote-retry PROTOCOL CONNECTION /path 显式重试。恢复时核对连接身份和源文件版本；若此前可能已成功上传，则比较服务器与缓存的完整内容。使用 archivefs remote-discard PROTOCOL CONNECTION /path --confirm 可显式放弃完整的待上传数据。GUI 的“在服务器上复制”、archivefs remote-copy 命令和资源管理器的“在服务器上粘贴副本”菜单项均通过正在运行的 UNC 后台进程执行，共用文件状态及缓存。资源管理器命令适用于同一已保存连接中的文件和目录，不覆盖现有目标。WebDAV 使用集合 COPY，S3 复制源目录下的对象，SSH 在服务器端暂存目录中完成复制后再重命名至目标位置。SFTP 文件复制仍优先使用 copy-data 扩展。WebDAV 和 S3 目录复制失败时可能保留部分目标内容，源文件始终保留，程序会报告错误。相关命令的路径使用挂载目录中显示的 Windows 名称，以斜杠分隔。SFTP 和 SCP 支持修改访问时间及最后修改时间；FTP/FTPS 读取 MLSD 修改时间，并在服务器支持 MFMT 时修改最后修改时间，时间精度为秒。创建时间、状态变更时间、Windows 特有的文件属性和 ACL 修改存在限制；远程卷显示的容量为虚拟值，不代表服务器剩余配额。

通过 \\afr$\archives\协议\连接名 浏览远程存档及嵌套存档。此目录为只读存档视图，原协议目录仍支持普通文件读写。双击已关联的远程存档时，资源管理器会打开相应的存档视图。存档读取直接使用远程连接的随机访问接口和内存缓存，无须在本地生成解压文件。对于 `.zip.001`、`.7z.001` 等编号分卷，只要全部分卷位于同一远程目录，即可从任意分卷打开完整存档。采用专用分卷格式的 ZIP 和 RAR 通过 Windows 原生 7-Zip 组件读取。

密码及令牌通过 Windows DPAPI 加密保存。SSH 需要核对可信的 SHA256 主机指纹。TLS 校验证书和主机名，可指定私有 CA 证书文件。请在不可信网络中使用 HTTPS 或 FTPS。

### 资源管理器挂载菜单

安装时可选择为受支持的文件类型注册 **挂载（WinArchiveFSPro）** 菜单。升级时保留原有选择。在 **工具与关于 → 资源管理器集成** 中，可经管理员授权注册或删除此菜单。在 Windows 11 上，已签名的发行版还会安装原生资源管理器扩展包，使挂载命令显示在新版右键菜单中。未签名的发行版通过 **显示更多选项** 使用传统菜单。扩展包按系统原生架构（x64 或 ARM64）选择，并为所有用户预配，安装时使用的账户会立即注册。其他账户可能需要注销后重新登录。卸载时自动删除。静默安装可使用 `/MOUNTMENU=1` 或 `/MOUNTMENU=0`。
