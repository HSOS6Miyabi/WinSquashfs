# WinArchiveFSPro 0.2.5

- Refines responsive WinUI layouts for archive browsing, creation, mounts, UNC settings, devices and remote connections, with content-sized actions, consistent spacing and clearer lists.
- Sizes the initial window to the current monitor's work area and DPI, with a preferred size of 1600 × 1000 DIP and maximum size of 1840 × 1120 DIP.
- Improves S3 connection editing with balanced two-column layouts and localized credential labels.
- Improves reinstallation and removal while the application, UNC agent, mounted volumes or Explorer shell extensions are in use.
- Preserves identical runtime files during reinstallation and registers a new shell extension DLL when an existing library is locked.
- Includes expanded three-architecture GUI and installer integration tests.
- WebDAV and S3 now follow every HTTP 300–399 response that includes a `Location` header, including cross-host redirects. Redirected requests replay the original method, credentials, headers and upload body; S3 recalculates SigV4 for the redirected URL.
- Reworks the archive browser into an Explorer-style path/search/file-list/preview layout and moves archive commands into the browser context menu, including automatic and explicit-drive mounting.

## 简体中文

- 优化归档浏览、创建存档、挂载、UNC 设置、设备管理及远程连接页面的自适应布局，改善按钮尺寸、控件间距和列表的可读性。
- 启动窗口根据当前显示器的 DPI 和工作区计算尺寸，首选尺寸为 1600 × 1000 DIP，最大尺寸为 1840 × 1120 DIP。
- 改进 S3 连接编辑页面的等宽双栏布局和简体中文凭据字段名称。
- 改善应用程序、UNC 后台进程、挂载卷或资源管理器扩展正在运行时的重新安装和卸载流程。
- 重新安装时保留内容相同的运行库文件；原有资源管理器扩展 DLL 被占用时，注册新的扩展库文件。
- 完善三种架构的界面及安装程序集成测试。
- WebDAV 和 S3 遇到带有 `Location` 响应头的 HTTP 300–399 响应时都会继续访问重定向目标，也接受跨主机跳转。重定向后重新发送原请求的方法、身份凭据、请求头和上传数据；S3 会针对新 URL 重新计算 SigV4。
- 将存档浏览页面调整为资源管理器式的路径、搜索、文件列表和预览布局，并将存档操作集中到浏览区域的右键菜单中，同时保留自动选择盘符和指定空闲盘符挂载。
