# Third-party components

WinArchiveFSPro uses the following third-party components. Component-specific license files are included in the distribution where required.

- WinFsp: https://github.com/winfsp/winfsp — GPL-3.0 with upstream exceptions. The project uses the WinFsp 2.2 SDK and MSI, build 2.2.26323, for native Windows drive and UNC filesystem integration.
- libsquashfs / squashfs-tools-ng 1.3.2: https://github.com/AgentD/squashfs-tools-ng/tree/v1.3.2 — LGPL-3.0-or-later library and GPL utilities. Official Windows binaries and source dependencies are published at https://infraroot.at/pub/squashfs/windows/ and https://infraroot.at/pub/squashfs/.
- Linux squashfs-tools: https://github.com/plougher/squashfs-tools — GPL-2.0-or-later. The Windows build uses the MSYS2 package from https://packages.msys2.org/packages/squashfs-tools; MSYS2 packaging and source packages are available from https://github.com/msys2/MSYS2-packages and https://repo.msys2.org/msys/sources/.
- LZO 2.10: https://www.oberhumer.com/opensource/lzo/ — GPL-2.0-or-later.
- DwarFS 0.15.10: https://github.com/mhx/dwarfs/tree/v0.15.10 — upstream GPL-3.0 and component-specific terms. WinArchiveFSPro uses the official C++ reader and creation tools.
- erofs-utils: https://github.com/erofs/erofs-utils/tree/7e52cbffa83fbe9eb10bbf110cb12d503a048081 — GPL-2.0-or-later/MIT according to the upstream source files. Native Windows distributions include the required reader and compression dependencies.
- libarchive: https://github.com/libarchive/libarchive — BSD-2-Clause and component-specific terms. It is used for TAR input and general archive decoding.
- libudfread (VideoLAN): LGPL-2.1-or-later. The embedded source is under `native/cpp/vendor/libudfread`, and the distribution includes `licenses/libudfread.txt`.
- libcurl: https://curl.se/libcurl/ — curl license. It provides HTTP, HTTPS, FTP, FTPS, HTTP Range, S3 request transport and AWS Signature V4 support. S3 Multipart Upload and server-side copy are implemented by WinArchiveFSPro through S3 HTTP requests carried by libcurl.
- libssh2: https://libssh2.org/ — BSD-3-Clause. It provides SSH transport, authentication and SFTP channel support.
- libxml2: https://gitlab.gnome.org/GNOME/libxml2 — MIT. It parses WebDAV XML, S3 ListObjectsV2 responses, Multipart Upload responses and S3 error documents.
- nlohmann/json: https://github.com/nlohmann/json — MIT. It is used for settings and saved remote connection metadata.
- Microsoft Windows App SDK, C++/WinRT and Visual C++ redistributable libraries retain their respective Microsoft license terms.
- vcpkg-installed dependency licenses are included under `licenses/vcpkg`.
- MSYS2 runtime and codec DLL versions are recorded in `licenses/msys2-versions.txt`; corresponding license files are copied from the MSYS2 installation and upstream SquashFS Windows distribution.

The optional Windows 7-Zip provider loads a separately installed `7z.dll` through the format-handler interfaces. WinArchiveFSPro does not redistribute 7-Zip. See the upstream 7-Zip license at https://www.7-zip.org/license.txt.

WinArchiveFSPro source code, native adapters and build scripts are available in this repository under the project license.
