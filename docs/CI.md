# Continuous integration

## Development and release validation

Ordinary changes on `main`, branches under `ci/`, and pull requests targeting `main` run the Windows x64 core tests and a framework-dependent WinUI compilation. Markdown-only and `docs/` changes do not start a development build. The existing Android, native SquashFS creator, UNC and WinFsp ODX workflows continue to run for their respective source changes.

Run the complete release validation with the `full_validation` input in the native build workflow, or include `[full-ci]` in the final commit message on a CI branch. The latter also works on `main` without publishing. Publishing requires `[release]` on `main`, the `publish` workflow input on `main`, or the matching version tag. All release-required jobs must succeed before distribution.

Quick validation uses one replaceable `windows-core` job per source branch. A branch push and its pull request therefore share the same quick-validation group, and the newer run supersedes the older duplicate. Complete validation runs use run-specific job groups and continue independently of later quick or complete validation runs. Formal publication uses its own group: a newer formal publication cancels an older formal publication on the same ref, while ordinary development and complete validation do not cancel it. If `main` advances before a main-branch publication schedules expensive jobs, its mode job stops the stale publication; the release script repeats the same source check immediately before modifying a Release.

## Dependency caches

The WinFsp MSI cache key contains the runtime version and full SHA-256 from `Directory.Build.props`. Every installation verifies the actual MSI hash and installed architecture/version. Product version changes do not invalidate this cache.

Native decoder binaries, the official DwarFS library, vcpkg-installed dependencies, WinUI NuGet packages, compiler results and the NSIS installer are cached independently. Decoder caches use source and build-script hashes; dependencies are reused only on a matching cache key. A cache miss rebuilds or downloads the dependency. Product binaries and release packages are built from the selected source commit and remain subject to the full release tests.

## Architecture distribution validation

The x86 and ARM64 application, installer, and shell test executables are compiled once per architecture. The reusable production-decoder workflow passes the resulting distribution to three independent validation jobs: portable application and localized UI, installed application and Explorer shell commands, and the ARM64 signed test Explorer command package. The validation jobs run on separate disposable Windows runners, which isolate desktop state, installed software, and mount/registration state. All jobs must complete successfully before the main release workflow assembles or publishes any distribution.

## Persistent native dependency bundles

The latest published product Release stores tested x64 native tools, x64 EROFS binaries, x86/ARM64 native decoders, and x64/x86/ARM64 DwarFS plus vcpkg build dependencies as content-addressed bundles. CI restores a matching bundle when the exact Actions cache entry is unavailable, verifies the Release asset SHA-256 and archive manifest, then saves the restored dependency to Actions cache. A missing or invalid bundle causes a normal dependency build. Every bundle contains license files and its source commit.

A successful complete validation on `main` publishes missing bundles to the current latest product Release. During formal publication, the product Release is published first, then the verified dependency bundles are attached to that newly published latest Release. A separate three-architecture validation job restores the published bundles from the latest Release on fresh Windows runners and exercises real archives and mounted filesystems. The three installers, three portable archives and `SHA256SUMS.txt` remain mandatory user-facing assets; verified cache assets use the `archivefs-dependency-*.zip` naming scheme.

The **Seed latest product Release dependency cache** workflow can initialize or extend the latest product Release from a previously validated native build. It accepts only a source commit already included in `main`, verifies the producer test results and dependency build inputs against the current Git tree, publishes the verified bundles, restores them on x64, x86 and ARM64 Windows runners, and exercises real archive creation, reading, extraction and mounted filesystems with the validated application artifacts.


## Remote filesystem and interface validation

The remote protocol workflow exercises WebDAV, FTP, FTPS, S3-compatible storage, SFTP and SCP against local protocol servers. The S3 suite checks strict path-style bucket URLs, empty signing-region configuration, detailed authorization errors, multipart uploads and server-side copy. A dedicated HTTP fixture returns every status code from 300 through 399 with a cross-host `Location` target; WebDAV and S3 must replay the original method, credentials and upload body for each response by default. Opt-out tests also verify that host and port changes are rejected before any request reaches the redirect target, while same-origin redirects still work. GUI tests check the default and saved opt-out. The Windows integration tests exercise actual mounted filesystem operations through WinFsp.

Complete validation also runs localized GUI tests on x64, x86 and ARM64. These verify startup window bounds and centering, mandatory two-column startup layout when at least 820 DIP of monitor work width is available, wide and compact layouts, archive browsing, preview and mounting, UNC and device pages, and remote connection editing. Archive-browser tests open the context menu from the file-list area, check command availability, verify that right-click selects the target item, execute recursive search from the menu and mount through the automatic-drive command. Hosted desktops with a supported smaller display mode also exercise actual compact-display startup and restore the original display mode before continuing. The S3 editor tests cover saved credentials, optional signing region, addressing mode and multipart settings. Actual mixed-DPI monitors and physical devices are covered separately by the dedicated hardware workflows.

## Dedicated physical and signing validation

The following manually dispatched workflows complement hosted CI. Their self-hosted runner labels identify isolated test environments. Use a successful native integration run containing the appropriate distribution artifacts for the exact checked-out source commit when a workflow requests a run ID. A quick development run is not sufficient.

| Workflow | Runner and prerequisites | Required inputs |
| --- | --- | --- |
| Physical Windows device and desktop integration | `archivefs-hardware`, interactive x64 Windows account, WinFsp, Windows SDK and vcpkg; Windows 10 build 17763 or later for desktop notification and mixed-DPI testing; connected MTP/PTP device for device testing | `run_id`, `mode`; for MTP/PTP, `shell_path`, `projected_path`, `size`, `sha256` describing the same preloaded test file |
| Physical Android device integration | `archivefs-android`, Linux runner, authorized dedicated Android device with Magisk or KernelSU and an existing local ADB server | `serial`, `manager`, `port` |
| Signed UNC filter live integration | `archivefs-kernel`, interactive x64 Windows test computer with the Microsoft-signed UNC filter installed and loaded | `run_id`, `require_unqualified` |
| Authenticode signing of tested distributions | `archivefs-signing`, Windows x64 runner, NSIS toolchain, approved `code-signing` environment, and an accessible signing certificate identified by the `ARCHIVEFS_SIGNING_CERT_SHA1` environment variable configured for the workflow | `run_id`; optional `alternate_run_id` for the tested x86 and ARM64 packages |

Use the repository's Actions interface to select the workflow and its source ref. Keep physical-device and production-signing items pending in `PROJECT_STATUS.md` until the corresponding workflow has actually succeeded.
