# SPDX-License-Identifier: GPL-3.0-only
import struct
from binascii import crc_hqx

B = 2048

def fixture(payload: bytes):
    # ECMA-167/UDF 1.02, physical partition with inline directories and short allocation descriptors.
    image = bytearray(1024 * B)
    def put(lba, buf):
        image[lba*B:lba*B+len(buf)] = buf
    def tag(buf, ident, lba, used):
        struct.pack_into('<HHBBHHHI', buf, 0, ident, 2, 0, 0, 1, crc_hqx(buf[16:used], 0), used-16, lba)
        buf[4] = sum(buf[:4] + buf[5:16]) & 255
        return buf
    def long_ad(buf, at, lba):
        struct.pack_into('<IIH', buf, at, B, lba, 0)
    def entry(lba, kind, data=None, extents=()):
        buf = bytearray(B)
        struct.pack_into('<H', buf, 20, 4)
        buf[27] = kind
        struct.pack_into('<H', buf, 34, 3 if data is not None else 0)
        struct.pack_into('<Q', buf, 56, len(data) if data is not None else sum(length for _, length in extents))
        if data is None:
            data = b''.join(struct.pack('<II', length, block) for block,length in extents)
        struct.pack_into('<I', buf, 172, len(data))
        buf[176:176+len(data)] = data
        return tag(buf,261,lba,176+len(data))
    def fid(name, target, kind=0, location=1):
        encoded = bytes([16]) + name.encode('utf-16-be') if name else b''
        size = (38 + len(encoded) + 3) & ~3
        buf = bytearray(size)
        struct.pack_into('<HBB', buf,16,1,kind,len(encoded))
        long_ad(buf,20,target)
        buf[38:38+len(encoded)] = encoded
        return tag(buf,257,location,size)
    for lba, name in [(16,b'BEA01'),(17,b'NSR02'),(18,b'TEA01')]:
        put(lba,b'\0'+name+b'\1')
    def anchor(lba):
        buf=bytearray(B)
        struct.pack_into('<IIII',buf,16,4*B,32,4*B,48)
        put(lba,tag(buf,2,lba,512))
    anchor(256);anchor(767);anchor(1023)
    partition=300
    for base in (32,48):
        pvd=bytearray(B);pvd[24:29]=b'\x08TEST';pvd[55]=5
        put(base,tag(pvd,1,base,512))
        pd=bytearray(B);struct.pack_into('<H',pd,22,0);struct.pack_into('<II',pd,188,partition,400)
        put(base+1,tag(pd,5,base+1,512))
        lvd=bytearray(B);struct.pack_into('<I',lvd,212,B);lvd[217:240]=b'*OSTA UDF Compliant'.ljust(23,b'\0')
        struct.pack_into('<H',lvd,240,0x0102);long_ad(lvd,248,0);struct.pack_into('<II',lvd,264,6,1)
        lvd[440:446]=struct.pack('<BBHH',1,6,1,0)
        put(base+2,tag(lvd,6,base+2,446));put(base+3,tag(bytearray(B),8,base+3,512))
    fsd=bytearray(B);long_ad(fsd,400,1);put(partition,tag(fsd,256,0,512))
    put(partition+1,entry(1,4,fid('',1,8|2)+fid('目录',2,2)+fid('empty',4)))
    put(partition+2,entry(2,4,fid('',1,8|2,2)+fid('数据😀.bin',3,0,2)))
    assert len(payload)==B*3+13
    put(partition+3,entry(3,5,extents=[(10,B),(20,B*2+13)]))
    put(partition+4,entry(4,5,b''))
    put(partition+10,payload[:B]);put(partition+20,payload[B:])
    return bytes(image)
