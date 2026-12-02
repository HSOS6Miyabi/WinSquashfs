/* SPDX-License-Identifier: GPL-3.0-only */
/* Whole-file ODX for writable ArchiveFS volumes. */
C_ASSERT(sizeof(FSCTL_OFFLOAD_READ_INPUT) == 32);
C_ASSERT(sizeof(FSCTL_OFFLOAD_READ_OUTPUT) == 528);
C_ASSERT(sizeof(FSCTL_OFFLOAD_WRITE_INPUT) == 544);
C_ASSERT(sizeof(FSCTL_OFFLOAD_WRITE_OUTPUT) == 16);

#if defined(ARCHIVEFS_ODX_TEST_TRACE)
#define ARCHIVEFS_TRACE_QUERY CTL_CODE(FILE_DEVICE_FILE_SYSTEM, 0xB01, METHOD_BUFFERED, FILE_READ_DATA)
#define ARCHIVEFS_TRACE_CAPACITY 64
/* Bounded scalar diagnostics for disposable test drivers only. */
static volatile LONG ArchiveFsTraceSequence;
static volatile LONG ArchiveFsTraceCodes[ARCHIVEFS_TRACE_CAPACITY];
static volatile LONG ArchiveFsTraceStatuses[ARCHIVEFS_TRACE_CAPACITY];
static volatile LONG ArchiveFsTraceReadReason, ArchiveFsTraceWriteReason;
static volatile LONG ArchiveFsTraceReadCount, ArchiveFsTraceWriteCount;
static volatile LONG ArchiveFsTraceReadForwarded, ArchiveFsTraceWriteForwarded;
static volatile LONG ArchiveFsTraceReadCompleted, ArchiveFsTraceWriteCompleted;
static volatile LONG64 ArchiveFsTraceReadLength, ArchiveFsTraceWriteLength;
static volatile LONG64 ArchiveFsTraceReadSize, ArchiveFsTraceWriteSize;
static BOOLEAN ArchiveFsTraceVolume(PDEVICE_OBJECT DeviceObject)
{
    const FSP_FSCTL_VOLUME_PARAMS *Params = &FspFsvolDeviceExtension(DeviceObject)->VolumeParams;
    UNICODE_STRING Name, Expected = RTL_CONSTANT_STRING(L"ArchiveFS");
    RtlInitUnicodeString(&Name, Params->FileSystemName);
    return RtlEqualUnicodeString(&Name, &Expected, FALSE);
}
static VOID ArchiveFsTraceFsctl(PDEVICE_OBJECT DeviceObject, PIO_STACK_LOCATION IrpSp, NTSTATUS Status)
{
    if (IrpSp->MinorFunction != IRP_MN_USER_FS_REQUEST || !ArchiveFsTraceVolume(DeviceObject))
        return;
    ULONG Code = IrpSp->Parameters.FileSystemControl.FsControlCode;
    if (Code == ARCHIVEFS_TRACE_QUERY)
        return;
    ULONG Index = ((ULONG)InterlockedIncrement(&ArchiveFsTraceSequence) - 1) % ARCHIVEFS_TRACE_CAPACITY;
    InterlockedExchange(&ArchiveFsTraceCodes[Index], (LONG)Code);
    InterlockedExchange(&ArchiveFsTraceStatuses[Index], Status);
}
static NTSTATUS ArchiveFsTraceQuery(PDEVICE_OBJECT DeviceObject, PIRP Irp, PIO_STACK_LOCATION IrpSp)
{
    PFILE_OBJECT FileObject = IrpSp->FileObject;
    ULONG Required = 16 * sizeof(LONG) + 4 * sizeof(LONG64) +
        2 * ARCHIVEFS_TRACE_CAPACITY * sizeof(LONG);
    if (!ArchiveFsTraceVolume(DeviceObject) || Irp->RequestorMode != UserMode ||
        !FileObject || !FspFileNodeIsValid(FileObject->FsContext) || !FileObject->FsContext2 ||
        !(((FSP_FILE_DESC *)FileObject->FsContext2)->GrantedAccess & FILE_READ_DATA))
        return STATUS_ACCESS_DENIED;
    if (!Irp->AssociatedIrp.SystemBuffer ||
        IrpSp->Parameters.FileSystemControl.OutputBufferLength < Required)
        return STATUS_BUFFER_TOO_SMALL;
    PUCHAR Buffer = Irp->AssociatedIrp.SystemBuffer;
    LONG Fields[16] = {0};
    Fields[0] = InterlockedCompareExchange(&ArchiveFsTraceSequence, 0, 0);
    Fields[1] = InterlockedCompareExchange(&ArchiveFsTraceReadCount, 0, 0);
    Fields[2] = InterlockedCompareExchange(&ArchiveFsTraceWriteCount, 0, 0);
    Fields[3] = InterlockedCompareExchange(&ArchiveFsTraceReadForwarded, 0, 0);
    Fields[4] = InterlockedCompareExchange(&ArchiveFsTraceWriteForwarded, 0, 0);
    Fields[5] = InterlockedCompareExchange(&ArchiveFsTraceReadCompleted, 0, 0);
    Fields[6] = InterlockedCompareExchange(&ArchiveFsTraceWriteCompleted, 0, 0);
    Fields[7] = InterlockedCompareExchange(&ArchiveFsTraceReadReason, 0, 0);
    Fields[8] = InterlockedCompareExchange(&ArchiveFsTraceWriteReason, 0, 0);
    RtlCopyMemory(Buffer, Fields, sizeof Fields);
    LONG64 Ranges[4];
    Ranges[0] = InterlockedCompareExchange64(&ArchiveFsTraceReadLength, 0, 0);
    Ranges[1] = InterlockedCompareExchange64(&ArchiveFsTraceWriteLength, 0, 0);
    Ranges[2] = InterlockedCompareExchange64(&ArchiveFsTraceReadSize, 0, 0);
    Ranges[3] = InterlockedCompareExchange64(&ArchiveFsTraceWriteSize, 0, 0);
    RtlCopyMemory(Buffer + sizeof Fields, Ranges, sizeof Ranges);
    for (ULONG i = 0; i < ARCHIVEFS_TRACE_CAPACITY; ++i)
    {
        LONG Pair[2];
        Pair[0] = InterlockedCompareExchange(&ArchiveFsTraceCodes[i], 0, 0);
        Pair[1] = InterlockedCompareExchange(&ArchiveFsTraceStatuses[i], 0, 0);
        RtlCopyMemory(Buffer + sizeof Fields + sizeof Ranges + i * sizeof Pair, Pair, sizeof Pair);
    }
    Irp->IoStatus.Information = Required;
    return STATUS_SUCCESS;
}
#define ODX_TRACE_COUNT(Field) InterlockedIncrement(Write ? &ArchiveFsTraceWrite##Field : &ArchiveFsTraceRead##Field)
#define ODX_TRACE_REASON(Value) InterlockedExchange(Write ? &ArchiveFsTraceWriteReason : &ArchiveFsTraceReadReason, Value)
#define ODX_TRACE_RANGE(Field, Value) InterlockedExchange64(Write ? &ArchiveFsTraceWrite##Field : &ArchiveFsTraceRead##Field, (LONG64)(Value))
#else
#define ODX_TRACE_COUNT(Field) ((void)0)
#define ODX_TRACE_REASON(Value) ((void)0)
#define ODX_TRACE_RANGE(Field, Value) ((void)0)
#endif

static NTSTATUS ArchiveFsOffloadControl(
    PDEVICE_OBJECT FsvolDeviceObject, PIRP Irp, PIO_STACK_LOCATION IrpSp)
{
    PAGED_CODE();

    BOOLEAN Write = FSCTL_OFFLOAD_WRITE == IrpSp->Parameters.FileSystemControl.FsControlCode;
    ODX_TRACE_COUNT(Count);
    ODX_TRACE_REASON(1);
    FSP_FSVOL_DEVICE_EXTENSION *Extension = FspFsvolDeviceExtension(FsvolDeviceObject);
    const FSP_FSCTL_VOLUME_PARAMS *Params = &Extension->VolumeParams;
    UNICODE_STRING Name;
    UNICODE_STRING Expected = RTL_CONSTANT_STRING(L"ArchiveFS");
    RtlInitUnicodeString(&Name, Params->FileSystemName);
    if (!Params->DeviceControl || Params->ReadOnlyVolume ||
        (Params->Prefix[0] && Params->FileInfoTimeout != 0) ||
        !RtlEqualUnicodeString(&Name, &Expected, FALSE) ||
        Irp->RequestorMode != UserMode)
        return STATUS_NOT_SUPPORTED;

    ULONG Code = IrpSp->Parameters.FileSystemControl.FsControlCode;
    ODX_TRACE_REASON(2);
    ULONG InSize = IrpSp->Parameters.FileSystemControl.InputBufferLength;
    ULONG OutSize = IrpSp->Parameters.FileSystemControl.OutputBufferLength;
    PVOID Buffer = Irp->AssociatedIrp.SystemBuffer;
    ULONG ExpectedIn = Write ? sizeof(FSCTL_OFFLOAD_WRITE_INPUT) : sizeof(FSCTL_OFFLOAD_READ_INPUT);
    ULONG ExpectedOut = Write ? sizeof(FSCTL_OFFLOAD_WRITE_OUTPUT) : sizeof(FSCTL_OFFLOAD_READ_OUTPUT);
    if (!Buffer || InSize != ExpectedIn || OutSize < ExpectedOut ||
        OutSize > FSP_FSCTL_DEVICECONTROL_SIZEMAX)
        return STATUS_INVALID_PARAMETER;

    ODX_TRACE_REASON(3);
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

    ODX_TRACE_RANGE(Length, Length);
    ODX_TRACE_REASON(4);
    PFILE_OBJECT FileObject = IrpSp->FileObject;
    if (!FileObject || !FspFileNodeIsValid(FileObject->FsContext) || !FileObject->FsContext2)
        return STATUS_INVALID_PARAMETER;
    FSP_FILE_NODE *FileNode = FileObject->FsContext;
    FSP_FILE_DESC *FileDesc = FileObject->FsContext2;
    if (FileDesc->FileNode != FileNode ||
        !(FileDesc->GrantedAccess & (Write ? FILE_WRITE_DATA : FILE_READ_DATA)))
        return STATUS_ACCESS_DENIED;

    FspFileNodeAcquireExclusive(FileNode, Full);
    ODX_TRACE_RANGE(Size, FileNode->Header.FileSize.QuadPart);
    ODX_TRACE_REASON(5);
    /* Keep the whole-file operation exclusive. Cached data is made coherent
     * with the same WinFsp helper used for noncached I/O before user mode can
     * perform a server-side copy behind the cache manager. */
    if (KeGetCurrentIrql() != PASSIVE_LEVEL ||
        FileNode->IsDirectory || FileNode->MainFileNode ||
        FlagOn(FileObject->Flags, FO_CLEANUP_COMPLETE) ||
        FileNode->NonPaged->SectionObjectPointers.ImageSectionObject ||
        FsRtlAreThereCurrentFileLocks(&FileNode->FileLock) ||
        *FspFileNodeAddrOfOplock(FileNode) ||
        Length != (UINT64)FileNode->Header.FileSize.QuadPart)
    {
        FspFileNodeRelease(FileNode, Full);
        return STATUS_NOT_SUPPORTED;
    }

    ODX_TRACE_REASON(6);
    UINT64 CacheOffset = 0;
    while (CacheOffset < Length)
    {
        UINT64 Remaining = Length - CacheOffset;
        ULONG CacheLength = (ULONG)(Remaining > MAXULONG ? MAXULONG : Remaining);
        NTSTATUS CacheResult = FspFileNodeFlushAndPurgeCache(
            FileNode, CacheOffset, CacheLength, Write);
        if (!NT_SUCCESS(CacheResult))
        {
            FspFileNodeRelease(FileNode, Full);
            return CacheResult;
        }
        CacheOffset += CacheLength;
    }

    ODX_TRACE_REASON(7);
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
    ODX_TRACE_COUNT(Forwarded);
    ODX_TRACE_REASON(0);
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
    ODX_TRACE_COUNT(Completed);
    return STATUS_SUCCESS;
}

