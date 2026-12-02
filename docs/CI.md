# Continuous integration

## Development and release validation

Ordinary changes on `main`, branches under `ci/`, and pull requests targeting `main` run the Windows x64 core tests and a framework-dependent WinUI compilation. Markdown-only and `docs/` changes do not start a development build. The existing Android, native SquashFS creator, UNC and WinFsp ODX workflows continue to run for their respective source changes.

Run the complete release validation with the `full_validation` input in the native build workflow, or include `[full-ci]` in the final commit message on a CI branch. The latter also works on `main` without publishing. Publishing requires `[release]` on `main`, the `publish` workflow input on `main`, or the matching version tag. All release-required jobs must succeed before distribution.

Quick builds, development full validation, and formal publication have separate concurrency groups for each Git ref. New quick builds supersede older quick builds, and a newer development full validation supersedes an older one. Formal publication runs are kept separate so development activity cannot cancel or delay an in-progress release.

## Dependency caches

The WinFsp MSI cache key contains the runtime version and full SHA-256 from `Directory.Build.props`. Every installation verifies the actual MSI hash and installed architecture/version. Product version changes do not invalidate this cache.

Native decoder binaries, the official DwarFS library, vcpkg-installed dependencies, WinUI NuGet packages, compiler results and the NSIS installer are cached independently. Decoder caches use source and build-script hashes; dependencies are reused only on a matching cache key. A cache miss rebuilds or downloads the dependency. Product binaries and release packages are built from the selected source commit and remain subject to the full release tests.

## Architecture distribution validation

The x86 and ARM64 application, installer, and shell test executables are compiled once per architecture. The reusable production-decoder workflow passes the resulting distribution to three independent validation jobs: portable application and localized UI, installed application and Explorer shell commands, and the ARM64 signed test Explorer command package. The validation jobs run on separate disposable Windows runners, which isolate desktop state, installed software, and mount/registration state. All jobs must complete successfully before the main release workflow assembles or publishes any distribution.

## Persistent native dependency bundles

The latest published product Release stores tested x64 native tools, x64 EROFS binaries, x86/ARM64 native decoders, and x64/x86/ARM64 DwarFS plus vcpkg build dependencies as content-addressed dependency bundles. CI restores a matching Release bundle when the exact Actions cache entry is unavailable, verifies the Release asset SHA-256 and archive manifest, then saves the restored dependency to Actions cache. A missing or invalid bundle causes a normal dependency build. Every bundle contains license files and its source commit.

A successful complete validation on `main` verifies and publishes missing bundles to the current latest Release. A product release build regenerates the verified bundles and publishes them only after the new product Release is available, so subsequent builds can restore directly from that new latest Release. The publish step downloads and restores every newly published archive before it succeeds. A separate three-architecture validation job then restores the published bundles from the latest Release on fresh Windows runners and exercises real archives and mounted filesystems. DwarFS, vcpkg, NuGet and compiler caches continue to use GitHub Actions caching.


The **Seed latest product Release native dependency cache** workflow can initialize the latest published product Release from a previously validated native build. It accepts only a source commit already included in `main`, verifies the producer test results and dependency build inputs against the current Git tree, publishes the verified bundles, restores them on x64, x86 and ARM64 Windows runners, and exercises real archive creation, reading, extraction and mounted filesystems with the validated application artifacts.


## Dedicated physical and signing validation

The following manually dispatched workflows complement hosted CI. Their self-hosted runner labels identify isolated test environments. Use a successful native integration run containing the appropriate distribution artifacts for the exact checked-out source commit when a workflow requests a run ID. A quick development run is not sufficient.

| Workflow | Runner and prerequisites | Required inputs |
| --- | --- | --- |
| Physical Windows device and desktop integration | `archivefs-hardware`, interactive x64 Windows account, WinFsp, Windows SDK and vcpkg; Windows 10 build 17763 or later for desktop notification and mixed-DPI testing; connected MTP/PTP device for device testing | `run_id`, `mode`; for MTP/PTP, `shell_path`, `projected_path`, `size`, `sha256` describing the same preloaded test file |
| Physical Android device integration | `archivefs-android`, Linux runner, authorized dedicated Android device with Magisk or KernelSU and an existing local ADB server | `serial`, `manager`, `port` |
| Signed UNC filter live integration | `archivefs-kernel`, interactive x64 Windows test computer with the Microsoft-signed UNC filter installed and loaded | `run_id`, `require_unqualified` |
| Authenticode signing of tested distributions | `archivefs-signing`, Windows x64 runner, NSIS toolchain, approved `code-signing` environment, and an accessible signing certificate identified by the `ARCHIVEFS_SIGNING_CERT_SHA1` environment variable configured for the workflow | `run_id`; optional `alternate_run_id` for the tested x86 and ARM64 packages |

Use the repository's Actions interface to select the workflow and its source ref. Keep physical-device and production-signing items pending in `PROJECT_STATUS.md` until the corresponding workflow has actually succeeded.
