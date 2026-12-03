# WinArchiveFSPro 0.2.4

- Improves compatibility with third-party S3-compatible storage. The signing region is optional; when left blank, SigV4 uses `us-east-1` as the compatibility signing scope.
- Adds explicit S3 addressing selection. Path-style addressing is the default for compatible third-party services, while virtual-hosted-style addressing remains available when required.
- Fixes path-style bucket listing URLs so requests use `endpoint/bucket?list-type=2...` without an extra slash before the query string.
- Shows S3 authorization details returned by the server, including error codes such as `SignatureDoesNotMatch`, server messages and reported bucket regions.
- Exposes native S3 Multipart Upload settings per connection. The default multipart threshold is 64 MiB and the default preferred part size is 16 MiB; very large objects automatically increase the part size to remain within the S3 10,000-part limit.
- Shows S3 addressing, signing region and multipart settings in saved connection details.
- Increases the default application window to a target size of 1360 × 900 while adapting to the available Windows work area.
- Validated with strict path-style S3 tests, configurable multipart uploads, WinFsp S3 mounted I/O, x64/x86/ARM64 localized UI tests, installer/portable validation, Linux sanitizers and ARM64 ODX integration.

## 简体中文

- 改进第三方 S3 兼容存储支持。签名区域现在可以留空；留空时使用 `us-east-1` 作为 SigV4 兼容签名范围。
- 新增明确的 S3 地址形式选择。第三方兼容服务默认使用路径形式，也可根据服务要求选择虚拟主机形式。
- 修复路径形式的存储桶列目录 URL，请求现在使用 `endpoint/bucket?list-type=2...`，查询参数前不再出现多余斜杠。
- S3 授权失败时显示服务器返回的详细信息，包括 `SignatureDoesNotMatch` 等错误代码、错误消息以及服务器报告的存储桶区域。
- 在每个连接中公开 S3 原生 Multipart Upload 参数。默认分块上传阈值为 64 MiB，首选分块大小为 16 MiB；超大对象会自动增大分块，以满足 S3 最多 10,000 个分块的限制。
- 已保存连接的详情页会显示 S3 地址形式、签名区域和 Multipart 参数。
- 启动窗口目标尺寸调整为 1360 × 900，并根据 Windows 可用工作区自动缩小。
- 已通过严格 Path-style S3、可配置 Multipart Upload、WinFsp S3 挂载读写、x64/x86/ARM64 三架构中英文界面、安装版与便携版、Linux Sanitizer 和 ARM64 ODX 集成测试。
