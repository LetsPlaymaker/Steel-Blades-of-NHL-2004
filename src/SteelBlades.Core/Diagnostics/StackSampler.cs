using System.Text;
using static SteelBlades.Core.Diagnostics.Native;

namespace SteelBlades.Core.Diagnostics;

/// <summary>
/// Debugger-free stack inspection of a 32-bit (WOW64) process: suspends each thread briefly,
/// reads EIP/ESP/EBP and scans the stack for values that point into loaded modules
/// (candidate return addresses). Good enough to see where a hung game waits.
/// </summary>
public static class StackSampler
{
    public sealed record Module(string Name, uint Base, uint Size)
    {
        public bool Contains(uint a) => a >= Base && a < Base + Size;
    }

    public sealed record ThreadSample(int ThreadId, uint Eip, uint Esp, uint Ebp, List<uint> StackRefs);

    public static List<Module> Modules(int pid)
    {
        var h = OpenProcess(PROCESS_ALL_NEEDED, false, pid);
        if (h == IntPtr.Zero)
            throw new System.ComponentModel.Win32Exception(System.Runtime.InteropServices.Marshal.GetLastWin32Error(), "OpenProcess failed");
        try
        {
            var mods = new IntPtr[1024];
            if (!EnumProcessModulesEx(h, mods, mods.Length * IntPtr.Size, out var needed, LIST_MODULES_32BIT))
                throw new System.ComponentModel.Win32Exception(System.Runtime.InteropServices.Marshal.GetLastWin32Error(), "EnumProcessModulesEx failed");
            var list = new List<Module>();
            for (int i = 0; i < needed / IntPtr.Size; i++)
            {
                var name = new char[260];
                int n = GetModuleBaseNameW(h, mods[i], name, name.Length);
                if (GetModuleInformation(h, mods[i], out var info, System.Runtime.InteropServices.Marshal.SizeOf<MODULEINFO>()))
                    list.Add(new Module(new string(name, 0, n), (uint)info.lpBaseOfDll.ToInt64(), (uint)info.SizeOfImage));
            }
            return list;
        }
        finally { CloseHandle(h); }
    }

    public static List<ThreadSample> Sample(int pid, IReadOnlyList<Module> modules, int maxRefs = 24)
    {
        var result = new List<ThreadSample>();
        var proc = OpenProcess(PROCESS_ALL_NEEDED, false, pid);
        var snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        try
        {
            var te = new THREADENTRY32 { dwSize = System.Runtime.InteropServices.Marshal.SizeOf<THREADENTRY32>() };
            for (bool ok = Thread32First(snap, ref te); ok; ok = Thread32Next(snap, ref te))
            {
                if (te.th32OwnerProcessID != pid) continue;
                var th = OpenThread(THREAD_ALL_NEEDED, false, te.th32ThreadID);
                if (th == IntPtr.Zero) continue;
                try
                {
                    if (Wow64SuspendThread(th) < 0) continue;
                    var ctx = new byte[716];
                    BitConverter.GetBytes(WOW64_CONTEXT_FULL).CopyTo(ctx, 0);
                    bool got = Wow64GetThreadContext(th, ctx);
                    byte[] stack = [];
                    uint eip = 0, esp = 0, ebp = 0;
                    if (got)
                    {
                        ebp = BitConverter.ToUInt32(ctx, 0xB4);
                        eip = BitConverter.ToUInt32(ctx, 0xB8);
                        esp = BitConverter.ToUInt32(ctx, 0xC4);
                        stack = ReadUpTo(proc, esp, 0x8000);
                    }
                    ResumeThread(th);
                    if (!got) continue;
                    var refs = new List<uint>();
                    for (int i = 0; i + 4 <= stack.Length && refs.Count < maxRefs; i += 4)
                    {
                        var v = BitConverter.ToUInt32(stack, i);
                        if (modules.Any(m => m.Contains(v))) refs.Add(v);
                    }
                    result.Add(new ThreadSample(te.th32ThreadID, eip, esp, ebp, refs));
                }
                finally { CloseHandle(th); }
            }
        }
        finally
        {
            CloseHandle(snap);
            CloseHandle(proc);
        }
        return result;
    }

    private static byte[] ReadUpTo(IntPtr proc, uint address, int max)
    {
        // Read page by page until the end of the committed stack.
        var ms = new MemoryStream();
        var buf = new byte[0x1000];
        uint a = address;
        int firstChunk = (int)(0x1000 - (address & 0xFFF));
        int size = firstChunk;
        while (ms.Length < max)
        {
            if (!ReadProcessMemory(proc, (IntPtr)a, buf, size, out var read) || read == IntPtr.Zero) break;
            ms.Write(buf, 0, (int)read);
            a += (uint)size;
            size = 0x1000;
        }
        return ms.ToArray();
    }

    public static string Format(uint address, IReadOnlyList<Module> modules)
    {
        var m = modules.FirstOrDefault(x => x.Contains(address));
        return m is null ? $"{address:X8}" : $"{m.Name}+{address - m.Base:X}";
    }

    public static string Describe(IReadOnlyList<ThreadSample> samples, IReadOnlyList<Module> modules)
    {
        var sb = new StringBuilder();
        foreach (var s in samples)
        {
            sb.AppendLine($"  thread {s.ThreadId}: eip {Format(s.Eip, modules)}");
            foreach (var r in s.StackRefs) sb.AppendLine($"      {Format(r, modules)}");
        }
        return sb.ToString();
    }
}
