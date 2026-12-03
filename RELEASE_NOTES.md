# WinArchiveFSPro 0.2.5

- WebDAV and S3 now follow every HTTP 300–399 response that supplies a `Location` redirect target. Redirects may move to a different host.
- Redirected WebDAV and S3 requests replay the original request method, credentials, headers and upload body. S3 requests are signed again for the redirected URL.
- Cross-host redirect coverage includes HTTP 301, 302, 303, 307 and 308 for WebDAV and S3, including directory requests and uploads.
- The default application window now targets 1600 × 1000 and automatically fits the available Windows work area.
- Mounted archives, UNC access, device management and remote connections now share one responsive management-page design.
- On wide windows, these management pages use a two-column layout with objects, status or connection lists on the left and settings or actions on the right. Compact windows automatically return to a single-column layout.
- The remote connection editor uses the same responsive layout and places connection/authentication settings beside cache and advanced settings.
- UI validation checks the enlarged default window, wide two-column layouts and compact single-column fallback.
- The archive browser now uses an Explorer-style layout with path navigation, search, Name/Type/Size detail columns and a preview/property pane. Archive actions are consolidated into the browser context menu.

## 简体中文

- WebDAV 和 S3 遇到带有 `Location` 重定向目标的 HTTP 300–399 响应时都会跟随重定向，允许跳转到其他主机。
- WebDAV 和 S3 在重定向后会重新发送原请求的方法、身份凭据、请求头和上传数据。S3 会针对重定向后的 URL 重新计算签名。
- 跨主机重定向测试覆盖 HTTP 301、302、303、307 和 308，并检查 WebDAV 与 S3 的目录请求和上传请求。
- 程序启动时以 1600 × 1000 为目标窗口尺寸，并根据 Windows 可用工作区自动调整。
- 挂载管理、UNC 访问、设备管理和远程连接统一采用同一套响应式管理页设计。
- 宽窗口使用双栏布局，左栏显示对象、状态或连接列表，右栏显示设置与操作；窗口宽度不足时自动恢复为单栏。
- 远程连接编辑页面使用相同的响应式布局，将连接与身份验证设置放在一侧，将缓存与高级设置放在另一侧。
- 界面自动测试会检查扩大后的默认窗口、宽窗口双栏布局以及紧凑窗口的单栏布局。
- 存档浏览页面采用资源管理器式布局，提供路径导航、搜索、“名称、类型、大小”三列文件列表和预览及属性区域。存档操作集中到浏览区域的右键菜单中。
