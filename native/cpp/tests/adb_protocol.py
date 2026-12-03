# SPDX-License-Identifier: GPL-3.0-only
import socket
import struct
import subprocess
import sys
import threading
import shlex
import time
import collections
import json
import math
import os
import pathlib
import select
import shutil
import tempfile

EXE = sys.argv[1]
NAME = "中文 '文件\n😀.bin"
META = b"81a4 4294967552 1700000000 1 99 1700000001"
DEVICES = b"serial-1        device product:p model:Phone transport_id:1\nserial-2\toffline transport_id:2\n"

def exact(conn, n):
    b = bytearray()
    while len(b) < n:
        part = conn.recv(n - len(b))
        if not part:
            raise EOFError()
        b.extend(part)
    return bytes(b)

def service(conn):
    return exact(conn, int(exact(conn, 4), 16)).decode("utf-8")

def packet(conn, channel, data):
    conn.sendall(struct.pack("<BI", channel, len(data)) + data)

def test(mode):
    sock = socket.socket()
    sock.bind(("127.0.0.1", 0))
    port = sock.getsockname()[1]
    if mode == "absent":
        sock.close()
        subprocess.run([EXE, str(port), mode], check=True, timeout=8)
        return
    sock.listen()
    sock.settimeout(5)
    errors = []
    commands = []
    def server():
        try:
            count = 1 if mode in ("empty", "timeout", "cancel", "short-read") else 2 if mode == "denied" else 7 if mode == "root" else 8
            for n in range(count):
                conn, _ = sock.accept()
                with conn:
                    conn.settimeout(4)
                    if n == 0 and mode != "short-read":
                        assert service(conn) == "host:devices-l"
                        if mode in ("timeout", "cancel"):
                            time.sleep(1.7)
                            return
                        payload = b"" if mode == "empty" else DEVICES
                        conn.sendall(b"OKAY" + f"{len(payload):04x}".encode() + payload)
                        continue
                    if n == 1 and mode in ("normal", "sync"):
                        assert service(conn) == "host-serial:serial-1:features"
                        payload = b"stat_v2,ls_v2" if mode == "sync" else b""
                        conn.sendall(b"OKAY" + f"{len(payload):04x}".encode() + payload)
                        continue
                    index = n - 1 if mode in ("normal", "sync") else n
                    assert service(conn) == "host:transport:serial-1"
                    conn.sendall(b"OKAY")
                    command = service(conn)
                    if mode == "sync" and index in (1,2,4,5,6):
                        assert command == "sync:"
                        conn.sendall(b"OKAY")
                        tag = exact(conn,4)
                        path = exact(conn,struct.unpack("<I",exact(conn,4))[0]).decode("utf-8")
                        def meta(mode,size,inode,modified=1700000000,changed=1700000001):
                            return struct.pack("<IQQIIIIQqqq",0,1,inode,mode,1,0,0,size,0,modified,changed)
                        if index == 1:
                            assert tag == b"LIS2" and path == "/storage"
                            for name,mode_bits,size,inode in [(NAME,0x81a4,4294967552,99),("dir",0x41ed,0,100)]:
                                raw=name.encode("utf-8")
                                conn.sendall(b"DNT2"+meta(mode_bits,size,inode)+struct.pack("<I",len(raw))+raw)
                            conn.sendall(b"DONE"+bytes(72))
                        elif index == 2:
                            assert tag == b"STA2" and path == "/storage/"+NAME
                            conn.sendall(b"STA2"+meta(0x81a4,4294967552,99))
                        elif index in (4,5):
                            assert tag == b"STA2" and path == "/storage/dir"
                            conn.sendall(b"STA2"+meta(0x41ed,0,100 if index == 4 else 101,1700000002,1700000003))
                        else:
                            assert tag == b"STA2" and path == "/storage/"+NAME
                            conn.sendall(b"STA2"+meta(0x81a4,4294967552,99,changed=1700000003))
                        continue
                    assert command.startswith("shell,v2,raw:")
                    command = command[len("shell,v2,raw:"):]
                    if mode in ("root", "denied"):
                        args = shlex.split(command)
                        assert args[:2] == ["su", "-c"] and len(args) == 3
                        assert '$(id -u)' in args[2]
                        command = args[2]
                    else:
                        assert not command.startswith("su ")
                    commands.append(command)
                    conn.sendall(b"OKAY")
                    assert exact(conn, 5) == b"\x04\x00\x00\x00\x00"
                    if mode == "denied":
                        packet(conn, 2, b"Permission denied")
                        packet(conn, 3, b"\x4d")
                        continue
                    if mode == "short-read":
                        assert all(argument in shlex.split(command) for argument in ("if=/storage/short.bin", "skip=0", "count=9"))
                        packet(conn, 1, bytes(range(8)))
                        packet(conn, 3, b"\0")
                        continue
                    if index == 1:
                        assert "printf" in command and "/storage" in command
                        data = NAME.encode() + b"\0" + META + b"\0dir\0" + b"41ed 0 1700000000 1 100 1700000001\0"
                    elif index == 2:
                        assert "stat -L" in command
                        assert shlex.split(command)[-1] == "/storage/" + NAME
                        data = META + b"\n"
                    elif index == 3:
                        assert "skip=4294967299" in command and "count=9" in command
                        assert "if=/storage/" + NAME in shlex.split(command)
                        data = bytes(i * 29 for i in range(9))
                    elif index in (4,5):
                        assert "stat -L" in command and shlex.split(command)[-1] == "/storage/dir"
                        data = f"41ed 0 1700000002 1 {100 if index == 4 else 101} 1700000003\n".encode()
                    else:
                        assert index == 6 and "stat -L" in command
                        assert shlex.split(command)[-1] == "/storage/" + NAME
                        data = b"81a4 4294967552 1700000000 1 99 1700000003\n"
                    # Deliberately split a UTF-8 filename and a binary read between packets.
                    packet(conn, 1, data[:1])
                    packet(conn, 1, data[1:])
                    packet(conn, 3, b"\0")
        except BaseException as exc:
            errors.append(exc)
    thread = threading.Thread(target=server)
    thread.start()
    try:
        subprocess.run([EXE, str(port), mode], check=True, timeout=10)
    finally:
        thread.join(6)
        sock.close()
    if errors:
        raise errors[0]
    assert not thread.is_alive()


def stat_record(mode=0x81a4, size=5, inode=99, error=0):
    return struct.pack("<IQQIIIIQqqq", error, 1, inode, mode, 1, 0, 0,
                       size, 0, 1700000000, 1700000001)


def dent(name, mode=0x81a4, size=5, inode=99):
    raw = name.encode("utf-8")
    return b"DNT2" + stat_record(mode, size, inode) + struct.pack("<I", len(raw)) + raw


def shell_directory_data():
    records = [(f"file-{i}.bin", False) for i in range(2000)]
    records += [(name, False) for name in (NAME, ".hidden", "..hidden", "linked-file")]
    records += [("dir", True), ("linked-dir", True)]
    return b"".join(name.encode("utf-8") + b"\0" +
                    (b"41ed 0" if directory else b"81a4 5") +
                    b" 1700000000 1 99 1700000001\0"
                    for name, directory in records)


def directory_test(mode, parent="/storage", run_shell=None):
    counts = collections.Counter()
    errors = []
    finished = threading.Event()
    sock = socket.socket()
    sock.bind(("127.0.0.1", 0))
    port = sock.getsockname()[1]
    sock.listen()
    sock.settimeout(0.1)

    def sync_request(conn):
        tag = exact(conn, 4)
        path = exact(conn, struct.unpack("<I", exact(conn, 4))[0]).decode("utf-8")
        counts[tag.decode("ascii")] += 1
        return tag, path

    def handle(conn):
        conn.settimeout(4)
        request = service(conn)
        time.sleep(0.01)
        if request == "host-serial:serial-1:features":
            counts["features"] += 1
            payload = b"stat_v2,ls_v2" if mode in ("large-sync", "links", "empty-shell") else b""
            conn.sendall(b"OKAY" + f"{len(payload):04x}".encode() + payload)
            return
        assert request == "host:transport:serial-1", request
        counts["transport"] += 1
        conn.sendall(b"OKAY")
        request = service(conn)
        time.sleep(0.01)
        conn.sendall(b"OKAY")
        if request == "sync:":
            counts["sync"] += 1
            tag, path = sync_request(conn)
            assert tag == b"LIS2" and path == parent, (tag, path)
            time.sleep(0.01)
            if mode == "large-sync":
                data = b"".join(dent(f"file-{i}.bin", size=0x100000100+i, inode=99+i)
                                for i in range(2000))
            elif mode == "links":
                data = dent("file-0.bin", size=0x100000100)
                data += b"".join(dent(f"link-{i}", mode=0xa1ff) for i in range(96))
            else:
                assert mode == "empty-shell"
                data = b""
            conn.sendall(data + b"DONE" + bytes(72))
            if mode != "links":
                assert conn.recv(1) == b"", "Unexpected per-entry request"
                return
            received = []
            while len(received) < 96:
                pending = [sync_request(conn)]
                # Deliver replies in delayed bursts, as with a transport that has latency.
                while select.select([conn], [], [], 0.01)[0]:
                    pending.append(sync_request(conn))
                counts["stat_bursts"] += 1
                time.sleep(0.01)
                response = bytearray()
                for tag, path in pending:
                    assert tag == b"STA2" and path.startswith(parent + "/link-"), (tag, path)
                    index = int(path.rsplit("-", 1)[1])
                    received.append(index)
                    error = 2 if index == 7 else 13 if index == 31 else 0
                    mode_bits = 0x11a4 if index == 32 else 0x41ed if index == 63 else 0x81a4
                    response += b"STA2" + stat_record(mode_bits, 0x100000100+index, 99+index, error)
                conn.sendall(response)
            assert received == list(range(96)), received
            assert counts["stat_bursts"] <= 8, counts
            return
        assert request.startswith("shell,v2,raw:"), request
        counts["shell"] += 1
        command = request[len("shell,v2,raw:"):]
        if mode == "large-root":
            args = shlex.split(command)
            assert args[:2] == ["su", "-c"] and len(args) == 3
            prefix = '[ "$(id -u)" = 0 ] || exit 77; '
            assert args[2].startswith(prefix)
            command = args[2][len(prefix):]
        else:
            assert not command.startswith("su ")
        assert exact(conn, 5) == b"\x04\x00\x00\x00\x00"
        if run_shell:
            result = run_shell(command)
            data = result.stdout
            if result.stderr:
                packet(conn, 2, result.stderr)
            exit_code = result.returncode
        else:
            assert 'stat -L -c' in command and '"$@"' in command
            data = b"" if mode == "empty-shell" else shell_directory_data()
            exit_code = 0
        for offset in range(0, len(data), 65536):
            packet(conn, 1, data[offset:offset+65536])
        packet(conn, 3, bytes([exit_code]))

    def server():
        try:
            while not finished.is_set():
                try:
                    conn, _ = sock.accept()
                except socket.timeout:
                    continue
                counts["connections"] += 1
                with conn:
                    handle(conn)
        except BaseException as exc:
            errors.append(exc)

    thread = threading.Thread(target=server)
    thread.start()
    started = time.monotonic()
    try:
        subprocess.run([EXE, str(port), mode, parent], check=True, timeout=20)
    finally:
        finished.set()
        thread.join(5)
        sock.close()
    elapsed = time.monotonic() - started
    if errors:
        raise errors[0]
    assert not thread.is_alive()
    expected = {"connections": 1 if mode == "large-root" else 3 if mode in ("large-sync", "empty-shell") else 2,
                "features": 0 if mode == "large-root" else 1,
                "transport": 2 if mode in ("large-sync", "empty-shell") else 1,
                "sync": 2 if mode == "large-sync" else 1 if mode in ("links", "empty-shell") else 0,
                "LIS2": 2 if mode == "large-sync" else 1 if mode in ("links", "empty-shell") else 0,
                "STA2": 96 if mode == "links" else 0,
                "shell": 0 if mode in ("large-sync", "links") else 1}
    for key, value in expected.items():
        assert counts[key] == value, (mode, key, counts, expected)
    print(f"PASS {mode}: requests={dict(counts)}, elapsed={elapsed:.3f}s, simulated delay=10ms")


def shell_batch_tests():
    if os.name == "nt":
        for mode in ("large-shell", "large-root", "empty-shell"):
            directory_test(mode)
        return
    real_stat = shutil.which("stat")
    real_printf = shutil.which("printf")
    assert real_stat and real_printf
    with tempfile.TemporaryDirectory(prefix="archivefs-adb-") as temporary:
        base = pathlib.Path(temporary)
        tools = base / "tools"
        tools.mkdir()
        counter = base / "stat-calls"
        print_counter = base / "printf-calls"
        wrapper = tools / "stat"
        wrapper.write_text("#!" + sys.executable + "\n" + r'''
import json, os, subprocess, sys, time
arguments = sys.argv[1:]
paths = arguments[3:]
with open(os.environ["ADB_STAT_COUNTER"], "a", encoding="utf-8") as output:
    output.write(json.dumps(paths, ensure_ascii=True) + "\n")
time.sleep(0.005)
failed = os.environ.get("ADB_STAT_FAILURE", "")
readable = [path for path in paths if path != failed]
result = subprocess.run([os.environ["ADB_REAL_STAT"]] + arguments[:3] + readable) if readable else None
sys.exit(1 if len(readable) != len(paths) else result.returncode)
''', encoding="utf-8")
        wrapper.chmod(0o755)
        print_wrapper = tools / "printf"
        print_wrapper.write_text("#!" + sys.executable + "\n" + r'''
import os, sys, time
assert sys.argv[1] == r"%s\000%s\000" and (len(sys.argv)-2) % 2 == 0
with open(os.environ["ADB_PRINTF_COUNTER"], "a", encoding="utf-8") as output:
    output.write(str((len(sys.argv)-2)//2) + "\n")
time.sleep(0.005)
os.execv(os.environ["ADB_REAL_PRINTF"], [os.environ["ADB_REAL_PRINTF"], *sys.argv[1:]])
''', encoding="utf-8")
        print_wrapper.chmod(0o755)
        environment = dict(os.environ, PATH=str(tools) + os.pathsep + os.environ.get("PATH", ""),
                           ADB_STAT_COUNTER=str(counter), ADB_REAL_STAT=real_stat,
                           ADB_PRINTF_COUNTER=str(print_counter), ADB_REAL_PRINTF=real_printf,
                           ADB_EXTERNAL_PRINTF=str(print_wrapper))

        def populate(parent):
            parent.mkdir(parents=True)
            for name in [f"file-{i}.bin" for i in range(2000)] + [NAME, ".hidden", "..hidden"]:
                (parent / name).write_bytes(b"hello")
            (parent / "dir").mkdir()
            (parent / "linked-file").symlink_to("file-0.bin")
            (parent / "linked-dir").symlink_to("dir", target_is_directory=True)
            (parent / "broken-link").symlink_to("absent")
            os.mkfifo(parent / "pipe")

        parent = base / "files"
        populate(parent)
        long_parent = base.joinpath(*(["d" * 96] * 11))
        assert len(os.fsencode(long_parent)) > 1024
        populate(long_parent)
        empty = base / "empty"
        empty.mkdir()
        for mode, directory in (("large-shell", parent), ("large-root", long_parent),
                                ("large-shell-error", parent), ("empty-shell", empty)):
            counter.write_text("", encoding="utf-8")
            print_counter.write_text("", encoding="utf-8")
            environment["ADB_STAT_FAILURE"] = str(directory / "file-0.bin") if mode == "large-shell-error" else ""

            def run_shell(command):
                # Force an external printf even when the host shell has a builtin.
                external_printf = 'printf() { "$ADB_EXTERNAL_PRINTF" "$@"; };\n'
                return subprocess.run(["/bin/sh", "-c", external_printf + command], env=environment,
                                      capture_output=True, timeout=15)

            directory_test(mode, str(directory), run_shell)
            calls = [json.loads(line) for line in counter.read_text(encoding="utf-8").splitlines()]
            print_calls = [int(line) for line in print_counter.read_text(encoding="utf-8").splitlines()]
            if mode == "empty-shell":
                assert not calls and not print_calls, (calls, print_calls)
                continue
            assert all(1 <= len(paths) <= 64 for paths in calls)
            assert all(sum(len(os.fsencode(path))+1 for path in paths[:-1]) < 32768 for paths in calls)
            assert max(map(len, calls)) > 1
            total_path_bytes = sum(len(os.fsencode(path))+1 for paths in calls for path in paths)
            maximum = max(math.ceil(2007/64), math.ceil(total_path_bytes/32768)) + 2
            if mode == "large-shell-error":
                maximum += 64
                assert sum(map(len, calls)) == 2007 + 64
                assert len(print_calls) == len(calls)-64 and sum(print_calls) == 2006
            else:
                assert sum(map(len, calls)) == 2007
                assert len(print_calls) == len(calls) and sum(print_calls) == 2007
            assert len(calls) <= maximum, (mode, len(calls), maximum)
            assert all(1 <= pairs <= 64 for pairs in print_calls)
            print(f"PASS {mode}: stat processes={len(calls)}, printf processes={len(print_calls)}, largest batch={max(map(len, calls))}, per-process delay=5ms")


for mode in ("absent", "empty", "normal", "sync", "root", "denied", "short-read", "timeout", "cancel"):
    test(mode)
directory_test("large-sync")
directory_test("links")
shell_batch_tests()
print("PASS ADB server absence, empty list, UTF-8, binary range, Root authorization, short reads, deadlines and cancellation")
