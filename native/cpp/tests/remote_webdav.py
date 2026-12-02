#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from threading import Thread
from urllib.parse import urlparse, unquote
from xml.sax.saxutils import escape
import tempfile
import subprocess
import hashlib
import binascii
import io
import tarfile
import zipfile
import sys
import struct


class Server(ThreadingHTTPServer):
    def __init__(self, patch):
        super().__init__(("127.0.0.1", 0), Handler)
        self.files = {"/dav/a.txt": b"0123456789"}
        self.dirs = {"/dav"}
        self.patch = patch
        self.puts = 0
        self.patches = 0
        self.copies = 0
        self.partial_copy = False
        self.lose_response = False
        self.expected_auth = None


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *args):
        pass

    def body(self):
        return self.rfile.read(int(self.headers.get("Content-Length", 0)))

    def path_value(self):
        return unquote(urlparse(self.path).path).rstrip("/")

    def etag(self, path):
        return '"' + hashlib.sha256(self.server.files[path]).hexdigest() + '"'

    def response(self, status, body=b"", **headers):
        self.send_response(status)
        self.send_header("Content-Length", str(len(body)))
        for key, value in headers.items():
            self.send_header(key.replace("_", "-"), value)
        self.end_headers()
        if body:
            try:
                self.wfile.write(body)
            except (ConnectionResetError, BrokenPipeError):
                pass

    def authorized(self):
        if self.server.expected_auth is None or self.headers.get("Authorization") == self.server.expected_auth:
            return True
        self.response(401, WWW_Authenticate='Basic realm="ArchiveFS test"')
        return False

    def condition(self, path):
        if path in self.server.files:
            return self.headers.get("If-Match") in (None, self.etag(path))
        return not self.headers.get("If-Match")

    def do_OPTIONS(self):
        self.response(204, DAV="1, 2, sabredav-partialupdate" if self.server.patch else "1, 2")

    def do_PROPFIND(self):
        self.body()
        if not self.authorized():
            return
        path = self.path_value()
        fs = self.server.files
        if path not in self.server.dirs and path not in fs:
            return self.response(404)
        paths = [path]
        if self.headers.get("Depth") == "1":
            paths += [p for p in list(fs) + sorted(self.server.dirs) if p.startswith(path + "/") and "/" not in p[len(path) + 1:]]
        rows = []
        for p in paths:
            if p in self.server.dirs:
                props = "<d:resourcetype><d:collection/></d:resourcetype>"
            else:
                props = "<d:resourcetype/><d:getcontentlength>%d</d:getcontentlength><d:getetag>%s</d:getetag>" % (len(fs[p]), escape(self.etag(p)))
            rows.append("<d:response><d:href>%s</d:href><d:propstat><d:prop>%s</d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response>" % (escape(p), props))
        self.response(207, ('<d:multistatus xmlns:d="DAV:">' + "".join(rows) + "</d:multistatus>").encode(), Content_Type="application/xml")

    def do_GET(self):
        if not self.authorized():
            return
        path = self.path_value()
        if path not in self.server.files:
            return self.response(404)
        if not self.condition(path):
            return self.response(412)
        data = self.server.files[path]
        if self.headers.get("Range"):
            a, b = map(int, self.headers["Range"][6:].split("-"))
            return self.response(206, data[a:b+1], Content_Range=f"bytes {a}-{b}/{len(data)}")
        self.response(200, data)

    def do_PATCH(self):
        path = self.path_value()
        data = self.body()
        if not self.server.patch:
            return self.response(405)
        if not self.condition(path):
            return self.response(412)
        assert self.headers["Content-Type"] == "application/x-sabredav-partialupdate"
        a, b = map(int, self.headers["X-Update-Range"][6:].split("-"))
        assert len(data) == b - a + 1
        value = bytearray(self.server.files[path])
        value.extend(b"\0" * max(0, b + 1 - len(value)))
        value[a:b+1] = data
        self.server.files[path] = bytes(value)
        self.server.patches += 1
        self.response(204)

    def do_PUT(self):
        path = self.path_value()
        data = self.body()
        if not self.condition(path) or (self.headers.get("If-None-Match") == "*" and path in self.server.files):
            return self.response(412)
        self.server.files[path] = data
        self.server.puts += 1
        if self.server.lose_response:
            self.server.lose_response = False
            self.close_connection = True
            return
        self.response(201)

    def do_COPY(self):
        path = self.path_value()
        dest = unquote(urlparse(self.headers["Destination"]).path)
        if (dest in self.server.files or dest in self.server.dirs) and self.headers.get("Overwrite") == "F":
            return self.response(412)
        if not self.condition(path):
            return self.response(412)
        if path in self.server.dirs:
            assert self.headers.get("Depth") == "infinity"
            self.server.dirs.add(dest)
            if self.server.partial_copy:
                return self.response(207, b'<d:multistatus xmlns:d="DAV:"><d:response><d:href>/blocked</d:href><d:status>HTTP/1.1 403 Forbidden</d:status></d:response></d:multistatus>', Content_Type="application/xml")
            for entry in list(self.server.dirs):
                if entry.startswith(path + "/"):
                    self.server.dirs.add(dest + entry[len(path):])
            for entry, data in list(self.server.files.items()):
                if entry.startswith(path + "/"):
                    self.server.files[dest + entry[len(path):]] = data
        elif path in self.server.files:
            self.server.files[dest] = self.server.files[path]
        else:
            return self.response(404)
        self.server.copies += 1
        self.response(201)

    def do_MOVE(self):
        path = self.path_value()
        dest = unquote(urlparse(self.headers["Destination"]).path)
        self.server.files[dest] = self.server.files.pop(path)
        self.response(201)

    def do_DELETE(self):
        self.server.files.pop(self.path_value())
        self.response(204)


def exercise_cache_profiles():
    server = Server(True)
    worker = Thread(target=server.serve_forever, daemon=True)
    worker.start()
    try:
        with tempfile.TemporaryDirectory() as directory:
            subprocess.run([sys.argv[1], f"http://127.0.0.1:{server.server_port}", directory, "cache-profiles"],
                           check=True, timeout=60)
        assert server.files == {"/dav/a.txt": b"0123456789"}
    finally:
        server.shutdown()
        server.server_close()
        worker.join()


def exercise(patch, mode, patches, puts):
    server = Server(patch)
    worker = Thread(target=server.serve_forever, daemon=True)
    worker.start()
    try:
        with tempfile.TemporaryDirectory() as directory:
            subprocess.run([sys.argv[1], f"http://127.0.0.1:{server.server_port}", directory, mode], check=True, timeout=30)
        assert server.files == {"/dav/a.txt": b"012AB5"}
        assert (server.patches, server.puts) == (patches, puts), (server.patches, server.puts)
        if mode == "winfsp":
            assert server.copies == 1
    finally:
        server.shutdown()
        server.server_close()
        worker.join()


def recovery(mode, expected):
    server = Server(True)
    server.lose_response = mode == "lost-response"
    worker = Thread(target=server.serve_forever, daemon=True)
    worker.start()
    try:
        with tempfile.TemporaryDirectory() as directory:
            subprocess.run([sys.argv[1], f"http://127.0.0.1:{server.server_port}", directory, mode], check=True, timeout=30)
        assert server.files == {"/dav/a.txt": expected}
        assert server.puts == 1, server.puts
    finally:
        server.shutdown()
        server.server_close()
        worker.join()

if len(sys.argv) == 4 and sys.argv[1] == "--serve":
    import base64
    from pathlib import Path
    server = Server(True)
    server.expected_auth = "Basic " + base64.b64encode(("ui:" + sys.argv[3]).encode()).decode()
    server.dirs.update({"/dav/destination", "/dav/destination2", "/dav/source", "/dav/source/nested", "/dav/source/nested/empty"})
    server.files["/dav/source/nested/file.txt"]=b"tree"
    ready = Path(sys.argv[2])
    temporary = ready.with_suffix(".tmp")
    temporary.write_text(str(server.server_port), encoding="ascii")
    temporary.replace(ready)
    server.serve_forever()
    sys.exit(0)

def exercise_archives(mode):
    inner = io.BytesIO()
    with tarfile.open(fileobj=inner, mode="w:gz") as tar:
        content = bytes(i % 251 for i in range(8192))
        info = tarfile.TarInfo("中文.txt")
        info.size = len(content)
        tar.addfile(info, io.BytesIO(content))
    outer = io.BytesIO()
    with zipfile.ZipFile(outer, "w", compression=zipfile.ZIP_DEFLATED) as archive:
        archive.writestr("inner.tar.gz", inner.getvalue())
    server = Server(True)
    server.files["/dav/outer.zip"] = outer.getvalue()
    split = io.BytesIO()
    with zipfile.ZipFile(split, "w", compression=zipfile.ZIP_STORED) as archive:
        archive.writestr("member.bin", content)
    data = split.getvalue()
    for index, start in enumerate(range(0, len(data), 4096), 1):
        server.files[f"/dav/split.zip.{index:03}"] = data[start:start + 4096]
        if index != 2:
            server.files[f"/dav/gap.zip.{index:03}"] = data[start:start + 4096]
    worker = Thread(target=server.serve_forever, daemon=True)
    worker.start()
    try:
        with tempfile.TemporaryDirectory() as directory:
            subprocess.run([sys.argv[1], f"http://127.0.0.1:{server.server_port}", directory, mode], check=True, timeout=40)
        assert server.files["/dav/outer.zip"][0] == 0
        assert server.files["/dav/split.zip.002"][0] == 0
        assert server.patches == 2 and server.puts == 0
    finally:
        server.shutdown()
        server.server_close()
        worker.join()


def exercise_directory_copy(mode):
    server=Server(True)
    server.dirs.update({"/dav/source","/dav/source/nested","/dav/source/nested/empty"})
    server.files["/dav/source/nested/file.txt"]=b"tree"
    server.partial_copy=mode=="copy-tree-partial"
    worker=Thread(target=server.serve_forever,daemon=True)
    worker.start()
    try:
        with tempfile.TemporaryDirectory() as directory:
            subprocess.run([sys.argv[1],f"http://127.0.0.1:{server.server_port}",directory,mode],check=True,timeout=30)
        assert server.files["/dav/source/nested/file.txt"]==b"tree"
        if not server.partial_copy:
            assert server.copies==1
            assert server.files["/dav/copy-tree/nested/file.txt"]==b"tree"
            assert "/dav/copy-tree/nested/empty" in server.dirs
        assert server.puts==server.patches==0
    finally:
        server.shutdown()
        server.server_close()
        worker.join()


def exercise_credentials():
    from pathlib import Path
    lines=(Path(__file__).with_name("fixtures")/"test_read_format_zip_traditional_encryption_data.zip.uu").read_bytes().splitlines()
    encrypted=b"".join(binascii.a2b_uu(line) for line in lines[1:-1] if line)
    server=Server(True)
    server.files["/dav/encrypted.zip"]=encrypted
    worker=Thread(target=server.serve_forever,daemon=True)
    worker.start()
    try:
        with tempfile.TemporaryDirectory() as directory:
            subprocess.run([sys.argv[1],f"http://127.0.0.1:{server.server_port}",directory,"archives-credentials"],check=True,timeout=40)
        assert server.files["/dav/encrypted.zip"]==encrypted
        assert server.puts==server.patches==0
    finally:
        server.shutdown()
        server.server_close()
        worker.join()


def exercise_spanned():
    from pathlib import Path
    server = Server(True)
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", compression=zipfile.ZIP_STORED) as archive:
        archive.writestr("member.bin", bytes(i % 251 for i in range(200000)))
    raw = bytearray(buf.getvalue())
    end = raw.rindex(b"PK\x05\x06")
    central = struct.unpack_from("<I", raw, end+16)[0]
    assert raw[central:central+4] == b"PK\x01\x02"
    struct.pack_into("<H", raw, central+34, 0)
    struct.pack_into("<I", raw, central+42, 4)
    server.files["/dav/spanned.z01"] = b"PK\x07\x08" + raw[:65536-4]
    server.files["/dav/spanned.z02"] = bytes(raw[65536-4:131072-4])
    struct.pack_into("<HH", raw, end+4, 2, 2)
    struct.pack_into("<I", raw, end+16, central-(131072-4))
    server.files["/dav/spanned.zip"] = bytes(raw[131072-4:])
    for i in range(1, 4):
        lines = (Path(__file__).with_name("fixtures") / f"test_rar_multivolume_single_file.part{i}.rar.uu").read_bytes().splitlines()
        server.files[f"/dav/multi.part{i}.rar"] = b"".join(binascii.a2b_uu(line) for line in lines[1:-1] if line)
    worker = Thread(target=server.serve_forever, daemon=True)
    worker.start()
    try:
        with tempfile.TemporaryDirectory() as directory:
            subprocess.run([sys.argv[1], f"http://127.0.0.1:{server.server_port}", directory, "archives-spanned"], check=True, timeout=90)
        assert server.puts == server.patches == 0
    finally:
        server.shutdown()
        server.server_close()
        worker.join()


if len(sys.argv)>2 and sys.argv[2]=="--spanned":
    exercise_spanned()
elif len(sys.argv)>2 and sys.argv[2]=="--winfsp":
    exercise(True, "winfsp", 2, 2)
    exercise_archives("archives-winfsp")
    exercise_credentials()
    exercise_directory_copy("copy-tree-winfsp")
else:
    exercise_cache_profiles()
    recovery("recover", b"012AB56789")
    recovery("conflict", b"XXXXXXXXXX")
    recovery("lost-response", b"012AB56789")
    exercise(True, "auto", 2, 2)
    exercise(False, "auto", 0, 4)
    exercise(True, "writeback", 0, 4)
    exercise_archives("archives")
    exercise_directory_copy("copy-tree")
    exercise_directory_copy("copy-tree-partial")
    print("PASS HTTP PATCH selected only for advertised capability; cache policy and whole-file fallback")
