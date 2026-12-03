# WinArchiveFSPro 0.2.4

- For third-party S3-compatible storage, the signing region can be left blank. SigV4 then uses `us-east-1` as the compatibility signing scope.
- S3 connections expose both path-style and virtual-hosted-style addressing. Path style is the default for third-party compatible services.
- Path-style bucket listing uses `endpoint/bucket?list-type=2...`.
- S3 authorization responses preserve useful service details, including error codes such as `SignatureDoesNotMatch`, service messages and reported bucket regions.
- Each S3 connection exposes native Multipart Upload settings. The default threshold is 64 MiB and the default preferred part size is 16 MiB. Very large objects automatically use larger parts when required to remain within the S3 limit of 10,000 parts.
- Saved S3 connection details display the addressing mode, signing region and Multipart Upload parameters.
- The application window targets 1360 × 900 at startup and automatically fits the available Windows work area.
- Release validation covers strict path-style S3 behavior, SigV4 compatibility for services without a region setting, detailed authorization responses, configurable Multipart Upload, WinFsp-mounted S3 I/O, localized x64/x86/ARM64 UI tests, installers, portable distributions, Linux sanitizers and ARM64 ODX.

## 简体中文

- 第三方 S3 兼容服务可以将签名区域留空。留空后，SigV4 使用 `us-east-1` 作为兼容签名范围。
- S3 连接可选择路径形式或虚拟主机形式的地址。第三方兼容服务默认使用路径形式。
- 路径形式的存储桶列目录请求使用 `endpoint/bucket?list-type=2...`。
- S3 授权响应会保留服务端提供的详细信息，包括 `SignatureDoesNotMatch` 等错误代码、服务端消息和存储桶区域。
- 每个 S3 连接都可以设置原生 Multipart Upload 参数。默认分块上传阈值为 64 MiB，默认首选分块大小为 16 MiB。对象过大时，程序会自动增大 Part，以满足 S3 最多 10,000 个 Part 的限制。
- 已保存的 S3 连接详情会显示地址形式、签名区域和 Multipart Upload 参数。
- 程序启动时以 1360 × 900 为目标窗口尺寸，并根据 Windows 可用工作区自动调整。
- 发行验证覆盖严格路径形式（Path-style）的 S3 请求、无区域设置的 SigV4 兼容签名、详细授权响应、可配置 Multipart Upload、WinFsp S3 挂载读写、x64/x86/ARM64 三架构中英文界面、安装版、便携版、Linux Sanitizer 和 ARM64 ODX。
