/* SPDX-License-Identifier: GPL-3.0-only */
/* Whole-file ODX for uncached ArchiveFS network volumes. */
C_ASSERT(sizeof(FSCTL_OFFLOAD_READ_INPUT) == 32);
C_ASSERT(sizeof(FSCTL_OFFLOAD_READ_OUTPUT) == 528);
C_ASSERT(sizeof(FSCTL_OFFLOAD_WRITE_INPUT) == 544);
C_ASSERT(sizeof(FSCTL_OFFLOAD_WRITE_OUTPUT) == 16);
static NTSTATUS ArchiveFsOffloadControl(
    PDEVICE_OBJECT FsvolDeviceObject, PIRP Irp, PIO_STACK_LOCATION IrpSp)
{
    PAGED_CODE();

    FSP_FSVOL_DEVICE_EXTENSION *Extension = FspFsvolDeviceExtension(FsvolDeviceObject);
    const FSP_FSCTL_VOLUME_PARAMS *Params = &Extension->VolumeParams;
    UNICODE_STRING Name;
    UNICODE_STRING Expected = RTL_CONSTANT_STRING(L"ArchiveFS");
    RtlInitUnicodeString(&Name, Params->FileSystemName);
    if (!Params->DeviceControl || Params->ReadOnlyVolume || !Params->Prefix[0] ||
        Params->FileInfoTimeout != 0 || !RtlEqualUnicodeString(&Name, &Expected, FALSE) ||
        Irp->RequestorMode != UserMode)
        return STATUS_NOT_SUPPORTED;

    ULONG Code = IrpSp->Parameters.FileSystemControl.FsControlCode;
    BOOLEAN Write = FSCTL_OFFLOAD_WRITE == Code;
    ULONG InSize = IrpSp->Parameters.FileSystemControl.InputBufferLength;
    ULONG OutSize = IrpSp->Parameters.FileSystemControl.OutputBufferLength;
    PVOID Buffer = Irp->AssociatedIrp.SystemBuffer;
    ULONG ExpectedIn = Write ? sizeof(FSCTL_OFFLOAD_WRITE_INPUT) : sizeof(FSCTL_OFFLOAD_READ_INPUT);
    ULONG ExpectedOut = Write ? sizeof(FSCTL_OFFLOAD_WRITE_OUTPUT) : sizeof(FSCTL_OFFLOAD_READ_OUTPUT);
    if (!Buffer || InSize != ExpectedIn || OutSize < ExpectedOut ||
        OutSize > FSP_FSCTL_DEVICECONTROL_SIZEMAX)
        return STATUS_INVALID_PARAMETER;

    UINT64 Length;
    if (Write)
    {
        FSCTL_OFFLOAD_WRITE_INPUT *Input = Buffer;
        if (Input->Size != ExpectedIn || Input->Flags || Input->FileOffset ||
            Input->TransferOffset || !Input->CopyLength)
            return STATUS_NOT_SUPPORTED;
        Length = Input->CopyLength;
    }
    else
    {
        FSCTL_OFFLOAD_READ_INPUT *Input = Buffer;
        if (Input->Size != ExpectedIn || Input->Flags || Input->Reserved ||
            Input->FileOffset || !Input->CopyLength)
            return STATUS_NOT_SUPPORTED;
        Length = Input->CopyLength;
    }

    PFILE_OBJECT FileObject = IrpSp->FileObject;
    if (!FileObject || !FspFileNodeIsValid(FileObject->FsContext) || !FileObject->FsContext2)
        return STATUS_INVALID_PARAMETER;
    FSP_FILE_NODE *FileNode = FileObject->FsContext;
    FSP_FILE_DESC *FileDesc = FileObject->FsContext2;
    if (FileDesc->FileNode != FileNode ||
        !(FileDesc->GrantedAccess & (Write ? FILE_WRITE_DATA : FILE_READ_DATA)))
        return STATUS_ACCESS_DENIED;

    FspFileNodeAcquireExclusive(FileNode, Full);
    /* Reject ranges, mapped files, cached I/O, byte locks and oplocks rather
     * than changing data behind the cache manager or another open handle. */
    if (FileNode->IsDirectory || FileNode->MainFileNode ||
        FlagOn(FileObject->Flags, FO_CLEANUP_COMPLETE | FO_CACHE_SUPPORTED) ||
        FileNode->NonPaged->SectionObjectPointers.DataSectionObject ||
        FileNode->NonPaged->SectionObjectPointers.ImageSectionObject ||
        FileNode->NonPaged->SectionObjectPointers.SharedCacheMap ||
        FsRtlAreThereCurrentFileLocks(&FileNode->FileLock) ||
        *FspFileNodeAddrOfOplock(FileNode) ||
        Length != (UINT64)FileNode->Header.FileSize.QuadPart)
    {
        FspFileNodeRelease(FileNode, Full);
        return STATUS_NOT_SUPPORTED;
    }

    FSP_FSCTL_TRANSACT_REQ *Request;
    NTSTATUS Result = FspIopCreateRequestEx(Irp, 0, InSize,
        FspFsvolFileSystemControlRequestFini, &Request);
    if (!NT_SUCCESS(Result))
    {
        FspFileNodeRelease(FileNode, Full);
        return Result;
    }
    Request->Kind = FspFsctlTransactDeviceControlKind;
    Request->Req.DeviceControl.UserContext = FileNode->UserContext;
    Request->Req.DeviceControl.UserContext2 = FileDesc->UserContext2;
    Request->Req.DeviceControl.IoControlCode = Code;
    Request->Req.DeviceControl.Buffer.Offset = 0;
    Request->Req.DeviceControl.Buffer.Size = (UINT16)InSize;
    Request->Req.DeviceControl.OutputLength = ExpectedOut;
    RtlCopyMemory(Request->Buffer, Buffer, InSize);
    FspFileNodeSetOwner(FileNode, Full, Request);
    FspIopRequestContext(Request, RequestFileNode) = FileNode;
    return FSP_STATUS_IOQ_POST;
}

static NTSTATUS ArchiveFsOffloadComplete(
    PIRP Irp, const FSP_FSCTL_TRANSACT_RSP *Response)
{
    PAGED_CODE();

    PIO_STACK_LOCATION IrpSp = IoGetCurrentIrpStackLocation(Irp);
    BOOLEAN Write = FSCTL_OFFLOAD_WRITE == IrpSp->Parameters.FileSystemControl.FsControlCode;
    ULONG Expected = Write ? sizeof(FSCTL_OFFLOAD_WRITE_OUTPUT) : sizeof(FSCTL_OFFLOAD_READ_OUTPUT);
    ULONG Offset = Response->Rsp.DeviceControl.Buffer.Offset;
    ULONG Size = Response->Rsp.DeviceControl.Buffer.Size;
    Irp->IoStatus.Information = 0;
    if (Response->Kind != FspFsctlTransactDeviceControlKind || Size != Expected ||
        IrpSp->Parameters.FileSystemControl.OutputBufferLength < Expected ||
        (PUINT8)Response + Response->Size < Response->Buffer ||
        Offset + Size > (SIZE_T)((PUINT8)Response + Response->Size - Response->Buffer))
        return STATUS_INTERNAL_ERROR;

    PVOID Buffer = Irp->AssociatedIrp.SystemBuffer;
    UINT64 Length;
    if (Write)
    {
        FSCTL_OFFLOAD_WRITE_OUTPUT Output;
        Length = ((FSCTL_OFFLOAD_WRITE_INPUT *)Buffer)->CopyLength;
        RtlCopyMemory(&Output, Response->Buffer + Offset, sizeof Output);
        if (Output.Size != Expected || Output.Flags || Output.LengthWritten != Length)
            return STATUS_INTERNAL_ERROR;
        FSP_FILE_NODE *FileNode = IrpSp->FileObject->FsContext;
        FspFileNodeInvalidateFileInfo(FileNode);
        FspFileNodeNotifyChange(FileNode, FILE_NOTIFY_CHANGE_LAST_WRITE, FILE_ACTION_MODIFIED, TRUE);
        SetFlag(IrpSp->FileObject->Flags, FO_FILE_MODIFIED);
    }
    else
    {
        FSCTL_OFFLOAD_READ_OUTPUT Output;
        Length = ((FSCTL_OFFLOAD_READ_INPUT *)Buffer)->CopyLength;
        RtlCopyMemory(&Output, Response->Buffer + Offset, sizeof Output);
        if (Output.Size != Expected || Output.Flags || Output.TransferLength != Length)
            return STATUS_INTERNAL_ERROR;
    }
    RtlCopyMemory(Buffer, Response->Buffer + Offset, Expected);
    Irp->IoStatus.Information = Expected;
    return STATUS_SUCCESS;
}

