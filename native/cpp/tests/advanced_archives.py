# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the independent native provider with real encrypted and spanned archives."""
import binascii
import ctypes
from ctypes import wintypes
import io
import pathlib
import queue
import threading
import random
import struct
import subprocess
import sys
import tempfile
import zipfile

exe, sevenzip = (pathlib.Path(x).resolve() for x in sys.argv[1:])
password = 'archivefs-test-pass'
fixtures = pathlib.Path(__file__).with_name('fixtures')

def cli(*args, secret=None, ok=True):
    command = [str(exe), '--lang', 'en-US']
    if secret is not None:
        command.append('--password-stdin')
    result = subprocess.run(command + list(map(str, args)),
                            input=None if secret is None else (secret+'\n').encode(),
                            capture_output=True, timeout=120)
    assert (result.returncode == 0) == ok, (args, result.returncode, result.stdout, result.stderr)
    return result.stdout.decode('utf-8').strip()

class Credential(ctypes.Structure):
    _fields_ = [("Flags", wintypes.DWORD), ("Type", wintypes.DWORD),
                ("TargetName", wintypes.LPWSTR), ("Comment", wintypes.LPWSTR),
                ("LastWritten", wintypes.FILETIME), ("CredentialBlobSize", wintypes.DWORD),
                ("CredentialBlob", ctypes.c_void_p), ("Persist", wintypes.DWORD),
                ("AttributeCount", wintypes.DWORD), ("Attributes", ctypes.c_void_p),
                ("TargetAlias", wintypes.LPWSTR), ("UserName", wintypes.LPWSTR)]

def credential_persistence(image):
    target = "WinArchiveFSPro:archive:" + str(image.absolute()).upper()
    advapi = ctypes.WinDLL("advapi32", use_last_error=True)
    credential = ctypes.POINTER(Credential)()
    advapi.CredReadW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD,
                                ctypes.POINTER(ctypes.POINTER(Credential))]
    advapi.CredReadW.restype = wintypes.BOOL
    advapi.CredFree.argtypes = [ctypes.c_void_p]
    if not advapi.CredReadW(target, 1, 0, ctypes.byref(credential)):
        assert ctypes.get_last_error() == 1168
        return None
    try:
        return credential.contents.Persist
    finally:
        advapi.CredFree(credential)

def check_read(image, name, offset, data, secret=None):
    assert cli('read', image, name, offset, len(data), secret=secret) == data.hex().upper(), (image, name, offset)

def make_fixture(root, name):
    lines = (fixtures / (name+'.uu')).read_bytes().splitlines()
    assert lines[0].startswith(b'begin ') and lines[-1] == b'end'
    out = root / name
    out.write_bytes(b''.join(binascii.a2b_uu(line) for line in lines[1:-1] if line))
    return out

def create(root, *args):
    subprocess.run([str(sevenzip), 'a', '-y', '-bb0', *map(str,args)],
                   cwd=root, check=True, capture_output=True, timeout=120)

with tempfile.TemporaryDirectory(prefix='archivefs-advanced-') as tmp:
    root = pathlib.Path(tmp)
    data = random.Random(1977).randbytes(256*1024+173)
    (root/'data.bin').write_bytes(data)
    (root/'中文.txt').write_text('native archive reader',encoding='utf-8')
    image = root/'encrypted.7z'
    create(root,'-t7z','-mhe=on','-ms=on','-p'+password,image,'data.bin','中文.txt')
    cli('verify',image,ok=False)
    cli('verify',image,secret='wrong-password',ok=False)
    assert cli('verify',image,secret=password).startswith('Verified 2 files,')
    for offset,count in [(65529,127),(len(data)-64,64),(0,63),(131071,513)]:
        check_read(image,'data.bin',offset,data[offset:offset+count],password)
    assert '中文.txt' in cli('list',image,secret=password)
    cli('password-save',image,secret='wrong-password',ok=False)
    assert credential_persistence(image) is None
    cli('password-session',image,secret=password)
    assert credential_persistence(image) == 1, ("session credential persistence", credential_persistence(image))
    try:
        check_read(image,'data.bin',313,data[313:440])
        cli('password-save',image,secret=password)
        assert credential_persistence(image) == 2, ("persistent credential persistence", credential_persistence(image))
        assert '中文.txt' in cli('list',image)
    finally:
        cli('password-forget',image)
    assert credential_persistence(image) is None
    cli('verify',image,ok=False)
    # A direct mount can retain an explicitly supplied password only in memory.
    cli('mount',image,secret='wrong-password',ok=False)
    mounted=subprocess.Popen([str(exe),'--password-stdin','mount',str(image)],
                             stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE)
    lines=queue.Queue()
    drive=None
    try:
        mounted.stdin.write((password+'\n').encode());mounted.stdin.close()
        threading.Thread(target=lambda: lines.put(mounted.stdout.readline()),daemon=True).start()
        drive=lines.get(timeout=60).decode('utf-8').strip()
        assert len(drive)==2 and drive[1]==':',drive
        with open(pathlib.Path(drive+'\\')/'data.bin','rb') as member:
            for offset in (0,65529,len(data)-64):
                member.seek(offset);assert member.read(64)==data[offset:offset+64]
        assert credential_persistence(image) is None
        cli('eject',drive)
        assert mounted.wait(timeout=30)==0
    finally:
        if mounted.poll() is None:
            if drive and len(drive)==2 and drive[1]==':':
                try: cli('eject',drive)
                except Exception: pass
            if mounted.poll() is None: mounted.kill()
            mounted.wait(timeout=10)
        mounted.stdout.close();mounted.stderr.close()
    assert credential_persistence(image) is None
    # Read an encrypted inner archive using its own credential, without extraction.
    outer=root/'outer.zip'
    with zipfile.ZipFile(outer,'w',compression=zipfile.ZIP_DEFLATED) as z:
        z.write(image,'folder/inner.7z')
    inner=outer/'folder'/'inner.7z'
    cli('verify',inner,ok=False)
    check_read(inner,'data.bin',65529,data[65529:65700],password)
    cli('password-session',inner,secret=password)
    try:
        assert credential_persistence(inner)==1
        check_read(inner,'data.bin',313,data[313:440])
        assert credential_persistence(outer) is None
    finally:
        cli('password-forget',inner)
    cli('verify',inner,ok=False)
    data_only=root/'data-encrypted.7z'
    create(root,'-t7z','-mhe=off','-ms=off','-p'+password,data_only,'data.bin','中文.txt')
    cli('password-session',data_only,secret='wrong-password',ok=False)
    cli('password-session',data_only,secret=password)
    try:
        check_read(data_only,'data.bin',313,data[313:440])
    finally:
        cli('password-forget',data_only)
    plain=root/'plain.zip'
    with zipfile.ZipFile(plain,'w') as z:
        z.writestr('plain.txt',b'plain')
    cli('password-save',plain,secret=password,ok=False)
    aes=root/'aes.zip'
    (root/'small.txt').write_text('password test',encoding='ascii')
    create(root,'-tzip','-mem=AES256','-mx=0','-p'+password,aes,'data.bin','small.txt')
    cli('password-session',aes,secret='incorrect',ok=False)
    cli('password-session',aes,secret=password)
    try:
        check_read(aes,'small.txt',0,b'password test')
        assert credential_persistence(aes)==1
    finally:
        cli('password-forget',aes)
    # Password checking authenticates one encrypted member; integrity checking
    # verifies all members.
    with zipfile.ZipFile(aes) as z:
        large=z.getinfo('data.bin')
    raw=bytearray(aes.read_bytes())
    name_len,extra_len=struct.unpack_from('<HH',raw,large.header_offset+26)
    raw[large.header_offset+30+name_len+extra_len+32]^=0xff
    aes.write_bytes(raw)
    cli('password-session',aes,secret=password)
    try:
        check_read(aes,'small.txt',0,b'password test')
        cli('verify',aes,ok=False)
    finally:
        cli('password-forget',aes)
    out=root/'unpacked'
    cli('unpack',image,out,secret=password)
    assert (out/'data.bin').read_bytes()==data
    create(root,'-t7z','-mx=0','-v64k','-p'+password,'-mhe=on',root/'split.7z','data.bin')
    first=root/'split.7z.001'
    second=root/'split.7z.002'
    assert first.exists() and second.exists()
    check_read(first,'data.bin',65529,data[65529:65700],password)
    check_read(second,'data.bin',len(data)-37,data[-37:],password)
    nested_split=root/'nested-split.zip'
    with zipfile.ZipFile(nested_split,'w',compression=zipfile.ZIP_STORED) as z:
        for part in sorted(root.glob('split.7z.*')):
            z.write(part,'parts/'+part.name)
    nested_first=nested_split/'parts'/first.name
    nested_second=nested_split/'parts'/second.name
    check_read(nested_second,'data.bin',65529,data[65529:65700],password)
    cli('password-session',nested_first,secret=password)
    try:
        check_read(nested_second,'data.bin',len(data)-37,data[-37:])
    finally:
        cli('password-forget',nested_second)
    cli('verify',nested_first,ok=False)
    saved=second.read_bytes()
    second.unlink()
    cli('verify',first,secret=password,ok=False)
    second.write_bytes(saved)

    for version in (4,5):
        rar=make_fixture(root,f'test_read_format_rar{version}_encrypted_filenames.rar')
        cli('verify',rar,secret='wrong',ok=False)
        listing=cli('list',rar,secret='password')
        assert 'a.txt' in listing and 'b.txt' in listing
        check_read(rar,'a.txt',0,b'This is from a.txt','password')
        cli('verify',rar,secret='password')

    volumes=[make_fixture(root,f'test_rar_multivolume_single_file.part{i}.rar') for i in range(1,4)]
    entry='LibarchiveAddingTest.html'
    prefix=b'<!DOCTYPE HTML PUBLIC "-//W3C//DTD HTML 4.0 Transitional//EN">\n<'
    check_read(volumes[0],entry,0,prefix)
    assert cli('verify',volumes[1])=='Verified 1 files, 20111 bytes.'
    suffix=b'<P STYLE="margin-bottom: 0in"><BR>\n</P>\n</BODY>\n</HTML>'
    check_read(volumes[2],entry,20111-len(suffix),suffix)
    saved=volumes[1].read_bytes()
    volumes[1].unlink()
    cli('verify',volumes[0],ok=False)
    volumes[1].write_bytes(saved)

    # A native spanned ZIP: disk numbers and local/central offsets are relative
    # to the respective disks, unlike a generic numbered byte-stream split.
    buf=io.BytesIO()
    with zipfile.ZipFile(buf,'w',compression=zipfile.ZIP_STORED) as z:
        z.writestr('member.bin',data)
    raw=bytearray(buf.getvalue())
    end=raw.rindex(b'PK\x05\x06')
    central=struct.unpack_from('<I',raw,end+16)[0]
    assert raw[central:central+4]==b'PK\x01\x02'
    struct.pack_into('<H',raw,central+34,0)
    struct.pack_into('<I',raw,central+42,4)
    first_disk=b'PK\x07\x08'+raw[:65536-4]
    second_disk=raw[65536-4:131072-4]
    final_start=131072-4
    struct.pack_into('<HH',raw,end+4,2,2)
    struct.pack_into('<I',raw,end+16,central-final_start)
    z01=root/'spanned.z01';z02=root/'spanned.z02';zip_path=root/'spanned.zip'
    z01.write_bytes(first_disk);z02.write_bytes(second_disk);zip_path.write_bytes(raw[final_start:])
    for path in (zip_path,z01,z02):
        assert cli('verify',path)==f'Verified 1 files, {len(data)} bytes.'
        check_read(path,'member.bin',65500,data[65500:65650])
        check_read(path,'member.bin',131000,data[131000:131200])
    z02.unlink()
    cli('verify',zip_path,ok=False)
print('Encrypted 7z, RAR4/RAR5, saved credentials, numbered 7z and spanned ZIP/RAR tests passed')
