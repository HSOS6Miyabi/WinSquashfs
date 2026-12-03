# WinArchiveFSPro

[简体中文](README.zh-CN.md)

A native Windows archive, filesystem-image and remote-filesystem manager. It browses, creates, extracts, verifies and mounts supported archives and filesystem images, and exposes configured remote storage through WinFsp.

## Features

- WinUI 3 interface in English and Simplified Chinese, Explorer-style archive browsing, previews, recursive search, recent archives, appearance settings and drag and drop. The default window targets 1600 × 1000 and automatically fits the available Windows work area. Management pages switch to a two-column master-detail layout on wide windows and return to a single column when space is limited; their primary actions are kept inside the page cards.
- Multi-file and directory selection, eight compression presets, format-specific advanced settings, and batch creation and extraction.
- Native WinFsp read-only mounts for archives and filesystem images, plus writable or read-only remote filesystem projections.
- WebDAV, S3, FTP, FTPS, SFTP and SCP connections with per-connection authentication, caching, recovery and server-side copy controls.
- Third-party S3 compatibility with path-style or virtual-hosted-style addressing, optional signing region, detailed authorization errors and configurable native Multipart Upload.
- Shared image caching, configurable per-image and aggregate decoded-data cache capacities and idle expiration.
- Explorer Open/Edit, multi-selection archive creation, server-side remote copy and eject commands.

| Format | Reader | Creator |
| --- | --- | --- |
| SquashFS | libsquashfs, parallel read contexts | mksquashfs (x64), tar2sqfs (x86/ARM64) |
| DwarFS | official C++ DwarFS 0.15.10 | mkdwarfs |
| EROFS | liberofs, single-device raw images | mkfs.erofs |

Regular files and directories are projected into Windows. Symbolic links and special files are displayed as metadata. Incompatible Windows names are encoded deterministically. Extreme compression uses format-specific high-ratio settings.

### Archive browser

The archive browser uses an Explorer-style layout. The top row contains one-level-up navigation, the current archive path and search. Typing in the search box filters the current directory; pressing Enter searches subdirectories. The main area shows archive contents in Name, Type and Size columns beside the preview and property pane on wide windows and stacks the two panes on compact windows.

Archive operations are available from the browser context menu instead of a persistent row of action buttons. Right-click the file list or preview area to open an archive, choose a recent archive, batch extract, open a selected directory, extract selected or all entries, search subdirectories, mount or verify the archive, open or copy its UNC path, manage the archive password, or close the archive. Right-clicking a file-list item selects it before the menu opens. Directories can also be entered by double-clicking.

### Additional archive formats

ZIP (including ZIP64), 7z, RAR, TAR, CPIO, CAB, ISO9660, AR and LHA are available through the same read-only browser, CLI, drive mounts and UNC namespace. TAR supports gzip, bzip2, xz, Zstandard, LZ4, LZMA, lzip and Unix compress filters; standalone compressed streams appear as a single file. Ordinary TAR entries use indexed physical offsets, including sparse extent maps. GZIP-compressed TAR uses an in-memory index of bounded decompressor snapshots to restart near the requested uncompressed offset, including concatenated GZIP members. The snapshot reservation shares the configured image cache budget with decoded pages. XZ-compressed TAR uses the XZ block index to locate independently compressed blocks without decompressing earlier blocks. Small blocks are cached within the configured budget, and large blocks are streamed. Seekable Zstandard TAR uses its final seek table to jump to independent frames, verifying frame checksums when present. Other compressed TAR and solid archives reuse decoder cursors and decoded-page caches; a backward cache miss can require replaying a stream. No extracted files or intermediate TAR files are written for reads.

Archive creation remains available for SquashFS, DwarFS and EROFS. The reader supports ZIP passwords (including AES), numbered byte-stream volumes such as `.7z.001` and `.zip.001`, and UDF optical images with 2048-byte logical blocks. Opening an encrypted archive in the GUI, mounting it, or accessing it through the UNC agent requests its password automatically. An incorrect password can be retried in the same dialog. Passwords are kept in Windows Credential Manager for the current sign-in session by default; select the remember option for persistence across sign-outs. The archive browser context menu can open the password dialog for an archive chosen from disk; when an archive is already open, it can also remove that archive's stored password. CLI passwords can be supplied through `--password-stdin`; `password-session` stores a session credential, `password-save` stores a persistent credential, and `password-forget` removes it. Password checking validates encrypted headers or the smallest encrypted member, while Verify checks every member. Batch extraction pauses for each locked archive and resumes from that archive after unlocking. Use `WinArchiveFSPro.exe --batch-extract OUTPUT_DIRECTORY IMAGE...` to start a batch from the command line. A direct CLI mount using `--password-stdin mount IMAGE` keeps the supplied password in memory for that mount only. Numbered parts must be in the same directory, contiguous and complete. Encrypted 7z/RAR and format-specific spanning ZIP/RAR volumes are available on Windows using an independently installed, matching-architecture 7-Zip (26.00 recommended). The application automatically locates its standard installation or uses an absolute DLL path supplied in `ARCHIVEFS_7ZIP_DLL`. Decompression uses the native in-memory stream interfaces; large solid members can require repeated decoding for random reads. UDF partition maps outside the embedded libudfread reader's supported subset are not supported. The installer offers archive-specific Explorer commands without changing existing default archive applications.

## Installation

Windows 10 1809 or newer, with native x64, x86 and ARM64 packages. Choose the installer for the operating system's architecture. Mounting and UNC access require WinFsp 2.2.26323 or a compatible newer 2.x version. The installer installs or upgrades WinFsp; the portable distribution includes its MSI in prerequisites. No .NET runtime is required.

[Releases](https://github.com/HSOS6Miyabi/WinSquashfs/releases) · [Builds](https://github.com/HSOS6Miyabi/WinSquashfs/actions) · [Project validation status](PROJECT_STATUS.md) · [CI and hardware validation](docs/CI.md)

## UNC access

Start the independent UNC agent in the application. It stays running when the GUI closes, can start at login, and can be managed from its notification area icon.

    \\afr$\C\images\linux.squashfs\etc\os-release
    \\afr$\C\images\linux.squashfs
    \\afr$\path\archive.dwarfs
    \\afr$\UNC\NAS\backup\archive.erofs

The read-only `\\afr$` namespace exposes enabled drive mappings, configured directory aliases, and network shares. New local or mapped drive letters are detected automatically. Double-click a remote image or run `archivefs unc-alias IMAGE` to use an exact host/share alias such as `\\afr.NAS.localhost\backup`; `\\afr$\UNC` is the direct entry point for a host or share. Explicit image paths are recognized by content. Source reads use the hosting process's Windows credentials. Transient local sources use opportunistic locks where available, with short-lived reads and identity checks otherwise. Changed sources invalidate their cached generations. Explicit drive mounts protect the source until ejected. Version 0.2.3 retires the former `\\$sfs`, `\\sfs$` and `\\sfs.localhost` entry points; update saved shortcuts and scripts to the corresponding `\\afr$` or `\\afw$` path.

## Command line and development

Run archivefs --help for commands. Use --lang zh-CN for Chinese output. See [native build instructions](native/cpp/README.md) for CMake, MSVC, vcpkg and Windows integration tests.

GPL-3.0-only. See [THIRD-PARTY.md](THIRD-PARTY.md).


### Portable devices and Android files

Start the UNC agent to browse `\\afr$\mtp` (MTP/PTP), `\\afr$\adb` (existing ADB connections), and `\\afr$\adb.r` (Android files with authorized su access). Manage these read-only namespaces and the local ADB port in the Devices page. The agent never starts or restarts an ADB server. ADB uses UTF-8 filenames and 64-bit sizes and offsets; Root access requires authorization on the Android device.

Slow archive opens display a native Windows progress notification based on the furthest successfully read offset relative to the image size. Nested SquashFS, DwarFS and EROFS images are opened directly from their parent archive readers without extracting them to disk.

Mounted archives resolve symbolic links within the archive, including absolute POSIX targets. Unresolved links and special files are visible as unavailable filesystem objects. Use `archivefs readlink IMAGE ENTRY` to inspect a link target.


### Remote connections

Use **Remote connections → New connection** to configure a storage endpoint, credentials, cache policy and protocol-specific options. The editor can test directory access before saving. Saved connections expose their UNC path, connection details, cache and recovery controls, and server-side copy actions. The editor warns about unsaved changes, rejects duplicate names, and prevents removing or changing the identity of a connection while recoverable cached writes still refer to it.

Writable connections appear under `\\afw$\PROTOCOL\CONNECTION`; read-only connections appear under `\\afr$\PROTOCOL\CONNECTION`. Aggregate roots are available at `\\afw$\root` and `\\afr$\root`.

    \\afw$\dav
    \\afw$\s3
    \\afw$\ftp
    \\afw$\ftps
    \\afw$\sftp
    \\afw$\scp

#### S3-compatible storage

S3 connections support AWS S3 and third-party S3-compatible services. The connection editor exposes the settings that affect request signing, URL construction and large-object uploads.

| Setting | Behavior |
| --- | --- |
| Server endpoint | HTTP or HTTPS service endpoint. Keep the bucket in the separate Bucket field. |
| Bucket | Required S3 bucket name. |
| Object prefix | Optional path inside the bucket. Leading and trailing slashes are normalized. |
| S3 addressing | **Path style** uses `endpoint/bucket/key` and is the default for third-party services. **Virtual-hosted style** uses `bucket.endpoint/key`. |
| Signing region | Optional. Leave it blank when the service has no region setting. A blank value uses `us-east-1` as the SigV4 signing scope for compatibility. |
| Access key ID / Secret access key | SigV4 credentials. A session token can be supplied when the service issues temporary credentials. |
| Multipart threshold | Object size at which native S3 Multipart Upload begins. Default: 64 MiB. Valid range: 5–5120 MiB. |
| Preferred part size | Preferred size for each uploaded part. Default: 16 MiB. Valid range: 5–5120 MiB. The application automatically increases the part size when required to stay within the S3 limit of 10,000 parts. |

Path-style bucket listing requests use the standard `endpoint/bucket?list-type=2...` form. S3 reads use HTTP Range requests. Objects below the multipart threshold use a normal PUT; larger objects use `CreateMultipartUpload`, numbered part uploads and `CompleteMultipartUpload`. If an upload fails after multipart creation, the client issues `AbortMultipartUpload`. Large or exclusive server-side copies use multipart copy operations when required.

When an S3 service returns an authorization error, the connection test preserves useful server details such as `AccessDenied`, `SignatureDoesNotMatch`, the server message and any reported bucket region. WebDAV and S3 follow any HTTP 300–399 response that provides a `Location` target, including redirects to a different host. Redirected requests keep the original credentials, request method and upload body. For a third-party service that has no region setting, leave **Signing region** blank and select **Path style** unless the provider explicitly requires virtual-hosted-style addressing.

WebDAV supports HTTP Range reads and advertised SabreDAV PATCH partial updates; server-specific partial PUT is explicitly opt-in. FTP and FTPS use MLSD listings, REST reads and APPE for append writes. SFTP uses positioned I/O and prefers the negotiated `copy-data` extension for server-side copies. SCP uses SSH commands for positioned access and SCP uploads, with optional authorized non-interactive `sudo`.

S3 represents empty directories with zero-byte objects whose keys end in `/`. Creating a child removes a redundant parent marker after the child is committed. Removing or moving the final child recreates the parent marker when required so the empty directory remains visible. S3 directory rename and recursive copy involve multiple object operations and therefore are not atomic.

Connection settings also include read-only mode, request timeout, metadata lifetime, read cache, write cache and write policy. Automatic mode uses direct random writes when the protocol supports them and uses local writeback when necessary. S3 object data does not support in-place random modification, so random writes are staged locally and uploaded when the file is flushed. Writeback recovery records and cached data are flushed locally before a successful cached write returns.

After restart or an ambiguous upload result, an intact pending write can be reopened and retried. Use the GUI recovery actions or:

    archivefs remote-retry PROTOCOL CONNECTION /path
    archivefs remote-discard PROTOCOL CONNECTION /path --confirm

Server-side copy is available from the GUI, the Explorer remote context menu and the CLI:

    archivefs remote-copy PROTOCOL CONNECTION /source /destination
    archivefs remote-copy PROTOCOL CONNECTION /source /destination --replace

WebDAV uses collection COPY, S3 copies objects within the bucket, and SSH-backed protocols use their available server-side mechanisms. The original source is retained when a recursive copy cannot complete. SFTP and SCP support access and modification time updates; FTP and FTPS report MLSD modification times and update modification time when the server accepts MFMT. The displayed remote capacity is nominal and does not represent the service quota.

Use `\\afr$\archives\PROTOCOL\CONNECTION` to browse supported archives stored on a remote connection through a read-only archive view. Archive reads use the remote random-access interface and memory cache without extracting the archive to a local file tree. Numbered volumes such as `.zip.001` and `.7z.001` can be opened from any member of a complete set in the same remote directory. Format-specific spanned ZIP and RAR volumes use the Windows 7-Zip provider.

Credentials are protected with Windows DPAPI. SSH requires a verified SHA256 host fingerprint. TLS validates certificates and hostnames and can use a private CA certificate file.

### Explorer Mount command

Setup offers an optional **Mount (WinArchiveFSPro)** command for supported file types. Existing choices are retained during upgrades. In **Tools and about → File Explorer integration**, the command can be registered or removed with administrator approval. On Windows 11, the signed distribution also installs a native Explorer command package for the modern context menu. Unsigned distributions use the classic command under **Show more options**. The package is selected for the native system architecture (x64 or ARM64), provisioned for all users, and registered for the installing user. Other users may need to sign out and back in. Uninstalling removes the command. For unattended installations, use `/MOUNTMENU=1` or `/MOUNTMENU=0`.
