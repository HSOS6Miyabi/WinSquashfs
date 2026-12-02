# WinArchiveFSPro 0.2.3

- Splits UNC access into the read-only `\\afr$` namespace and the writable `\\afw$` namespace. Local archives, portable devices and read-only remote connections use `\\afr$`; writable remote connections use `\\afw$`.
- Retires the former `\\$sfs`, `\\sfs$` and `\\sfs.localhost` entry points. Shortcuts, scripts and mapped locations using those names should be updated to the corresponding `\\afr$` or `\\afw$` path.
- Normalizes WinFsp network prefixes at the native mount boundary so the split namespaces work consistently across x64, x86 and ARM64, including the tested ODX and S3 server-side copy paths.
- Preserves existing WinArchiveFSPro settings during upgrade from v0.2.2 while switching UNC access to the new namespace names.
- Improves release validation with parallel architecture tests, replaceable development full-validation runs, early PowerShell syntax checks and verified dependency bundles restored from the dedicated `ci-dependencies-v1` prerelease, keeping product Release downloads limited to user-facing files.
