# WinArchiveFSPro 0.2.6

- WebDAV and S3 follow HTTP 300–399 responses with a Location header, preserving methods, credentials, request headers and upload bodies; S3 signs the redirected URL again.
- Add a per-connection cross-origin redirect setting, enabled by default for both new and existing profiles. Disable it in Authentication to reject scheme, host and port changes before forwarding the request. Same-origin redirects remain supported. The UI explains the credential and data forwarding implications.
- Rework the archive browser into an Explorer-style path, search, file-list and preview layout with context-menu archive commands and automatic or explicit-drive mounting.
- Prefer a 1600 × 1000 DIP startup window within the monitor work area, with a maximum of 1840 × 1120 DIP.
- Improve installer recovery for files in use: offer an Explorer restart when appropriate or schedule installation completion at administrator sign-in after reboot.
- Add protocol redirect-policy, localized GUI preference and installer recovery regression coverage.

## 简体中文

- WebDAV 和 S3 支持带有 Location 的 HTTP 300–399 重定向，保留原请求的方法、凭据、请求头及上传数据，S3 针对重定向 URL 重新签名。
- 新增按连接配置的跨源重定向选项，新建及已有连接默认启用。可在身份验证区域取消勾选，在转发请求前阻止协议、主机或端口变化的重定向；同源重定向仍可使用。界面提示凭据及数据转发风险。
- 将存档浏览页面改为资源管理器式路径、搜索、文件列表与预览布局，并集中右键菜单操作，支持自动选择或指定盘符挂载。
- 启动窗口首选 1600 × 1000 DIP，最大 1840 × 1120 DIP，并适配当前显示器工作区。
- 改善文件占用时的安装恢复：适时提供资源管理器重启选项，或安排重启 Windows 后管理员登录时继续安装。
- 新增重定向策略、中英文界面设置及安装恢复回归测试。
