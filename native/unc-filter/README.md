# WinArchiveFSPro UNC alias minifilter

The optional minifilter gives network-hosted archives a short read-only UNC spelling. A path such as
`\\afr.HOST.localhost\SHARE\archive.tar.gz\member` is reparsed to
`\\afr$\UNC\HOST\SHARE\archive.tar.gz\member`. Administrators may explicitly enable the shorter
`\\afr.HOST\SHARE\...` spelling with the `IncludeUnqualified` policy. Qualified aliases are the default so normal DNS and SMB hostnames remain unaffected.

The filter also reparses the exact server roots `\\afr$\` and `\\afw$\` to their respective `root` shares. `afr$` contains read-only local archives, device namespaces, read-only remote connections and remote archive views. `afw$` contains writable remote connections.

The driver only rewrites names. File data, authentication, remote protocol operations, HTTP redirects, S3 addressing and signing, caching, recovery, multipart uploads and archive parsing remain in the WinFsp user-mode filesystems. Changes to the WinUI archive browser do not alter the minifilter namespace or path-rewrite rules.

## Build and installation

Build the driver with the Windows Driver Kit through the repository's UNC filter workflows. Development packages use test signing on disposable validation runners. Production deployment requires a Microsoft-trusted signed package.

The package installs the minifilter service and its altitude, then registers the optional `IncludeUnqualified` policy. Reboot or explicit filter loading may be required according to Windows driver policy.

## Validation

The repository includes three layers of tests:

1. `native/unc-filter/tests/alias_path.cpp` validates parsing, UTF-16 handling, path rejection and randomized inputs.
2. Hosted Windows integration validates the test-signed driver, WinFsp namespace, Explorer-facing network provider and dynamic SMB aliases.
3. The dedicated signed-driver workflow validates production-signed packages when signing credentials and a suitable Windows machine are available.

The read-only dynamic alias always targets `afr$`. Writable remote filesystems are exposed directly through `afw$` and do not use dynamic SMB aliases.
