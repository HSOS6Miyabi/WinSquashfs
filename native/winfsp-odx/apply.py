#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Apply the ODX extension to the supported WinFsp source revision."""
from pathlib import Path
import subprocess
import sys

REVISION = "ada6de157df4fa99f5a866b6ac7af66918d6d838"
HERE = Path(__file__).resolve().parent

def replace_once(source, anchor, replacement):
    if source.count(anchor) != 1:
        raise RuntimeError("Unexpected WinFsp source layout")
    return source.replace(anchor, replacement, 1)

def main():
    root = Path(sys.argv[1]).resolve()
    revision = subprocess.check_output(["git", "-C", str(root), "rev-parse", "HEAD"], text=True).strip()
    if revision != REVISION:
        raise RuntimeError("Unsupported WinFsp revision: " + revision)
    path = root / "src/sys/fsctl.c"
    source = path.read_text(encoding="utf-8")
    helper = (HERE / "offload.c.inc").read_text(encoding="utf-8")
    anchor = "static NTSTATUS FspFsvolFileSystemControl(\n    PDEVICE_OBJECT FsvolDeviceObject, PIRP Irp, PIO_STACK_LOCATION IrpSp)\n{"
    source = replace_once(source, anchor, helper + anchor)
    source = replace_once(source, "        case FSCTL_GET_RETRIEVAL_POINTERS:\n            Result = FspFsvolFileSystemControlGetRetrievalPointers(FsvolDeviceObject, Irp, IrpSp);\n            break;", "        case FSCTL_GET_RETRIEVAL_POINTERS:\n            Result = FspFsvolFileSystemControlGetRetrievalPointers(FsvolDeviceObject, Irp, IrpSp);\n            break;\n        case FSCTL_OFFLOAD_READ:\n        case FSCTL_OFFLOAD_WRITE:\n            Result = ArchiveFsOffloadControl(FsvolDeviceObject, Irp, IrpSp);\n            break;\n#if defined(ARCHIVEFS_ODX_TEST_TRACE)\n        case ARCHIVEFS_TRACE_QUERY:\n            Result = ArchiveFsTraceQuery(FsvolDeviceObject, Irp, IrpSp);\n            break;\n#endif")
    source = replace_once(source, "        case FSCTL_SET_REPARSE_POINT:\n        case FSCTL_DELETE_REPARSE_POINT:\n            Result = FspFsvolFileSystemControlReparsePointComplete(Irp, Response, TRUE);\n            break;", "        case FSCTL_SET_REPARSE_POINT:\n        case FSCTL_DELETE_REPARSE_POINT:\n            Result = FspFsvolFileSystemControlReparsePointComplete(Irp, Response, TRUE);\n            break;\n        case FSCTL_OFFLOAD_READ:\n        case FSCTL_OFFLOAD_WRITE:\n            Result = ArchiveFsOffloadComplete(Irp, Response);\n            break;")
    source = replace_once(source, "    return Result;\n}\n\nNTSTATUS FspFsvolFileSystemControlComplete(", "#if defined(ARCHIVEFS_ODX_TEST_TRACE)\n    ArchiveFsTraceFsctl(FsvolDeviceObject, IrpSp, Result);\n#endif\n    return Result;\n}\n\nNTSTATUS FspFsvolFileSystemControlComplete(")
    path.write_text(source, encoding="utf-8", newline="\n")

if __name__ == "__main__":
    main()
