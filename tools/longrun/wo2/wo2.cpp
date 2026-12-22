// 18.AB: exact two-ended search over WEST-ONLY N:N layouts at H <= 3 (C++ port of womitm.py forward + womitm2.py
// backward). Every rule is a line-by-line port; see the Python files and RESEARCH 18.AA/18.AB for the reasons.
//
// Exactness:
//   - all flows, shares, subspace bases are exact rationals (int64 num/den with __int128 intermediates; any value that
//     does not fit aborts with "OVERFLOW", never wraps);
//   - slot totals t and capacity coefficients are stored as numerators over the fixed denominator DT = 2^30 * 3^18
//     (west-only flows are sums of products of 1/k, k in {1,2,3}); a value that is not a multiple of 1/DT aborts;
//   - subspaces (V forward, U backward) are stored as canonical RREF rows scaled to primitive integer vectors;
//   - hash tables only bucket: every merge compares the full key (auditor point 5).
// Symmetry: top/bottom mirror (only when the port rows are mirror-symmetric). Each half stores min(key, mirror key);
// the join tests a forward state against both a backward state and its mirror image.
// Modes:
//   wo2 fwd  N H W [in] [out]            forward only to the W edge (exact), prints FOUND grid or INF
//   wo2 bcount N H W ncols               backward state counts
//   wo2 mitm N H W L [in] [out] [maxhits] forward W-L columns (the last one streamed, not stored), backward L, join
// in/out: comma lists of rows (default 0..N-1). Output grids are printed for an external exact_check.
#include <bits/stdc++.h>
#include <omp.h>
using namespace std;
typedef long long ll;
typedef __int128 i128;

[[noreturn]] void die(const char* m) { fprintf(stderr, "ABORT: %s\n", m); fflush(stdout); exit(3); }

static i128 g128(i128 a, i128 b) { if (a < 0) a = -a; if (b < 0) b = -b; while (b) { i128 t = a % b; a = b; b = t; } return a; }
static ll fit(i128 v) { if (v > (i128)LLONG_MAX || v < (i128)LLONG_MIN) die("OVERFLOW"); return (ll)v; }

struct Q { ll n = 0, d = 1; };
static Q mk(i128 n, i128 d) {
    if (d == 0) die("division by zero");
    if (d < 0) { n = -n; d = -d; }
    i128 g = g128(n, d); if (g > 1) { n /= g; d /= g; }
    Q q; q.n = fit(n); q.d = fit(d); return q;
}
static Q add(Q a, Q b) { return mk((i128)a.n * b.d + (i128)b.n * a.d, (i128)a.d * b.d); }
static Q sub(Q a, Q b) { return mk((i128)a.n * b.d - (i128)b.n * a.d, (i128)a.d * b.d); }
static Q mul(Q a, Q b) { return mk((i128)a.n * b.n, (i128)a.d * b.d); }
static Q dvq(Q a, Q b) { return mk((i128)a.n * b.d, (i128)a.d * b.n); }
static bool isz(Q a) { return a.n == 0; }
static int cmpq(Q a, Q b) { i128 x = (i128)a.n * b.d, y = (i128)b.n * a.d; return x < y ? -1 : x > y ? 1 : 0; }

const ll DT = (1LL << 30) * 387420489LL;   // 2^30 * 3^18
static ll tonum(Q a) { i128 v = (i128)a.n * DT; if (v % a.d) die("DENOMINATOR not dividing DT"); return fit(v / a.d); }
static Q fromnum(ll v) { return mk(v, DT); }

int H, N, NS;            // NS = 2H slots: surface r -> r, tunnel r -> H + r
typedef array<Q, 6> Vec;
static Vec zv() { Vec v; return v; }
static Vec oh(int i) { Vec v; v[i].n = 1; return v; }
static Vec vadd(const Vec& a, const Vec& b) { Vec r; for (int i = 0; i < NS; i++) r[i] = add(a[i], b[i]); return r; }
static Vec vmul(const Vec& a, Q s) { Vec r; for (int i = 0; i < NS; i++) r[i] = mul(a[i], s); return r; }
static Q dot(const Vec& a, const Vec& b) { Q s; for (int i = 0; i < NS; i++) if (a[i].n && b[i].n) s = add(s, mul(a[i], b[i])); return s; }
static bool vz(const Vec& a) { for (int i = 0; i < NS; i++) if (a[i].n) return false; return true; }

// canonical subspace: RREF, each row scaled to a primitive integer vector (pivot positive)
static vector<array<ll, 6>> canon_space(vector<Vec> rows) {
    vector<Vec> R;
    for (auto& v : rows) if (!vz(v)) R.push_back(v);
    int r = 0;
    for (int col = 0; col < NS && r < (int)R.size(); col++) {
        int piv = -1;
        for (int i = r; i < (int)R.size(); i++) if (R[i][col].n) { piv = i; break; }
        if (piv < 0) continue;
        swap(R[r], R[piv]);
        Q p = R[r][col];
        for (int j = 0; j < NS; j++) R[r][j] = dvq(R[r][j], p);
        for (int i = 0; i < (int)R.size(); i++) if (i != r && R[i][col].n) {
            Q f = R[i][col];
            for (int j = 0; j < NS; j++) R[i][j] = sub(R[i][j], mul(f, R[r][j]));
        }
        r++;
    }
    vector<array<ll, 6>> out;
    for (int i = 0; i < r; i++) {
        i128 L = 1;
        for (int j = 0; j < NS; j++) if (R[i][j].n) { i128 d = R[i][j].d; L = L / g128(L, d) * d; if (L > (i128)LLONG_MAX) die("OVERFLOW lcm"); }
        array<ll, 6> a{}; i128 G = 0;
        for (int j = 0; j < NS; j++) { i128 v = (i128)R[i][j].n * (L / R[i][j].d); a[j] = fit(v); G = g128(G, v); }
        if (G > 1) for (int j = 0; j < NS; j++) a[j] = (ll)(a[j] / (ll)G);
        out.push_back(a);
    }
    return out;
}
static Vec qvec(const array<ll, 6>& a) { Vec v; for (int j = 0; j < NS; j++) v[j] = mk(a[j], 1); return v; }

// ---------------------------------------------------------------- pieces (bmsolver/pieces.py)
// codes: 0 none, 1 B0, 2 B1, 3 B2, 4 S0, 5 S1, 6 S2, 7 I1, 8 O1 ; directions 0 N, 1 W, 2 S, 3 E
const char* NAME[9] = {"..", "B0", "B1", "B2", "S0", "S1", "S2", "I1", "O1"};
char KIND[9] = {0, 'B', 'B', 'B', 'S', 'S', 'S', 'I', 'O'};
int ORI[9] = {0, 0, 1, 2, 0, 1, 2, 1, 1};
const int UG = 7;
bool PUSHD[9][4], ACCD[9][4];
static void init_pieces() {
    for (int c = 1; c < 9; c++) {
        int o = ORI[c]; char k = KIND[c];
        for (int d = 0; d < 4; d++) {
            bool p = false;
            if (k == 'B' || k == 'O') p = (d == o);
            if (k == 'S') p = (d == o || d == (o + 1) % 4 || d == (o + 3) % 4);
            PUSHD[c][d] = p;
            bool a = false;
            if (k == 'B') a = (o != (d + 2) % 4);
            if (k == 'S' || k == 'I') a = (o == d);
            ACCD[c][d] = a;
        }
    }
}
static int MIRC[9] = {0, 3, 2, 1, 6, 5, 4, 7, 8};   // top/bottom mirror: N <-> S

struct Out { char k; int r2; };   // k: 'W', 'T', 'V'
// accepted outputs per tile; false if a belt/exit is stuck or an east link would form
static bool tile_outputs(const int* codes, const bool* wacc, const bool* eacc, vector<Out>* outs) {
    for (int r = 0; r < H; r++) {
        outs[r].clear();
        int c = codes[r];
        if (!c) continue;
        if (c == 7) { outs[r].push_back({'T', r}); continue; }
        for (int d = 0; d < 4; d++) {
            if (!PUSHD[c][d]) continue;
            if (d == 1) {
                if (wacc[r]) outs[r].push_back({'W', r});
                else if (KIND[c] == 'B' || KIND[c] == 'O') return false;
            } else if (d == 3) {
                if (eacc[r] || KIND[c] == 'B' || KIND[c] == 'O') return false;
            } else {
                int r2 = d == 0 ? r - 1 : r + 1;
                if (r2 >= 0 && r2 < H && codes[r2] && ACCD[codes[r2]][d]) outs[r].push_back({'V', r2});
                else if (KIND[c] == 'B' || KIND[c] == 'O') return false;
            }
        }
        if (outs[r].empty()) return false;
    }
    return true;
}
static Q share(int c, const vector<Out>& o) { return KIND[c] == 'S' ? mk(1, (ll)o.size()) : mk(1, 1); }

vector<int> IN_ROWS, OUT_ROWS;
static bool in_in(int r) { return find(IN_ROWS.begin(), IN_ROWS.end(), r) != IN_ROWS.end(); }
static bool in_out(int r) { return find(OUT_ROWS.begin(), OUT_ROWS.end(), r) != OUT_ROWS.end(); }
static int code_word(const int* c) { int w = 0; for (int r = H - 1; r >= 0; r--) w = w * 9 + c[r]; return w; }
static void word_codes(int w, int* c) { for (int r = 0; r < H; r++) { c[r] = w % 9; w /= 9; } }

// ---------------------------------------------------------------- forward
struct FS { int sw[3]; bool acce[3]; int chk[3]; Vec t; vector<Vec> V; };
typedef array<ll, 19> FKey;     // [rows, t[6], V 2 x 6]
static FKey fkey(const FS& s) {
    FKey k{}; ll w = 0;
    for (int r = 0; r < H; r++) w = w * 64 + s.sw[r] * 16 + (s.acce[r] ? 8 : 0) + (s.chk[r] < 0 ? 7 : s.chk[r]);
    k[0] = w;
    for (int i = 0; i < NS; i++) k[1 + i] = tonum(s.t[i]);
    auto V = canon_space(s.V);
    if (V.size() > 2) die("V dimension > 2");
    for (size_t i = 0; i < V.size(); i++) for (int j = 0; j < NS; j++) k[7 + 6 * i + j] = V[i][j];
    return k;
}
static FS fdecode(const FKey& k) {
    FS s; ll w = k[0];
    for (int r = H - 1; r >= 0; r--) { int b = w % 64; w /= 64; s.sw[r] = b / 16; s.acce[r] = b & 8; s.chk[r] = (b & 7) == 7 ? -1 : (b & 7); }
    for (int i = 0; i < NS; i++) s.t[i] = fromnum(k[1 + i]);
    for (int i = 0; i < 2; i++) { array<ll, 6> a; bool nz = false; for (int j = 0; j < 6; j++) { a[j] = k[7 + 6 * i + j]; nz |= a[j] != 0; } if (nz) s.V.push_back(qvec(a)); }
    return s;
}
static int slotmir(int s) { return s < H ? H - 1 - s : H + (H - 1 - (s - H)); }
static Vec vmir(const Vec& v) { Vec r; for (int i = 0; i < NS; i++) r[slotmir(i)] = v[i]; return r; }
static FS fmirror(const FS& s) {
    FS m;
    for (int r = 0; r < H; r++) { m.sw[r] = s.sw[H - 1 - r]; m.acce[r] = s.acce[H - 1 - r]; m.chk[r] = s.chk[H - 1 - r]; }
    m.t = vmir(s.t); for (auto& v : s.V) m.V.push_back(vmir(v));
    return m;
}
bool MIRROR = false, STATS = false;
int STREAM = 1, SHARD = 0, SHARDS = 1, THREADS = 1;
bool DROPCAP = false;   // NEGATIVE CONTROL ONLY: ignore the west capacity sets at the join
static FKey fcanon(const FS& s, bool* flipped) {
    FKey a = fkey(s); *flipped = false;
    if (MIRROR) { FKey b = fkey(fmirror(s)); if (b < a) { *flipped = true; return b; } }
    return a;
}
static FS fstart() {
    FS s; int i = 0;
    vector<Vec> D;
    for (int r = 0; r < H; r++) { s.sw[r] = in_in(r) ? 1 : 0; s.acce[r] = false; s.chk[r] = -1; s.t[r] = mk(in_in(r) ? 1 : 0, 1); }
    for (int r = 0; r < H; r++) if (in_in(r)) {
        Vec d; for (int q = 0; q < NS; q++) d[q] = sub(mk(q == r ? 1 : 0, 1), dvq(s.t[q], mk(N, 1)));
        D.push_back(d); i++;
    }
    s.V = D; return s;
}
static bool ffinal(const FS& s) {
    if (!canon_space(s.V).empty()) return false;
    for (int r = 0; r < H; r++) {
        if (s.chk[r] >= 0) return false;
        if (in_out(r) && (s.sw[r] != 1 || cmpq(s.t[r], mk(1, 1)) != 0)) return false;
    }
    return true;
}
template <class F>
static void fsucc(const FS& st, int x, F emit) {
    bool last = x == 0;
    vector<int> cand[3];
    for (int r = 0; r < H; r++) for (int c = 0; c < 9; c++) {
        bool a1 = c && ACCD[c][1];
        if (st.sw[r] == 1 && !a1) continue;
        if (st.sw[r] == 2 && a1) continue;
        if (c == 8 && (st.chk[r] < 0 || st.chk[r] + 1 > UG)) continue;
        if (c == 7 && (st.sw[r] != 1 || last)) continue;
        if (c && st.acce[r] && PUSHD[c][3]) continue;
        if (st.chk[r] >= 0 && c != 8 && st.chk[r] + 1 >= UG) continue;
        cand[r].push_back(c);
    }
    int codes[3] = {0, 0, 0}; size_t idx[3] = {0, 0, 0};
    for (int r = H; r < 3; r++) cand[r] = {0};
    for (idx[0] = 0; idx[0] < cand[0].size(); idx[0]++)
    for (idx[1] = 0; idx[1] < cand[1].size(); idx[1]++)
    for (idx[2] = 0; idx[2] < cand[2].size(); idx[2]++) {
        for (int r = 0; r < 3; r++) codes[r] = cand[r][idx[r]];
        Vec ext[3];
        for (int r = 0; r < H; r++) { ext[r] = zv(); if (!codes[r]) continue; if (st.sw[r] == 1) ext[r] = vadd(ext[r], oh(r)); if (codes[r] == 8) ext[r] = vadd(ext[r], oh(H + r)); }
        vector<vector<bool>> wopts(H);
        for (int r = 0; r < H; r++) {
            int c = codes[r];
            if (c && c != 7 && PUSHD[c][1]) {
                if (last) wopts[r] = {in_out(r)};
                else wopts[r] = KIND[c] == 'S' ? vector<bool>{true, false} : vector<bool>{true};
            } else wopts[r] = {false};
        }
        size_t wi[3] = {0, 0, 0};
        for (int r = H; r < 3; r++) wopts.push_back({false});
        for (wi[0] = 0; wi[0] < wopts[0].size(); wi[0]++)
        for (wi[1] = 0; wi[1] < wopts[1].size(); wi[1]++)
        for (wi[2] = 0; wi[2] < wopts[2].size(); wi[2]++) {
            bool wa[3], ea[3];
            for (int r = 0; r < 3; r++) { wa[r] = wopts[r][wi[r]]; ea[r] = r < H ? st.acce[r] : false; }
            vector<Out> outs[3];
            if (!tile_outputs(codes, wa, ea, outs)) continue;
            Vec inflow[3]; for (int r = 0; r < H; r++) inflow[r] = ext[r];
            bool conv = false;
            for (int it = 0; it <= H; it++) {
                Vec nw[3]; for (int r = 0; r < H; r++) nw[r] = ext[r];
                for (int r = 0; r < H; r++) if (codes[r]) { Q sh = share(codes[r], outs[r]); for (auto& o : outs[r]) if (o.k == 'V') nw[o.r2] = vadd(nw[o.r2], vmul(inflow[r], sh)); }
                bool same = true;
                for (int r = 0; r < H && same; r++) for (int i = 0; i < NS; i++) if (cmpq(nw[r][i], inflow[r][i])) { same = false; break; }
                for (int r = 0; r < H; r++) inflow[r] = nw[r];
                if (same) { conv = true; break; }
            }
            if (!conv) continue;
            bool ok = true;
            for (int r = 0; r < H && ok; r++) if (codes[r]) { Q tt = dot(inflow[r], st.t); if (tt.n <= 0 || cmpq(tt, mk(1, 1)) > 0) ok = false; }
            if (!ok) continue;
            Vec coef[6]; for (int s = 0; s < NS; s++) coef[s] = zv();
            FS ns;
            for (int r = 0; r < H && ok; r++) {
                int c = codes[r]; int nchk = -1;
                if (st.chk[r] >= 0 && c != 8) { nchk = st.chk[r] + 1; coef[H + r] = oh(H + r); }
                if (c == 7) {
                    coef[H + r] = vadd(coef[H + r], inflow[r]);
                    if (nchk < 0) nchk = 0;
                    if (cmpq(dot(coef[H + r], st.t), mk(1, 1)) > 0) { ok = false; break; }
                }
                int nsw = 0;
                if (c && c != 7 && PUSHD[c][1]) {
                    if (wa[r]) { nsw = 1; coef[r] = vmul(inflow[r], share(c, outs[r])); }
                    else nsw = 2;
                }
                ns.sw[r] = nsw; ns.acce[r] = (c == 1 || c == 3); ns.chk[r] = nchk;
            }
            if (!ok) continue;
            for (int s = 0; s < NS; s++) ns.t[s] = dot(coef[s], st.t);
            for (auto& b : st.V) { Vec v; for (int s = 0; s < NS; s++) v[s] = dot(coef[s], b); ns.V.push_back(v); }
            int cc[3] = {codes[0], codes[1], codes[2]};
            emit(ns, code_word(cc));
        }
    }
}

// ---------------------------------------------------------------- backward
struct BS { int acc[3]; bool pe[3]; int ook[3]; bool oohas[3]; vector<Vec> U; vector<int> pos; vector<Vec> cap; };
static ll brows(const BS& s) { ll w = 0; for (int r = 0; r < H; r++) w = w * 128 + s.acc[r] * 32 + (s.pe[r] ? 16 : 0) + (s.ook[r] < 0 ? 15 : s.ook[r] * 2 + (s.oohas[r] ? 1 : 0)); return w; }
static vector<int> reduce_pos(vector<int> m) {
    sort(m.begin(), m.end()); m.erase(unique(m.begin(), m.end()), m.end());
    vector<int> o; for (int a : m) { bool dom = false; for (int b : m) if (b != a && (b & a) == b) { dom = true; break; } if (!dom) o.push_back(a); }
    return o;
}
static vector<array<ll, 6>> reduce_cap(const vector<Vec>& caps) {
    vector<array<ll, 6>> A;
    for (auto& v : caps) { if (vz(v)) continue; array<ll, 6> a{}; for (int i = 0; i < NS; i++) { if (v[i].n < 0) die("negative cap coefficient"); a[i] = tonum(v[i]); } A.push_back(a); }
    sort(A.begin(), A.end()); A.erase(unique(A.begin(), A.end()), A.end());
    vector<array<ll, 6>> o;
    for (auto& a : A) { bool dom = false; for (auto& b : A) if (b != a) { bool le = true; for (int i = 0; i < NS; i++) if (a[i] > b[i]) { le = false; break; } if (le) { dom = true; break; } } if (!dom) o.push_back(a); }
    return o;
}
// key layout: [rows, posbitmap, U 2x6, ncap, cap...]
typedef vector<ll> BKey;
static BKey bkey(const BS& s) {
    BKey k; k.push_back(brows(s));
    unsigned long long pb = 0; for (int m : reduce_pos(s.pos)) pb |= 1ULL << m; k.push_back((ll)pb);
    auto U = canon_space(s.U); if (U.size() > 2) die("U dimension > 2");
    for (int i = 0; i < 2; i++) for (int j = 0; j < 6; j++) k.push_back(i < (int)U.size() ? U[i][j] : 0);
    auto C = reduce_cap(s.cap); k.push_back((ll)C.size());
    for (auto& a : C) for (int j = 0; j < 6; j++) k.push_back(a[j]);
    return k;
}
static BS bdecode(const BKey& k) {
    BS s; ll w = k[0];
    for (int r = H - 1; r >= 0; r--) { int b = w % 128; w /= 128; s.acc[r] = b / 32; s.pe[r] = b & 16; int o = b & 15; if (o == 15) { s.ook[r] = -1; s.oohas[r] = false; } else { s.ook[r] = o / 2; s.oohas[r] = o & 1; } }
    unsigned long long pb = (unsigned long long)k[1]; for (int m = 0; m < 64; m++) if (pb >> m & 1) s.pos.push_back(m);
    for (int i = 0; i < 2; i++) { array<ll, 6> a; bool nz = false; for (int j = 0; j < 6; j++) { a[j] = k[2 + 6 * i + j]; nz |= a[j] != 0; } if (nz) s.U.push_back(qvec(a)); }
    int nc = (int)k[14];
    for (int i = 0; i < nc; i++) { Vec v; for (int j = 0; j < 6; j++) v[j] = j < NS ? fromnum(k[15 + 6 * i + j]) : Q(); s.cap.push_back(v); }
    return s;
}
static int maskmir(int m) { int o = 0; for (int i = 0; i < NS; i++) if (m >> i & 1) o |= 1 << slotmir(i); return o; }
static BS bmirror(const BS& s) {
    BS m;
    for (int r = 0; r < H; r++) { int q = H - 1 - r; m.acc[r] = s.acc[q]; m.pe[r] = s.pe[q]; m.ook[r] = s.ook[q]; m.oohas[r] = s.oohas[q]; }
    for (auto& u : s.U) m.U.push_back(vmir(u));
    for (int p : s.pos) m.pos.push_back(maskmir(p));
    for (auto& c : s.cap) m.cap.push_back(vmir(c));
    return m;
}
static BKey bcanon(const BS& s, bool* flipped) {
    BKey a = bkey(s); *flipped = false;
    if (MIRROR) { BKey b = bkey(bmirror(s)); if (b < a) { *flipped = true; return b; } }
    return a;
}
static BS bstart() {
    BS s;
    for (int r = 0; r < H; r++) { s.acc[r] = in_out(r) ? 1 : 0; s.pe[r] = false; s.ook[r] = -1; s.oohas[r] = false; }
    for (int r = 0; r < H; r++) if (in_out(r)) { Vec v; for (int q = 0; q < NS; q++) v[q] = sub(mk(q == r ? 1 : 0, 1), in_out(q) && q < H ? mk(1, N) : mk(0, 1)); s.U.push_back(v); }
    return s;
}
static int maskv(const Vec& v) { int m = 0; for (int i = 0; i < NS; i++) if (v[i].n) m |= 1 << i; return m; }
static bool bfinal(const BS& s) {
    for (int r = 0; r < H; r++) {
        if (s.ook[r] >= 0 && !s.oohas[r]) return false;
        if (in_in(r) && !s.acc[r]) return false;
        if (!in_in(r) && s.acc[r] == 2) return false;
    }
    for (auto& u : s.U) for (int r = 0; r < H; r++) if (in_in(r) && u[r].n) return false;
    Vec t = zv(); for (int r = 0; r < H; r++) if (in_in(r)) t[r] = mk(1, 1);
    int act = maskv(t);
    for (int m : s.pos) if (!(m & act)) return false;
    for (auto& c : s.cap) if (cmpq(dot(c, t), mk(1, 1)) > 0) return false;
    return true;
}
int WGLOB;
template <class F>
static void bsucc(const BS& st, int x, F emit) {
    bool first = x == WGLOB - 1;
    vector<int> cand[3];
    for (int r = 0; r < H; r++) for (int c = 0; c < 9; c++) {
        if (c && st.pe[r] && ACCD[c][3]) continue;
        if (c && (KIND[c] == 'B' || KIND[c] == 'O') && PUSHD[c][1] && !st.acc[r]) continue;
        if (c == 7 && (st.ook[r] < 0 || st.ook[r] + 1 > UG)) continue;
        if (c == 8 && st.ook[r] >= 0 && !st.oohas[r]) continue;
        if (st.ook[r] >= 0 && !st.oohas[r] && c != 7 && st.ook[r] + 1 >= UG) continue;
        if (first && in_in(r) && !(c && ACCD[c][1])) continue;
        if (st.acc[r] == 2 && !(c && c != 7 && PUSHD[c][1])) continue;
        cand[r].push_back(c);
    }
    for (int r = H; r < 3; r++) cand[r] = {0};
    bool wacc[3], noe[3] = {false, false, false};
    for (int r = 0; r < 3; r++) wacc[r] = r < H ? st.acc[r] != 0 : false;
    size_t idx[3]; int codes[3];
    for (idx[0] = 0; idx[0] < cand[0].size(); idx[0]++)
    for (idx[1] = 0; idx[1] < cand[1].size(); idx[1]++)
    for (idx[2] = 0; idx[2] < cand[2].size(); idx[2]++) {
        for (int r = 0; r < 3; r++) codes[r] = cand[r][idx[r]];
        vector<Out> outs[3];
        if (!tile_outputs(codes, wacc, noe, outs)) continue;
        Vec a[3]; bool have[3] = {false, false, false};
        for (int it = 0; it <= H; it++) {
            bool ch = false;
            for (int r = 0; r < H; r++) {
                if (!codes[r] || have[r]) continue;
                bool ready = true; for (auto& o : outs[r]) if (o.k == 'V' && !have[o.r2]) ready = false;
                if (!ready) continue;
                Q sh = share(codes[r], outs[r]); Vec v = zv();
                for (auto& o : outs[r]) v = vadd(v, vmul(o.k == 'W' ? oh(r) : o.k == 'T' ? oh(H + r) : a[o.r2], sh));
                a[r] = v; have[r] = true; ch = true;
            }
            if (!ch) break;
        }
        bool allh = true; for (int r = 0; r < H; r++) if (codes[r] && !have[r]) allh = false;
        if (!allh) continue;
        Vec ext[3];
        for (int r = 0; r < H; r++) { ext[r] = zv(); if (!codes[r]) continue; if (ACCD[codes[r]][1]) ext[r] = vadd(ext[r], oh(r)); if (codes[r] == 8) ext[r] = vadd(ext[r], oh(H + r)); }
        Vec inflow[3]; for (int r = 0; r < H; r++) inflow[r] = ext[r];
        for (int it = 0; it <= H; it++) {
            Vec nw[3]; for (int r = 0; r < H; r++) nw[r] = ext[r];
            for (int r = 0; r < H; r++) if (codes[r]) { Q sh = share(codes[r], outs[r]); for (auto& o : outs[r]) if (o.k == 'V') nw[o.r2] = vadd(nw[o.r2], vmul(inflow[r], sh)); }
            bool same = true;
            for (int r = 0; r < H && same; r++) for (int i = 0; i < NS; i++) if (cmpq(nw[r][i], inflow[r][i])) { same = false; break; }
            for (int r = 0; r < H; r++) inflow[r] = nw[r];
            if (same) break;
        }
        bool vin[3] = {false, false, false};
        for (int r = 0; r < H; r++) for (auto& o : outs[r]) if (o.k == 'V') vin[o.r2] = true;
        Vec A[6]; for (int s = 0; s < NS; s++) A[s] = zv();
        BS ns; bool ok = true;
        for (int r = 0; r < H && ok; r++) {
            int c = codes[r];
            int nacc = (c && ACCD[c][1]) ? 1 : 0;
            if (c && c != 8 && !vin[r]) { if (!nacc) { ok = false; break; } nacc = 2; }
            if (nacc) A[r] = a[r];
            int nk = -1; bool nh = false;
            if (c == 8) { nk = 0; nh = false; A[H + r] = a[r]; }
            else if (st.ook[r] >= 0) {
                nk = st.ook[r] + 1; nh = st.oohas[r] || c == 7; A[H + r] = oh(H + r);
                if (nk + 1 > UG) { if (!nh) { ok = false; break; } nk = -1; nh = false; A[H + r] = zv(); }
            }
            ns.acc[r] = nacc; ns.pe[r] = c && PUSHD[c][3]; ns.ook[r] = nk; ns.oohas[r] = nh;
        }
        if (!ok) continue;
        auto push = [&](const Vec& v) { Vec o; for (int s = 0; s < NS; s++) o[s] = dot(A[s], v); return o; };
        for (auto& u : st.U) ns.U.push_back(push(u));
        for (auto& b : st.cap) ns.cap.push_back(push(b));
        for (int r = 0; r < H; r++) if (codes[r]) ns.cap.push_back(inflow[r]);
        for (auto& cv : ns.cap) if (vz(cv)) { ok = false; break; }
        if (!ok) continue;
        for (int m : st.pos) {
            int nm = 0;
            for (int s = 0; s < NS; s++) for (int j = 0; j < NS; j++) if ((m >> j & 1) && A[s][j].n) nm |= 1 << s;
            if (!nm) { ok = false; break; }
            ns.pos.push_back(nm);
        }
        if (!ok) continue;
        for (int r = 0; r < H; r++) if (codes[r]) ns.pos.push_back(maskv(inflow[r]));
        emit(ns, code_word(codes));
    }
}

// ---------------------------------------------------------------- layers
struct VH { size_t operator()(const vector<ll>& v) const { size_t h = 1469598103934665603ULL; for (ll x : v) { h ^= (size_t)x + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2); } return h; } };
struct AH { size_t operator()(const FKey& v) const { size_t h = 1469598103934665603ULL; for (ll x : v) { h ^= (size_t)x + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2); } return h; } };
struct Rec { uint32_t par; uint16_t codes; uint8_t flip; };
static unsigned long long smix(unsigned long long z) { z += 0x9E3779B97F4A7C15ULL; z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL; z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL; return z ^ (z >> 31); }
static unsigned long long keyhash(const FKey& k) { unsigned long long h = 0x1234567ULL; for (ll v : k) h = smix(h ^ (unsigned long long)v); return h; }   // deterministic across machines
static long rss_mb() { FILE* f = fopen("/proc/self/status", "r"); if (!f) return -1; char line[256]; long kb = -1; while (fgets(line, 256, f)) if (!strncmp(line, "VmHWM:", 6)) kb = atol(line + 6); fclose(f); return kb / 1024; }
long FSH = 1, FK = 0, RSJ = 1, RJ = 0; long nshardskip = 0; bool PLAIN = false;
double TLIMIT = 1e18; std::atomic<bool> TIMEUP(false);
struct FLayer { vector<FKey> keys; vector<Rec> rec; unordered_map<FKey, uint32_t, AH> idx; };
struct BLayer {
    vector<BKey> keys; vector<Rec> rec; vector<bool> alive;
    unordered_map<BKey, uint32_t, VH> idx;                 // full key -> index
    unordered_map<BKey, vector<uint32_t>, VH> grp;          // (rows, pos, U) -> indices with live cap sets
};
static bool cap_contained(const BKey& k1, const BKey& k2) {   // region(cap of k1) subset of region(cap of k2)
    int n1 = (int)k1[14], n2 = (int)k2[14];
    for (int i = 0; i < n2; i++) {
        bool found = false;
        for (int j = 0; j < n1 && !found; j++) { bool le = true; for (int q = 0; q < 6; q++) if (k2[15 + 6 * i + q] > k1[15 + 6 * j + q]) { le = false; break; } if (le) found = true; }
        if (!found) return false;
    }
    return true;
}
static void badd(BLayer& L, const BKey& k, Rec rc) {
    if (L.idx.count(k)) return;
    BKey g(k.begin(), k.begin() + 14);
    auto& lst = L.grp[g];
    for (uint32_t i : lst) if (cap_contained(k, L.keys[i])) return;
    vector<uint32_t> keep;
    for (uint32_t i : lst) { if (cap_contained(L.keys[i], k)) L.alive[i] = false; else keep.push_back(i); }
    uint32_t id = (uint32_t)L.keys.size();
    L.keys.push_back(k); L.rec.push_back(rc); L.alive.push_back(true); L.idx[k] = id;
    keep.push_back(id); lst = keep;
}

static void mir_codes(int* c) { int t[3]; for (int r = 0; r < H; r++) t[r] = MIRC[c[H - 1 - r]]; for (int r = 0; r < H; r++) c[r] = t[r]; }

int main(int argc, char** argv) {
    init_pieces();
    if (argc < 5) { fprintf(stderr, "usage: see header\n"); return 2; }
    string mode = argv[1]; N = atoi(argv[2]); H = atoi(argv[3]); int W = atoi(argv[4]); WGLOB = W; NS = 2 * H;
    if (H > 3) die("H <= 3 only (G1)");
    int argi = 5; int L = 0, ncols = 0; long maxhits = 20;
    if (mode == "mitm") L = atoi(argv[argi++]);
    if (mode == "bcount" || mode == "fcount") ncols = atoi(argv[argi++]);
    auto parse = [](const char* s) { vector<int> v; stringstream ss(s); string t; while (getline(ss, t, ',')) v.push_back(stoi(t)); return v; };
    for (int i = 0; i < N; i++) { IN_ROWS.push_back(i); OUT_ROWS.push_back(i); }
    for (; argi < argc; argi++) {
        string a = argv[argi];
        if (a == "--in") IN_ROWS = parse(argv[++argi]);
        else if (a == "--out") OUT_ROWS = parse(argv[++argi]);
        else if (a == "--mirror") MIRROR = true;
        else if (a == "--stats") STATS = true;
        else if (a == "--dropcap") DROPCAP = true;
        else if (a == "--plainjoin") PLAIN = true;
        else if (a == "--time") TLIMIT = atof(argv[++argi]);
        else if (a == "--fshard") { string v = argv[++argi]; FK = stol(v.substr(0, v.find('/'))); FSH = stol(v.substr(v.find('/') + 1)); }
        else if (a == "--resplit") { string v = argv[++argi]; RJ = stol(v.substr(0, v.find('/'))); RSJ = stol(v.substr(v.find('/') + 1)); }
        else if (a == "--stream") STREAM = atoi(argv[++argi]);
        else if (a == "--threads") THREADS = atoi(argv[++argi]);
        else if (a == "--shard") { string v = argv[++argi]; SHARD = stoi(v.substr(0, v.find('/'))); SHARDS = stoi(v.substr(v.find('/') + 1)); }
        else if (a == "--maxhits") maxhits = atol(argv[++argi]);
    }
    if (FSH < 1 || FK < 0 || FK >= FSH) die("--fshard k/K needs K >= 1 and 0 <= k < K");
    if (RSJ < 1 || RJ < 0 || RJ >= RSJ) die("--resplit j/J needs J >= 1 and 0 <= j < J");
    if (SHARDS < 1 || SHARD < 0 || SHARD >= SHARDS) die("--shard s/S needs S >= 1 and 0 <= s < S");
    if (STREAM < 1 || THREADS < 1) die("--stream and --threads need values >= 1");
    if (MIRROR) {
        for (int r : IN_ROWS) if (!in_in(H - 1 - r)) die("--mirror needs mirror-symmetric input rows");
        for (int r : OUT_ROWS) if (!in_out(H - 1 - r)) die("--mirror needs mirror-symmetric output rows");
    }
    auto T0 = chrono::steady_clock::now();
    auto el = [&]() { return chrono::duration<double>(chrono::steady_clock::now() - T0).count(); };

    // forward layers (stored), the last forward column optionally streamed
    int fcols = mode == "fwd" ? W : mode == "fcount" ? ncols : mode == "mitm" ? W - L : 0;
    int fstore = mode == "mitm" ? fcols - STREAM : fcols;
    if (mode == "mitm" && fstore < 0) die("--stream larger than the forward half");
    if ((FSH > 1 || RSJ > 1) && fstore < 1) die("--fshard/--resplit need at least one stored forward layer (lower --stream or L)");
    vector<FLayer> FL(1);
    { bool fl; FKey k = fcanon(fstart(), &fl); FL[0].keys.push_back(k); FL[0].rec.push_back({0, 0, 0}); FL[0].idx[k] = 0; }
    for (int i = 0; i < fstore; i++) {
        int x = W - 1 - i; FLayer nx;
        auto& cur = FL.back();
        for (uint32_t si = 0; si < cur.keys.size(); si++) {
            if ((si & 1023) == 0 && el() > TLIMIT) { TIMEUP = true; break; }
            FS st = fdecode(cur.keys[si]);
            fsucc(st, x, [&](const FS& ns, int cw) {
                bool fl; FKey k = fcanon(ns, &fl);
                if (i == fstore - 1 && (FSH > 1 || RSJ > 1)) {        // forward shard of the last stored layer
                    unsigned long long h = keyhash(k);
                    if ((long)(h % (unsigned long long)FSH) != FK) { nshardskip++; return; }
                    if ((long)((h / (unsigned long long)FSH) % (unsigned long long)RSJ) != RJ) { nshardskip++; return; }
                }
                if (nx.idx.count(k)) return;
                nx.idx[k] = (uint32_t)nx.keys.size(); nx.keys.push_back(k); nx.rec.push_back({si, (uint16_t)cw, (uint8_t)fl});
            });
        }
        FL.push_back(move(nx));
        { unsigned long long ds = 0, dx = 0; for (auto& k : FL.back().keys) { unsigned long long h = keyhash(k); ds += h; dx ^= h * 0x9E3779B97F4A7C15ULL + 1; }
          printf("LAYER f %d col %d states %zu digest %016llx:%016llx%s t %.1f rss_mb %ld\n", i + 1, x, FL.back().keys.size(), ds, dx,
                 (i == fstore - 1 && (FSH > 1 || RSJ > 1)) ? " (shard part)" : "", el(), rss_mb()); fflush(stdout); }
        if (FL.size() >= 2) { auto& old = FL[FL.size() - 2]; vector<FKey>().swap(old.keys); unordered_map<FKey, uint32_t, AH>().swap(old.idx); }
        if (TIMEUP) { printf("RESULT %s N %d H %d W %d: UNKNOWN (time limit %.0f s hit while building forward layer %d)\n", mode.c_str(), N, H, W, TLIMIT, i + 1); return 4; }
        if (FL.back().keys.empty()) break;
    }
    auto fchain = [&](int layer, uint32_t si, int phi, map<pair<int, int>, int>& g) {
        // reconstruct columns W-1 .. W-layer from stored layer `layer`, state si, in frame phi
        for (int k = layer; k >= 1; k--) {
            Rec rc = FL[k].rec[si]; int c[3]; word_codes(rc.codes, c);
            int php = phi ^ rc.flip; if (php) mir_codes(c);
            int x = W - k; for (int r = 0; r < H; r++) if (c[r]) g[{x, r}] = c[r];
            phi = php; si = rc.par;
        }
    };
    auto print_grid = [&](map<pair<int, int>, int>& g, const char* tag) {
        printf("GRID %s\n", tag);
        for (int r = 0; r < H; r++) { for (int x = 0; x < W; x++) { auto it = g.find({x, r}); printf("%s%s", x ? " " : "", it == g.end() ? ".." : NAME[it->second]); } printf("\n"); }
        printf("END\n"); fflush(stdout);
    };
    if (mode == "fcount") return 0;
    if (mode == "fwd") {
        long nf = 0; auto& last = FL.back();
        for (uint32_t si = 0; si < last.keys.size(); si++) if (ffinal(fdecode(last.keys[si]))) {
            nf++;
            if (nf <= maxhits) { map<pair<int, int>, int> g; fchain((int)FL.size() - 1, si, 0, g); print_grid(g, "fwd"); }
        }
        printf("RESULT fwd N %d H %d W %d layers %zu finals %ld -> %s t %.1f\n", N, H, W, FL.size() - 1, nf, nf ? "FOUND" : (FL.size() - 1 == (size_t)W ? "INF (west-only scope)" : "INF (empty layer)"), el());
        return 0;
    }
    // backward layers
    int bcols = mode == "bcount" ? ncols : L;
    vector<BLayer> BL(1);
    { bool fl; BKey k = bcanon(bstart(), &fl); BL[0].keys.push_back(k); BL[0].rec.push_back({0, 0, 0}); BL[0].alive.push_back(true); BL[0].idx[k] = 0; BL[0].grp[BKey(k.begin(), k.begin() + 14)] = {0}; }
    for (int x = 0; x < bcols; x++) {
        BLayer nx; auto& cur = BL.back();
        for (uint32_t si = 0; si < cur.keys.size(); si++) {
            if ((si & 1023) == 0 && el() > TLIMIT) { printf("RESULT %s N %d H %d W %d: UNKNOWN (time limit %.0f s hit while building backward layer %d)\n", mode.c_str(), N, H, W, TLIMIT, x + 1); return 4; }
            if (!cur.alive[si]) continue;
            BS st = bdecode(cur.keys[si]);
            bsucc(st, x, [&](const BS& ns, int cw) { bool fl; BKey k = bcanon(ns, &fl); badd(nx, k, {si, (uint16_t)cw, (uint8_t)fl}); });
        }
        BL.push_back(move(nx));
        auto& b = BL.back(); size_t live = 0; for (bool a : b.alive) live += a;
        size_t mx = 0; for (auto& kv : b.grp) mx = max(mx, kv.second.size());
        printf("  b col %d (%d done) live states %zu (shape,U,POS) %zu max-sets %zu t %.1f\n", x, x + 1, live, b.grp.size(), mx, el()); fflush(stdout);
        if (!live) break;
    }
    if (mode == "bcount") return 0;
    auto bchain = [&](uint32_t si, int phi, map<pair<int, int>, int>& g) {
        for (int k = L; k >= 1; k--) {
            Rec rc = BL[k].rec[si]; int c[3]; word_codes(rc.codes, c);
            int php = phi ^ rc.flip; if (php) mir_codes(c);
            int x = k - 1; for (int r = 0; r < H; r++) if (c[r]) g[{x, r}] = c[r];
            phi = php; si = rc.par;
        }
    };
    // join index over the live backward states and their mirror images: rows -> list of (U key, members)
    struct Mem { uint32_t si; int phi; BS st; };
    struct UG_ { vector<array<ll, 6>> U; vector<Mem> mem; };
    unordered_map<ll, vector<UG_>> bidx;      // rows -> groups of members with the same U (full-key compare)
    auto& BLast = BL.back();
    auto addm = [&](const BS& s, Mem m) {
        auto U = canon_space(s.U); auto& gs = bidx[brows(s)];
        for (auto& g : gs) if (g.U == U) { g.mem.push_back(m); return; }
        gs.push_back({U, {m}});
    };
    for (uint32_t si = 0; si < BLast.keys.size(); si++) if (BLast.alive[si]) {
        BS s = bdecode(BLast.keys[si]);
        addm(s, {si, 0, s});
        if (MIRROR) { BS m = bmirror(s); addm(m, {si, 1, m}); }
    }
    { size_t ng = 0, nm = 0, mxg = 0; for (auto& kv : bidx) { ng += kv.second.size(); mxg = max(mxg, kv.second.size()); for (auto& g : kv.second) nm += g.mem.size(); }
      printf("  join index: rows keys %zu, U groups %zu (max per rows %zu), members %zu\n", bidx.size(), ng, mxg, nm); fflush(stdout); }
    auto compatible = [&](const FS& f, const BS& b) {
        for (int r = 0; r < H; r++) {
            int sw = f.sw[r], acc = b.acc[r];
            if (sw == 1 && !acc) return false;
            if (sw == 2 && acc) return false;
            if (acc == 2 && sw != 1) return false;
            if (f.acce[r] && b.pe[r]) return false;
            if (f.chk[r] >= 0) { if (b.ook[r] < 0 || f.chk[r] + b.ook[r] + 1 > UG) return false; }
            else if (b.ook[r] >= 0 && !b.oohas[r]) return false;
        }
        return true;
    };
    vector<ll> browkeys; for (auto& kv : bidx) browkeys.push_back(kv.first);
    // the join, run in parallel over the stored forward states of this shard; the last STREAM forward columns are
    // generated depth-first (not stored, not deduplicated: redundant work only, never lost states)
    std::atomic<long> hits(0), tested(0), utested(0), gen(0), done_states(0); long nmine = 0;   // stays 0 (prints "0 of 0") when this part of the last forward layer, or the backward layer, is empty
    std::atomic<long> kdim[7]; for (auto& z : kdim) z = 0;
    int T = THREADS;
    vector<unordered_map<ll, vector<ll>>> ccache(T);
    std::mutex outmu;
    // flat join index (exact; same tests as the plain join, cheapest first: positivity bitmap, orthogonality, capacity)
    struct FM { ll u[12]; int nu; unsigned long long posb; uint32_t capoff; uint16_t ncap; uint32_t si; uint8_t phi; };
    vector<FM> fmem; vector<ll> fcap; unordered_map<ll, pair<size_t, size_t>> frange; unordered_map<ll, BS> brep;
    size_t nU1 = 0, nU2 = 0, nU0 = 0;
    for (auto& kv : bidx) {
        size_t st0 = fmem.size();
        brep[kv.first] = kv.second[0].mem[0].st;
        for (auto& grp : kv.second) for (auto& m : grp.mem) {
            FM x{}; x.nu = (int)grp.U.size(); (x.nu == 0 ? nU0 : x.nu == 1 ? nU1 : nU2)++;
            for (int i = 0; i < x.nu; i++) for (int j = 0; j < 6; j++) x.u[6 * i + j] = grp.U[i][j];
            for (int pm : m.st.pos) x.posb |= 1ULL << pm;
            x.capoff = (uint32_t)(fcap.size() / 6); x.ncap = (uint16_t)m.st.cap.size();
            if (fcap.size() / 6 + x.ncap > 0xFFFFFFFFULL) die("cap index overflow");
            for (auto& c : m.st.cap) for (int j = 0; j < 6; j++) fcap.push_back(j < NS ? tonum(c[j]) : 0);
            x.si = m.si; x.phi = (uint8_t)m.phi; fmem.push_back(x);
        }
        frange[kv.first] = {st0, fmem.size()};
    }
    printf("  flat join index: members %zu (U dim 0/1/2: %zu/%zu/%zu), cap rows %zu, rss_mb %ld\n", fmem.size(), nU0, nU1, nU2, fcap.size() / 6, rss_mb()); fflush(stdout);
    if (!PLAIN) { unordered_map<ll, vector<UG_>>().swap(bidx); }
    const i128 DT2 = (i128)DT * DT;
    auto try_join = [&](const FS& f, uint32_t fpar, const vector<int>& cws, int tid) {
        ll fr = 0; for (int r = 0; r < H; r++) fr = fr * 64 + f.sw[r] * 16 + (f.acce[r] ? 8 : 0) + (f.chk[r] < 0 ? 7 : f.chk[r]);
        auto& cc = ccache[tid];
        auto it = cc.find(fr);
        if (it == cc.end()) {
            vector<ll> ok;
            for (ll bk : browkeys) if (compatible(f, brep.at(bk))) ok.push_back(bk);
            it = cc.emplace(fr, ok).first;
        }
        if (it->second.empty()) return;
        if (!PLAIN) {
            vector<Vec> Wsp = f.V; Wsp.push_back(f.t);
            auto Wc = canon_space(Wsp);
            int act = maskv(f.t);
            unsigned long long Dact = 0; for (int m = 0; m < 64; m++) if (!(m & act)) Dact |= 1ULL << m;
            ll tn[6] = {0, 0, 0, 0, 0, 0}; for (int j = 0; j < NS; j++) tn[j] = tonum(f.t[j]);
            if (STATS) { int dk = __builtin_popcount(act) - (int)Wc.size(); kdim[dk < 0 ? 0 : dk > 6 ? 6 : dk]++; }
            long lt = 0, lu = 0;
            for (ll bk : it->second) {
                auto rg = frange.at(bk);
                for (size_t q = rg.first; q < rg.second; q++) {
                    const FM& m = fmem[q]; lt++;
                    if (m.posb & Dact) continue;
                    bool orth = true;
                    for (int i = 0; i < m.nu && orth; i++) for (auto& w : Wc) { i128 sm = 0; for (int j = 0; j < NS; j++) sm += (i128)m.u[6 * i + j] * w[j]; if (sm) { orth = false; break; } }
                    if (!orth) continue;
                    lu++;
                    bool cap = true;
                    if (!DROPCAP) for (int c = 0; c < m.ncap; c++) { const ll* a = &fcap[6 * ((size_t)m.capoff + c)]; i128 sm = 0; for (int j = 0; j < NS; j++) sm += (i128)a[j] * tn[j]; if (sm > DT2) { cap = false; break; } }
                    if (!cap) continue;
                    long h = ++hits;
                    if (h <= maxhits) {
                        map<pair<int, int>, int> g;
                        for (size_t d = 0; d < cws.size(); d++) { int c[3]; word_codes(cws[d], c); int x = L + (int)cws.size() - 1 - (int)d; for (int r = 0; r < H; r++) if (c[r]) g[{x, r}] = c[r]; }
                        fchain((int)FL.size() - 1, fpar, 0, g);
                        bchain(m.si, m.phi, g);
                        std::lock_guard<std::mutex> lk(outmu);
                        print_grid(g, "mitm");
                    }
                }
            }
            tested += lt; utested += lu;
            return;
        }
        vector<Vec> Wsp = f.V; Wsp.push_back(f.t);
        auto Wc = canon_space(Wsp);
        int act = maskv(f.t);
        long lt = 0, lu = 0;
        for (ll bk : it->second) for (auto& grp : bidx.at(bk)) {
            lt++;
            bool orth = true;
            for (auto& u : grp.U) { for (auto& w : Wc) { i128 sm = 0; for (int j = 0; j < NS; j++) sm += (i128)u[j] * w[j]; if (sm) { orth = false; break; } } if (!orth) break; }
            if (!orth) continue;
            for (auto& m : grp.mem) {
                lu++;
                bool pos = true; for (int pm : m.st.pos) if (!(pm & act)) { pos = false; break; }
                if (!pos) continue;
                bool cap = true; if (!DROPCAP) for (auto& c : m.st.cap) if (cmpq(dot(c, f.t), mk(1, 1)) > 0) { cap = false; break; }
                if (!cap) continue;
                long h = ++hits;
                if (h <= maxhits) {
                    map<pair<int, int>, int> g;
                    for (size_t d = 0; d < cws.size(); d++) {           // streamed columns L+S-1 .. L
                        int c[3]; word_codes(cws[d], c); int x = L + (int)cws.size() - 1 - (int)d;
                        for (int r = 0; r < H; r++) if (c[r]) g[{x, r}] = c[r];
                    }
                    fchain((int)FL.size() - 1, fpar, 0, g);
                    bchain(m.si, m.phi, g);
                    std::lock_guard<std::mutex> lk(outmu);
                    print_grid(g, "mitm");
                }
            }
        }
        tested += lt; utested += lu;
    };
    if ((int)FL.size() - 1 == fstore && !FL.back().keys.empty() && !BLast.keys.empty()) {
        auto& cur = FL.back();
        long n = (long)cur.keys.size();
        nmine = 0; for (long si = 0; si < n; si++) if (si % SHARDS == SHARD) nmine++;
        #pragma omp parallel for schedule(dynamic, 16) num_threads(T)
        for (long si = 0; si < n; si++) {
            if (si % SHARDS != SHARD) continue;
            if (TIMEUP.load() || el() > TLIMIT) { TIMEUP = true; continue; }
            done_states++;
            int tid = omp_get_thread_num();
            FS st = fdecode(cur.keys[si]);
            vector<int> cws;
            std::function<void(const FS&, int)> dfs = [&](const FS& s0, int x) {
                fsucc(s0, x, [&](const FS& ns, int cw) {
                    cws.push_back(cw);
                    if (x == L) { gen++; try_join(ns, (uint32_t)si, cws, tid); }
                    else dfs(ns, x - 1);
                    cws.pop_back();
                });
            };
            dfs(st, L + STREAM - 1);
        }
        printf("  streamed forward columns %d..%d (shard %d/%d): %ld leaves, %ld U-group tests, %ld member tests\n",
               L + STREAM - 1, L, SHARD, SHARDS, gen.load(), tested.load(), utested.load());
    }
    if (STATS) { printf("  dim(W-perp within active slots) histogram:"); for (int i = 0; i < 7; i++) printf(" %d:%ld", i, kdim[i].load()); printf("\n"); }
    bool part = SHARDS > 1 || FSH > 1 || RSJ > 1;
    printf("COVERAGE stored-forward-states %ld of %ld processed (stream shard %d/%d, fshard %ld/%ld, resplit %ld/%ld), leaves %ld, member tests %ld, orth-pass %ld, rss_mb %ld\n",
           done_states.load(), nmine, SHARD, SHARDS, FK, FSH, RJ, RSJ, gen.load(), tested.load(), utested.load(), rss_mb());
    const char* verdict = TIMEUP ? "UNKNOWN (time limit; partial coverage, never INF)" : hits ? "CANDIDATES (exact_check each grid)" : (part ? "no hit in this shard" : "INF (west-only scope)");
    printf("RESULT mitm N %d H %d W %d L %d mirror %d stream %d shard %d/%d fshard %ld/%ld resplit %ld/%ld: hits %ld -> %s t %.1f\n", N, H, W, L,
           (int)MIRROR, STREAM, SHARD, SHARDS, FK, FSH, RJ, RSJ, hits.load(), verdict, el());
    return 0;
}
