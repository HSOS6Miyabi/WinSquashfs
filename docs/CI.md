# Continuous integration

## Development and release validation

Ordinary changes on `main`, branches under `ci/`, and pull requests targeting `main` run the Windows x64 core tests and a framework-dependent WinUI compilation. Markdown-only and `docs/` changes do not start a development build. The existing Android, native SquashFS creator, UNC and WinFsp ODX workflows continue to run for their respective source changes.

Run the complete release validation with the `full_validation` input in the native build workflow, or include `[full-ci]` in the final commit message on a CI branch. The latter also works on `main` without publishing. Publishing requires `[release]` on `main`, the `publish` workflow input on `main`, or the matching version tag. All release-required jobs must succeed before distribution.

Quick builds and full validation have separate concurrency groups for each Git ref. New quick builds supersede older quick builds; they do not cancel a running release validation.

## Dependency caches

The WinFsp MSI cache key contains the runtime version and full SHA-256 from `Directory.Build.props`. Every installation verifies the actual MSI hash and installed architecture/version. Product version changes do not invalidate this cache.

Native decoder binaries, the official DwarFS library, vcpkg-installed dependencies, WinUI NuGet packages, compiler results and the NSIS installer are cached independently. Decoder caches use source and build-script hashes; dependencies are reused only on a matching cache key. A cache miss rebuilds or downloads the dependency. Product binaries and release packages are built from the selected source commit and remain subject to the full release tests.

## Architecture distribution validation

The x86 and ARM64 application, installer, and shell test executables are compiled once per architecture. The reusable production-decoder workflow passes the resulting distribution to three independent validation jobs: portable application and localized UI, installed application and Explorer shell commands, and the ARM64 signed test Explorer command package. The validation jobs run on separate disposable Windows runners, which isolate desktop state, installed software, and mount/registration state. All jobs must complete successfully before the main release workflow assembles or publishes any distribution.

## Persistent native dependency bundles

The separate `ci-dependencies-v1` prerelease stores tested x64 native tools, x64 EROFS binaries and x86/ARM64 native decoders. CI restores the matching bundle if the exact Actions cache entry is unavailable, verifies the Release asset SHA-256 and archive manifest, then saves the restored dependency to Actions cache. A missing or invalid bundle causes a normal dependency build. Every bundle contains license files and its source commit.

A successful complete main-branch validation publishes missing bundles, then downloads and restores the published archives to verify their contents. Existing assets are retained; the dependency prerelease does not replace the latest product release. DwarFS, vcpkg, NuGet and compiler caches continue to use GitHub Actions caching.

The **Seed persistent native dependency cache** workflow can initialize the prerelease directly from a previously tested native build. Supply its workflow run ID. The workflow accepts only a source commit already included in `main`, verifies the producer test results, verifies the original build input files against the current Git tree, and downloads and verifies the published archives. The workflow then restores each architecture's binaries directly from the Release on Windows and exercises real archive creation, reading, extraction, and mounted filesystems using the tested application artifacts. It does not rebuild the application or publish a product release.
