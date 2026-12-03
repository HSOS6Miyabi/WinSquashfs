# libudfread

Upstream: VideoLAN libudfread 1.2.0 development snapshot `139a2194525f2745b98a98e4d8fa627d07440176`, retrieved from the OpenEmbedded mirror (`oe-mirrors/libudfread`). License: LGPL-2.1-or-later; see `COPYING` and the upstream source headers.

The embedded C sources include bounded descriptor traversal, partition-map validation, metadata-allocation limits and directory-record checks. WinArchiveFSPro uses the callback-based image API with an independently bounded random-access source reader.

This vendored module is used only for UDF image reading. Remote filesystem transports, including S3 addressing, request signing, caching and Multipart Upload, are implemented outside libudfread.
