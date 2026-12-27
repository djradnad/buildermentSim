// 18.AC step A prototype: exact FORWARD search with east links as virtual inputs (H <= 3), forward only.
// NOT part of the signed wo2 build; research code for the growth measurement and small-box validation.
//
// Model (piece rules of bmsolver/pieces.py, H <= 3, no vertical tunnels (G1)):
//   codes 1..12: B0 B1 B2 B3 S0 S1 S2 S3 I1 O1 I3 O3 (direction 0 N, 1 W, 2 S, 3 E).
// The sweep goes east -> west one column at a time, as in wo2. The line between column x+1 (done) and x (next) holds:
//   known west-moving flows on 2H slots (surface r, west tunnel r): totals t and V = span{F_c - t/N} (AA1 form);
//   OPEN east streams crossing the line: a surface stream at row r (the tile at x+1 takes an east-moving stream from x)
//   and an east-tunnel stream at row r (an O3 east of x whose entrances I3 are still to come). Each is an unknown item
//   vector x_j; B[s][j] = scalar share of x_j in slot s (splitters split every item alike, so every flow is linear in
//   (known flows, x) with scalar coefficients);
//   deferred capacity constraints c0 + sum_j b_j |x_j| <= 1 (throughputs that involve an open stream).
// When the column that feeds an open stream is placed, x_j = share * (inflow of the feeding tile), linear in the old
// slots and the streams. All closing equations of a column are solved together exactly: u = A u + c ->
// u = (I - A)^-1 c, accepted only if I - A is nonsingular with (I - A)^-1 >= 0 (a nonsingular M-matrix: spectral
// radius of A < 1, the stream's flow escapes). Otherwise the layout has a trapped loop; rejected and counted
// (HYPOTHESIS: impossible under H0).
// The solution is one linear map applied to every item alike, so t and V transform by it: the AA1 compression stays
// exact for the forward decision (the final test needs only t and V of the output slots).
// Exact rationals: int64 num/den with __int128 intermediates, abort on overflow.
// Modes:  woe fcount N H W ncols EMAX [--in rows] [--out rows] [--mirror] [--time s]
//         woe fwd    N H W EMAX [--in] [--out] [--mirror] [--maxhits K] [--pin gridfile] [--allfinal]   prints FOUND grids
//         (--srcshard k/K --hashout F: with --hashlast, expand only source states si%K==k and write the sorted hashes to F)
//         (--hashlast, fcount only: the last layer is counted by distinct 128-bit key hashes, not stored)
//         (--nodedup: no dedup at all, every partial layout kept: a full enumeration for tiny boxes)
//         (--allfinal: no dedup on the last column, so every final path is printed: a soundness test for exact_check)
// EMAX = maximum number of open east streams across any line (surface + tunnel). EMAX 0 = west-only.
#include <bits/stdc++.h>
using namespace std;
typedef long long ll; typedef __int128 i128;
[[noreturn]] void die(const char* m) { fprintf(stderr, "ABORT: %s\n", m); fflush(stdout); exit(3); }
static i128 g128(i128 a, i128 b) { if (a < 0) a = -a; if (b < 0) b = -b; while (b) { i128 t = a % b; a = b; b = t; } return a; }
static ll fit(i128 v) { if (v > (i128)LLONG_MAX || v < (i128)LLONG_MIN) die("OVERFLOW"); return (ll)v; }
struct Q { ll n = 0, d = 1; bool operator==(const Q& o) const { return n == o.n && d == o.d; } };
static Q mk(i128 n, i128 d) { if (d == 0) die("division by zero"); if (d < 0) { n = -n; d = -d; } i128 g = g128(n, d); if (g > 1) { n /= g; d /= g; } Q q; q.n = fit(n); q.d = fit(d); return q; }
static Q add(Q a, Q b) { if (!a.n) return b; if (!b.n) return a; return mk((i128)a.n * b.d + (i128)b.n * a.d, (i128)a.d * b.d); }
static Q sub(Q a, Q b) { return mk((i128)a.n * b.d - (i128)b.n * a.d, (i128)a.d * b.d); }
static Q mul(Q a, Q b) { if (!a.n || !b.n) return Q(); return mk((i128)a.n * b.n, (i128)a.d * b.d); }
static Q dvq(Q a, Q b) { return mk((i128)a.n * b.d, (i128)a.d * b.n); }
static int cmpq(Q a, Q b) { i128 x = (i128)a.n * b.d, y = (i128)b.n * a.d; return x < y ? -1 : x > y ? 1 : 0; }
static int sgn(Q a) { return a.n > 0 ? 1 : a.n < 0 ? -1 : 0; }
static const Q ONE = {1, 1};

int H, N, NS, UG = 7, EMAX = 0;
// extended coordinates in a column step: [0,6) old known slots, [6,12) old streams, [12,18) new streams
// stream id: surface OPEN at row r -> r, east tunnel at row r -> 3 + r
const int XK = 0, XO = 6, XN = 12, XD = 18;
typedef array<Q, XD> XV;
typedef array<Q, 6> V6;
static XV xadd(const XV& a, const XV& b) { XV r; for (int i = 0; i < XD; i++) r[i] = add(a[i], b[i]); return r; }
static XV xmul(const XV& a, Q s) { XV r; for (int i = 0; i < XD; i++) r[i] = mul(a[i], s); return r; }
static XV xe(int i) { XV v; v[i] = ONE; return v; }

const char* NAME[13] = {"..", "B0", "B1", "B2", "B3", "S0", "S1", "S2", "S3", "I1", "O1", "I3", "O3"};
char KIND[13] = {0, 'B', 'B', 'B', 'B', 'S', 'S', 'S', 'S', 'I', 'O', 'I', 'O'};
int ORI[13] = {0, 0, 1, 2, 3, 0, 1, 2, 3, 1, 1, 3, 3};
int MIRC[13] = {0, 3, 2, 1, 4, 7, 6, 5, 8, 9, 10, 11, 12};
bool PUSHD[13][4], ACCD[13][4];
static void init_pieces() {
    for (int c = 1; c < 13; c++) { int o = ORI[c]; char k = KIND[c];
        for (int d = 0; d < 4; d++) {
            PUSHD[c][d] = (k == 'B' || k == 'O') ? d == o : k == 'S' ? (d == o || d == (o + 1) % 4 || d == (o + 3) % 4) : false;
            ACCD[c][d] = k == 'B' ? o != (d + 2) % 4 : (k == 'S' || k == 'I') ? o == d : false;
        } }
}
const int I1 = 9, O1 = 10, I3 = 11, O3 = 12;
vector<int> IN_ROWS, OUT_ROWS;
static bool in_in(int r) { return find(IN_ROWS.begin(), IN_ROWS.end(), r) != IN_ROWS.end(); }
static bool in_out(int r) { return find(OUT_ROWS.begin(), OUT_ROWS.end(), r) != OUT_ROWS.end(); }

struct Def { Q c0; array<Q, 6> b; };
struct FS {
    int sw[3] = {0, 0, 0};     // 0 none, 1 x+1 pushes W and x must accept, 2 x+1 pushes W (splitter side), x must not accept
    int ea[3] = {0, 0, 0};     // 0 x+1 does not accept from W, 1 accepts but no link (x must not push E), 2 OPEN stream
    int chk[3] = {-1, -1, -1}; // west tunnel open: columns since its entrance
    int etd[3] = {-1, -1, -1}; // east tunnel open: distance from its exit O3
    V6 t; vector<V6> V; array<array<Q, 6>, 6> B{}; vector<Def> defs;
};
static vector<array<ll, 6>> canon_space(vector<V6> rows) {
    vector<V6> R; for (auto& v : rows) { bool nz = false; for (int i = 0; i < NS; i++) nz |= v[i].n != 0; if (nz) R.push_back(v); }
    int r = 0;
    for (int col = 0; col < NS && r < (int)R.size(); col++) {
        int piv = -1; for (int i = r; i < (int)R.size(); i++) if (R[i][col].n) { piv = i; break; }
        if (piv < 0) continue; swap(R[r], R[piv]); Q p = R[r][col];
        for (int j = 0; j < NS; j++) R[r][j] = dvq(R[r][j], p);
        for (int i = 0; i < (int)R.size(); i++) if (i != r && R[i][col].n) { Q f = R[i][col]; for (int j = 0; j < NS; j++) R[i][j] = sub(R[i][j], mul(f, R[r][j])); }
        r++;
    }
    vector<array<ll, 6>> out;
    for (int i = 0; i < r; i++) {
        i128 L = 1; for (int j = 0; j < NS; j++) if (R[i][j].n) { i128 d = R[i][j].d; L = L / g128(L, d) * d; if (L > (i128)LLONG_MAX) die("OVERFLOW lcm"); }
        array<ll, 6> a{}; i128 G = 0;
        for (int j = 0; j < NS; j++) { i128 v = (i128)R[i][j].n * (L / R[i][j].d); a[j] = fit(v); G = g128(G, v); }
        if (G > 1) for (int j = 0; j < NS; j++) a[j] = (ll)(a[j] / (ll)G);
        out.push_back(a);
    }
    return out;
}
static bool implied_by(const Def& a, const Def& b) {   // b.c0 >= a.c0 and b.b >= a.b pointwise: b <= 1 implies a <= 1 (|x| >= 0)
    if (cmpq(b.c0, a.c0) < 0) return false; for (int j = 0; j < 6; j++) if (cmpq(b.b[j], a.b[j]) < 0) return false; return true;
}
static void reduce_defs(vector<Def>& D) {
    vector<Def> keep;
    for (size_t i = 0; i < D.size(); i++) {
        bool drop = false;
        for (size_t j = 0; j < D.size() && !drop; j++) if (j != i && implied_by(D[i], D[j]) && (!implied_by(D[j], D[i]) || j < i)) drop = true;
        if (!drop) keep.push_back(D[i]);
    }
    D = keep;
}
typedef vector<ll> Key;
static int sid_mir(int id) { return id < 3 ? H - 1 - id : 3 + (H - 1 - (id - 3)); }
static int slot_mir(int s) { return s < H ? H - 1 - s : H + (H - 1 - (s - H)); }
static bool sid_ok(int j) { return j < 3 ? j < H : j - 3 < H; }
// compact canonical key: [rows, t (n,d) x NS, dimV, V rows, nB, (slot*6+id, n, d)..., nDefs, defs sorted (c0n, c0d, nb, (id, n, d)...)]
static Key fkey(const FS& s) {
    Key k; ll w = 0;
    for (int r = 0; r < H; r++) w = w * 1024 + s.sw[r] * 256 + s.ea[r] * 64 + (s.chk[r] < 0 ? 7 : s.chk[r]) * 8 + (s.etd[r] < 0 ? 7 : s.etd[r]);
    k.push_back(w);
    for (int i = 0; i < NS; i++) { k.push_back(s.t[i].n); k.push_back(s.t[i].d); }
    auto V = canon_space(s.V); if (V.size() > 2) die("V dim > 2");
    k.push_back(V.size()); for (auto& a : V) for (int j = 0; j < NS; j++) k.push_back(a[j]);
    size_t nbpos = k.size(); k.push_back(0); ll nb = 0;
    for (int i = 0; i < NS; i++) for (int j = 0; j < 6; j++) if (s.B[i][j].n) { k.push_back(i * 6 + j); k.push_back(s.B[i][j].n); k.push_back(s.B[i][j].d); nb++; }
    k[nbpos] = nb;
    vector<vector<ll>> ds;
    for (auto& d : s.defs) { vector<ll> v{d.c0.n, d.c0.d, 0}; for (int j = 0; j < 6; j++) if (d.b[j].n) { v.push_back(j); v.push_back(d.b[j].n); v.push_back(d.b[j].d); v[2]++; } ds.push_back(v); }
    sort(ds.begin(), ds.end()); k.push_back(ds.size()); for (auto& v : ds) k.insert(k.end(), v.begin(), v.end());
    return k;
}
static FS fdecode(const ll* k) {
    FS s; size_t p = 0; ll w = k[p++];
    for (int r = H - 1; r >= 0; r--) { int b = w % 1024; w /= 1024; s.sw[r] = b / 256; s.ea[r] = (b / 64) % 4; int c = (b / 8) % 8, e = b % 8; s.chk[r] = c == 7 ? -1 : c; s.etd[r] = e == 7 ? -1 : e; }
    for (int i = 0; i < NS; i++) { s.t[i].n = k[p]; s.t[i].d = k[p + 1]; p += 2; }
    ll nv = k[p++]; for (ll a = 0; a < nv; a++) { V6 v; for (int j = 0; j < NS; j++) v[j] = mk(k[p++], 1); s.V.push_back(v); }
    ll nb = k[p++]; for (ll a = 0; a < nb; a++) { ll ij = k[p]; s.B[ij / 6][ij % 6].n = k[p + 1]; s.B[ij / 6][ij % 6].d = k[p + 2]; p += 3; }
    ll nd = k[p++]; for (ll a = 0; a < nd; a++) { Def d; d.c0.n = k[p]; d.c0.d = k[p + 1]; ll m = k[p + 2]; p += 3; for (ll q = 0; q < m; q++) { d.b[k[p]].n = k[p + 1]; d.b[k[p]].d = k[p + 2]; p += 3; } s.defs.push_back(d); }
    return s;
}
struct Arena { vector<ll> a; vector<uint64_t> off; size_t size() const { return off.size(); }
    const ll* at(size_t i) const { return a.data() + off[i]; } size_t len(size_t i) const { return (i + 1 < off.size() ? off[i + 1] : a.size()) - off[i]; } };
static FS fmirror(const FS& s) {
    FS m;
    for (int r = 0; r < H; r++) { int q = H - 1 - r; m.sw[r] = s.sw[q]; m.ea[r] = s.ea[q]; m.chk[r] = s.chk[q]; m.etd[r] = s.etd[q]; }
    for (int i = 0; i < NS; i++) m.t[slot_mir(i)] = s.t[i];
    for (auto& v : s.V) { V6 w; for (int i = 0; i < NS; i++) w[slot_mir(i)] = v[i]; m.V.push_back(w); }
    for (int i = 0; i < NS; i++) for (int j = 0; j < 6; j++) if (sid_ok(j)) m.B[slot_mir(i)][sid_mir(j)] = s.B[i][j];
    for (auto& d : s.defs) { Def e; e.c0 = d.c0; for (int j = 0; j < 6; j++) if (sid_ok(j)) e.b[sid_mir(j)] = d.b[j]; m.defs.push_back(e); }
    return m;
}
bool MIRROR = false;
static Key fcanon(const FS& s, bool* fl) { Key a = fkey(s); *fl = false; if (MIRROR) { Key b = fkey(fmirror(s)); if (b < a) { *fl = true; return b; } } return a; }
static FS fstart() {
    FS s;
    for (int r = 0; r < H; r++) { s.sw[r] = in_in(r) ? 1 : 0; s.t[r] = mk(in_in(r) ? 1 : 0, 1); }
    for (int r = 0; r < H; r++) if (in_in(r)) { V6 d; for (int q = 0; q < NS; q++) d[q] = sub(mk(q == r ? 1 : 0, 1), dvq(s.t[q], mk(N, 1))); s.V.push_back(d); }
    return s;
}
static bool ffinal(const FS& s) {
    if (!canon_space(s.V).empty() || !s.defs.empty()) return false;
    for (int r = 0; r < H; r++) {
        if (s.chk[r] >= 0 || s.etd[r] >= 0 || s.ea[r] == 2) return false;
        if (in_out(r) && (s.sw[r] != 1 || cmpq(s.t[r], ONE) != 0)) return false;
    }
    return true;
}
long CNT_NOTM = 0, CNT_NOCONV = 0, REJ[3][2][2] = {}; int LASTK = 0, LASTSING = 0, LASTSELF = 0;   // [k=1,2,3+][singular?][1x1 self-loop with A=1?]
// solve u = A u + c (k unknowns; c has no old-stream terms). false if I - A is singular or (I - A)^-1 has a negative entry
static bool solve_streams(int k, vector<vector<Q>>& A, vector<XV>& c, vector<XV>& u) {
    LASTSING = 0; LASTK = k; LASTSELF = 0; for (int i = 0; i < k; i++) if (cmpq(A[i][i], ONE) == 0) LASTSELF = 1;
    vector<vector<Q>> M(k, vector<Q>(2 * k));
    for (int i = 0; i < k; i++) for (int j = 0; j < k; j++) { M[i][j] = sub(i == j ? ONE : Q(), A[i][j]); M[i][k + j] = i == j ? ONE : Q(); }
    for (int col = 0; col < k; col++) {
        int piv = -1; for (int i = col; i < k; i++) if (M[i][col].n) { piv = i; break; }
        if (piv < 0) { LASTSING = 1; return false; }
        swap(M[col], M[piv]); Q p = M[col][col];
        for (int j = 0; j < 2 * k; j++) M[col][j] = dvq(M[col][j], p);
        for (int i = 0; i < k; i++) if (i != col && M[i][col].n) { Q f = M[i][col]; for (int j = 0; j < 2 * k; j++) M[i][j] = sub(M[i][j], mul(f, M[col][j])); }
    }
    for (int i = 0; i < k; i++) for (int j = 0; j < k; j++) if (sgn(M[i][k + j]) < 0) return false;
    u.assign(k, XV());
    for (int i = 0; i < k; i++) for (int j = 0; j < k; j++) if (M[i][k + j].n) u[i] = xadd(u[i], xmul(c[j], M[i][k + j]));
    return true;
}
static Q known_total(const XV& v, const FS& st) { Q s; for (int i = 0; i < NS; i++) if (v[XK + i].n) s = add(s, mul(v[XK + i], st.t[i])); return s; }

template <class F>
static void fsucc(const FS& st, int x, F emit) {
    bool last = x == 0;
    vector<int> cand[3];
    for (int r = H; r < 3; r++) cand[r] = {0};
    for (int r = 0; r < H; r++) for (int c = 0; c < 13; c++) {
        bool a1 = c && ACCD[c][1];
        if (st.sw[r] == 1 && !a1) continue;
        if (st.sw[r] == 2 && a1) continue;
        if (c == O1 && (st.chk[r] < 0 || st.chk[r] + 1 > UG)) continue;
        if (st.chk[r] >= 0 && c != O1 && st.chk[r] + 1 >= UG) continue;
        if (c == I1 && (st.sw[r] != 1 || last)) continue;
        bool pe = c && PUSHD[c][3];
        if (st.ea[r] == 2 && !pe) continue;                                        // an open surface stream must be fed by x
        if (st.ea[r] == 1 && pe) continue;                                         // x+1 accepts from W and no link was chosen
        if (st.ea[r] == 0 && pe && (KIND[c] == 'B' || KIND[c] == 'O')) continue;    // east push into nothing: stuck
        if (c == O3 && (st.ea[r] != 2 || st.etd[r] >= 0)) continue;                // a second exit would steal the entrances
        if (c == I3 && (st.etd[r] < 0 || st.etd[r] + 1 > UG || last)) continue;
        if (st.etd[r] >= 0 && c != I3 && st.etd[r] + 1 >= UG) continue;
        cand[r].push_back(c);
    }
    int codes[3];
    for (size_t i0 = 0; i0 < cand[0].size(); i0++) for (size_t i1 = 0; i1 < cand[1].size(); i1++) for (size_t i2 = 0; i2 < cand[2].size(); i2++) {
        codes[0] = cand[0][i0]; codes[1] = cand[1][i1]; codes[2] = cand[2][i2];
        vector<array<int, 3>> opts[3];   // per row: W push accepted?, W-side state of this tile (0/1/2), I3 merge?
        for (int r = 0; r < 3; r++) {
            int c = r < H ? codes[r] : 0;
            vector<int> wo = {0}, eo = {0}, mo = {0};
            if (c && c != I1 && PUSHD[c][1]) { if (last) wo = {in_out(r) ? 1 : 0}; else wo = KIND[c] == 'S' ? vector<int>{1, 0} : vector<int>{1}; }
            if (c && ACCD[c][3]) { if (last) eo = {1}; else if (c == I3) eo = {2}; else eo = EMAX > 0 ? vector<int>{1, 2} : vector<int>{1}; }
            if (c == I3) mo = EMAX >= 2 ? vector<int>{0, 1} : vector<int>{0};
            for (int a : wo) for (int b : eo) for (int m : mo) opts[r].push_back({a, b, m});
        }
        for (auto& o0 : opts[0]) for (auto& o1 : opts[1]) for (auto& o2 : opts[2]) {
            array<int, 3> O[3] = {o0, o1, o2};
            struct Out { char k; int r2; };
            vector<Out> outs[3]; bool ok = true;
            for (int r = 0; r < H && ok; r++) {
                int c = codes[r]; if (!c) continue;
                if (c == I1) { outs[r].push_back({'T', r}); continue; }
                if (c == I3) { outs[r].push_back({'U', r}); continue; }
                for (int d = 0; d < 4; d++) {
                    if (!PUSHD[c][d]) continue;
                    if (d == 1) { if (O[r][0]) outs[r].push_back({'W', r}); else if (KIND[c] != 'S') ok = false; }
                    else if (d == 3) { if (st.ea[r] == 2) outs[r].push_back({'E', r}); else if (KIND[c] != 'S') ok = false; }
                    else { int r2 = d == 0 ? r - 1 : r + 1;
                        if (r2 >= 0 && r2 < H && codes[r2] && ACCD[codes[r2]][d]) outs[r].push_back({'V', r2});
                        else if (KIND[c] != 'S') ok = false; }
                }
                if (outs[r].empty()) ok = false;
            }
            if (!ok) continue;
            XV ext[3];
            for (int r = 0; r < H; r++) {
                ext[r] = XV(); int c = codes[r]; if (!c) continue;
                if (st.sw[r] == 1) { ext[r][XK + r] = ONE; for (int j = 0; j < 6; j++) if (st.B[r][j].n) ext[r][XO + j] = add(ext[r][XO + j], st.B[r][j]); }
                if (c == O1) { ext[r][XK + H + r] = add(ext[r][XK + H + r], ONE); for (int j = 0; j < 6; j++) if (st.B[H + r][j].n) ext[r][XO + j] = add(ext[r][XO + j], st.B[H + r][j]); }
                if (c == O3) ext[r][XN + 3 + r] = add(ext[r][XN + 3 + r], ONE);
                if (c && ACCD[c][3] && O[r][1] == 2) ext[r][XN + r] = add(ext[r][XN + r], ONE);
            }
            XV inflow[3]; for (int r = 0; r < H; r++) inflow[r] = ext[r];
            bool conv = false;
            for (int it = 0; it <= H; it++) {
                XV nw[3]; for (int r = 0; r < H; r++) nw[r] = ext[r];
                for (int r = 0; r < H; r++) if (codes[r] && KIND[codes[r]] != 'I') {
                    Q sh = KIND[codes[r]] == 'S' ? mk(1, (ll)outs[r].size()) : ONE;
                    for (auto& o : outs[r]) if (o.k == 'V') nw[o.r2] = xadd(nw[o.r2], xmul(inflow[r], sh));
                }
                bool same = true; for (int r = 0; r < H && same; r++) for (int i = 0; i < XD; i++) if (!(nw[r][i] == inflow[r][i])) { same = false; break; }
                for (int r = 0; r < H; r++) inflow[r] = nw[r];
                if (same) { conv = true; break; }
            }
            if (!conv) { CNT_NOCONV++; continue; }
            vector<int> oldids; for (int r = 0; r < H; r++) { if (st.ea[r] == 2) oldids.push_back(r); if (st.etd[r] >= 0) oldids.push_back(3 + r); }
            int k = oldids.size();
            vector<vector<Q>> A(k, vector<Q>(k)); vector<XV> cvec(k);
            for (int i = 0; i < k; i++) {
                int id = oldids[i]; XV rhs;
                if (id < 3) { int r = id; int c = codes[r];
                    if (c == O3) rhs = xe(XN + 3 + r);
                    else { Q sh = KIND[c] == 'S' ? mk(1, (ll)outs[r].size()) : ONE; rhs = xmul(inflow[r], sh); }
                } else { int r = id - 3;
                    if (codes[r] == I3) { rhs = xe(XN + r); if (O[r][2]) rhs[XN + 3 + r] = ONE; }
                    else rhs = xe(XN + 3 + r);
                }
                for (int j = 0; j < k; j++) A[i][j] = rhs[XO + oldids[j]];
                for (int q = XO; q < XN; q++) rhs[q] = Q();
                cvec[i] = rhs;
            }
            vector<XV> u;
            if (k && !solve_streams(k, A, cvec, u)) { CNT_NOTM++; REJ[min(k, 3) - 1][LASTSING][LASTSELF]++; continue; }
            auto subst = [&](const XV& v) { XV r = v; for (int i = 0; i < k; i++) { Q f = v[XO + oldids[i]]; if (f.n) { r[XO + oldids[i]] = Q(); r = xadd(r, xmul(u[i], f)); } } return r; };
            for (int r = 0; r < H; r++) inflow[r] = subst(inflow[r]);
            bool newopen[6] = {false, false, false, false, false, false};
            FS ns;
            for (int r = 0; r < H; r++) {
                int c = codes[r];
                ns.ea[r] = c && ACCD[c][3] ? O[r][1] : 0;
                if (ns.ea[r] == 2) newopen[r] = true;
                ns.etd[r] = -1;
                if (c == O3) ns.etd[r] = 0;
                else if (st.etd[r] >= 0) ns.etd[r] = (c == I3 && !O[r][2]) ? -1 : st.etd[r] + 1;
                if (ns.etd[r] >= 0) newopen[3 + r] = true;
            }
            { bool dead = false; for (int r = 0; r < H; r++) if (ns.etd[r] >= UG) dead = true; if (dead) continue; }   // 18.AE fix: an I3 merge at etd+1 = UG needs a further entrance beyond reach (dead); etd = 7 also aliased "closed" in the 3-bit key
            int ne = 0; for (int j = 0; j < 6; j++) ne += newopen[j];
            if (ne > EMAX) continue;
            vector<Def> defs;
            auto addcap = [&](const XV& v, bool* okp) {
                Def d; d.c0 = known_total(v, st); bool hasx = false;
                for (int j = 0; j < 6; j++) { d.b[j] = v[XN + j]; if (d.b[j].n) { hasx = true; if (!newopen[j]) die("coefficient on a stream that is not open"); } }
                if (!hasx) { if (cmpq(d.c0, ONE) > 0) *okp = false; } else if (cmpq(d.c0, ONE) >= 0) *okp = false; else defs.push_back(d);
            };
            for (int r = 0; r < H && ok; r++) if (codes[r]) {
                Q kt = known_total(inflow[r], st); bool pos = sgn(kt) > 0;
                for (int j = 0; j < 6; j++) { if (sgn(inflow[r][XN + j]) < 0) die("negative coefficient"); if (inflow[r][XN + j].n) pos = true; }
                if (!pos) { ok = false; break; }
                addcap(inflow[r], &ok);
            }
            if (!ok) continue;
            for (int i = 0; i < k && ok; i++) { bool pos = sgn(known_total(u[i], st)) > 0; for (int j = 0; j < 6; j++) if (u[i][XN + j].n) pos = true; if (!pos) ok = false; }
            if (!ok) continue;
            for (auto& d : st.defs) {
                Def e; e.c0 = d.c0;
                for (int j = 0; j < 6; j++) if (d.b[j].n) { bool isold = false; for (int i = 0; i < k; i++) isold |= oldids[i] == j; if (!isold) die("deferred constraint on a stream that is not open"); }
                for (int i = 0; i < k; i++) { Q b = d.b[oldids[i]]; if (!b.n) continue; e.c0 = add(e.c0, mul(b, known_total(u[i], st))); for (int j = 0; j < 6; j++) e.b[j] = add(e.b[j], mul(b, u[i][XN + j])); }
                bool hasx = false; for (int j = 0; j < 6; j++) hasx |= e.b[j].n != 0;
                if (!hasx) { if (cmpq(e.c0, ONE) > 0) { ok = false; break; } } else if (cmpq(e.c0, ONE) >= 0) { ok = false; break; } else defs.push_back(e);
            }
            if (!ok) continue;
            for (int r = 0; r < H; r++) if (newopen[3 + r]) { Def d; d.b[3 + r] = ONE; defs.push_back(d); }
            XV slot[6];
            for (int r = 0; r < H; r++) {
                int c = codes[r]; int nchk = -1;
                if (st.chk[r] >= 0 && c != O1) { nchk = st.chk[r] + 1; XV v = xe(XK + H + r); for (int j = 0; j < 6; j++) if (st.B[H + r][j].n) v[XO + j] = st.B[H + r][j]; slot[H + r] = subst(v); }
                if (c == I1) { slot[H + r] = xadd(slot[H + r], inflow[r]); if (nchk < 0) nchk = 0; }
                if (nchk >= 0) addcap(slot[H + r], &ok);
                int nsw = 0;
                if (c && c != I1 && PUSHD[c][1]) { if (O[r][0]) { nsw = 1; Q sh = KIND[c] == 'S' ? mk(1, (ll)outs[r].size()) : ONE; slot[r] = xmul(inflow[r], sh); } else nsw = 2; }
                ns.sw[r] = nsw; ns.chk[r] = nchk;
            }
            if (!ok) continue;
            for (int s = 0; s < NS; s++) { ns.t[s] = known_total(slot[s], st); for (int j = 0; j < 6; j++) { if (slot[s][XN + j].n && !newopen[j]) die("slot on a stream that is not open"); ns.B[s][j] = slot[s][XN + j]; } }
            for (auto& b : st.V) { V6 v; for (int s = 0; s < NS; s++) { Q a; for (int i = 0; i < NS; i++) if (slot[s][XK + i].n && b[i].n) a = add(a, mul(slot[s][XK + i], b[i])); v[s] = a; } ns.V.push_back(v); }
            reduce_defs(defs); ns.defs = defs;
            int cw = 0; for (int r = H - 1; r >= 0; r--) cw = cw * 13 + codes[r];
            emit(ns, cw);
        }
    }
}
struct Rec { uint32_t par; uint16_t codes; uint8_t flip; };
struct KH { size_t operator()(const Key& v) const { size_t h = 1469598103934665603ULL; for (ll x : v) h ^= (size_t)x + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2); return h; } };
static void mir_codes(int* c) { int t[3]; for (int r = 0; r < H; r++) t[r] = MIRC[c[H - 1 - r]]; for (int r = 0; r < H; r++) c[r] = t[r]; }
static vector<int> parse(const char* s) { vector<int> v; string t = s; size_t p = 0; while (p <= t.size()) { size_t q = t.find(',', p); if (q == string::npos) q = t.size(); v.push_back(stoi(t.substr(p, q - p))); p = q + 1; } return v; }
#ifndef WOE_NO_MAIN
int main(int argc, char** argv) {
    init_pieces();
    if (argc < 6) die("usage: see header");
    string mode = argv[1]; N = atoi(argv[2]); H = atoi(argv[3]); int W = atoi(argv[4]); NS = 2 * H;
    if (H < 1 || H > 3) die("H must be 1..3");
    int ai = 5, ncols = W; if (mode == "fcount") ncols = atoi(argv[ai++]); EMAX = atoi(argv[ai++]);
    if (EMAX < 0 || EMAX > 2 * H) die("EMAX range");
    long maxhits = 20; double tl = 1e18; string pin; bool allfinal = false, nodedup = false, hashlast = false; long SK = 0, SKN = 1; string hashout;
    for (int r = 0; r < N; r++) { IN_ROWS.push_back(r); OUT_ROWS.push_back(r); }
    for (; ai < argc; ai++) { string a = argv[ai];
        if (a == "--in") IN_ROWS = parse(argv[++ai]); else if (a == "--out") OUT_ROWS = parse(argv[++ai]);
        else if (a == "--mirror") MIRROR = true; else if (a == "--maxhits") maxhits = atol(argv[++ai]);
        else if (a == "--time") tl = atof(argv[++ai]); else if (a == "--pin") pin = argv[++ai]; else if (a == "--allfinal") allfinal = true; else if (a == "--nodedup") nodedup = true; else if (a == "--hashlast") hashlast = true; else if (a == "--srcshard") { string v = argv[++ai]; SK = stol(v.substr(0, v.find('/'))); SKN = stol(v.substr(v.find('/') + 1)); if (SKN < 1 || SK < 0 || SK >= SKN) die("srcshard range"); } else if (a == "--hashout") hashout = argv[++ai]; else die("unknown option"); }
    if (MIRROR) { for (int r : IN_ROWS) if (!in_in(H - 1 - r)) die("mirror needs symmetric rows"); for (int r : OUT_ROWS) if (!in_out(H - 1 - r)) die("mirror needs symmetric rows"); }
    vector<int> PINC;
    if (!pin.empty()) {
        if (MIRROR) die("--pin without --mirror");
        ifstream f(pin); vector<vector<string>> rows; string ln; while (getline(f, ln)) { istringstream is(ln); vector<string> r; string t; while (is >> t) r.push_back(t); if (!r.empty()) rows.push_back(r); }
        if ((int)rows.size() != H || (int)rows[0].size() != W) die("pin grid size");
        PINC.assign(W, 0);
        for (int x = 0; x < W; x++) { int c[3] = {0, 0, 0}; for (int r = 0; r < H; r++) { bool f2 = false; for (int q = 0; q < 13; q++) if (rows[r][x] == NAME[q]) { c[r] = q; f2 = true; } if (!f2) die("pin: piece outside the model"); }
            int w = 0; for (int r = H - 1; r >= 0; r--) w = w * 13 + c[r]; PINC[x] = w; }
    }
    auto T0 = chrono::steady_clock::now(); auto el = [&]() { return chrono::duration<double>(chrono::steady_clock::now() - T0).count(); };
    vector<vector<Rec>> recs(1); recs[0].push_back({0, 0, 0});
    Arena cur; { FS s0 = fstart(); bool fl; Key k = fcanon(s0, &fl); cur.off.push_back(0); cur.a.insert(cur.a.end(), k.begin(), k.end()); }
    for (int i = 0; i < ncols; i++) {
        int x = W - 1 - i; Arena nx; vector<Rec> nr;
        auto hf = [&](uint32_t id) { size_t h = 1469598103934665603ULL; const ll* p = nx.at(id); size_t L = nx.len(id); for (size_t q = 0; q < L; q++) h ^= (size_t)p[q] + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2); return h; };
        auto ef = [&](uint32_t u, uint32_t v) { size_t L = nx.len(u); return L == nx.len(v) && !memcmp(nx.at(u), nx.at(v), L * sizeof(ll)); };
        unordered_set<uint32_t, decltype(hf), decltype(ef)> nidx(1024, hf, ef);
        long byE[8] = {0}, withdef = 0;
        if (hashlast && mode == "fcount" && i == ncols - 1) {
            vector<array<unsigned long long, 3>> hs; long nemit = 0, nsrc = 0;
            auto mix = [](unsigned long long z) { z += 0x9E3779B97F4A7C15ULL; z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL; z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL; return z ^ (z >> 31); };
            for (uint32_t si = 0; si < cur.size(); si++) {
                if ((long)(si % SKN) != SK) continue;
                if ((si & 255) == 0 && el() > tl) { printf("RESULT fcount UNKNOWN (time limit at hashed layer %d after %u of %zu states)\n", i + 1, si, cur.size()); return 4; }
                FS st = fdecode(cur.at(si)); nsrc++;
                fsucc(st, x, [&](const FS& ns, int cw) {
                    nemit++; bool fl; Key k = fcanon(ns, &fl); unsigned long long h1 = 0x1234567ULL, h2 = 0x7654321ULL;
                    for (ll v : k) { h1 = mix(h1 ^ (unsigned long long)v); h2 = mix(h2 + 0x51ED27ULL * (unsigned long long)v + 1); }
                    int e = 0; for (int r = 0; r < H; r++) e += (ns.ea[r] == 2) + (ns.etd[r] >= 0);
                    hs.push_back({h1, h2, (unsigned long long)e});
                    if (hs.size() % 20000000 == 0) { sort(hs.begin(), hs.end()); hs.erase(unique(hs.begin(), hs.end()), hs.end()); }
                });
            }
            sort(hs.begin(), hs.end()); hs.erase(unique(hs.begin(), hs.end()), hs.end());
            for (auto& h : hs) byE[h[2]]++;
            if (!hashout.empty()) { FILE* f = fopen(hashout.c_str(), "wb"); fwrite(hs.data(), sizeof(hs[0]), hs.size(), f); fclose(f); }
            printf("SRCSHARD %ld/%ld of %zu source states: expanded %ld, emits %ld (%.2f per source)\n", SK, SKN, cur.size(), nsrc, nemit, nsrc ? (double)nemit / nsrc : 0.0);
            printf("LAYER f %d col %d states %zu (distinct 128-bit key hashes)  open-streams 0:%ld 1:%ld 2:%ld 3+:%ld  rejected(non-M %ld, noconv %ld) t %.1f\n",
                   i + 1, x, hs.size(), byE[0], byE[1], byE[2], byE[3] + byE[4] + byE[5] + byE[6], CNT_NOTM, CNT_NOCONV, el());
            return 0;
        }
        for (uint32_t si = 0; si < cur.size(); si++) {
            if ((si & 255) == 0 && el() > tl) { printf("RESULT %s UNKNOWN (time limit at layer %d after %u of %zu states)\n", mode.c_str(), i + 1, si, cur.size()); return 4; }
            FS st = fdecode(cur.at(si));
            fsucc(st, x, [&](const FS& ns, int cw) {
                if (!PINC.empty() && cw != PINC[x]) return;
                bool fl; Key k = fcanon(ns, &fl);
                uint32_t id = nx.size(); nx.off.push_back(nx.a.size()); nx.a.insert(nx.a.end(), k.begin(), k.end());
                if (!nodedup && !(allfinal && i == ncols - 1 && mode == "fwd")) { if (!nidx.insert(id).second) { nx.a.resize(nx.off.back()); nx.off.pop_back(); return; } }
                nr.push_back({si, (uint16_t)cw, (uint8_t)fl});
                int e = 0; for (int r = 0; r < H; r++) e += (ns.ea[r] == 2) + (ns.etd[r] >= 0); byE[e]++; withdef += !ns.defs.empty();
            });
        }
        printf("LAYER f %d col %d states %zu  open-streams 0:%ld 1:%ld 2:%ld 3+:%ld  with-deferred %ld  rejected(non-M %ld, noconv %ld) words %zu t %.1f\n",
               i + 1, x, nx.size(), byE[0], byE[1], byE[2], byE[3] + byE[4] + byE[5] + byE[6], withdef, CNT_NOTM, CNT_NOCONV, nx.a.size(), el());
        fflush(stdout);
        nidx.clear();
        recs.push_back(nr); cur = move(nx);
        if (cur.size() == 0) break;
    }
    printf("NONM rejections by [k][singular][some A_ii = 1]:"); for (int a = 0; a < 3; a++) for (int b = 0; b < 2; b++) for (int c = 0; c < 2; c++) if (REJ[a][b][c]) printf(" k%s/%s/%s:%ld", a == 2 ? "3+" : to_string(a + 1).c_str(), b ? "sing" : "neg", c ? "self1" : "-", REJ[a][b][c]); printf("\n");
    if (mode == "fcount") return 0;
    long nf = 0;
    if ((int)recs.size() - 1 == W) for (uint32_t si = 0; si < cur.size(); si++) if (ffinal(fdecode(cur.at(si)))) {
        nf++; if (nf > maxhits) continue;
        map<pair<int, int>, int> g; uint32_t q = si; int phi = 0;
        for (int k = W; k >= 1; k--) {   // same frame walk as wo2's fchain
            Rec rc = recs[k][q]; int c[3]; int w = rc.codes; for (int r = 0; r < H; r++) { c[r] = w % 13; w /= 13; }
            int php = phi ^ rc.flip; if (php) mir_codes(c);
            int xx = W - k; for (int r = 0; r < H; r++) if (c[r]) g[{xx, r}] = c[r];
            phi = php; q = rc.par;
        }
        printf("GRID woe\n"); for (int r = 0; r < H; r++) { for (int xx = 0; xx < W; xx++) { auto it = g.find({xx, r}); printf("%s%s", xx ? " " : "", it == g.end() ? ".." : NAME[it->second]); } printf("\n"); } printf("END\n");
    }
    printf("RESULT fwd N %d H %d W %d EMAX %d finals %ld -> %s t %.1f\n", N, H, W, EMAX, nf, nf ? "FOUND" : "INF (scope: at most EMAX open east streams per line)", el());
}
#endif
