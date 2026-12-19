# Pair ATV Offroad Fury and ATV Offroad Fury 2 functions by the strings they refer to: every lui + low-half pair (or gp-relative load) that
# forms the start of a NUL-terminated printable string is a reference; a function's fingerprint is the ordered list of
# its string texts. A fingerprint that occurs once in each game pairs the two functions.
# Out: out1\strmatch.tsv (g2 entry, name, g1 entry, strings), summary on stdout.
param(
    [string]$G1Elf = "C:\re-work\ATV Offroad Fury\extracted\ATV Offroad Fury (USA) (v3.01)\scus_971.04",
    [string]$G1Funcs = "C:\re-work\ATV Offroad Fury\recomp\info\functions.tsv",
    [string]$G2Elf = "C:\re-work\ATV Offroad Fury 2\extracted\ATV Offroad Fury 2 (USA) (v2.00)\scus_972.11",
    [string]$G2Funcs = "C:\re-work\ATV Offroad Fury 2\out1\ghidra\functions.tsv",
    [string]$Out = "C:\re-work\ATV Offroad Fury 2\out1"
)
$src = @'
using System; using System.Collections.Generic; using System.IO; using System.Text; using System.Linq;
public static class StrMatch {
    class Img {
        public byte[] B; public List<uint[]> Segs = new List<uint[]>();
        public Img(string p) {
            B = File.ReadAllBytes(p);
            uint ph = BitConverter.ToUInt32(B, 0x1c); int n = BitConverter.ToUInt16(B, 0x2c);
            for (int i = 0; i < n; i++) { int o = (int)ph + i * 32; if (BitConverter.ToUInt32(B, o) == 1 && BitConverter.ToUInt32(B, o + 16) > 0) Segs.Add(new uint[] { BitConverter.ToUInt32(B, o + 8), BitConverter.ToUInt32(B, o + 4), BitConverter.ToUInt32(B, o + 16) }); }
        }
        public int Off(uint a) { foreach (var s in Segs) if (a >= s[0] && a < s[0] + s[2]) return (int)(s[1] + a - s[0]); return -1; }
        public string Str(uint a) {
            int o = Off(a); if (o < 0) return null;
            if (o > 0 && B[o - 1] != 0) return null; // not the start of a string
            int e = o; while (e < B.Length && B[e] != 0 && e - o < 200) { if (B[e] < 9 || B[e] > 126) return null; e++; }
            if (e - o < 4 || e >= B.Length || B[e] != 0) return null;
            return Encoding.ASCII.GetString(B, o, e - o);
        }
    }
    static List<KeyValuePair<uint, string>> Funcs(string path) {
        var f = new List<KeyValuePair<uint, string>>();
        foreach (var line in File.ReadLines(path).Skip(1)) { var p = line.Split('\t'); f.Add(new KeyValuePair<uint, string>(Convert.ToUInt32(p[0].Trim(), 16), p[2])); }
        return f.OrderBy(x => x.Key).ToList();
    }
    // fingerprint per function entry
    static Dictionary<uint, string> Prints(Img m, List<KeyValuePair<uint, string>> f) {
        var res = new Dictionary<uint, StringBuilder>();
        for (int fi = 0; fi < f.Count; fi++) {
            uint a = f[fi].Key, e = fi + 1 < f.Count ? f[fi + 1].Key : a + 0x4000;
            if (e - a > 0x40000) e = a + 0x40000;
            var lui = new uint[32]; var at = new int[32];
            for (uint ia = a; ia < e; ia += 4) {
                int o = m.Off(ia); if (o < 0) break;
                uint x = BitConverter.ToUInt32(m.B, o), op = x >> 26, rs = (x >> 21) & 31, rt = (x >> 16) & 31;
                int idx = (int)((ia - a) / 4);
                if (op == 0x0f) { lui[rt] = x << 16; at[rt] = idx + 1; continue; }
                if ((op == 9 || op == 0x0d) && at[rs] > 0 && idx - (at[rs] - 1) < 24) {
                    uint v = op == 0x0d ? lui[rs] | (x & 0xffff) : (uint)(lui[rs] + (short)(x & 0xffff));
                    string s = m.Str(v);
                    if (s != null) { StringBuilder sb; if (!res.TryGetValue(a, out sb)) res[a] = sb = new StringBuilder(); sb.Append(s).Append('\u0001'); }
                }
            }
        }
        return res.ToDictionary(x => x.Key, x => x.Value.ToString());
    }
    public static string Run(string e1, string f1p, string e2, string f2p, string outDir) {
        var m1 = new Img(e1); var m2 = new Img(e2);
        var f1 = Funcs(f1p); var f2 = Funcs(f2p);
        var p1 = Prints(m1, f1); var p2 = Prints(m2, f2);
        var n1 = f1.ToDictionary(x => x.Key, x => x.Value);
        var u1 = p1.GroupBy(x => x.Value).Where(g => g.Count() == 1).ToDictionary(g => g.Key, g => g.First().Key);
        var u2 = p2.GroupBy(x => x.Value).Where(g => g.Count() == 1).ToDictionary(g => g.Key, g => g.First().Key);
        int hit = 0;
        using (var w = new StreamWriter(Path.Combine(outDir, "strmatch.tsv"))) {
            w.WriteLine("g2_entry\tname\tg1_entry\tstrings");
            foreach (var kv in u2.OrderBy(x => x.Value)) {
                uint a1; if (!u1.TryGetValue(kv.Key, out a1)) continue;
                hit++;
                w.WriteLine("{0:x8}\t{1}\t{2:x8}\t{3}", kv.Value, n1[a1], a1, kv.Key.Replace('\u0001', '|').Replace('\t', ' ').Replace('\n', ' ').Replace('\r', ' '));
            }
        }
        return string.Format("functions with strings: ATV Offroad Fury {0}, ATV Offroad Fury 2 {1}; unique fingerprints paired: {2}\n", p1.Count, p2.Count, hit);
    }
}
'@
Add-Type -TypeDefinition $src
[StrMatch]::Run($G1Elf, $G1Funcs, $G2Elf, $G2Funcs, $Out)
