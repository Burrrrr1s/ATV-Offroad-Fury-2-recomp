# Name ATV Offroad Fury 2's functions from ATV Offroad Fury (full symbols) by matching machine code.
#   1. exact: an ATV Offroad Fury function whose code, with addresses masked (jal/j targets, lui immediates and the low halves that go
#      with them, gp-relative offsets), occurs exactly once in ATV Offroad Fury 2 and nowhere else in ATV Offroad Fury;
#   2. calls: in every matched pair the calls at the same places name the callees (majority vote), and the lui/low-half
#      pairs give the matching global addresses (data objects named from ATV Offroad Fury's symbol table);
#   repeated until nothing new is found.
# Out: out1\names.tsv (g2 entry, g2 end, name, how), out1\data.tsv (g2 address, g1 address, name), summary on stdout.
param(
    [string]$G1Elf = "C:\re-work\ATV Offroad Fury\extracted\ATV Offroad Fury (USA) (v3.01)\scus_971.04",
    [string]$G1Funcs = "C:\re-work\ATV Offroad Fury\recomp\info\functions.tsv",
    [string]$G1Syms = "C:\re-work\ATV Offroad Fury\out1\symbols_us.tsv",
    [string]$G2Elf = "C:\re-work\ATV Offroad Fury 2\extracted\ATV Offroad Fury 2 (USA) (v2.00)\scus_972.11",
    [string]$Out = "C:\re-work\ATV Offroad Fury 2\out1"
)
$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force $Out | Out-Null

$src = @'
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;

public class Img {
    public byte[] B; public uint Va, Size; // Va/Size: the first (code) segment
    List<uint[]> segs = new List<uint[]>(); // va, off, size
    public Img(string path) {
        B = File.ReadAllBytes(path);
        uint ph = BitConverter.ToUInt32(B, 0x1c); int n = BitConverter.ToUInt16(B, 0x2c);
        Va = 0xffffffff;
        for (int i = 0; i < n; i++) {
            int o = (int)ph + i * 32;
            if (BitConverter.ToUInt32(B, o) != 1 || BitConverter.ToUInt32(B, o + 16) == 0) continue;
            uint va = BitConverter.ToUInt32(B, o + 8), off = BitConverter.ToUInt32(B, o + 4), sz = BitConverter.ToUInt32(B, o + 16);
            segs.Add(new uint[] { va, off, sz });
            if (va < Va) { Va = va; Size = sz; }
        }
    }
    public bool Has(uint a) { foreach (var s in segs) if (a >= s[0] && a + 4 <= s[0] + s[2]) return true; return false; }
    public uint W(uint a) {
        foreach (var s in segs) if (a >= s[0] && a + 4 <= s[0] + s[2]) return BitConverter.ToUInt32(B, (int)(s[1] + a - s[0]));
        return 0xffffffff;
    }
}
public static class Match {
    // normalised instruction words of [a, end); also the addresses (jal targets, lui+lo pairs) found at each index
    public static uint[] Norm(Img m, uint a, uint end, List<KeyValuePair<int, uint>> calls, List<KeyValuePair<int, uint>> refs, int mode = 0) {
        int n = (int)((end - a) / 4);
        var w = new uint[n];
        var luiVal = new uint[32]; var luiIdx = new int[32];
        for (int r = 0; r < 32; r++) luiIdx[r] = -1;
        for (int i = 0; i < n; i++) {
            uint x = m.W(a + (uint)i * 4), op = x >> 26, rs = (x >> 21) & 31, rt = (x >> 16) & 31;
            uint v = x;
            if (op == 2 || op == 3) { v = x & 0xfc000000; if (calls != null && op == 3) calls.Add(new KeyValuePair<int, uint>(i, ((a + (uint)i * 4) & 0xf0000000) | ((x & 0x03ffffff) << 2))); }
            else if (op == 0x0f) { v = x & 0xffff0000; luiVal[rt] = x << 16; luiIdx[rt] = i; }
            else if (IsImm(op)) {
                if (rs == 28) v = x & 0xffff0000;
                else if (rs != 0 && luiIdx[rs] >= 0 && i - luiIdx[rs] < 24) {
                    v = x & 0xffff0000;
                    if (refs != null) refs.Add(new KeyValuePair<int, uint>(i, (uint)(luiVal[rs] + (short)(x & 0xffff))));
                }
            }
            // a register written by something other than lui stops being an address base (approximate)
            uint dst = Dest(x);
            if (dst != 0 && op != 0x0f && dst < 32 && !(IsImm(op) && dst == rs && op == 9)) luiIdx[dst] = -1;
            if (mode >= 1 && (IsImm(op) || (op >= 1 && op <= 7) || op == 0x14 || op == 0x15 || op == 0x16 || op == 0x17 || op == 0x0a || op == 0x0b || op == 0x0c || op == 0x0e || op == 0x08)) v &= 0xffff0000;
            if (mode >= 1 && op == 0 && ((x & 63) == 0 || (x & 63) == 2 || (x & 63) == 3)) v &= ~0x7c0u; // shift amounts
            if (mode >= 2) v = (op == 0 || op == 0x1c) ? (op << 26) | (x & 63) : (op == 0x11 || op == 0x12) ? (x & 0xffe0003f) & 0xfe00003f | (x & 0x03e00000) : (op == 1 ? (x & 0xfc1f0000) : (op << 26));
            w[i] = v;
        }
        return w;
    }
    static bool IsImm(uint op) { return op == 9 || op == 0x0d || (op >= 0x20 && op <= 0x2f) || op == 0x31 || op == 0x35 || op == 0x37 || op == 0x39 || op == 0x3d || op == 0x3f || op == 0x1e || op == 0x1f || op == 0x1a || op == 0x1b; }
    static uint Dest(uint x) {
        uint op = x >> 26;
        if (op == 0) return (x >> 11) & 31;
        if (op == 0x1c) return (x >> 11) & 31;
        if (op == 8 || op == 9 || op == 0x0a || op == 0x0b || op == 0x0c || op == 0x0d || op == 0x0e || op == 0x0f || (op >= 0x20 && op <= 0x27) || op == 0x37 || op == 0x1a || op == 0x1b || op == 0x1e) return (x >> 16) & 31;
        return 0;
    }
    static ulong Hash(uint[] w, int from, int n) { ulong h = 1469598103934665603UL; for (int i = from; i < from + n; i++) { h ^= w[i]; h *= 1099511628211UL; } return h; }

    public class F1 { public uint A, E; public string Name; public uint[] N; public ulong H; }

    public static string Run(string g1elf, string g1funcs, string g1syms, string g2elf, string outDir) {
        var m1 = new Img(g1elf); var m2 = new Img(g2elf);
        var log = new StringBuilder();
        // ATV Offroad Fury functions
        var f1 = new List<F1>();
        foreach (var line in File.ReadLines(g1funcs).Skip(1)) {
            var p = line.Split('\t'); if (p.Length < 3) continue;
            uint a = Convert.ToUInt32(p[0].Trim(), 16), e = Convert.ToUInt32(p[1].Trim(), 16);
            if (!m1.Has(a) || e <= a || e - a > 0x40000) continue;
            f1.Add(new F1 { A = a, E = e, Name = p[2] });
        }
        f1 = f1.OrderBy(f => f.A).ToList();
        // a function ends where the next begins (Ghidra bodies can stop early at data or tail calls)
        for (int i = 0; i + 1 < f1.Count; i++) if (f1[i + 1].A > f1[i].A) f1[i].E = Math.Max(f1[i].E, f1[i + 1].A);
        var byAddr1 = f1.ToDictionary(f => f.A);
        foreach (var f in f1) { f.N = Norm(m1, f.A, f.E, null, null); f.H = Hash(f.N, 0, f.N.Length); }
        // ATV Offroad Fury data symbols
        var dsym = new Dictionary<uint, string>();
        if (File.Exists(g1syms))
            foreach (var line in File.ReadLines(g1syms).Skip(1)) {
                var p = line.Split('\t').Select(s => s.Trim('"')).ToArray();
                if (p.Length < 7 || p[2] != "OBJECT") continue;
                try { uint a = Convert.ToUInt32(p[0], 16); if (!dsym.ContainsKey(a)) dsym[a] = p[6]; } catch { }
            }
        // ATV Offroad Fury 2: normalise the whole code image once (one function = whole image, so lui pairs inside a window)
        uint codeEnd2 = m2.Va + m2.Size;
        var n2 = Norm(m2, m2.Va, codeEnd2, null, null);
        // index ATV Offroad Fury 2 by hash of the first K normalised words at every word
        const int K = 6;
        var idx = new Dictionary<ulong, List<int>>();
        for (int i = 0; i + K <= n2.Length; i++) {
            ulong h = Hash(n2, i, K);
            List<int> l; if (!idx.TryGetValue(h, out l)) idx[h] = l = new List<int>(1);
            if (l.Count < 64) l.Add(i);
        }
        var name2 = new Dictionary<uint, string>(); var end2 = new Dictionary<uint, uint>(); var how = new Dictionary<uint, string>();
        var pair = new Dictionary<uint, uint>(); // g1 entry -> g2 entry
        int exact = 0;
        string[] modeName = { "exact", "noimm", "shape" };
        int[] minLen = { 6, 10, 24 };
        for (int mode = 0; mode < 3; mode++) {
            if (mode > 0) {
                foreach (var f in f1) { f.N = Norm(m1, f.A, f.E, null, null, mode); f.H = Hash(f.N, 0, f.N.Length); }
                n2 = Norm(m2, m2.Va, codeEnd2, null, null, mode);
                idx.Clear();
                for (int i = 0; i + K <= n2.Length; i++) {
                    ulong h = Hash(n2, i, K);
                    List<int> l; if (!idx.TryGetValue(h, out l)) idx[h] = l = new List<int>(1);
                    if (l.Count < 64) l.Add(i);
                }
            }
            var dup1 = f1.GroupBy(f => f.H).Where(g => g.Count() > 1).Select(g => g.Key).ToHashSet();
            int got = 0;
            foreach (var f in f1) {
                int n = f.N.Length;
                if (n < minLen[mode] || dup1.Contains(f.H) || pair.ContainsKey(f.A)) continue;
                List<int> cand; if (!idx.TryGetValue(Hash(f.N, 0, K), out cand)) continue;
                int found = -1, hits = 0;
                foreach (int c in cand) {
                    if (c + n > n2.Length) continue;
                    bool ok = true;
                    for (int i = 0; i < n && ok; i++) if (n2[c + i] != f.N[i]) ok = false;
                    if (ok) { hits++; found = c; }
                }
                if (hits != 1) continue;
                uint a2 = m2.Va + (uint)found * 4;
                if (name2.ContainsKey(a2)) continue;
                name2[a2] = f.Name; end2[a2] = a2 + (f.E - f.A); how[a2] = modeName[mode]; pair[f.A] = a2; got++;
            }
            exact += got;
            log.AppendFormat("pass {0}: {1}\n", modeName[mode], got);
        }        log.AppendFormat("ATV Offroad Fury: {0} functions; exact matches: {1}\n", f1.Count, exact);
        // propagate through calls and collect data address pairs
        var data = new Dictionary<uint, Dictionary<uint, int>>(); // g2 data -> g1 data votes
        var done = new HashSet<uint>();
        int round = 0, added;
        do {
            added = 0; round++;
            var votes = new Dictionary<uint, Dictionary<uint, int>>(); // g2 callee -> g1 callee votes
            foreach (var kv in pair.ToList()) {
                if (done.Contains(kv.Key)) continue;
                done.Add(kv.Key);
                var f = byAddr1[kv.Key];
                var c1 = new List<KeyValuePair<int, uint>>(); var r1 = new List<KeyValuePair<int, uint>>();
                var c2 = new List<KeyValuePair<int, uint>>(); var r2 = new List<KeyValuePair<int, uint>>();
                Norm(m1, f.A, f.E, c1, r1);
                if (!end2.ContainsKey(kv.Value)) continue;
                Norm(m2, kv.Value, kv.Value + (f.E - f.A), c2, r2);
                if (c1.Count == c2.Count)
                    for (int i = 0; i < c1.Count; i++) {
                        Dictionary<uint, int> v; if (!votes.TryGetValue(c2[i].Value, out v)) votes[c2[i].Value] = v = new Dictionary<uint, int>();
                        v[c1[i].Value] = (v.ContainsKey(c1[i].Value) ? v[c1[i].Value] : 0) + 1;
                    }
                if (r1.Count == r2.Count)
                    for (int i = 0; i < r1.Count; i++) {
                        if (r1[i].Key != r2[i].Key) continue;
                        Dictionary<uint, int> v; if (!data.TryGetValue(r2[i].Value, out v)) data[r2[i].Value] = v = new Dictionary<uint, int>();
                        v[r1[i].Value] = (v.ContainsKey(r1[i].Value) ? v[r1[i].Value] : 0) + 1;
                    }
            }
            foreach (var kv in votes) {
                if (name2.ContainsKey(kv.Key)) continue;
                var best = kv.Value.OrderByDescending(x => x.Value).First();
                int total = kv.Value.Values.Sum();
                if (best.Value * 2 <= total) continue;
                F1 f; if (!byAddr1.TryGetValue(best.Key, out f)) continue;
                if (pair.ContainsKey(f.A)) continue; // already placed elsewhere
                name2[kv.Key] = f.Name; how[kv.Key] = "call"; pair[f.A] = kv.Key; added++;
                // same code at the callee? then its own calls can be trusted
                var nb = Norm(m2, kv.Key, kv.Key + (f.E - f.A), null, null, 2);
                bool same = kv.Key + (f.E - f.A) <= codeEnd2 && nb.SequenceEqual(Norm(m1, f.A, f.E, null, null, 2));
                if (same) { how[kv.Key] = "call+same"; end2[kv.Key] = kv.Key + (f.E - f.A); }
                else done.Add(f.A); // body differs: do not read calls from it
            }
            log.AppendFormat("round {0}: +{1} through calls\n", round, added);
        } while (added > 0 && round < 20);
        // write
        using (var w = new StreamWriter(Path.Combine(outDir, "names.tsv"))) {
            w.WriteLine("g2_entry\tg2_end\tname\thow\tg1_entry");
            var rev = pair.ToDictionary(x => x.Value, x => x.Key);
            foreach (var a in name2.Keys.OrderBy(x => x))
                w.WriteLine("{0:x8}\t{1}\t{2}\t{3}\t{4:x8}", a, end2.ContainsKey(a) ? end2[a].ToString("x8") : "", name2[a], how[a], rev[a]);
        }
        int named = 0;
        using (var w = new StreamWriter(Path.Combine(outDir, "data.tsv"))) {
            w.WriteLine("g2_addr\tg1_addr\tvotes\tname");
            foreach (var kv in data.OrderBy(x => x.Key)) {
                var best = kv.Value.OrderByDescending(x => x.Value).First();
                string nm = dsym.ContainsKey(best.Key) ? dsym[best.Key] : (byAddr1.ContainsKey(best.Key) ? byAddr1[best.Key].Name : "");
                if (nm != "") named++;
                w.WriteLine("{0:x8}\t{1:x8}\t{2}/{3}\t{4}", kv.Key, best.Key, best.Value, kv.Value.Values.Sum(), nm);
            }
        }
        log.AppendFormat("ATV Offroad Fury 2 named functions: {0} (exact {1}, through calls {2}); data addresses paired: {3}, named: {4}\n",
            name2.Count, exact, name2.Count - exact, data.Count, named);
        return log.ToString();
    }
}
'@
Add-Type -TypeDefinition $src -Language CSharp
[Match]::Run($G1Elf, $G1Funcs, $G1Syms, $G2Elf, $Out)
