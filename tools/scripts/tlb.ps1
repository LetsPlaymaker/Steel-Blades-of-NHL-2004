param([string]$file, [string[]]$names)
$src = @'
using System; using System.Runtime.InteropServices;
using CT = System.Runtime.InteropServices.ComTypes;
public static class Tlb {
  [DllImport("oleaut32.dll", CharSet=CharSet.Unicode, PreserveSig=false)] static extern void LoadTypeLibEx(string f, int kind, out CT.ITypeLib tl);
  public static string Find(string file, string[] names) {
    CT.ITypeLib tl; LoadTypeLibEx(file, 2, out tl); var sb = new System.Text.StringBuilder();
    int n = tl.GetTypeInfoCount();
    for (int i = 0; i < n; i++) {
      CT.ITypeInfo ti; tl.GetTypeInfo(i, out ti); string tn, d1, d2; int ctx; ti.GetDocumentation(-1, out tn, out d1, out ctx, out d2);
      IntPtr pa; ti.GetTypeAttr(out pa); var ta = (CT.TYPEATTR)Marshal.PtrToStructure(pa, typeof(CT.TYPEATTR));
      for (int f = 0; f < ta.cFuncs; f++) {
        IntPtr pf; ti.GetFuncDesc(f, out pf); var fd = (CT.FUNCDESC)Marshal.PtrToStructure(pf, typeof(CT.FUNCDESC));
        string fn, a, b; int c; ti.GetDocumentation(fd.memid, out fn, out a, out c, out b);
        foreach (var x in names) if (fn == x) sb.AppendLine(tn + " kind " + ta.typekind + " flags " + ta.wTypeFlags + ": " + fn + " oVft " + fd.oVft + " (slot " + fd.oVft/4 + ") invkind " + fd.invkind + " params " + fd.cParams + " funcs " + ta.cFuncs + " vtbl " + ta.cbSizeVft);
        ti.ReleaseFuncDesc(pf);
      }
      ti.ReleaseTypeAttr(pa);
    }
    return sb.ToString();
  }
}
'@
Add-Type -TypeDefinition $src
[Tlb]::Find($file, $names)
