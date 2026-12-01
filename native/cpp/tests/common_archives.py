# SPDX-License-Identifier: GPL-3.0-only
import bz2
import binascii
import gzip
import io
import lzma
import pathlib
import random
import struct
import subprocess
import sys
import tarfile
import tempfile
import zipfile

exe = pathlib.Path(sys.argv[1]).resolve()

def run(*args, ok=True):
    result = subprocess.run([str(exe), '--lang', 'en-US', *map(str, args)], capture_output=True, timeout=30)
    assert (result.returncode == 0) == ok, (result.args, result.returncode, result.stderr)
    return result.stdout.decode('utf-8').strip()

def read(image, name, offset, count, expected):
    assert run('read', image, name, offset, count) == expected.hex().upper(), (image, name, offset)

def add_tar(tar, name, data):
    entry = tarfile.TarInfo(name)
    entry.size = len(data)
    tar.addfile(entry, io.BytesIO(data))

def cpio_entry(name, data, inode, links=1, mode=0o100644):
    name = name.encode() + b'\0'
    values = (inode, mode, 0, 0, links, 0, len(data), 0, 0, 0, 0, len(name), 0)
    header = b'070701' + b''.join(f'{n:08x}'.encode() for n in values) + name
    return header + b'\0' * (-len(header) % 4) + data + b'\0' * (-len(data) % 4)

def fixture(root, name):
    source = pathlib.Path(__file__).with_name('fixtures') / (name + '.uu')
    lines = source.read_bytes().splitlines()
    assert lines[0].startswith(b'begin ') and lines[-1] == b'end'
    image = root / name
    image.write_bytes(b''.join(binascii.a2b_uu(line) for line in lines[1:-1] if line))
    return image

with tempfile.TemporaryDirectory(prefix='archivefs-common-') as tmp:
    root = pathlib.Path(tmp)
    data = random.Random(2026).randbytes(384 * 1024) + b'abcd' * 32768
    name = '目录/文件😀.bin'
    long_name = 'long/' + 'a' * 180 + '.txt'
    tar_bytes = io.BytesIO()
    with tarfile.open(fileobj=tar_bytes, mode='w', format=tarfile.PAX_FORMAT) as tar:
        add_tar(tar, name, data)
        add_tar(tar, long_name, b'pax long filename')
        add_tar(tar, 'empty', b'')
        for link, kind, target in [('hard',tarfile.LNKTYPE,name),('symlink',tarfile.SYMTYPE,name)]:
            entry=tarfile.TarInfo(link);entry.type=kind;entry.linkname=target;tar.addfile(entry)
    raw = tar_bytes.getvalue()
    for suffix, blob in [('tar', raw), ('tar.gz',gzip.compress(raw)), ('tar.bz2',bz2.compress(raw)), ('tar.xz',lzma.compress(raw))]:
        image = root / ('archive.' + suffix)
        image.write_bytes(blob)
        assert run('info',image).startswith('TAR ')
        assert '目录' in run('list',image)
        assert run('readlink',image,'symlink') == name
        for offset,count in [(65529,127),(len(data)-17,64),(0,1),(131071,513)]:
            read(image,name,offset,count,data[offset:offset+count])
        read(image,'hard',123,64,data[123:187])
        read(image,long_name,0,32,b'pax long filename')
        output=root/('extracted-'+suffix)
        run('unpack',image,output)
        assert (output/name).read_bytes()==data
        assert (output/'empty').stat().st_size==0
    for compression in (zipfile.ZIP_STORED,zipfile.ZIP_DEFLATED,zipfile.ZIP_BZIP2,zipfile.ZIP_LZMA):
        image=root/f'archive-{compression}.zip'
        with zipfile.ZipFile(image,'w',compression=compression,allowZip64=True) as z:
            with z.open(name,'w',force_zip64=True) as member:member.write(data)
            z.writestr('empty',b'')
        assert run('info',image).startswith('ZIP ')
        read(image,name,65529,127,data[65529:65656])
        read(image,name,len(data)-17,64,data[-17:])
        assert run('verify',image)==f'Verified 2 files, {len(data)} bytes.'
    # Numbered parts are a single logical byte stream, without a merged file.
    image=root/'split.zip'
    with zipfile.ZipFile(image,'w',compression=zipfile.ZIP_DEFLATED) as archive:
        archive.writestr('member.bin',data)
    blob=image.read_bytes()
    image.unlink()
    parts=[]
    for i,offset in enumerate(range(0,len(blob),131071),1):
        part=root/f'split.zip.{i:03d}'
        part.write_bytes(blob[offset:offset+131071]);parts.append(part)
    read(parts[0],'member.bin',131020,123,data[131020:131143])
    read(parts[1],'member.bin',len(data)-31,31,data[-31:])
    assert run('verify',parts[-1])==f'Verified 1 files, {len(data)} bytes.'
    assert not image.exists()
    missing=parts[1].read_bytes()
    parts[1].unlink()
    run('verify',parts[0],ok=False)
    parts[1].write_bytes(missing)
    for part in parts: part.unlink()
    image=root/'links.cpio'
    image.write_bytes(cpio_entry('a',b'',11,2)+cpio_entry('b',data,11,2)+cpio_entry('TRAILER!!!',b'',0,1,0))
    assert run('info',image).startswith('CPIO ')
    for member in ('a','b'):
        read(image,member,333,127,data[333:460])
    assert run('verify',image)==f'Verified 2 files, {len(data)*2} bytes.'
    for name,blob in [('payload.bin.gz',gzip.compress(data)),('payload.bin.bz2',bz2.compress(data)),('payload.bin.xz',lzma.compress(data))]:
        image=root/name
        image.write_bytes(blob)
        read(image,'payload.bin',65529,127,data[65529:65656])
        assert run('verify',image)==f'Verified 1 files, {len(data)} bytes.'
    empty=root/'empty.txt.gz';empty.write_bytes(gzip.compress(b''))
    assert 'empty.txt' in run('list',empty)
    bad=root/'traversal.zip'
    with zipfile.ZipFile(bad,'w') as z:z.writestr('../escape.txt','invalid')
    run('info',bad,ok=False)
    bad=root/'invalid.tar.gz';bad.write_bytes(gzip.compress(b'not a tar archive'))
    run('info',bad,ok=False)
    bad=root/'unknown.bin';bad.write_bytes(b'not an archive')
    run('info',bad,ok=False)
    image=fixture(root,'test_read_format_rar.rar')
    assert run('info',image).startswith('RAR ')
    read(image,'test.txt',0,64,b'test text document\r\n')
    image=fixture(root,'test_read_format_rar5_multiple_files_solid.rar')
    assert run('info',image).startswith('RAR ')
    for magic in (4,1,3,2):
        data5=b''.join(struct.pack('<I',max(0,k*k-3*k+1+magic)) for k in range(1,1025))
        for offset,count in ((0,37),(1000,113),(4092,12)):
            read(image,f'test{magic}.bin',offset,count,data5[offset:offset+count])
    image=fixture(root,'test_read_format_rar5_stored.rar')
    assert run('info',image).startswith('RAR ')
    run('verify',image)
    image=fixture(root,'test_read_format_cab_3.cab')
    assert run('info',image).startswith('CAB ')
    run('verify',image)
    image=fixture(root,'test_read_format_lha_header2.lzh')
    assert run('info',image).startswith('LHA ')
    run('verify',image)
    from udf_fixture import fixture as make_udf, B as udf_block
    optical_data=bytes(i%251 for i in range(udf_block*3+13))
    optical=root/'optical.udf'
    optical.write_bytes(make_udf(optical_data))
    optical_name='目录/数据😀.bin'
    assert run('info',optical).startswith('UDF ')
    assert '目录' in run('list',optical)
    for offset,count in ((0,127),(2041,41),(4091,127),(len(optical_data)-13,13)):
        read(optical,optical_name,offset,count,optical_data[offset:offset+count])
    assert run('verify',optical)==f'Verified 2 files, {len(optical_data)} bytes.'
    optical_out=root/'udf-extracted'
    run('unpack',optical,optical_out)
    assert (optical_out/optical_name).read_bytes()==optical_data
    damaged=bytearray(optical.read_bytes());damaged[256*udf_block+4]^=1;damaged[767*udf_block+4]^=1;damaged[1023*udf_block+4]^=1
    invalid=root/'invalid.udf';invalid.write_bytes(damaged)
    run('info',invalid,ok=False)
    # A packed sparse TAR header with two extents and a 64-bit logical EOF.
    logical=2**32+8192
    sparse=root/'sparse.tar'
    entry=tarfile.TarInfo('sparse.bin');entry.size=1024;entry.type=tarfile.GNUTYPE_SPARSE
    header=bytearray(entry.tobuf(format=tarfile.GNU_FORMAT))
    for idx,(offset,length) in enumerate([(0,512),(2**32+4096,512)]):
        base=386+idx*24
        header[base:base+12]=f'{offset:011o}\0'.encode()
        header[base+12:base+24]=f'{length:011o}\0'.encode()
    header[483:495]=f'{logical:011o}\0'.encode()
    header[148:156]=b' '*8
    header[148:156]=f'{sum(header):06o}\0 '.encode()
    sparse.write_bytes(header+b'A'*512+b'B'*512+b'\0'*1024)
    read(sparse,'sparse.bin',508,12,b'AAAA'+b'\0'*8)
    read(sparse,'sparse.bin',2**32+4092,12,b'\0'*4+b'B'*8)
    read(sparse,'sparse.bin',logical-8,16,b'\0'*8)
print('PASS common archives, Unicode, PAX, ZIP64, CPIO links, sparse 64-bit TAR and invalid input')
