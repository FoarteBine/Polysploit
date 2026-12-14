using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;

namespace Polysploit
{
    /// <summary>
    /// In-process replacement for the old Injector.exe helper:
    /// enumerates game processes, injects Polysploitlib.dll and calls its
    /// ExecuteLua/Unload exports directly via WinAPI from this process.
    /// </summary>
    public class InjectorClient : IDisposable
    {
        private const string LibFileName = "Polysploitlib.dll";
        private const string CompilerDllName = "Luau.Compiler.dll";
        private const int ResultBufferSize = 256;
        private static readonly string LogPath = Path.Combine(Path.GetTempPath(), "polysploit_inject.log");

        private static void Log(string msg)
        {
            try { File.AppendAllText(LogPath, DateTime.Now.ToString("HH:mm:ss.fff") + " " + msg + "\n"); } catch { }
        }

        private IntPtr _compilerDll;
        private LuauCompileDelegate? _luauCompile;
        private readonly object _compilerLock = new();

        #region Public API

        /// <summary>Validates that the native libraries are next to the app. Replaces spawning Injector.exe.</summary>
        public void Start()
        {
            string libPath = Path.Combine(AppDomain.CurrentDomain.BaseDirectory, LibFileName);
            if (!File.Exists(libPath))
                throw new FileNotFoundException(LibFileName + " not found at " + libPath);

            string workspace = Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "workspace");
            Directory.CreateDirectory(workspace);
        }

        public Task<List<ClientItem>> GetClientsAsync()
        {
            return Task.Run(() =>
            {
                var clients = new List<ClientItem>();
                foreach (uint pid in EnumGameProcessIds())
                {
                    bool attached = GetRemoteModuleBase(pid, LibFileName) != 0;
                    clients.Add(new ClientItem
                    {
                        Pid = (int)pid,
                        Name = "Polytoria",
                        IsSelected = true,
                        Status = attached ? ClientStatus.Ready : ClientStatus.NotAttached
                    });
                }
                return clients;
            });
        }

        public Task<string> AttachAsync()
        {
            return Task.Run(() =>
            {
                Log("AttachAsync: running PowerShell injector");
                string scriptPath = Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "Injector.ps1");
                if (!File.Exists(scriptPath))
                    return "Injector.ps1 not found at " + scriptPath;

                string dllPath = Path.Combine(AppDomain.CurrentDomain.BaseDirectory, LibFileName);
                string appDir = AppDomain.CurrentDomain.BaseDirectory;

                var psi = new System.Diagnostics.ProcessStartInfo
                {
                    FileName = "powershell.exe",
                    Arguments = $"-NoProfile -ExecutionPolicy Bypass -File \"{scriptPath}\" -DllPath \"{dllPath}\" -AppDir \"{appDir}\"",
                    UseShellExecute = false,
                    RedirectStandardOutput = true,
                    RedirectStandardError = true,
                    CreateNoWindow = true
                };
                using var p = System.Diagnostics.Process.Start(psi)!;
                string output = p.StandardOutput.ReadToEnd();
                p.StandardError.ReadToEnd();
                p.WaitForExit(30000);
                Log("AttachAsync: PS done");
                return string.IsNullOrWhiteSpace(output) ? "Injector script produced no output." : output.TrimEnd();
            });
        }

        public Task<string> UnloadAsync()
        {
            return Task.Run(() =>
            {
                int unloaded = 0;
                foreach (uint pid in EnumGameProcessIds())
                {
                    if (UnloadDll(pid)) unloaded++;
                }
                return unloaded > 0
                    ? $"Unloaded from {unloaded} client(s)."
                    : "No attached clients to unload.";
            });
        }

        public Task<string> ExecuteAsync(int pid, string code)
        {
            return Task.Run(() => Execute((uint)pid, code));
        }

        public void Dispose()
        {
            lock (_compilerLock)
            {
                if (_compilerDll != IntPtr.Zero)
                {
                    FreeLibrary(_compilerDll);
                    _compilerDll = IntPtr.Zero;
                    _luauCompile = null;
                }
            }
        }

        #endregion

        #region Injection / remote calls

        /// <summary>Process IDs of running Polytoria clients.</summary>
        public static IEnumerable<uint> GameProcessIds() => EnumGameProcessIds();

        private static IEnumerable<uint> EnumGameProcessIds()
        {
            IntPtr snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
            if (snap == INVALID_HANDLE_VALUE) yield break;

            try
            {
                var pe = new PROCESSENTRY32W { dwSize = (uint)Marshal.SizeOf<PROCESSENTRY32W>() };
                if (!Process32FirstW(snap, ref pe)) yield break;

                do
                {
                    string name = pe.szExeFile;
                    if (name.Contains("Polytoria", StringComparison.OrdinalIgnoreCase))
                    {
                        yield return pe.th32ProcessID;
                    }
                } while (Process32NextW(snap, ref pe));
            }
            finally
            {
                CloseHandle(snap);
            }
        }


        private static bool UnloadDll(uint pid)
        {
            UIntPtr remoteBase = GetRemoteModuleBase(pid, LibFileName);
            if (remoteBase == UIntPtr.Zero) return false;

            IntPtr proc = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_VM_OPERATION, false, pid);
            if (proc == IntPtr.Zero) return false;

            try
            {
                // Ask the DLL to shut its overlay and hooks down first: freeing
                // a module whose hooks are still live crashed the client.
                UIntPtr unloadAddr = GetExportAddress(pid, "Unload");
                if (unloadAddr != UIntPtr.Zero)
                {
                    IntPtr ut = CreateRemoteThread(proc, IntPtr.Zero, 0, (IntPtr)unloadAddr, IntPtr.Zero, 0, IntPtr.Zero);
                    if (ut != IntPtr.Zero)
                    {
                        try { WaitForSingleObject(ut, 5000); }
                        finally { CloseHandle(ut); }
                    }
                }

                // Do not FreeLibrary: unmapping code that the game may still
                // call (globals, WndProc, D3D trampolines) crashed the client.
                // Unload() removes hooks and stops the overlay; the module stays
                // mapped until the process exits.
                return true;
            }
            finally
            {
                CloseHandle(proc);
            }
        }

        private string Execute(uint pid, string code)
        {
            UIntPtr execAddr = GetExportAddress(pid, "ExecuteLua");
            if (execAddr == UIntPtr.Zero) return "ExecuteLua export not found (client not attached?).";

            byte[] bytecode = CompileBytecode(code);
            if (bytecode.Length == 0) return "Compilation failed.";

            IntPtr proc = OpenProcess(
                PROCESS_CREATE_THREAD | PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
                false, pid);
            if (proc == IntPtr.Zero) return "OpenProcess failed.";

            try
            {
                int totalSize = bytecode.Length + ResultBufferSize;
                IntPtr remoteMem = VirtualAllocEx(proc, IntPtr.Zero, (UIntPtr)totalSize,
                    MEM_COMMIT, PAGE_READWRITE);
                if (remoteMem == IntPtr.Zero) return "VirtualAllocEx failed.";

                try
                {
                    IntPtr resultPtr = remoteMem + bytecode.Length;
                    WriteProcessMemory(proc, remoteMem, bytecode, (UIntPtr)bytecode.Length, IntPtr.Zero);

                    var parameters = new RemoteParams
                    {
                        bytecode = remoteMem,
                        bytecode_len = bytecode.Length,
                        result_buf = resultPtr,
                        result_max = ResultBufferSize
                    };
                    IntPtr paramsMem = VirtualAllocEx(proc, IntPtr.Zero, (UIntPtr)Marshal.SizeOf<RemoteParams>(),
                        MEM_COMMIT, PAGE_READWRITE);
                    if (paramsMem == IntPtr.Zero) return "VirtualAllocEx failed.";

                    try
                    {
                        WriteProcessMemory(proc, paramsMem, ref parameters,
                            (UIntPtr)Marshal.SizeOf<RemoteParams>(), IntPtr.Zero);

                        IntPtr thread = CreateRemoteThread(proc, IntPtr.Zero, 0, (IntPtr)execAddr, paramsMem, 0, IntPtr.Zero);
                        if (thread == IntPtr.Zero) return "CreateRemoteThread failed.";

                        try { WaitForSingleObject(thread, INFINITE); }
                        finally { CloseHandle(thread); }

                        var result = new byte[ResultBufferSize];
                        ReadProcessMemory(proc, resultPtr, result, (UIntPtr)(ResultBufferSize - 1), IntPtr.Zero);
                        int len = Array.IndexOf<byte>(result, 0);
                        if (len < 0) len = ResultBufferSize - 1;
                        return Encoding.ASCII.GetString(result, 0, len);
                    }
                    finally
                    {
                        VirtualFreeEx(proc, paramsMem, UIntPtr.Zero, MEM_RELEASE);
                    }
                }
                finally
                {
                    VirtualFreeEx(proc, remoteMem, UIntPtr.Zero, MEM_RELEASE);
                }
            }
            finally
            {
                CloseHandle(proc);
            }
        }

        private byte[] CompileBytecode(string code)
        {
            if (!EnsureCompiler()) return Array.Empty<byte>();

            byte[] sourceBytes = Encoding.UTF8.GetBytes(code);
            IntPtr sourcePtr = Marshal.AllocHGlobal(sourceBytes.Length + 1);
            try
            {
                Marshal.Copy(sourceBytes, 0, sourcePtr, sourceBytes.Length);
                Marshal.WriteByte(sourcePtr, sourceBytes.Length, 0);

                var compile = _luauCompile!;
                IntPtr bytecodePtr = compile(sourcePtr, (UIntPtr)sourceBytes.Length, UIntPtr.Zero, out UIntPtr size);
                if (bytecodePtr == IntPtr.Zero || size == UIntPtr.Zero) return Array.Empty<byte>();

                byte[] bytecode = new byte[(int)size];
                Marshal.Copy(bytecodePtr, bytecode, 0, bytecode.Length);
                // The compiler allocates the buffer with malloc; the old injector freed it the same way.
                NativeMethods.free(bytecodePtr);
                return bytecode;
            }
            finally
            {
                Marshal.FreeHGlobal(sourcePtr);
            }
        }

        private bool EnsureCompiler()
        {
            if (_luauCompile != null) return true;

            lock (_compilerLock)
            {
                if (_luauCompile != null) return true;

                // Game folder first: that compiler matches the Luau version of the
                // client. Then the app folder, then the default search path.
                var candidates = new List<string>();
                foreach (var dir in GameInstall.Directories())
                    candidates.Add(Path.Combine(dir, CompilerDllName));
                candidates.Add(Path.Combine(AppDomain.CurrentDomain.BaseDirectory, CompilerDllName));
                candidates.Add(CompilerDllName);

                foreach (var path in candidates)
                {
                    IntPtr h = LoadLibraryW(path);
                    if (h == IntPtr.Zero) continue;

                    IntPtr proc = GetProcAddress(h, "luau_compile");
                    if (proc == IntPtr.Zero)
                    {
                        FreeLibrary(h);
                        continue;
                    }

                    _compilerDll = h;
                    _luauCompile = Marshal.GetDelegateForFunctionPointer<LuauCompileDelegate>(proc);
                    return true;
                }

                return false;
            }
        }

        private static UIntPtr GetRemoteModuleBase(uint pid, string moduleName)
        {
            IntPtr snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid);
            if (snap == INVALID_HANDLE_VALUE) return UIntPtr.Zero;

            try
            {
                var me = new MODULEENTRY32W { dwSize = (uint)Marshal.SizeOf<MODULEENTRY32W>() };
                if (!Module32FirstW(snap, ref me)) return UIntPtr.Zero;

                do
                {
                    if (me.szModule.Equals(moduleName, StringComparison.OrdinalIgnoreCase))
                        return me.modBaseAddr;
                } while (Module32NextW(snap, ref me));

                return UIntPtr.Zero;
            }
            finally
            {
                CloseHandle(snap);
            }
        }

        private static UIntPtr GetExportAddress(uint pid, string exportName)
        {
            UIntPtr remoteBase = GetRemoteModuleBase(pid, LibFileName);
            if (remoteBase == UIntPtr.Zero) return UIntPtr.Zero;

            string dllPath = Path.Combine(AppDomain.CurrentDomain.BaseDirectory, LibFileName);
            IntPtr local = LoadLibraryW(dllPath);
            if (local == IntPtr.Zero) return UIntPtr.Zero;

            try
            {
                IntPtr localFn = GetProcAddress(local, exportName);
                if (localFn == IntPtr.Zero) return UIntPtr.Zero;
                return remoteBase + (UIntPtr)((ulong)localFn - (ulong)local);
            }
            finally
            {
                FreeLibrary(local);
            }
        }

        #endregion

        #region Native interop

        private const uint TH32CS_SNAPPROCESS = 0x2;
        private const uint TH32CS_SNAPMODULE = 0x8;
        private static readonly IntPtr INVALID_HANDLE_VALUE = new(-1);
        private const uint INFINITE = 0xFFFFFFFF;
        private const uint MEM_COMMIT = 0x1000;
        private const uint MEM_RELEASE = 0x8000;
        private const uint PAGE_READWRITE = 0x4;
        private const int PROCESS_CREATE_THREAD = 0x2;
        private const int PROCESS_VM_OPERATION = 0x8;
        private const int PROCESS_VM_WRITE = 0x20;
        private const int PROCESS_VM_READ = 0x10;
        private const int PROCESS_QUERY_INFORMATION = 0x400;
        private const int PROCESS_ALL_ACCESS = 0x1F0FFF;

        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        private struct PROCESSENTRY32W
        {
            public uint dwSize;
            public uint cntUsage;
            public uint th32ProcessID;
            public UIntPtr th32DefaultHeapID;
            public uint th32ModuleID;
            public uint cntThreads;
            public uint th32ParentProcessID;
            public int pcPriClassBase;
            public uint dwFlags;
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 260)]
            public string szExeFile;
        }

        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        private struct MODULEENTRY32W
        {
            public uint dwSize;
            public uint th32ModuleID;
            public uint th32ProcessID;
            public uint GlblcntUsage;
            public uint ProccntUsage;
            public UIntPtr modBaseAddr;
            public uint modBaseSize;
            public UIntPtr hModule;
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)]
            public string szModule;
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 260)]
            public string szExePath;
        }

        // Must match the C++ RemoteParams { const char*; int; char*; int; }
        [StructLayout(LayoutKind.Sequential)]
        private struct RemoteParams
        {
            public IntPtr bytecode;
            public int bytecode_len;
            public IntPtr result_buf;
            public int result_max;
        }

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate IntPtr LuauCompileDelegate(
            IntPtr source, UIntPtr sourceSize, UIntPtr options, out UIntPtr outSize);

        private static class NativeMethods
        {
            [DllImport("ucrtbase.dll", CallingConvention = CallingConvention.Cdecl)]
            public static extern void free(IntPtr ptr);
        }

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern IntPtr CreateToolhelp32Snapshot(uint flags, uint processId);

        [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        private static extern bool Process32FirstW(IntPtr snapshot, ref PROCESSENTRY32W entry);

        [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        private static extern bool Process32NextW(IntPtr snapshot, ref PROCESSENTRY32W entry);

        [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        private static extern bool Module32FirstW(IntPtr snapshot, ref MODULEENTRY32W entry);

        [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        private static extern bool Module32NextW(IntPtr snapshot, ref MODULEENTRY32W entry);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern IntPtr OpenProcess(int access, bool inheritHandle, uint processId);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern IntPtr VirtualAllocEx(IntPtr process, IntPtr address, UIntPtr size,
            uint allocationType, uint protect);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool VirtualFreeEx(IntPtr process, IntPtr address, UIntPtr size, uint freeType);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool WriteProcessMemory(IntPtr process, IntPtr baseAddress,
            byte[] buffer, UIntPtr size, IntPtr bytesWritten);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool WriteProcessMemory(IntPtr process, IntPtr baseAddress,
            ref RemoteParams buffer, UIntPtr size, IntPtr bytesWritten);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool ReadProcessMemory(IntPtr process, IntPtr baseAddress,
            byte[] buffer, UIntPtr size, IntPtr bytesRead);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern IntPtr CreateRemoteThread(IntPtr process, IntPtr attributes, UIntPtr stackSize,
            IntPtr startAddress, IntPtr parameter, uint creationFlags, IntPtr threadId);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern uint WaitForSingleObject(IntPtr handle, uint milliseconds);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool GetExitCodeThread(IntPtr thread, out uint exitCode);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool CloseHandle(IntPtr handle);

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern IntPtr LoadLibraryW(string fileName);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool FreeLibrary(IntPtr module);

        [DllImport("kernel32.dll", CharSet = CharSet.Ansi, SetLastError = true)]
        private static extern IntPtr GetModuleHandleW(string moduleName);

        [DllImport("kernel32.dll", CharSet = CharSet.Ansi, SetLastError = true)]
        private static extern IntPtr GetProcAddress(IntPtr module, string procName);

        #endregion
    }
}
