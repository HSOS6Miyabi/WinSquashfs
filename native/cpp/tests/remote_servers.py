#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
import os
import json
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import threading
import time
import getpass
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlsplit


def execute(*args):
    return subprocess.check_output(args, text=True).strip()


def port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def wait(p):
    end = time.monotonic() + 20
    while time.monotonic() < end:
        try:
            with socket.create_connection(("127.0.0.1", p), timeout=1):
                return
        except OSError:
            time.sleep(0.1)
    raise RuntimeError("Test server failed to start")


def test(protocol, phase=None, **variables):
    env = {k: v for k, v in os.environ.items() if not k.startswith("REMOTE_")}
    env.update({f"REMOTE_{k.upper()}": str(v) for k, v in variables.items()})
    args = [sys.argv[1], protocol]
    if phase is not None:
        args.append(phase)
    subprocess.run(args, env=env, check=True, timeout=180)


def ftp(root, tls=False):
    from pyftpdlib.authorizers import DummyAuthorizer
    from pyftpdlib.handlers import FTPHandler, TLS_FTPHandler
    from pyftpdlib.servers import FTPServer
    directory = root / ("ftps" if tls else "ftp")
    directory.mkdir()
    auth = DummyAuthorizer()
    auth.add_user("test", "local-test-password", str(directory), perm="elradfmwMT")
    handler = type("LocalHandler", (TLS_FTPHandler if tls else FTPHandler,), {})
    handler.authorizer = auth
    cert = ""
    if tls:
        cert = root / "cert.pem"
        key = root / "key.pem"
        subprocess.run(["openssl", "req", "-x509", "-nodes", "-newkey", "rsa:2048", "-days", "1",
                        "-subj", "/CN=127.0.0.1", "-addext", "subjectAltName=IP:127.0.0.1",
                        "-keyout", str(key), "-out", str(cert)], check=True, capture_output=True)
        handler.certfile = str(cert)
        handler.keyfile = str(key)
        handler.tls_control_required = True
        handler.tls_data_required = True
    server = FTPServer(("127.0.0.1", 0), handler)
    p = server.socket.getsockname()[1]
    worker = threading.Thread(target=server.serve_forever, kwargs={"timeout": 0.1, "handle_exit": False}, daemon=True)
    worker.start()
    try:
        test("ftps" if tls else "ftp", endpoint=f"ftp://127.0.0.1:{p}", root="/",
             user="test", secret="local-test-password", ca_file=cert)
    finally:
        server.close_all()
        worker.join(timeout=5)


def http_redirects():
    records = []
    redirect_code = [301]
    destination = ["host"]

    class Target(BaseHTTPRequestHandler):
        def log_message(self, _format, *_args):
            pass

        def _body(self):
            length = int(self.headers.get("Content-Length", "0"))
            return self.rfile.read(length) if length else b""

        def _handle(self):
            body = self._body()
            records.append((self.command, self.path, self.headers.get("Authorization", ""), body))
            if self.command == "PROPFIND":
                payload = b'<?xml version="1.0"?><d:multistatus xmlns:d="DAV:"/>'
                self.send_response(207)
                self.send_header("Content-Type", "application/xml")
                self.send_header("Content-Length", str(len(payload)))
                self.end_headers()
                self.wfile.write(payload)
                return
            if self.command == "GET" and "list-type=2" in urlsplit(self.path).query:
                payload = b"<ListBucketResult><IsTruncated>false</IsTruncated></ListBucketResult>"
                self.send_response(200)
                self.send_header("Content-Type", "application/xml")
                self.send_header("Content-Length", str(len(payload)))
                self.end_headers()
                self.wfile.write(payload)
                return
            if self.command == "PUT":
                self.send_response(200)
                self.send_header("ETag", '"redirect-etag"')
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            self.send_response(405)
            self.send_header("Content-Length", "0")
            self.end_headers()

        do_GET = _handle
        do_PUT = _handle
        do_PROPFIND = _handle

    target = ThreadingHTTPServer(("127.0.0.1", 0), Target)

    class Redirect(Target):
        def log_message(self, _format, *_args):
            pass

        def _handle(self):
            if self.path.startswith("/redirect-target/"):
                self.path = self.path[len("/redirect-target"):]
                return super()._handle()
            length = int(self.headers.get("Content-Length", "0"))
            if length:
                self.rfile.read(length)
            self.send_response(redirect_code[0])
            if destination[0] == "same":
                location = "/redirect-target" + self.path
            else:
                host = "localhost" if destination[0] == "host" else "127.0.0.1"
                location = f"http://{host}:{target.server_port}{self.path}"
            self.send_header("Location", location)
            self.send_header("Content-Length", "0")
            self.end_headers()

        do_GET = _handle
        do_PUT = _handle
        do_PROPFIND = _handle

    redirect = ThreadingHTTPServer(("127.0.0.1", 0), Redirect)
    workers = [
        threading.Thread(target=target.serve_forever, daemon=True),
        threading.Thread(target=redirect.serve_forever, daemon=True),
    ]
    for worker in workers:
        worker.start()
    try:
        endpoint = f"http://127.0.0.1:{redirect.server_port}"
        for code in range(300, 400):
            redirect_code[0] = code
            for protocol in ("dav", "s3"):
                records.clear()
                values = dict(endpoint=endpoint, root="/", user="redirect-user", secret="redirect-secret")
                if protocol == "s3":
                    values["bucket"] = "redirect-bucket"
                test(protocol, phase="redirect", **values)
                expected = ["PROPFIND", "PUT"] if protocol == "dav" else ["GET", "PUT"]
                assert [record[0] for record in records] == expected, (code, protocol, records)
                assert all(record[2] for record in records), (code, protocol, records)
                if protocol == "dav":
                    assert records[0][2].startswith("Basic "), (code, records)
                    assert b"propfind" in records[0][3].lower(), (code, records)
                else:
                    assert records[0][2].startswith("AWS4-HMAC-SHA256 "), (code, records)
                assert records[1][3] == b"abc", (code, protocol, records)
        print("PASS WebDAV and S3 cross-host HTTP 300-399 redirects with credentials, methods and upload bodies", flush=True)
        for code in (301, 307, 308, 399):
            redirect_code[0] = code
            for protocol in ("dav", "s3"):
                values = dict(endpoint=endpoint, root="/", user="redirect-user", secret="redirect-secret",
                              allow_cross_origin_redirects=0)
                if protocol == "s3":
                    values["bucket"] = "redirect-bucket"
                for cross in ("host", "port"):
                    destination[0] = cross
                    records.clear()
                    test(protocol, phase="redirect-blocked", **values)
                    assert not records, (code, protocol, cross, records)
                destination[0] = "same"
                records.clear()
                test(protocol, phase="redirect", **values)
                expected = ["PROPFIND", "PUT"] if protocol == "dav" else ["GET", "PUT"]
                assert [record[0] for record in records] == expected, (code, protocol, records)
                assert all(record[2] for record in records), (code, protocol, records)
                assert records[1][3] == b"abc", (code, protocol, records)
        print("PASS redirect opt-out blocks host and port changes without blocking same-origin redirects", flush=True)
    finally:
        redirect.shutdown()
        target.shutdown()
        redirect.server_close()
        target.server_close()
        for worker in workers:
            worker.join(timeout=5)


def strict_s3_path_and_error():
    requests = []

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, _format, *_args):
            pass

        def do_GET(self):
            parsed = urlsplit(self.path)
            requests.append((parsed.path, parsed.query))
            if parsed.path == "/denied-bucket":
                body = (b"<Error><Code>SignatureDoesNotMatch</Code>"
                        b"<Message>signature mismatch from compatibility server</Message>"
                        b"<Region>compatibility-region</Region></Error>")
                self.send_response(403)
                self.send_header("Content-Type", "application/xml")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
                return
            if parsed.path != "/strict-bucket":
                self.send_response(404)
                self.end_headers()
                return
            body = b"<ListBucketResult><IsTruncated>false</IsTruncated></ListBucketResult>"
            self.send_response(200)
            self.send_header("Content-Type", "application/xml")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    worker = threading.Thread(target=server.serve_forever, daemon=True)
    worker.start()
    endpoint = f"http://127.0.0.1:{server.server_port}"
    try:
        test("s3", phase="strict-path", endpoint=endpoint, root="/", bucket="strict-bucket",
             user="test", secret="local-test-password")
        assert requests and requests[-1][0] == "/strict-bucket", requests
        assert "list-type=2" in requests[-1][1], requests[-1]

        env = {k: v for k, v in os.environ.items() if not k.startswith("REMOTE_")}
        env.update({
            "REMOTE_ENDPOINT": endpoint,
            "REMOTE_ROOT": "/",
            "REMOTE_BUCKET": "denied-bucket",
            "REMOTE_USER": "test",
            "REMOTE_SECRET": "local-test-password",
        })
        failed = subprocess.run([sys.argv[1], "s3", "strict-path"], env=env, text=True,
                                capture_output=True, timeout=30)
        assert failed.returncode == 1, failed
        assert "SignatureDoesNotMatch" in failed.stderr, failed.stderr
        assert "signature mismatch from compatibility server" in failed.stderr, failed.stderr
        assert "server region: compatibility-region" in failed.stderr, failed.stderr
        print("PASS strict path-style S3 bucket URL and detailed authorization error", flush=True)
    finally:
        server.shutdown()
        server.server_close()
        worker.join(timeout=5)


def s3(winfsp=False):
    import boto3
    from moto.server import ThreadedMotoServer
    p = port()
    server = ThreadedMotoServer(ip_address="127.0.0.1", port=p, verbose=False)
    server.start()
    url = f"http://127.0.0.1:{p}"
    try:
        client = boto3.client("s3", endpoint_url=url, region_name="us-east-1",
                              aws_access_key_id="test", aws_secret_access_key="local-test-password")
        client.create_bucket(Bucket="archivefs-test")
        if winfsp:
            client.put_object(Bucket="archivefs-test", Key="mounted/", Body=b"")
            test("s3", phase="winfsp", endpoint=url, root="/mounted", bucket="archivefs-test",
                 user="test", secret="local-test-password")
            keys = {obj["Key"]: obj["Size"] for obj in client.list_objects_v2(Bucket="archivefs-test").get("Contents", [])}
            assert keys == {"mounted/": 0}, keys
            return
        test("s3", endpoint=url, root="/", bucket="archivefs-test", user="test", secret="local-test-password",
             s3_multipart_threshold_mib=5, s3_part_mib=5)
        assert not client.list_multipart_uploads(Bucket="archivefs-test").get("Uploads")
        assert not client.list_objects_v2(Bucket="archivefs-test").get("Contents")
        # Inspect raw object keys between separate processes, so an in-memory
        # directory entry cannot hide a missing or redundant S3 marker.
        bucket = "archivefs-test"
        prefix = "configured/"
        client.put_object(Bucket=bucket, Key=prefix, Body=b"")
        settings = dict(endpoint=url, root="/configured", bucket=bucket,
                        user="test", secret="local-test-password")

        def keys():
            return {obj["Key"]: obj["Size"] for obj in client.list_objects_v2(Bucket=bucket).get("Contents", [])}

        def phase(name, expected):
            test("s3", phase=name, **settings)
            assert keys() == {prefix: 0, **{prefix+k: v for k, v in expected.items()}}, (name, keys())

        phase("create", {"parent/": 0})
        phase("write", {"parent/a +%.txt": 3, "parent/nested/": 0})
        phase("move", {"parent/nested/": 0, "other/b.txt": 3})
        phase("last-child", {"parent/": 0, "other/": 0})
        phase("tree", {"parent/copied/data": 4, "parent/copied/empty/": 0,
                       "other/tree/data": 4, "other/tree/empty/": 0})
        phase("cleanup", {})
        for key, value in {"legacy/": b"", "legacy/nested/": b"",
                           "legacy/nested/empty/": b"", "legacy/nested/file": b"legacy"}.items():
            client.put_object(Bucket=bucket, Key=prefix+key, Body=value)
        phase("legacy", {"legacy/": 0, "legacy/nested/": 0,
                         "legacy/nested/empty/": 0, "legacy/nested/file": 6,
                         "moved/nested/empty/": 0, "moved/nested/file": 6})
        for key in keys():
            if key != prefix:
                client.delete_object(Bucket=bucket, Key=key)
        client.put_object(Bucket=bucket, Key=prefix+"foreign/", Body=b"keep")
        phase("foreign", {"foreign/": 4})
        assert client.get_object(Bucket=bucket, Key=prefix+"foreign/")["Body"].read() == b"keep"
        client.delete_object(Bucket=bucket, Key=prefix+"foreign/")
        client.put_object(Bucket=bucket, Key=prefix+"blocked/", Body=b"")
        client.put_object(Bucket=bucket, Key=prefix+"blocked/a", Body=b"original")
        phase("conflict", {"blocked/": 0, "blocked/a": 8})
        for key in keys():
            client.delete_object(Bucket=bucket, Key=key)
        assert not keys()
        assert not client.list_multipart_uploads(Bucket=bucket).get("Uploads")
        print("PASS raw S3 empty markers, real objects, nested prefixes, copy/move, and failed write", flush=True)
    finally:
        server.stop()


def ssh(root):
    directory = root / "ssh-files"
    directory.mkdir()
    key = root / "client"
    host = root / "host"
    subprocess.run(["ssh-keygen", "-q", "-t", "rsa", "-b", "2048", "-m", "PEM", "-N", "", "-f", str(key)], check=True)
    subprocess.run(["ssh-keygen", "-q", "-t", "rsa", "-b", "2048", "-m", "PEM", "-N", "", "-f", str(host)], check=True)
    fingerprint = execute("ssh-keygen", "-lf", str(host) + ".pub", "-E", "sha256").split()[1]
    p = port()
    config = root / "sshd_config"
    config.write_text(f"Port {p}\nListenAddress 127.0.0.1\nHostKey {host}\nAuthorizedKeysFile {key}.pub\nStrictModes no\nPasswordAuthentication no\nPubkeyAuthentication yes\nUsePAM yes\nPermitRootLogin prohibit-password\nSubsystem sftp internal-sftp\nPidFile {root}/sshd.pid\n")
    subprocess.run(["sudo", "mkdir", "-p", "/run/sshd"], check=True)
    process = subprocess.Popen(["sudo", "/usr/sbin/sshd", "-D", "-e", "-f", str(config)], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    try:
        wait(p)
        settings = dict(endpoint=f"127.0.0.1:{p}", root=str(directory), user=getpass.getuser(),
                        host_key=fingerprint, private_key=str(key))
        test("sftp", **settings, disable_helper="1")
        test("scp", **settings)
        test("scp", **settings, sudo="1")
    finally:
        if process.poll() is None:
            subprocess.run(["sudo", "kill", "-TERM", str(process.pid)], check=False)
        try:
            process.communicate(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.communicate()


def serve_s3(ready_file):
    """Expose a bucket and temporary STS credentials for the UI test."""
    import boto3
    from moto.server import ThreadedMotoServer
    p = port()
    server = ThreadedMotoServer(ip_address="127.0.0.1", port=p, verbose=False)
    server.start()
    endpoint = f"http://127.0.0.1:{p}"
    try:
        base = dict(endpoint_url=endpoint, region_name="us-east-1")
        sts = boto3.client("sts", **base, aws_access_key_id="test",
                           aws_secret_access_key="local-test-password")
        credentials = sts.get_session_token(DurationSeconds=3600)["Credentials"]
        client = boto3.client("s3", **base,
                              aws_access_key_id=credentials["AccessKeyId"],
                              aws_secret_access_key=credentials["SecretAccessKey"],
                              aws_session_token=credentials["SessionToken"])
        client.create_bucket(Bucket="ui-test-bucket")
        client.put_object(Bucket="ui-test-bucket", Key="documents/projects/sample.txt",
                          Body=b"S3 remote UI test")
        assert client.list_objects_v2(Bucket="ui-test-bucket", Prefix="documents/projects/")["KeyCount"] == 1
        target = Path(ready_file)
        temporary = target.with_suffix(".tmp")
        temporary.write_text(json.dumps(dict(endpoint=endpoint,
            access_key=credentials["AccessKeyId"], secret_key=credentials["SecretAccessKey"],
            session_token=credentials["SessionToken"])), encoding="utf-8")
        temporary.replace(target)
        threading.Event().wait()
    finally:
        server.stop()


if __name__ == "__main__" and len(sys.argv) == 3 and sys.argv[1] == "--serve-s3":
    serve_s3(sys.argv[2])
elif __name__ == "__main__" and "--s3-winfsp" in sys.argv[2:]:
    s3(winfsp=True)
elif __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="archivefs-remote-") as tmp:
        root = Path(tmp)
        ftp(root)
        ftp(root, True)
        http_redirects()
        strict_s3_path_and_error()
        s3()
        ssh(root)
