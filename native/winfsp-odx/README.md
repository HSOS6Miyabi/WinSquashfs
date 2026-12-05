# Native Windows ODX extension for WinFsp 2.2

This extension adds standard buffered `FSCTL_OFFLOAD_READ` and `FSCTL_OFFLOAD_WRITE` handling to writable ArchiveFS volumes. It accepts whole-file transfers to an already sized destination and forwards the operation to the ArchiveFS user-mode control handler. Source and destination versions are checked by the remote projection before S3 performs the conditional server-side copy.

ArchiveFS keeps the file node exclusively acquired while preparing an ODX operation. Byte-locked, oplocked, image-mapped, read-only, partial-range, and unsupported requests are declined. For cached disk mounts, the driver uses WinFsp's cache-coherency helper before forwarding the operation: source data is flushed before an offload read, while destination data is flushed and purged before an offload write. This follows the cache-coherency procedure documented for Windows ODX and prevents a server-side copy from bypassing dirty or stale cache pages.

The patch is applied to the exact WinFsp revision recorded in `apply.py`. The `WinFsp native ODX integration` workflow runs automatically when the extension or relevant application code changes, and can also be started manually. It builds the ARM64 test driver, executes explicit standard ODX controls against a mounted S3 integration fixture, verifies S3 conditional server-side copying, and verifies the Windows `CopyFileW` path on an ArchiveFS disk mount. The same test also verifies correct ordinary copying through the custom ArchiveFS UNC namespace.

Microsoft documents NTFS and Windows SMB/Hyper-V as the supported built-in ODX scenarios. ArchiveFS therefore keeps this WinFsp extension under its dedicated live-driver test. User-facing remote copies continue to use ArchiveFS server-side copy capabilities directly when the Windows redirector does not issue ODX for a custom UNC namespace.

The workflow also builds unsigned x64, x86 and ARM64 driver binaries without the test diagnostics and checks their PE machine type and native subsystem. These build artifacts are separate from the live-test driver; they require signing and live validation before production deployment.

The live-test workflow installs a temporary test driver. Its driver artifact is for development testing and is not a redistributable signed driver package. A production kernel distribution requires the Microsoft driver-signing and compatibility process.

## Live validation

The Windows ARM64 live-driver workflow completed successfully in [GitHub Actions run 47478544462](https://github.com/HSOS6Miyabi/WinSquashfs/actions/runs/47478544462) for commit `c640aefc3fcce335bb33f24e42d5a1f48cde05b3`. The test executed standard offload read/write controls, confirmed a Windows disk `CopyFileW` used one S3 conditional server-side copy with zero source data reads, and confirmed the custom UNC namespace copied the same data correctly through its ordinary path.
