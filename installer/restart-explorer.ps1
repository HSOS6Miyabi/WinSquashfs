# SPDX-License-Identifier: GPL-3.0-only
Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Runtime.InteropServices.ComTypes;
using System.Text;

public sealed class ArchiveFSExplorerRestart : IDisposable {
    private uint session;
    private bool active;
    private bool shutdownAttempted;

    [StructLayout(LayoutKind.Sequential)]
    public struct UniqueProcess {
        public uint ProcessId;
        public FILETIME StartTime;
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    public struct ProcessInfo {
        public UniqueProcess Process;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)]
        public string ApplicationName;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)]
        public string ServiceName;
        public uint ApplicationType;
        public uint AppStatus;
        public uint SessionId;
        [MarshalAs(UnmanagedType.Bool)]
        public bool Restartable;
    }

    [DllImport("rstrtmgr.dll", CharSet = CharSet.Unicode)]
    private static extern int RmStartSession(out uint session, uint flags, StringBuilder key);
    [DllImport("rstrtmgr.dll", CharSet = CharSet.Unicode)]
    private static extern int RmRegisterResources(uint session, uint fileCount,
        [MarshalAs(UnmanagedType.LPArray, ArraySubType = UnmanagedType.LPWStr)] string[] files,
        uint processCount, [In] UniqueProcess[] processes, uint serviceCount, IntPtr services);
    [DllImport("rstrtmgr.dll", CharSet = CharSet.Unicode)]
    private static extern int RmGetList(uint session, out uint needed, ref uint count,
        [In, Out] ProcessInfo[] processes, out uint rebootReasons);
    [DllImport("rstrtmgr.dll")]
    private static extern int RmShutdown(uint session, uint flags, IntPtr callback);
    [DllImport("rstrtmgr.dll")]
    private static extern int RmRestart(uint session, uint flags, IntPtr callback);
    [DllImport("rstrtmgr.dll")]
    private static extern int RmEndSession(uint session);

    private static void Check(int result) {
        if (result != 0) throw new Win32Exception(result);
    }

    private ArchiveFSExplorerRestart() {
        Check(RmStartSession(out session, 0, new StringBuilder(33)));
        active = true;
    }

    private ProcessInfo[] GetOwners(out uint rebootReasons) {
        ProcessInfo[] owners = null;
        uint count = 0;
        for (int attempt = 0; attempt < 8; ++attempt) {
            uint needed;
            int result = RmGetList(session, out needed, ref count, owners, out rebootReasons);
            if (result == 0) {
                if (count == 0) return new ProcessInfo[0];
                Array.Resize(ref owners, (int)count);
                return owners;
            }
            if (result != 234) Check(result);
            count = needed;
            owners = new ProcessInfo[count];
        }
        throw new InvalidOperationException("Restart Manager process list did not stabilize.");
    }

    public static bool CanRestart(ProcessInfo[] owners, uint currentSession, uint rebootReasons) {
        if (currentSession == 0 || rebootReasons != 0 || owners.Length == 0) return false;
        foreach (ProcessInfo owner in owners) {
            // RmExplorer = 4; never close an unrelated process or another session.
            if (owner.ApplicationType != 4 || owner.SessionId != currentSession || !owner.Restartable)
                return false;
        }
        return true;
    }

    public static ArchiveFSExplorerRestart ForFiles(string[] files, uint currentSession) {
        if (files.Length == 0 || currentSession == 0) return null;
        UniqueProcess[] processes;
        uint reasons;
        using (var query = new ArchiveFSExplorerRestart()) {
            Check(RmRegisterResources(query.session, (uint)files.Length, files, 0, null, 0, IntPtr.Zero));
            ProcessInfo[] owners = query.GetOwners(out reasons);
            if (!CanRestart(owners, currentSession, reasons)) return null;
            var identities = new List<UniqueProcess>();
            foreach (ProcessInfo owner in owners) identities.Add(owner.Process);
            processes = identities.ToArray();
        }

        // Register the verified process identities, rather than the files, so that
        // a newly opened file cannot cause an unrelated application to be closed.
        var restart = new ArchiveFSExplorerRestart();
        try {
            Check(RmRegisterResources(restart.session, 0, null, (uint)processes.Length, processes, 0, IntPtr.Zero));
            if (!CanRestart(restart.GetOwners(out reasons), currentSession, reasons)) {
                restart.Dispose();
                return null;
            }
            return restart;
        } catch {
            restart.Dispose();
            throw;
        }
    }

    public int Shutdown() {
        shutdownAttempted = true;
        // RmShutdownOnlyRegistered: do not force termination or close applications
        // that Restart Manager cannot restore.
        return RmShutdown(session, 0x10, IntPtr.Zero);
    }

    public int Restart() {
        if (!shutdownAttempted) return 0;
        int result = RmRestart(session, 0, IntPtr.Zero);
        shutdownAttempted = false;
        return result;
    }

    public void Dispose() {
        if (!active) return;
        try {
            if (shutdownAttempted) Restart();
        } finally {
            RmEndSession(session);
            active = false;
        }
    }
}
'@
