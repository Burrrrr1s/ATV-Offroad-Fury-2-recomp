# Code that refers to a string, in either game: finds the string's address(es), then lui/addiu (or ori/lw...) pairs that
# form it, and prints the referencing instruction address with the containing function (from a functions.tsv).
#   strref.ps1 -Text "some literal" [-Elf ...] [-Funcs ...]
param(
    [Parameter(Mandatory)] [string]$Text,
    [string]$Elf = "C:\re-work\ATV Offroad Fury 2\extracted\ATV Offroad Fury 2 (USA) (v2.00)\scus_972.11",
    [string]$Funcs = "C:\re-work\ATV Offroad Fury 2\out1\ghidra\functions.tsv"
)
$src = @'
using System; using System.Collections.Generic; using System.IO; using System.Text; using System.Linq;
public static class StrRef {
    public static string Run(string elf, string funcs, string text) {
        var b = File.ReadAllBytes(elf);
        uint ph = BitConverter.ToUInt32(b, 0x1c); int n = BitConverter.ToUInt16(b, 0x2c);
        var segs = new List<uint[]>();
        for (int i = 0; i < n; i++) { int o = (int)ph + i * 32; if (BitConverter.ToUInt32(b, o) == 1 && BitConverter.ToUInt32(b, o + 16) > 0) segs.Add(new uint[] { BitConverter.ToUInt32(b, o + 8), BitConverter.ToUInt32(b, o + 4), BitConverter.ToUInt32(b, o + 16) }); }
        var pat = Encoding.ASCII.GetBytes(text + "\0");
        var addrs = new HashSet<uint>();
        foreach (var s in segs)
            for (uint k = 0; k + pat.Length <= s[2]; k++) {
                bool ok = true; for (int j = 0; j < pat.Length && ok; j++) if (b[s[1] + k + j] != pat[j]) ok = false;
                if (ok) addrs.Add(s[0] + k);
            }
        var f = new List<KeyValuePair<uint, string>>();
        foreach (var line in File.ReadLines(funcs).Skip(1)) { var p = line.Split('\t'); f.Add(new KeyValuePair<uint, string>(Convert.ToUInt32(p[0].Trim(), 16), p[2])); }
        f = f.OrderBy(x => x.Key).ToList();
        var sb = new StringBuilder();
        foreach (var a in addrs) sb.AppendFormat("string at {0:x8}\n", a);
        foreach (var s in segs) {
            var lui = new uint[32]; var at = new int[32];
            for (uint k = 0; k + 4 <= s[2]; k += 4) {
                uint x = BitConverter.ToUInt32(b, (int)(s[1] + k)), op = x >> 26, rs = (x >> 21) & 31, rt = (x >> 16) & 31;
                int idx = (int)(k / 4);
                if (op == 0x0f) { lui[rt] = x << 16; at[rt] = idx + 1; continue; }
                if ((op == 9 || op == 0x0d || (op >= 0x20 && op <= 0x2f)) && at[rs] > 0 && idx - (at[rs] - 1) < 16) {
                    uint v = op == 0x0d ? lui[rs] | (x & 0xffff) : (uint)(lui[rs] + (short)(x & 0xffff));
                    if (addrs.Contains(v)) {
                        uint ia = s[0] + k; string fn = "?"; uint fa = 0;
                        foreach (var kv in f) { if (kv.Key > ia) break; fn = kv.Value; fa = kv.Key; }
                        sb.AppendFormat("  ref {0:x8} in {1:x8} {2}\n", ia, fa, fn);
                    }
                }
            }
        }
        return sb.ToString();
    }
}
'@
Add-Type -TypeDefinition $src
[StrRef]::Run($Elf, $Funcs, $Text)
