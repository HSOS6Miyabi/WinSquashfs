# WinArchiveFSPro — C++ native application

WinArchiveFSPro manages read-only SquashFS, DwarFS and EROFS filesystem images. The native C++23 core is shared by the command-line program, the WinUI 3 application and the WinFsp UNC background process.

## Core build and tests

CMake 3.22 or newer, a C++23 compiler, libarchive and Python 3 are required. Linux builds also require OpenSSL. Windows application builds require the Windows SDK, MSVC, WinFsp SDK and nlohmann-json.

```sh
cmake -S native/cpp -B build/native -DCMAKE_BUILD_TYPE=Release
cmake --build build/native --parallel
ctest --test-dir build/native --output-on-failure
```

The test configuration builds independent deterministic decoder and creator implementations. It covers cache concurrency, positioned reads, file identity, image-tree navigation, extraction, command-line parsing, binary TAR streaming, compression preset arguments and projected filesystem paths.

For a Windows application build, set `ARCHIVEFS_WITH_DWARFS=ON` and provide the official DwarFS 0.15.10 CMake package. The SquashFS and EROFS libraries use the existing native decoder interfaces. The SquashFS adapter provides independent read contexts for parallel decompression.

### Additional archive formats

ZIP (including ZIP64), 7z, RAR, TAR, CPIO, CAB, ISO9660, AR and LHA are available through the same read-only browser, CLI, drive mounts and UNC namespace. TAR supports gzip, bzip2, xz, Zstandard, LZ4, LZMA, lzip and Unix compress filters; standalone compressed streams appear as a single file. Ordinary TAR entries use indexed physical offsets, including sparse extent maps. GZIP-compressed TAR uses an in-memory index of bounded decompressor snapshots to restart near the requested uncompressed offset, including concatenated GZIP members. The snapshot reservation shares the configured image cache budget with decoded pages. XZ-compressed TAR uses the XZ block index to locate independently compressed blocks without decompressing earlier blocks. Small blocks are cached within the configured budget, and large blocks are streamed. Seekable Zstandard TAR uses its final seek table to jump to independent frames, verifying frame checksums when present. Other compressed TAR and solid archives reuse decoder cursors and decoded-page caches; a backward cache miss can require replaying a stream. No extracted files or intermediate TAR files are written for reads.

Archive creation remains available for SquashFS, DwarFS and EROFS. Encrypted archives requiring passwords, split/multi-volume archives and UDF-only discs are not supported. The installer offers archive-specific Explorer commands without changing existing default archive applications.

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
- `Projection` and `ImagePool`: read-only drive and UNC namespace projection, concurrent image opening, active leases, aggregate decoded-data cache reservations and idle expiration.
- `NativeMount`: WinFsp native callbacks and volume lifecycle.
- `Settings`, `MountedVolume` and the UNC agent: per-user settings, background access, notification area controls, mount management and Explorer integration.

The UNC agent exposes read-only archive paths under `\\afr# WinArchiveFSPro — C++ native application

WinArchiveFSPro manages read-only SquashFS, DwarFS and EROFS filesystem images. The native C++23 core is shared by the command-line program, the WinUI 3 application and the WinFsp UNC background process.

## Core build and tests

CMake 3.22 or newer, a C++23 compiler, libarchive and Python 3 are required. Linux builds also require OpenSSL. Windows application builds require the Windows SDK, MSVC, WinFsp SDK and nlohmann-json.

```sh
cmake -S native/cpp -B build/native -DCMAKE_BUILD_TYPE=Release
cmake --build build/native --parallel
ctest --test-dir build/native --output-on-failure
```

The test configuration builds independent deterministic decoder and creator implementations. It covers cache concurrency, positioned reads, file identity, image-tree navigation, extraction, command-line parsing, binary TAR streaming, compression preset arguments and projected filesystem paths.

For a Windows application build, set `ARCHIVEFS_WITH_DWARFS=ON` and provide the official DwarFS 0.15.10 CMake package. The SquashFS and EROFS libraries use the existing native decoder interfaces. The SquashFS adapter provides independent read contexts for parallel decompression.

### Additional archive formats

ZIP (including ZIP64), 7z, RAR, TAR, CPIO, CAB, ISO9660, AR and LHA are available through the same read-only browser, CLI, drive mounts and UNC namespace. TAR supports gzip, bzip2, xz, Zstandard, LZ4, LZMA, lzip and Unix compress filters; standalone compressed streams appear as a single file. Ordinary TAR entries use indexed physical offsets, including sparse extent maps. GZIP-compressed TAR uses an in-memory index of bounded decompressor snapshots to restart near the requested uncompressed offset, including concatenated GZIP members. The snapshot reservation shares the configured image cache budget with decoded pages. XZ-compressed TAR uses the XZ block index to locate independently compressed blocks without decompressing earlier blocks. Small blocks are cached within the configured budget, and large blocks are streamed. Seekable Zstandard TAR uses its final seek table to jump to independent frames, verifying frame checksums when present. Other compressed TAR and solid archives reuse decoder cursors and decoded-page caches; a backward cache miss can require replaying a stream. No extracted files or intermediate TAR files are written for reads.

Archive creation remains available for SquashFS, DwarFS and EROFS. Encrypted archives requiring passwords, split/multi-volume archives and UDF-only discs are not supported. The installer offers archive-specific Explorer commands without changing existing default archive applications.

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
- `Projection` and `ImagePool`: read-only drive and UNC namespace projection, concurrent image opening, active leases, aggregate decoded-data cache reservations and idle expiration.
- `NativeMount`: WinFsp native callbacks and volume lifecycle.
- `Settings`, `MountedVolume` and the UNC agent: per-user settings, background access, notification area controls, mount management and Explorer integration.

, including drive mappings, configured aliases and `\\afr$\UNC`. Network images can also use qualified aliases such as `\\afr.NAS.localhost\backup\archive.squashfs`. Writable remote filesystem volumes use `\\afw# WinArchiveFSPro — C++ native application

WinArchiveFSPro manages read-only SquashFS, DwarFS and EROFS filesystem images. The native C++23 core is shared by the command-line program, the WinUI 3 application and the WinFsp UNC background process.

## Core build and tests

CMake 3.22 or newer, a C++23 compiler, libarchive and Python 3 are required. Linux builds also require OpenSSL. Windows application builds require the Windows SDK, MSVC, WinFsp SDK and nlohmann-json.

```sh
cmake -S native/cpp -B build/native -DCMAKE_BUILD_TYPE=Release
cmake --build build/native --parallel
ctest --test-dir build/native --output-on-failure
```

The test configuration builds independent deterministic decoder and creator implementations. It covers cache concurrency, positioned reads, file identity, image-tree navigation, extraction, command-line parsing, binary TAR streaming, compression preset arguments and projected filesystem paths.

For a Windows application build, set `ARCHIVEFS_WITH_DWARFS=ON` and provide the official DwarFS 0.15.10 CMake package. The SquashFS and EROFS libraries use the existing native decoder interfaces. The SquashFS adapter provides independent read contexts for parallel decompression.

### Additional archive formats

ZIP (including ZIP64), 7z, RAR, TAR, CPIO, CAB, ISO9660, AR and LHA are available through the same read-only browser, CLI, drive mounts and UNC namespace. TAR supports gzip, bzip2, xz, Zstandard, LZ4, LZMA, lzip and Unix compress filters; standalone compressed streams appear as a single file. Ordinary TAR entries use indexed physical offsets, including sparse extent maps. GZIP-compressed TAR uses an in-memory index of bounded decompressor snapshots to restart near the requested uncompressed offset, including concatenated GZIP members. The snapshot reservation shares the configured image cache budget with decoded pages. XZ-compressed TAR uses the XZ block index to locate independently compressed blocks without decompressing earlier blocks. Small blocks are cached within the configured budget, and large blocks are streamed. Seekable Zstandard TAR uses its final seek table to jump to independent frames, verifying frame checksums when present. Other compressed TAR and solid archives reuse decoder cursors and decoded-page caches; a backward cache miss can require replaying a stream. No extracted files or intermediate TAR files are written for reads.

Archive creation remains available for SquashFS, DwarFS and EROFS. Encrypted archives requiring passwords, split/multi-volume archives and UDF-only discs are not supported. The installer offers archive-specific Explorer commands without changing existing default archive applications.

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
- `Projection` and `ImagePool`: read-only drive and UNC namespace projection, concurrent image opening, active leases, aggregate decoded-data cache reservations and idle expiration.
- `NativeMount`: WinFsp native callbacks and volume lifecycle.
- `Settings`, `MountedVolume` and the UNC agent: per-user settings, background access, notification area controls, mount management and Explorer integration.

; read-only remote connections and archive views use `\\afr# WinArchiveFSPro — C++ native application

WinArchiveFSPro manages read-only SquashFS, DwarFS and EROFS filesystem images. The native C++23 core is shared by the command-line program, the WinUI 3 application and the WinFsp UNC background process.

## Core build and tests

CMake 3.22 or newer, a C++23 compiler, libarchive and Python 3 are required. Linux builds also require OpenSSL. Windows application builds require the Windows SDK, MSVC, WinFsp SDK and nlohmann-json.

```sh
cmake -S native/cpp -B build/native -DCMAKE_BUILD_TYPE=Release
cmake --build build/native --parallel
ctest --test-dir build/native --output-on-failure
```

The test configuration builds independent deterministic decoder and creator implementations. It covers cache concurrency, positioned reads, file identity, image-tree navigation, extraction, command-line parsing, binary TAR streaming, compression preset arguments and projected filesystem paths.

For a Windows application build, set `ARCHIVEFS_WITH_DWARFS=ON` and provide the official DwarFS 0.15.10 CMake package. The SquashFS and EROFS libraries use the existing native decoder interfaces. The SquashFS adapter provides independent read contexts for parallel decompression.

### Additional archive formats

ZIP (including ZIP64), 7z, RAR, TAR, CPIO, CAB, ISO9660, AR and LHA are available through the same read-only browser, CLI, drive mounts and UNC namespace. TAR supports gzip, bzip2, xz, Zstandard, LZ4, LZMA, lzip and Unix compress filters; standalone compressed streams appear as a single file. Ordinary TAR entries use indexed physical offsets, including sparse extent maps. GZIP-compressed TAR uses an in-memory index of bounded decompressor snapshots to restart near the requested uncompressed offset, including concatenated GZIP members. The snapshot reservation shares the configured image cache budget with decoded pages. XZ-compressed TAR uses the XZ block index to locate independently compressed blocks without decompressing earlier blocks. Small blocks are cached within the configured budget, and large blocks are streamed. Seekable Zstandard TAR uses its final seek table to jump to independent frames, verifying frame checksums when present. Other compressed TAR and solid archives reuse decoder cursors and decoded-page caches; a backward cache miss can require replaying a stream. No extracted files or intermediate TAR files are written for reads.

Archive creation remains available for SquashFS, DwarFS and EROFS. Encrypted archives requiring passwords, split/multi-volume archives and UDF-only discs are not supported. The installer offers archive-specific Explorer commands without changing existing default archive applications.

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
- `Projection` and `ImagePool`: read-only drive and UNC namespace projection, concurrent image opening, active leases, aggregate decoded-data cache reservations and idle expiration.
- `NativeMount`: WinFsp native callbacks and volume lifecycle.
- `Settings`, `MountedVolume` and the UNC agent: per-user settings, background access, notification area controls, mount management and Explorer integration.

. No extracted file tree is stored on disk to serve filesystem reads.

### Symbolic links and special objects

`archivefs readlink IMAGE ENTRY` prints the stored link target. Mounted and UNC archives resolve relative and absolute POSIX symbolic links inside their own image, using exact original filename bytes. Dangling links, cycles, paths escaping the image, and non-file special objects remain visible but cannot be opened for data access. They are not exposed as host devices or Windows reparse points. Extraction copies regular files and directories.


### Physical Windows and Android validation

Run the `Physical Windows device and desktop integration` workflow on an interactive, dedicated x64 Windows test computer with the `archivefs-hardware` runner label, installed WinFsp, Windows SDK, vcpkg, and Visual Studio C++ tools. Supply a successful native integration run ID for the checked-out commit. Desktop tests require Windows 10 build 17763 or newer (before Windows 11), enabled notifications, and at least two monitors configured at distinct DPI values. The native test checks Windows notification creation, accepted progress updates, and removal using notification history; WinUI interaction tests check the actual monitor and DPI after moving the window.

For MTP/PTP, preload a nonempty test file onto the physical device, connect and unlock the device, and authorize access. Supply its path relative to This PC, its corresponding path relative to the `mtp` UNC share, size, and SHA-256. The test copies the same file through Explorer's shell namespace and through the UNC projection in both orders, validates both copies, and verifies parallel random reads. Measurements are saved as JSON. No files are written to the device. Use a dedicated account with the archive agent initially stopped. The script restores its original settings. To cover MTP and PTP, run with a device in each mode. These tests are deliberately separate from hosted CI because virtual runners do not provide these physical devices or display configurations.

The physical Android workflow accepts a designated device serial and validates authorized root access with Magisk or KernelSU. See `.github/workflows/android-hardware.yml`.

### Authenticode signing

The `Authenticode signing of tested distributions` workflow prepares signed x64, x86, and ARM64 release candidates on a dedicated `archivefs-signing` Windows runner. Restrict the `code-signing` environment to trusted release branches and require approval. Install NSIS 3.08 or newer, the Windows SDK, Visual Studio C++ tools, and a trusted code signing certificate with its private key in the runner account's CurrentUser/My certificate store. Set the environment variable `ARCHIVEFS_SIGNING_CERT_SHA1` to that certificate's thumbprint (the SHA-1 thumbprint identifies the certificate; signatures and RFC 3161 timestamps use SHA-256). Do not upload a private key to the repository. The signing workflow accepts only successful artifact-producing runs for its exact commit. It preserves the unsigned input, signs the application binaries, rebuilds and signs the installers and embedded uninstallers, verifies publisher and timestamp, and uploads the signed distributions and SHA-256 manifest for release review. It does not publish a release or overwrite an existing third-party signature.


### Release candidates

The native integration workflow builds all three architectures in one run, checks the x64 installation and upgrade paths, and requires successful architecture-specific distribution tests before assembling a release candidate. On development branches the workflow uploads the three installers, three portable ZIP files, SHA256SUMS.txt and SOURCE_COMMIT.txt in the `WinArchiveFSPro-release-candidate` artifact. The development workflow does not publish a release. The optional UNC alias minifilter is built and signed separately; see [its build and deployment documentation](../unc-filter/README.md).

### Remote write recovery and copy

The protocol integration workflow exercises independent FTP, FTPS, S3-compatible test, SFTP and SCP servers. The WebDAV fixture checks cache policy, process restart recovery, lost upload replies and concurrent version changes. Windows tests also exercise native mounted operations and the remote profile GUI. Server-side copy uses a private WinFsp device control so the mounted projection coordinates cache flushing and destination conflicts. Stock WinFsp 2.2 does not forward native ODX FSCTLs through its user-mode Control callback; use the explicit copy command or the GUI. S3 recursive rename is not atomic; copy failures retain source objects, and a concurrent change during deletion may leave duplicate objects. Incomplete or duplicate recovery records remain on disk for manual inspection and prevent conflicting writes when their target can be identified.
