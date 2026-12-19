# Name ATV Offroad Fury 2's functions from ATV Offroad Fury with features that survive a compiler change (the two games were built with
# different compiler setups, so the instructions differ even where the source did not):
#   strings referred to, constants (lui values that are not addresses: mostly floats; ori/addiu-built 32-bit values),
#   hardware registers (0x1000xxxx-0x1200xxxx), syscall numbers, size, number of calls, and the call graph.
# Seeds: whole-function matches from fnmatch.ps1 (out1\names.tsv, how = exact/noimm/shape) and unique string
# fingerprints (out1\strmatch.tsv). Then, around every matched pair, the unmatched callees and callers of both sides are
# scored against each other; a pair is taken when each is the other's best, the score is high enough and clearly ahead of
# the runner-up. Repeated until nothing changes.
# Out: out1\gnames.tsv (g2 entry, name, how, score, g1 entry); summary on stdout.
param(
    [string]$G1Elf = "C:\re-work\ATV Offroad Fury\extracted\ATV Offroad Fury (USA) (v3.01)\scus_971.04",
    [string]$G1Funcs = "C:\re-work\ATV Offroad Fury\recomp\info\functions.tsv",
    [string]$G2Elf = "C:\re-work\ATV Offroad Fury 2\extracted\ATV Offroad Fury 2 (USA) (v2.00)\scus_972.11",
    [string]$G2Funcs = "C:\re-work\ATV Offroad Fury 2\out1\ghidra\functions.tsv",
    [string]$Out = "C:\re-work\ATV Offroad Fury 2\out1",
    [double]$Min = 3.0
)
$src = @'
using System; using System.Collections.Generic; using System.IO; using System.Text; using System.Linq;
public static class GMatch {
    class Img {
        public byte[] B; public List<uint[]> Segs = new List<uint[]>();
        public Img(string p) {
            B = File.ReadAllBytes(p);
            uint ph = BitConverter.ToUInt32(B, 0x1c); int n = BitConverter.ToUInt16(B, 0x2c);
            for (int i = 0; i < n; i++) { int o = (int)ph + i * 32; if (BitConverter.ToUInt32(B, o) == 1 && BitConverter.ToUInt32(B, o + 16) > 0) Segs.Add(new uint[] { BitConverter.ToUInt32(B, o + 8), BitConverter.ToUInt32(B, o + 4), BitConverter.ToUInt32(B, o + 16) }); }
        }
        public int Off(uint a) { foreach (var s in Segs) if (a >= s[0] && a + 4 <= s[0] + s[2]) return (int)(s[1] + a - s[0]); return -1; }
        public bool In(uint a) { return Off(a) >= 0; }
        public string Str(uint a) {
            int o = Off(a); if (o < 0) return null;
            if (o > 0 && B[o - 1] != 0) return null;
            int e = o; while (e < B.Length && B[e] != 0 && e - o < 200) { if (B[e] < 9 || B[e] > 126) return null; e++; }
            if (e - o < 3 || e >= B.Length) return null;
            return Encoding.ASCII.GetString(B, o, e - o);
        }
    }
    public class Fn {
        public uint A, E; public string Name; public int N;
        public List<uint> Calls = new List<uint>(); public HashSet<uint> Callers = new HashSet<uint>();
        public HashSet<string> Strs = new HashSet<string>(); public HashSet<uint> Consts = new HashSet<uint>();
        public HashSet<uint> Hw = new HashSet<uint>(); public HashSet<int> Sys = new HashSet<int>();
        public int Branches;
        public List<uint[]> Args = new List<uint[]>(); // callee, argument register (4-7), constant value
    }
    static Dictionary<uint, Fn> Load(Img m, string path) {
        var list = new List<Fn>();
        foreach (var line in File.ReadLines(path).Skip(1)) {
            var p = line.Split('\t'); if (p.Length < 3) continue;
            uint a = Convert.ToUInt32(p[0].Trim(), 16), e = Convert.ToUInt32(p[1].Trim(), 16);
            if (!m.In(a)) continue;
            list.Add(new Fn { A = a, E = e, Name = p[2] });
        }
        list = list.OrderBy(f => f.A).ToList();
        for (int i = 0; i < list.Count; i++) {
            var f = list[i];
            uint end = i + 1 < list.Count ? list[i + 1].A : f.E;
            if (end <= f.A || end - f.A > 0x20000) end = Math.Max(f.E, f.A + 4);
            f.E = end;
            var lui = new uint[32]; var at = new int[32]; var li = new int[32]; var liv = new uint[32];
            int n = 0;
            for (uint ia = f.A; ia < f.E; ia += 4, n++) {
                int o = m.Off(ia); if (o < 0) break;
                uint x = BitConverter.ToUInt32(m.B, o), op = x >> 26, rs = (x >> 21) & 31, rt = (x >> 16) & 31;
                if (op == 3) {
                    uint callee = (ia & 0xf0000000) | ((x & 0x03ffffff) << 2);
                    f.Calls.Add(callee);
                    for (int r = 4; r < 8; r++) if (li[r] > 0 && n - (li[r] - 1) < 8) f.Args.Add(new uint[] { callee, (uint)r, liv[r] });
                    int od = m.Off(ia + 4);
                    if (od >= 0) { uint y = BitConverter.ToUInt32(m.B, od); if ((y >> 26) == 9 && ((y >> 21) & 31) == 0 && ((y >> 16) & 31) >= 4 && ((y >> 16) & 31) < 8) f.Args.Add(new uint[] { callee, (y >> 16) & 31, (uint)(short)(y & 0xffff) }); }
                    for (int r = 4; r < 8; r++) li[r] = 0;
                    continue;
                }
                if (op >= 4 && op <= 7 || op >= 0x14 && op <= 0x17 || op == 1) f.Branches++;
                if (op == 0 && (x & 63) == 0x0c) { if (li[3] > 0 && n - li[3] < 8) f.Sys.Add((int)liv[3]); else f.Sys.Add(-1); }
                if (op == 0x0f) {
                    lui[rt] = x << 16; at[rt] = n + 1;
                    uint v = x << 16;
                    if (!m.In(v) && (v >> 24) != 0x10 && (v >> 24) != 0x11 && (v >> 24) != 0x12 && v != 0 && v >= 0x10000) f.Consts.Add(v); // floats etc.
                    continue;
                }
                if ((op == 9 || op == 0x0d) && rs == 0) { li[rt] = n + 1; liv[rt] = op == 9 ? (uint)(short)(x & 0xffff) : (x & 0xffff); }
                else if (op == 0 && (x & 63) == 0x2d && ((x >> 16) & 31) == 0 && rs == 0) { li[(x >> 11) & 31] = n + 1; liv[(x >> 11) & 31] = 0; }
                if ((op == 9 || op == 0x0d || (op >= 0x20 && op <= 0x2f) || op == 0x37 || op == 0x3f || op == 0x1e || op == 0x1f || op == 0x31 || op == 0x39) && at[rs] > 0 && n - (at[rs] - 1) < 24) {
                    uint v = op == 0x0d ? lui[rs] | (x & 0xffff) : (uint)(lui[rs] + (short)(x & 0xffff));
                    if ((v >> 24) >= 0x10 && (v >> 24) <= 0x12) f.Hw.Add(v);
                    else if (m.In(v)) { string s = m.Str(v); if (s != null) f.Strs.Add(s); }
                    else if (op == 0x0d || op == 9) f.Consts.Add(v);
                }
                if (op == 0x0d && rs == 0 && (x & 0xffff) >= 0x100) f.Consts.Add(x & 0xffff);
            }
            f.N = n;
        }
        var d = list.ToDictionary(f => f.A);
        foreach (var f in list) foreach (var c in f.Calls) { Fn g; if (d.TryGetValue(c, out g)) g.Callers.Add(f.A); }
        return d;
    }
    static double Jac<T>(HashSet<T> a, HashSet<T> b) { if (a.Count == 0 && b.Count == 0) return -1; int i = a.Count(x => b.Contains(x)); return (double)i / (a.Count + b.Count - i); }
    static Dictionary<uint, uint> m12, m21;
    // game code vs Sony/compiler libraries: ATV Offroad Fury libraries start at 0x293170 (MSL runtime, then SDK, zlib),
    // ATV Offroad Fury 2 at 0x3458f0 (zlib, runtime, SDK); 0x345000-0x3458f0 in ATV Offroad Fury 2 is not classified
    static int Lib1(uint a) { return a >= 0x293170 ? 1 : 0; }
    static int Lib2(uint a) { return a >= 0x3458f0 ? 1 : a >= 0x345000 ? -1 : 0; }
    static double Score(Fn a, Fn b) {
        int l2 = Lib2(b.A); if (l2 >= 0 && l2 != Lib1(a.A)) return -100;
        double s = 0;
        double j;
        j = Jac(a.Strs, b.Strs); if (j >= 0) s += 4 * j - (j == 0 ? 2 : 0);
        j = Jac(a.Consts, b.Consts); if (j >= 0) s += 2 * j - (j == 0 && a.Consts.Count + b.Consts.Count > 3 ? 1 : 0);
        j = Jac(a.Hw, b.Hw); if (j >= 0) s += 3 * j - (j == 0 ? 2 : 0);
        j = Jac(a.Sys, b.Sys); if (j >= 0) s += 2 * j - (j == 0 ? 2 : 0);
        // calls: matched callees agree?
        var ca = new HashSet<uint>(a.Calls.Where(c => m12.ContainsKey(c)).Select(c => m12[c]));
        var cb = new HashSet<uint>(b.Calls.Where(c => m21.ContainsKey(c)));
        if (ca.Count + cb.Count > 0) { int i = ca.Count(x => cb.Contains(x)); s += 4.0 * i / Math.Max(ca.Count, cb.Count) - (i == 0 ? 1.5 : 0); }
        var ra = new HashSet<uint>(a.Callers.Where(c => m12.ContainsKey(c)).Select(c => m12[c]));
        var rb = new HashSet<uint>(b.Callers.Where(c => m21.ContainsKey(c)));
        if (ra.Count + rb.Count > 0) { int i = ra.Count(x => rb.Contains(x)); s += 2.0 * i / Math.Max(ra.Count, rb.Count); }
        // constant arguments to callees that are matched
        var ga = new HashSet<string>(a.Args.Where(x => m12.ContainsKey(x[0])).Select(x => m12[x[0]] + ":" + x[1] + "=" + x[2]));
        var gb = new HashSet<string>(b.Args.Where(x => m21.ContainsKey(x[0])).Select(x => x[0] + ":" + x[1] + "=" + x[2]));
        j = Jac(ga, gb); if (j >= 0) s += 3 * j - (j == 0 ? 1.5 : 0);
        // shape
        double sz = (double)Math.Min(a.N, b.N) / Math.Max(1, Math.Max(a.N, b.N)); s += 1.5 * sz - (sz < 0.5 ? 1.5 : 0);
        int nc = Math.Max(a.Calls.Count, b.Calls.Count); if (nc > 0) s += 1.0 * Math.Min(a.Calls.Count, b.Calls.Count) / nc; else s += 0.5;
        int nb = Math.Max(a.Branches, b.Branches); if (nb > 0) s += 0.5 * Math.Min(a.Branches, b.Branches) / nb;
        return s;
    }
    public static string Run(string e1, string f1p, string e2, string f2p, string outDir, double min) {
        var i1 = new Img(e1); var i2 = new Img(e2);
        var F1 = Load(i1, f1p); var F2 = Load(i2, f2p);
        m12 = new Dictionary<uint, uint>(); m21 = new Dictionary<uint, uint>();
        var how = new Dictionary<uint, string>(); var sc = new Dictionary<uint, double>();
        var log = new StringBuilder();
        Action<uint, uint, string, double> take = (a1, a2, h, s) => { m12[a1] = a2; m21[a2] = a1; how[a2] = h; sc[a2] = s; };
        // hand-identified (out1\manual.tsv: g2 entry, ATV Offroad Fury name): first, they win
        var byName1 = new Dictionary<string, uint>(); foreach (var f in F1.Values) if (!byName1.ContainsKey(f.Name)) byName1[f.Name] = f.A;
        var manual = Path.Combine(outDir, "manual.tsv");
        if (File.Exists(manual))
            foreach (var line in File.ReadLines(manual).Skip(1)) {
                var p = line.Split('\t'); if (p.Length < 2) continue;
                uint a2 = Convert.ToUInt32(p[0], 16); uint a1;
                if (!byName1.TryGetValue(p[1], out a1) || !F2.ContainsKey(a2)) continue;
                if (m12.ContainsKey(a1)) { m21.Remove(m12[a1]); }
                if (m21.ContainsKey(a2)) { m12.Remove(m21[a2]); }
                take(a1, a2, "manual", 100);
            }
        // seeds
        foreach (var line in File.ReadLines(Path.Combine(outDir, "names.tsv")).Skip(1)) {
            var p = line.Split('\t'); if (p[3] == "call") continue;
            uint a2 = Convert.ToUInt32(p[0], 16), a1 = Convert.ToUInt32(p[4], 16);
            if (F1.ContainsKey(a1) && F2.ContainsKey(a2) && !m12.ContainsKey(a1) && !m21.ContainsKey(a2)) take(a1, a2, p[3], 99);
        }
        int seedCode = m12.Count;
        foreach (var line in File.ReadLines(Path.Combine(outDir, "strmatch.tsv")).Skip(1)) {
            var p = line.Split('\t');
            uint a2 = Convert.ToUInt32(p[0], 16), a1 = Convert.ToUInt32(p[2], 16);
            if (F1.ContainsKey(a1) && F2.ContainsKey(a2) && !m12.ContainsKey(a1) && !m21.ContainsKey(a2)) take(a1, a2, "strings", 50);
        }
        log.AppendFormat("ATV Offroad Fury {0} functions, ATV Offroad Fury 2 {1}; seeds: {2} code, {3} strings\n", F1.Count, F2.Count, seedCode, m12.Count - seedCode);
        // unique rich fingerprints (strings + hw + syscalls + consts) over all functions
        Func<Fn, string> fp = f => (f.Strs.Count + f.Hw.Count + f.Sys.Count(x => x >= 0) + f.Consts.Count < 3) ? null :
            string.Join("|", f.Strs.OrderBy(x => x)) + "#" + string.Join(",", f.Hw.OrderBy(x => x)) + "#" + string.Join(",", f.Sys.OrderBy(x => x)) + "#" + string.Join(",", f.Consts.OrderBy(x => x));
        var u1 = F1.Values.Where(f => !m12.ContainsKey(f.A)).Select(f => new { f, k = fp(f) }).Where(x => x.k != null).GroupBy(x => x.k).Where(g => g.Count() == 1).ToDictionary(g => g.Key, g => g.First().f);
        int fpn = 0;
        foreach (var g in F2.Values.Where(f => !m21.ContainsKey(f.A)).Select(f => new { f, k = fp(f) }).Where(x => x.k != null).GroupBy(x => x.k).Where(g => g.Count() == 1)) {
            Fn a; if (u1.TryGetValue(g.Key, out a) && !m12.ContainsKey(a.A)) { take(a.A, g.First().f.A, "features", 40); fpn++; }
        }
        log.AppendFormat("unique feature fingerprints: {0}\n", fpn);
        var o1 = F1.Keys.OrderBy(x => x).ToList(); var o2 = F2.Keys.OrderBy(x => x).ToList();
        var pos1 = new Dictionary<uint, int>(); for (int i = 0; i < o1.Count; i++) pos1[o1[i]] = i;
        var pos2 = new Dictionary<uint, int>(); for (int i = 0; i < o2.Count; i++) pos2[o2[i]] = i;
        for (int outer = 1; outer <= 6; outer++) {
        // propagation
        for (int round = 1; round <= 30; round++) {
            var cand = new Dictionary<uint, Dictionary<uint, double>>(); // g1 -> g2 -> score
            foreach (var kv in m12.ToList()) {
                Fn a = F1[kv.Key], b = F2[kv.Value];
                var s1 = a.Calls.Where(c => F1.ContainsKey(c) && !m12.ContainsKey(c)).Concat(a.Callers.Where(c => !m12.ContainsKey(c))).Distinct().ToList();
                var s2 = b.Calls.Where(c => F2.ContainsKey(c) && !m21.ContainsKey(c)).Concat(b.Callers.Where(c => !m21.ContainsKey(c))).Distinct().ToList();
                if (s1.Count == 0 || s2.Count == 0 || s1.Count * s2.Count > 4000) continue;
                foreach (var x in s1) {
                    Dictionary<uint, double> d; if (!cand.TryGetValue(x, out d)) cand[x] = d = new Dictionary<uint, double>();
                    foreach (var y in s2) if (!d.ContainsKey(y)) d[y] = Score(F1[x], F2[y]);
                }
            }
            // best per side
            var best2 = new Dictionary<uint, KeyValuePair<uint, double>>();
            foreach (var kv in cand) foreach (var y in kv.Value) { KeyValuePair<uint, double> b; if (!best2.TryGetValue(y.Key, out b) || y.Value > b.Value) best2[y.Key] = new KeyValuePair<uint, double>(kv.Key, y.Value); }
            int added = 0;
            foreach (var kv in cand) {
                var ord = kv.Value.OrderByDescending(x => x.Value).ToList();
                var top = ord[0];
                double second = ord.Count > 1 ? ord[1].Value : 0;
                if (top.Value < min || top.Value - second < 1.0) continue;
                if (best2[top.Key].Key != kv.Key) continue;
                // runner-up on the other side
                double other = cand.Where(c => c.Key != kv.Key && c.Value.ContainsKey(top.Key)).Select(c => c.Value[top.Key]).DefaultIfEmpty(0).Max();
                if (top.Value - other < 1.0) continue;
                if (m12.ContainsKey(kv.Key) || m21.ContainsKey(top.Key)) continue;
                take(kv.Key, top.Key, "graph", top.Value); added++;
            }
            log.AppendFormat("round {0}: +{1}\n", round, added);
            if (added == 0) break;
        }
        // gaps: between two matched neighbours (in address order, same order in both games) with the same number of
        // unmatched functions in between on both sides, pair those in order when each pair scores reasonably
        int gap = 0;
        var pairs = m21.OrderBy(x => x.Key).ToList();
        for (int k = 0; k + 1 < pairs.Count; k++) {
            int b0 = pos2[pairs[k].Key], b1 = pos2[pairs[k + 1].Key], a0 = pos1[pairs[k].Value], a1 = pos1[pairs[k + 1].Value];
            int n2 = b1 - b0 - 1, n1 = a1 - a0 - 1;
            if (n1 != n2 || n1 < 1 || n1 > 12 || a1 < a0) continue;
            bool ok = true; var add = new List<uint[]>();
            for (int i = 1; i <= n1 && ok; i++) {
                uint x = o1[a0 + i], y = o2[b0 + i];
                if (m12.ContainsKey(x) || m21.ContainsKey(y)) { ok = false; break; }
                double s = Score(F1[x], F2[y]);
                if (s < 1.5) ok = false; else add.Add(new uint[] { x, y, (uint)(s * 10) });
            }
            if (!ok) continue;
            foreach (var q in add) { take(q[0], q[1], "order", q[2] / 10.0); gap++; }
        }
        log.AppendFormat("pass {0}: gaps filled {1}\n", outer, gap);
        if (gap == 0) break;
        }
        using (var w = new StreamWriter(Path.Combine(outDir, "gnames.tsv"))) {
            w.WriteLine("g2_entry\tname\thow\tscore\tg1_entry");
            foreach (var kv in m21.OrderBy(x => x.Key)) w.WriteLine("{0:x8}\t{1}\t{2}\t{3:F1}\t{4:x8}", kv.Key, F1[kv.Value].Name, how[kv.Key], sc[kv.Key], kv.Value);
        }
        log.AppendFormat("named: {0} of {1} ATV Offroad Fury 2 functions\n", m21.Count, F2.Count);
        return log.ToString();
    }
}
'@
Add-Type -TypeDefinition $src
[GMatch]::Run($G1Elf, $G1Funcs, $G2Elf, $G2Funcs, $Out, $Min)
