# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the independent native provider with real encrypted and spanned archives."""
import binascii
import io
import pathlib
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
    cli('password-save',image,secret=password)
    try:
        check_read(image,'data.bin',313,data[313:440])
        assert '中文.txt' in cli('list',image)
    finally:
        cli('password-forget',image)
    cli('verify',image,ok=False)
    out=root/'unpacked'
    cli('unpack',image,out,secret=password)
    assert (out/'data.bin').read_bytes()==data
    create(root,'-t7z','-mx=0','-v64k','-p'+password,'-mhe=on',root/'split.7z','data.bin')
    first=root/'split.7z.001'
    second=root/'split.7z.002'
    assert first.exists() and second.exists()
    check_read(first,'data.bin',65529,data[65529:65700],password)
    check_read(second,'data.bin',len(data)-37,data[-37:],password)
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
