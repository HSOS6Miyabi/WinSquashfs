# WinArchiveFSPro 0.2.7

- Synchronize mounted volumes, drive selection, page navigation and asynchronous file drops. Improve responsive archive browser panels and file-list column alignment, and enable selected-entry extraction only for regular files and directories.
- Suggest creation output paths from the selected sources, archive format and creation mode while preserving manually chosen destinations. Reset compression tuning without clearing the selected format, sources or destination.
- Refresh UNC paths, clipboard actions and service status after applying settings. Save settings and restart the service as a single operation, retaining saved settings if the restart fails.
- Keep synchronous eject, remote copy, upload recovery and SSH fingerprint operations non-cancellable while they are running.
- Respect remote metadata lifetimes and newer server observations. Flush independent pending writes and namespace routes even when another upload fails, retaining recoverable data.
- Validate remote directory copies against the original metadata snapshot, including changes to known revisions and newly available revision metadata; preserve destination staging and cleanup.
- Reduce unnecessary archive reads with small decoded-data caches and improve name allocation for case-insensitive collisions during archive, device and remote directory enumeration.
- Expand regression coverage for archive caching, creation paths, name allocation, remote metadata and directory copies, UNC settings and localized Windows UI behavior.

## 简体中文

- 同步挂载卷、盘符选择、页面导航及异步拖放操作。优化归档浏览页面的自适应布局和文件列表列对齐，仅允许提取选中的普通文件和目录。
- 根据所选源文件、归档格式及创建模式建议输出路径，并保留手动指定的目标路径。重置压缩参数时保留所选格式、源文件及目标路径。
- 应用 UNC 设置后刷新访问路径、复制路径操作和服务状态。将设置保存与服务重启纳入同一次操作，重启失败时保留已保存的设置。
- 同步弹出、远程复制、上传恢复及 SSH 指纹操作执行期间不提供取消功能。
- 遵循远程元数据的有效期，保留较新的服务器元数据。部分上传失败时继续处理相互独立的待写入数据和命名空间操作，保留可恢复的数据。
- 依据原始元数据快照验证远程目录复制，检查已知修订标识的变化并接受后来获得的修订信息，完善目标目录暂存和清理流程。
- 在解码数据缓存容量较小时减少不必要的归档读取，优化归档、设备及远程目录枚举中的不区分大小写的重名处理。
- 扩充归档缓存、创建路径、名称分配、远程元数据与目录复制、UNC 设置及中英文 Windows 界面的回归测试。
