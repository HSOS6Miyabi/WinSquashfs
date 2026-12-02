# WinArchiveFSPro

[简体中文](README.zh-CN.md)

A native Windows application for browsing, creating, extracting, verifying and mounting SquashFS, DwarFS and EROFS images.

## Features

- WinUI 3 interface in English and Simplified Chinese, previews, recursive file search, recent images, appearance settings and drag and drop.
- Multi-file and directory selection, eight compression presets, format-specific advanced settings, and batch creation and extraction.
- Native WinFsp read-only drive mounts and UNC access, with parallel random reads and no temporary extracted file tree.
- Shared image caching, configurable per-image and aggregate decoded-data cache capacities and idle expiration.
- Explorer Open/Edit, multi-selection archive creation and eject commands.

| Format | Reader | Creator |
| --- | --- | --- |
| SquashFS | libsquashfs, parallel read contexts | mksquashfs (x64), tar2sqfs (x86/ARM64) |
| DwarFS | official C++ DwarFS 0.15.10 | mkdwarfs |
| EROFS | liberofs, single-device raw images | mkfs.erofs |

Regular files and directories are projected into Windows. Symbolic links and special files are displayed as metadata. Incompatible Windows names are encoded deterministically. Extreme compression uses format-specific high-ratio settings.

### Additional archive formats

ZIP (including ZIP64), 7z, RAR, TAR, CPIO, CAB, ISO9660, AR and LHA are available through the same read-only browser, CLI, drive mounts and UNC namespace. TAR supports gzip, bzip2, xz, Zstandard, LZ4, LZMA, lzip and Unix compress filters; standalone compressed streams appear as a single file. Ordinary TAR entries use indexed physical offsets, including sparse extent maps. GZIP-compressed TAR uses an in-memory index of bounded decompressor snapshots to restart near the requested uncompressed offset, including concatenated GZIP members. The snapshot reservation shares the configured image cache budget with decoded pages. XZ-compressed TAR uses the XZ block index to locate independently compressed blocks without decompressing earlier blocks. Small blocks are cached within the configured budget, and large blocks are streamed. Seekable Zstandard TAR uses its final seek table to jump to independent frames, verifying frame checksums when present. Other compressed TAR and solid archives reuse decoder cursors and decoded-page caches; a backward cache miss can require replaying a stream. No extracted files or intermediate TAR files are written for reads.

Archive creation remains available for SquashFS, DwarFS and EROFS. The reader supports ZIP passwords (including AES), numbered byte-stream volumes such as `.7z.001` and `.zip.001`, and UDF optical images with 2048-byte logical blocks. Opening an encrypted archive in the GUI, mounting it, or accessing it through the UNC agent requests its password automatically. An incorrect password can be retried in the same dialog. Passwords are kept in Windows Credential Manager for the current sign-in session by default; select the remember option for persistence across sign-outs. The Passwords menu can remove a stored password. CLI passwords can be supplied through `--password-stdin`; `password-session` stores a session credential, `password-save` stores a persistent credential, and `password-forget` removes it. Password checking validates encrypted headers or the smallest encrypted member, while Verify checks every member. Batch extraction pauses for each locked archive and resumes from that archive after unlocking. Use `WinArchiveFSPro.exe --batch-extract OUTPUT_DIRECTORY IMAGE...` to start a batch from the command line. A direct CLI mount using `--password-stdin mount IMAGE` keeps the supplied password in memory for that mount only. Numbered parts must be in the same directory, contiguous and complete. Encrypted 7z/RAR and format-specific spanning ZIP/RAR volumes are available on Windows using an independently installed, matching-architecture 7-Zip (26.00 recommended). The application automatically locates its standard installation or uses an absolute DLL path supplied in `ARCHIVEFS_7ZIP_DLL`. Decompression uses the native in-memory stream interfaces; large solid members can require repeated decoding for random reads. UDF partition maps outside the embedded libudfread reader's supported subset are not supported. The installer offers archive-specific Explorer commands without changing existing default archive applications.

## Installation

Windows 10 1809 or newer, with native x64, x86 and ARM64 packages. Choose the installer for the operating system's architecture. Mounting and UNC access require WinFsp 2.2.26323 or a compatible newer 2.x version. The installer installs or upgrades WinFsp; the portable distribution includes its MSI in prerequisites. No .NET runtime is required.

[Releases](https://github.com/HSOS6Miyabi/WinSquashfs/releases) · [Builds](https://github.com/HSOS6Miyabi/WinSquashfs/actions) · [Project validation status](PROJECT_STATUS.md) · [CI and hardware validation](docs/CI.md)

## UNC access

Start the independent UNC agent in the application. It stays running when the GUI closes, can start at login, and can be managed from its notification area icon.

    \\afr$\C\images\linux.squashfs\etc\os-release
    \\afr$\C\images\linux.squashfs
    \\afr$\path\archive.dwarfs
    \\afr$\UNC\NAS\backup\archive.erofs

The read-only namespace exposes enabled drive mappings, configured directory aliases, and network shares under `\\afr# WinArchiveFSPro

[简体中文](README.zh-CN.md)

A native Windows application for browsing, creating, extracting, verifying and mounting SquashFS, DwarFS and EROFS images.

## Features

- WinUI 3 interface in English and Simplified Chinese, previews, recursive file search, recent images, appearance settings and drag and drop.
- Multi-file and directory selection, eight compression presets, format-specific advanced settings, and batch creation and extraction.
- Native WinFsp read-only drive mounts and UNC access, with parallel random reads and no temporary extracted file tree.
- Shared image caching, configurable per-image and aggregate decoded-data cache capacities and idle expiration.
- Explorer Open/Edit, multi-selection archive creation and eject commands.

| Format | Reader | Creator |
| --- | --- | --- |
| SquashFS | libsquashfs, parallel read contexts | mksquashfs (x64), tar2sqfs (x86/ARM64) |
| DwarFS | official C++ DwarFS 0.15.10 | mkdwarfs |
| EROFS | liberofs, single-device raw images | mkfs.erofs |

Regular files and directories are projected into Windows. Symbolic links and special files are displayed as metadata. Incompatible Windows names are encoded deterministically. Extreme compression uses format-specific high-ratio settings.

### Additional archive formats

ZIP (including ZIP64), 7z, RAR, TAR, CPIO, CAB, ISO9660, AR and LHA are available through the same read-only browser, CLI, drive mounts and UNC namespace. TAR supports gzip, bzip2, xz, Zstandard, LZ4, LZMA, lzip and Unix compress filters; standalone compressed streams appear as a single file. Ordinary TAR entries use indexed physical offsets, including sparse extent maps. GZIP-compressed TAR uses an in-memory index of bounded decompressor snapshots to restart near the requested uncompressed offset, including concatenated GZIP members. The snapshot reservation shares the configured image cache budget with decoded pages. XZ-compressed TAR uses the XZ block index to locate independently compressed blocks without decompressing earlier blocks. Small blocks are cached within the configured budget, and large blocks are streamed. Seekable Zstandard TAR uses its final seek table to jump to independent frames, verifying frame checksums when present. Other compressed TAR and solid archives reuse decoder cursors and decoded-page caches; a backward cache miss can require replaying a stream. No extracted files or intermediate TAR files are written for reads.

Archive creation remains available for SquashFS, DwarFS and EROFS. The reader supports ZIP passwords (including AES), numbered byte-stream volumes such as `.7z.001` and `.zip.001`, and UDF optical images with 2048-byte logical blocks. Opening an encrypted archive in the GUI, mounting it, or accessing it through the UNC agent requests its password automatically. An incorrect password can be retried in the same dialog. Passwords are kept in Windows Credential Manager for the current sign-in session by default; select the remember option for persistence across sign-outs. The Passwords menu can remove a stored password. CLI passwords can be supplied through `--password-stdin`; `password-session` stores a session credential, `password-save` stores a persistent credential, and `password-forget` removes it. Password checking validates encrypted headers or the smallest encrypted member, while Verify checks every member. Batch extraction pauses for each locked archive and resumes from that archive after unlocking. Use `WinArchiveFSPro.exe --batch-extract OUTPUT_DIRECTORY IMAGE...` to start a batch from the command line. A direct CLI mount using `--password-stdin mount IMAGE` keeps the supplied password in memory for that mount only. Numbered parts must be in the same directory, contiguous and complete. Encrypted 7z/RAR and format-specific spanning ZIP/RAR volumes are available on Windows using an independently installed, matching-architecture 7-Zip (26.00 recommended). The application automatically locates its standard installation or uses an absolute DLL path supplied in `ARCHIVEFS_7ZIP_DLL`. Decompression uses the native in-memory stream interfaces; large solid members can require repeated decoding for random reads. UDF partition maps outside the embedded libudfread reader's supported subset are not supported. The installer offers archive-specific Explorer commands without changing existing default archive applications.

## Installation

Windows 10 1809 or newer, with native x64, x86 and ARM64 packages. Choose the installer for the operating system's architecture. Mounting and UNC access require WinFsp 2.2.26323 or a compatible newer 2.x version. The installer installs or upgrades WinFsp; the portable distribution includes its MSI in prerequisites. No .NET runtime is required.

[Releases](https://github.com/HSOS6Miyabi/WinSquashfs/releases) · [Builds](https://github.com/HSOS6Miyabi/WinSquashfs/actions) · [Project validation status](PROJECT_STATUS.md)

## UNC access

Start the independent UNC agent in the application. It stays running when the GUI closes, can start at login, and can be managed from its notification area icon.

    \\afr$\C\images\linux.squashfs\etc\os-release
    \\afr$\C\images\linux.squashfs
    \\afr$\path\archive.dwarfs
    \\afr$\UNC\NAS\backup\archive.erofs

. New local or mapped drive letters are detected automatically. Double-click a remote image or run `archivefs unc-alias IMAGE` to use an exact host/share alias such as `\\afr.NAS.localhost\backup`; `\\afr$\UNC` is the direct entry point for a host or share. Explicit image paths are recognized by content. Source reads use the hosting process's Windows credentials. Transient local sources use opportunistic locks where available, with short-lived reads and identity checks otherwise. Changed sources invalidate their cached generations. Explicit drive mounts protect the source until ejected.

## Command line and development

Run archivefs --help for commands. Use --lang zh-CN for Chinese output. See [native build instructions](native/cpp/README.md) for CMake, MSVC, vcpkg and Windows integration tests.

GPL-3.0-only. See [THIRD-PARTY.md](THIRD-PARTY.md).


### Portable devices and Android files

Start the UNC agent to browse `\\afr$\mtp` (MTP/PTP), `\\afr$\adb` (existing ADB connections), and `\\afr$\adb.r` (Android files with authorized su access). Manage these read-only namespaces and the local ADB port in the Devices page. The agent never starts or restarts an ADB server. ADB uses UTF-8 filenames and 64-bit sizes and offsets; Root access requires authorization on the Android device.

Slow archive opens display a native Windows progress notification based on the furthest successfully read offset relative to the image size. Nested SquashFS, DwarFS and EROFS images are opened directly from their parent archive readers without extracting them to disk.

Mounted archives resolve symbolic links within the archive, including absolute POSIX targets. Unresolved links and special files are visible as unavailable filesystem objects. Use `archivefs readlink IMAGE ENTRY` to inspect a link target.


### Remote connections

Use **Remote connections → New connection** to configure a storage endpoint, test directory access, and save. Select a saved connection to open its UNC path, copy the path, edit its cache settings, or use the maintenance and recovery tools. The editor confirms unsaved changes before leaving, validates duplicate names, and prevents removing or changing the identity of a connection with pending cached writes. S3 accepts an optional object prefix without a leading or trailing slash and can fill in the standard AWS regional endpoint. Browse the six protocol shares:

    \\$sfs\dav
    \\$sfs\s3
    \\$sfs\ftp
    \\$sfs\ftps
    \\$sfs\sftp
    \\$sfs\scp

Writable remote connections are mounted under `\\afw$\PROTOCOL\CONNECTION`; connections configured as read-only are mounted under `\\afr$\PROTOCOL\CONNECTION`. Their aggregate roots are `\\afw$\root` and `\\afr$\root`. The optional signed UNC filter also makes the corresponding server roots directly browsable.

WebDAV supports Range reads and advertised SabreDAV PATCH partial updates. Server-specific partial PUT is explicitly opt-in. FTP and FTPS use MLSD listings, REST reads and APPE for append writes. S3 uses Signature V4, path-style bucket URLs, ListObjectsV2, Range reads, PUT and CopyObject. S3 uploads of 64 MiB or larger use multipart upload. Exclusive and large copies use multipart server-side copying, with a destination precondition on completion. Directory rename copies every object before checking source versions and conditionally deleting original objects; it is not atomic. Empty directories use zero-byte objects with a trailing `/` key. Creating a file or subdirectory removes the redundant parent marker after the child is committed. Removing or moving the last child recreates the parent marker so that the empty directory remains visible. Cleanup uses conditional deletion and preserves nonempty trailing-slash objects. Concurrent operations by other clients are subject to S3's lack of atomic multi-object transactions.

SFTP uses positioned I/O. Server-side copy prefers the negotiated copy-data extension and optionally uses SSH commands when the extension is unavailable. SCP uses positioned SSH commands and SCP upload, with optional authorized non-interactive sudo. The SSH command root can differ from the SFTP-visible root.

Connection settings include read-only mode, timeout, metadata expiration and separate read and write cache limits. Automatic mode prefers direct writes; writeback stages a complete file locally and uploads on flush; direct mode rejects operations requiring staging. Writeback data and recovery records are flushed locally before successful cached writes return. After restart or an ambiguous upload failure, intact pending writes can be reopened for reading and explicitly retried. Recovery checks the connection identity and original version, and compares content when the previous upload may have succeeded. Use archivefs remote-retry PROTOCOL CONNECTION /path, or the Retry pending upload action. Use archivefs remote-discard PROTOCOL CONNECTION /path --confirm to explicitly discard an intact pending write. The server-side copy action, archivefs remote-copy command and Explorer's Paste copy on server context-menu command operate through the running UNC agent, sharing its file state and caches. The Explorer command accepts copied files and directories within the same saved connection and does not overwrite existing destinations. WebDAV uses a native collection COPY, S3 copies the objects under the source prefix, and SSH copies directory contents into a server-side staging directory before renaming it into place. SFTP file copies continue to prefer the copy-data extension. WebDAV and S3 collection copies can leave a partial destination if the server fails; the source is retained and errors are reported. Paths for these commands use the displayed Windows names with slash separators. SFTP and SCP support access and modification time updates; FTP/FTPS report MLSD modification times and support updates on servers accepting MFMT. Times have one-second resolution. Creation/change times, Windows-specific attributes and ACL changes are limited. The remote volume capacity is nominal, not the server quota.

Use \\$sfs\archives\PROTOCOL\CONNECTION to browse remote archives, including nested archives, through a read-only view. The original protocol shares retain normal file read/write semantics. Opening an associated remote archive maps to this view. Archive reads use the remote connection's random-access data and memory cache; they do not extract archives to local disk. Numbered volumes such as `.zip.001` and `.7z.001` can be opened from any member of a complete set in the same remote directory. Format-specific spanned ZIP and RAR volumes use the native Windows 7-Zip provider.

Credentials use Windows DPAPI. SSH requires a trusted SHA256 host fingerprint; TLS validates certificates and hostnames, optionally using a private CA file. Use HTTPS or FTPS on untrusted networks.

### Explorer Mount command

Setup offers an optional **Mount (WinArchiveFSPro)** command for supported file types. Existing choices are retained during upgrades. In **Tools and about → File Explorer integration**, the command can be registered or removed with administrator approval. On Windows 11, the signed distribution also installs a native Explorer command package for the modern context menu. Unsigned distributions use the classic command under **Show more options**. The package is selected for the native system architecture (x64 or ARM64), provisioned for all users, and registered for the installing user. Other users may need to sign out and back in. Uninstalling removes the command. For unattended installations, use `/MOUNTMENU=1` or `/MOUNTMENU=0`.
