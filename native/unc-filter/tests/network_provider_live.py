# SPDX-License-Identifier: GPL-3.0-only
"""Validate the installed MPR enumeration provider without depending on SMB."""
import ctypes
from ctypes import wintypes

PROVIDER = "WinArchiveFSPro Namespace"
WN_SUCCESS, WN_MORE_DATA, WN_NO_MORE_ENTRIES = 0, 234, 259
RESOURCE_GLOBALNET, RESOURCETYPE_DISK = 2, 1
RESOURCEUSAGE_CONNECTABLE, RESOURCEUSAGE_CONTAINER = 1, 2


class NetResource(ctypes.Structure):
    _fields_ = [("scope", wintypes.DWORD), ("type", wintypes.DWORD),
                ("display", wintypes.DWORD), ("usage", wintypes.DWORD),
                ("local", wintypes.LPWSTR), ("remote", wintypes.LPWSTR),
                ("comment", wintypes.LPWSTR), ("provider", wintypes.LPWSTR)]


def mpr_api():
    mpr = ctypes.WinDLL("mpr")
    mpr.WNetGetResourceInformationW.argtypes = [
        ctypes.POINTER(NetResource), ctypes.c_void_p, ctypes.POINTER(wintypes.DWORD),
        ctypes.POINTER(wintypes.LPWSTR)]
    mpr.WNetGetResourceInformationW.restype = wintypes.DWORD
    mpr.WNetOpenEnumW.argtypes = [wintypes.DWORD, wintypes.DWORD, wintypes.DWORD,
                                  ctypes.POINTER(NetResource), ctypes.POINTER(wintypes.HANDLE)]
    mpr.WNetOpenEnumW.restype = wintypes.DWORD
    mpr.WNetEnumResourceW.argtypes = [wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD),
                                      ctypes.c_void_p, ctypes.POINTER(wintypes.DWORD)]
    mpr.WNetEnumResourceW.restype = wintypes.DWORD
    mpr.WNetCloseEnum.argtypes = [wintypes.HANDLE]
    mpr.WNetCloseEnum.restype = wintypes.DWORD
    mpr.WNetGetResourceParentW.argtypes = [ctypes.POINTER(NetResource), ctypes.c_void_p,
                                           ctypes.POINTER(wintypes.DWORD)]
    mpr.WNetGetResourceParentW.restype = wintypes.DWORD
    return mpr


def info(mpr, remote, provider=None):
    nr = NetResource(type=RESOURCETYPE_DISK, remote=remote, provider=provider)
    size = wintypes.DWORD(4096)
    buffer = ctypes.create_string_buffer(size.value)
    suffix = wintypes.LPWSTR()
    status = mpr.WNetGetResourceInformationW(ctypes.byref(nr), buffer,
                                             ctypes.byref(size), ctypes.byref(suffix))
    assert status == WN_SUCCESS, ("WNetGetResourceInformation", remote, status)
    result = NetResource.from_buffer(buffer)
    return result.remote, result.provider, result.usage, suffix.value


def enumerate_server(mpr, remote):
    # Explicit provider plus server name tests direct enumeration. Information
    # lookup below also verifies that MPR can select the provider itself.
    nr = NetResource(type=RESOURCETYPE_DISK, remote=remote, provider=PROVIDER)
    handle = wintypes.HANDLE()
    status = mpr.WNetOpenEnumW(RESOURCE_GLOBALNET, RESOURCETYPE_DISK, 0,
                               ctypes.byref(nr), ctypes.byref(handle))
    assert status == WN_SUCCESS, ("WNetOpenEnum", remote, status)
    try:
        size = wintypes.DWORD(1)
        count = wintypes.DWORD(1)
        tiny = ctypes.create_string_buffer(1)
        status = mpr.WNetEnumResourceW(handle, ctypes.byref(count), tiny, ctypes.byref(size))
        assert status == WN_MORE_DATA and size.value > 1, ("small buffer", status, size.value)
        names = []
        while True:
            size = wintypes.DWORD(512)
            count = wintypes.DWORD(1)
            buffer = ctypes.create_string_buffer(size.value)
            status = mpr.WNetEnumResourceW(handle, ctypes.byref(count), buffer, ctypes.byref(size))
            if status == WN_NO_MORE_ENTRIES:
                break
            assert status == WN_SUCCESS and count.value == 1, ("WNetEnumResource", status, count.value)
            entry = NetResource.from_buffer(buffer)
            assert entry.provider == PROVIDER and entry.usage & RESOURCEUSAGE_CONNECTABLE
            assert entry.remote.startswith(remote + "\\"), entry.remote
            names.append(entry.remote[len(remote) + 1:])
        assert len(names) == len(set(names))
        return set(names)
    finally:
        assert mpr.WNetCloseEnum(handle) == WN_SUCCESS


def check_namespace():
    mpr = mpr_api()
    expected = {"test", "unc", "dav", "s3", "ftp", "ftps", "sftp", "scp", "archives", "root"}
    for host in ("$sfs", "sfs$", "sfs.localhost"):
        remote = "\\\\" + host
        name, provider, usage, suffix = info(mpr, remote)
        assert name == remote and provider == PROVIDER and usage & RESOURCEUSAGE_CONTAINER and not suffix
        names = {n.casefold() for n in enumerate_server(mpr, remote)}
        assert expected.issubset(names), (remote, names)
        name, provider, usage, suffix = info(mpr, remote + "\\root\\dav")
        assert name == remote + "\\root" and provider == PROVIDER and suffix == "\\dav"
        assert usage & RESOURCEUSAGE_CONNECTABLE
        nr = NetResource(type=RESOURCETYPE_DISK, remote=remote + "\\root", provider=PROVIDER)
        size = wintypes.DWORD(4096)
        buffer = ctypes.create_string_buffer(size.value)
        assert mpr.WNetGetResourceParentW(ctypes.byref(nr), buffer, ctypes.byref(size)) == WN_SUCCESS
        assert NetResource.from_buffer(buffer).remote == remote
    # Verify unrelated paths are not claimed, even when this provider is explicitly selected.
    nr = NetResource(type=RESOURCETYPE_DISK, remote="\\\\unrelated-server\\share", provider=PROVIDER)
    size = wintypes.DWORD(4096)
    buffer = ctypes.create_string_buffer(size.value)
    suffix = wintypes.LPWSTR()
    assert mpr.WNetGetResourceInformationW(ctypes.byref(nr), buffer, ctypes.byref(size),
                                           ctypes.byref(suffix)) != WN_SUCCESS
    print("PASS native MPR namespace enumeration, buffer sizing, resource lookup and parent paths", flush=True)
