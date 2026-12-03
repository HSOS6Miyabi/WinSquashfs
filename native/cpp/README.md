# WinArchiveFSPro — C++ native application

WinArchiveFSPro manages read-only archives and filesystem images together with writable or read-only remote filesystems. The native C++23 core is shared by the command-line program, the WinUI 3 application and the WinFsp UNC background process.

## Core build and tests

CMake 3.22 or newer, a C++23 compiler, libarchive and Python 3 are required. Remote filesystem support also uses libcurl, libssh2 and libxml2. Linux builds require OpenSSL. Windows application builds require the Windows SDK, MSVC, WinFsp SDK, nlohmann-json and the vcpkg packages selected by the build script.

```sh
cmake -S native/cpp -B build/native -DCMAKE_BUILD_TYPE=Release
cmake --build build/native --parallel
ctest --test-dir build/native --output-on-failure
```

The test configuration builds independent deterministic decoder and creator implementations. It covers cache concurrency, positioned reads, file identity, image-tree navigation, extraction, command-line parsing, binary TAR streaming, compression preset arguments and projected filesystem paths.

For a Windows application build, set `ARCHIVEFS_WITH_DWARFS=ON` and provide the official DwarFS 0.15.10 CMake package. The SquashFS and EROFS libraries use the existing native decoder interfaces. The SquashFS adapter provides independent read contexts for parallel decompression.

### Additional archive formats

ZIP (including ZIP64), 7z, RAR, TAR, CPIO, CAB, ISO9660, AR and LHA are available through the same read-only browser, CLI, drive mounts and UNC namespace. TAR supports gzip, bzip2, xz, Zstandard, LZ4, LZMA, lzip and Unix compress filters; standalone compressed streams appear as a single file. Ordinary TAR entries use indexed physical offsets, including sparse extent maps. GZIP-compressed TAR uses an in-memory index of bounded decompressor snapshots to restart near the requested uncompressed offset, including concatenated GZIP members. The snapshot reservation shares the configured image cache budget with decoded pages. XZ-compressed TAR uses the XZ block index to locate independently compressed blocks without decompressing earlier blocks. Small blocks are cached within the configured budget, and large blocks are streamed. Seekable Zstandard TAR uses its final seek table to jump to independent frames, verifying frame checksums when present. Other compressed TAR and solid archives reuse decoder cursors and decoded-page caches; a backward cache miss can require replaying a stream. No extracted files or intermediate TAR files are written for reads.

Archive creation remains available for SquashFS, DwarFS and EROFS. Creating encrypted archives, split or multi-volume archives, and UDF images is not supported. Reading encrypted ZIP archives, numbered byte-stream volumes and supported UDF images is available through the native readers; encrypted 7z/RAR and format-specific spanning ZIP/RAR use the matching-architecture 7-Zip provider on Windows. The installer offers archive-specific Explorer commands without changing existing default archive applications.

## Windows distribution

Build the native SquashFS and EROFS dependencies with `scripts/build-native.sh` (MSYS2) and `scripts/build-erofs.sh` (Linux with Docker). Install WinFsp using `scripts/install-winfsp.ps1`, then use `native/cpp/scripts/build.ps1` in an MSVC developer environment. The build produces the native DLL, `archivefs.exe`, `WinArchiveFSPro.exe`, `WinArchiveFSPro.Unc.exe`, and the required compression tools in `artifacts/dist`.

The Windows workflow builds the official DwarFS library, runs the core tests and the real-archive integration tests, builds the installer, and verifies the installed application.

## Command-line usage

```text
archivefs info IMAGE
archivefs list IMAGE [DIRECTORY]
archivefs search IMAGE QUERY [DIRECTORY]
archivefs read IMAGE ENTRY OFFSET COUNT
archivefs verify IMAGE
archivefs unpack IMAGE DESTINATION
archivefs batch-unpack OUTPUT_DIRECTORY IMAGE...
archivefs create SquashFS|DwarFS|EROFS PRESET OUTPUT SOURCE...
archivefs batch-create SquashFS|DwarFS|EROFS PRESET OUTPUT_DIRECTORY SOURCE...
archivefs pack SOURCE OUTPUT [CODEC]
archivefs mount IMAGE [DRIVE:]
archivefs eject DRIVE:
archivefs unc-start
archivefs unc-stop
archivefs unc-status
archivefs unc-path IMAGE
archivefs unc-alias IMAGE
archivefs unc-open IMAGE
archivefs remote-list
archivefs remote-copy PROTOCOL CONNECTION /source /destination [--replace]
archivefs remote-retry PROTOCOL CONNECTION /path
archivefs remote-discard PROTOCOL CONNECTION /path --confirm
archivefs devices mtp|adb|adb.r
archivefs serve ALIAS ROOT [IDLE_SECONDS]
archivefs doctor
```

Use `--lang en-US`, `--lang zh-CN` or `--lang system` to select the command-line language. The portable core test executable is named `archivefs-read`.

## Architecture

- `RandomAccessSource` and `ReadSession`: positioned reads, scoped source handles and identity validation; Windows opportunistic locks release transient sources when conflicting operations occur.
- `ArchiveBackend`: format-specific metadata and regular-file access, including the official DwarFS file-view interface.
- `ArchiveReader`: concurrent page caching, capacity-based eviction and request coalescing.
- `ArchiveTree`: directory indexing, Windows filename encoding, recursive search, verification and extraction.
- `ImageCreator`: eight compression presets, format-specific options, multiple sources, individual archive batches, binary TAR streaming, child-process cancellation and atomic output publication.
- `Projection` and `ImagePool`: archive, device and remote filesystem projection, concurrent image opening, active leases, aggregate decoded-data cache reservations and idle expiration.
- `NativeMount`: WinFsp native callbacks and volume lifecycle.
- `Settings`, `MountedVolume` and the UNC agent: per-user settings, background access, notification area controls, mount management and Explorer integration.

The UNC agent separates volume semantics by host name. Read-only local archives, mapped drives, MTP/PTP, ADB, remote archive views and remote profiles configured as read-only use `\\afr$`; writable remote profiles use `\\afw$`. Local and network archive paths include `\\afr$\C`, `\\afr$\UNC\SERVER\SHARE\IMAGE` and configured aliases. Remote connections are exposed as `\\afr$\PROTOCOL\CONNECTION` or `\\afw$\PROTOCOL\CONNECTION`, with aggregate roots at `\\afr$\root` and `\\afw$\root`. Qualified read-only aliases such as `\\afr.NAS.localhost\backup\archive.squashfs` remain available. The former `\\$sfs`, `\\sfs$` and `\\sfs.localhost` names are retired. No extracted file tree is stored on disk to serve filesystem reads.

### Remote filesystem implementation

Remote profiles use one of six protocols: WebDAV, S3, FTP, FTPS, SFTP or SCP. Read-only profiles are projected under `\\afr$`; writable profiles are projected under `\\afw$`. The same profile configuration is used by the WinUI editor, the UNC agent and remote archive views.

S3 uses libcurl Signature V4 signing. A profile stores the service endpoint, bucket, optional object prefix, addressing mode, optional signing region, credentials and Multipart Upload settings. Path-style addressing builds `endpoint/bucket/key`; virtual-hosted-style addressing builds `bucket.endpoint/key`. A blank signing region uses `us-east-1` as the SigV4 compatibility scope. This supports S3-compatible services that do not expose a region setting without requiring the user to enter a region that the service does not provide.

Object reads use HTTP Range. Uploads below the configured threshold use PUT. Uploads at or above the threshold use native S3 Multipart Upload, with a default threshold of 64 MiB and a default preferred part size of 16 MiB. Both settings accept 5–5120 MiB. The implementation increases the part size when required to keep the number of parts at or below 10,000 and aborts an incomplete multipart upload after a failed operation. Large conditional server-side copies use multipart copy where necessary.

S3 list requests use ListObjectsV2 with the bucket query attached directly to the bucket URL, for example `endpoint/bucket?list-type=2...` in path-style mode. WebDAV and S3 replay any HTTP 300–399 response that includes a `Location` target, without restricting the destination host. Redirected requests retain credentials, the original request method and any upload body. S3 XML errors are parsed through libxml2. Authorization failures retain the service error code, message and reported bucket region so the GUI can distinguish errors such as `SignatureDoesNotMatch` from a generic permission failure.

S3 cannot modify arbitrary bytes inside an existing object. The remote projection therefore stages random writes in its local write cache and uploads the resulting complete object on flush. The writeback recovery record identifies the remote connection and source revision so interrupted or ambiguous uploads can be retried without silently replacing a changed object.

WebDAV supports HTTP Range and the advertised SabreDAV partial-update extension. FTP and FTPS use MLSD, REST and APPE where applicable. SFTP implements positioned I/O and can use the negotiated `copy-data` extension. SCP uses SSH commands for positioned access and SCP for upload. The remote projection provides common cache, recovery, namespace and server-side copy behavior above these transports.

### Symbolic links and special objects

`archivefs readlink IMAGE ENTRY` prints the stored link target. Mounted and UNC archives resolve relative and absolute POSIX symbolic links inside their own image, using exact original filename bytes. Dangling links, cycles, paths escaping the image, and non-file special objects remain visible but cannot be opened for data access. They are not exposed as host devices or Windows reparse points. Extraction copies regular files and directories.


### Physical Windows and Android validation

Run the `Physical Windows device and desktop integration` workflow on an interactive, dedicated x64 Windows test computer with the `archivefs-hardware` runner label, installed WinFsp, Windows SDK, vcpkg, and Visual Studio C++ tools. Supply a successful native integration run ID for the checked-out commit. Desktop tests require Windows 10 build 17763 or newer (before Windows 11), enabled notifications, and at least two monitors configured at distinct DPI values. The native test checks Windows notification creation, accepted progress updates, and removal using notification history; WinUI interaction tests check the actual monitor and DPI after moving the window.

For MTP/PTP, preload a nonempty test file onto the physical device, connect and unlock the device, and authorize access. Supply its path relative to This PC, its corresponding path relative to the `\\afr$\mtp` share, size, and SHA-256. The test copies the same file through Explorer's shell namespace and through the UNC projection in both orders, validates both copies, and verifies parallel random reads. Measurements are saved as JSON. No files are written to the device. Use a dedicated account with the archive agent initially stopped. The script restores its original settings. To cover MTP and PTP, run with a device in each mode. These tests are deliberately separate from hosted CI because virtual runners do not provide these physical devices or display configurations.

The physical Android workflow accepts a designated device serial and validates authorized root access with Magisk or KernelSU. See `.github/workflows/android-hardware.yml`.

### Authenticode signing

The `Authenticode signing of tested distributions` workflow prepares signed x64, x86, and ARM64 release candidates on a dedicated `archivefs-signing` Windows runner. Restrict the `code-signing` environment to trusted release branches and require approval. Install NSIS 3.08 or newer, the Windows SDK, Visual Studio C++ tools, and a trusted code signing certificate with its private key in the runner account's CurrentUser/My certificate store. Set the environment variable `ARCHIVEFS_SIGNING_CERT_SHA1` to that certificate's thumbprint (the SHA-1 thumbprint identifies the certificate; signatures and RFC 3161 timestamps use SHA-256). Do not upload a private key to the repository. The signing workflow accepts only successful artifact-producing runs for its exact commit. It preserves the unsigned input, signs the application binaries, rebuilds and signs the installers and embedded uninstallers, verifies publisher and timestamp, and uploads the signed distributions and SHA-256 manifest for release review. It does not publish a release or overwrite an existing third-party signature.


### Release candidates

The native integration workflow builds x64, x86 and ARM64 distributions, then runs architecture-specific portable/UI, installer/Shell and ARM64 Explorer validation in independent jobs before assembling a release candidate. Full validation runs are isolated from ordinary quick validation. Formal publication uses a separate concurrency group, and a newer publication supersedes an older publication on the same ref. On development branches the workflow uploads the three installers, three portable ZIP files, `SHA256SUMS.txt` and `SOURCE_COMMIT.txt` in the `WinArchiveFSPro-release-candidate` artifact.

Verified native, EROFS, DwarFS/vcpkg and architecture decoder dependency bundles are restored from the latest published product Release after their cache keys, asset SHA-256 values and archive manifests are checked. A successful complete validation on `main` publishes missing bundles to the current latest Release and then re-downloads them on x64, x86 and ARM64 for mounted-filesystem validation. Formal publication creates the new product Release first and then attaches the verified `archivefs-dependency-*.zip` bundles to it. The three installers, three portable ZIP files and `SHA256SUMS.txt` remain mandatory user-facing release assets. The optional UNC alias minifilter is built and signed separately; see [its build and deployment documentation](../unc-filter/README.md).

### Remote write recovery and copy

The protocol integration workflow exercises WebDAV, FTP, FTPS, S3-compatible storage, SFTP and SCP. The HTTP transport suite exercises cross-host 300, 301, 302, 303, 305, 307 and 308 redirects for WebDAV and S3, including credentials, request methods and upload bodies. The transport itself follows every 300–399 response that supplies a `Location` target. The S3 suite includes a strict path-style server that rejects a trailing slash before bucket query parameters, a regionless SigV4 profile, detailed authorization-error parsing, configurable Multipart Upload and ordinary object operations. The WebDAV fixture checks cache policy, restart recovery, lost upload replies and concurrent version changes. Windows tests exercise mounted remote operations and the remote profile GUI on x64, x86 and ARM64.

Production packages use the signed WinFsp 2.2 runtime and a private device control for explicit server-side copy so the mounted projection can coordinate cache flushing and destination conflicts. The separately tested WinFsp source extension adds standard `FSCTL_OFFLOAD_READ` and `FSCTL_OFFLOAD_WRITE`; ARM64 integration verifies the standard ODX path and S3 conditional server-side copy. S3 recursive rename consists of multiple object operations and is not atomic. Failed recursive copies retain the source. Recovery records remain available for explicit retry or discard when a cached write has not reached a confirmed final state.
