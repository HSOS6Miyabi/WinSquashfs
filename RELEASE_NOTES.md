# WinArchiveFSPro 0.2.2

- Adds the tested optional WinFsp 2.2 source extension for standard `FSCTL_OFFLOAD_READ` and `FSCTL_OFFLOAD_WRITE` on writable ArchiveFS disk mounts.
- Preserves cache coherency before offloaded transfers and declines unsafe partial-range, locked, oplocked, image-mapped and read-only requests.
- Validates Windows `CopyFileW` offload on ARM64 with S3 conditional server-side copy while retaining the ordinary copy path for the custom UNC namespace.
- Keeps the production packages on the signed WinFsp 2.2 runtime. The optional ODX kernel extension remains a separately tested source integration until a production driver completes Microsoft signing.
