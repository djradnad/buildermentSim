// aurepc.cpp: auditor's compiled port of aurepj.py (sha 24ac4125) for checklist item D.
// Forward half = aurepx forward (auditor's own), backward half and the Theorem J join written from aurepj.py only.
// No source shared with woabj / woe / woab*.  Exact rationals over int64 with __int128 intermediates; any overflow
// aborts the run with exit 3 (UNKNOWN), never a silent wrap.
//
// usage: aurepc N H W L EMAX [--in a,b] [--out a,b] [--shard k/K --shardlayer S] [--pin file] [--pinside fb]
//        [--batch n] [--hits file] [--maxhits n] [--ctrl nox|dropcap|nomt] [--findpin file] [--fwdonly n]
//   forward = columns W-1..L, backward = columns 0..L-1, join at line L.
// exit 0 normal (RESULT line says INF or FOUND), 2 usage/refusal, 3 overflow/abort (UNKNOWN).
#include <bits/stdc++.h>
using namespace std;
typedef long long ll;
typedef __int128 LL;

static void die(const char* m, int code) { printf("ABORT %s\n", m); fflush(stdout); exit(code); }

// ------------------------------------------------------------------------------------------- rationals
static inline unsigned long long ugcd(unsigned long long a, unsigned long long b) {
    if (!a) return b; if (!b) return a;
    int s = __builtin_ctzll(a | b); a >>= __builtin_ctzll(a);
    do { b >>= __builtin_ctzll(b); if (a > b) { auto t = a; a = b; b = t; } b -= a; } while (b);
    return a << s;
}
static inline unsigned __int128 ugcd128(unsigned __int128 a, unsigned __int128 b) {
    while (b) { auto t = a % b; a = b; b = t; } return a;
}
struct Q {
    ll n, d;
    Q() : n(0), d(1) {}
    Q(ll a) : n(a), d(1) {}
};
static const LL LIM = (LL)INT64_MAX;
static inline Q mk(LL n, LL d) {
    if (d < 0) { n = -n; d = -d; }
    Q q;
    if (n == 0) return q;
    unsigned __int128 un = n < 0 ? (unsigned __int128)(-n) : (unsigned __int128)n, ud = (unsigned __int128)d;
    unsigned __int128 g;
    if (un <= UINT64_MAX && ud <= UINT64_MAX) g = ugcd((unsigned long long)un, (unsigned long long)ud);
    else g = ugcd128(un, ud);
    n /= (LL)g; d /= (LL)g;
    if (n > LIM || n < -LIM || d > LIM) die("overflow", 3);
    q.n = (ll)n; q.d = (ll)d; return q;
}
static inline Q operator+(const Q& a, const Q& b) {
    if (a.n == 0) return b; if (b.n == 0) return a;
    if (a.d == 1 && b.d == 1) { LL s = (LL)a.n + b.n; if (s > LIM || s < -LIM) die("overflow", 3); Q q; q.n = (ll)s; return q; }
    if (a.d == b.d) return mk((LL)a.n + b.n, a.d);
    return mk((LL)a.n * b.d + (LL)b.n * a.d, (LL)a.d * b.d);
}
static inline Q operator-(const Q& a) { Q q = a; q.n = -q.n; return q; }
static inline Q operator-(const Q& a, const Q& b) { return a + (-b); }
static inline Q operator*(const Q& a, const Q& b) {
    if (a.n == 0 || b.n == 0) return Q();
    if (a.d == 1 && b.d == 1) { LL p = (LL)a.n * b.n; if (p > LIM || p < -LIM) die("overflow", 3); Q q; q.n = (ll)p; return q; }
    return mk((LL)a.n * b.n, (LL)a.d * b.d);
}
static inline Q operator/(const Q& a, const Q& b) {
    if (b.n == 0) die("division by zero", 3);
    return mk((LL)a.n * b.d, (LL)a.d * b.n);
}
static inline bool operator==(const Q& a, const Q& b) { return a.n == b.n && a.d == b.d; }
static inline bool operator!=(const Q& a, const Q& b) { return !(a == b); }
static inline int sgn(const Q& a) { return (a.n > 0) - (a.n < 0); }
static inline int cmpq(const Q& a, const Q& b) { LL l = (LL)a.n * b.d, r = (LL)b.n * a.d; return (l > r) - (l < r); }
static inline bool lexless(const Q& a, const Q& b) { return a.n != b.n ? a.n < b.n : a.d < b.d; }  // canonical order only
static const Q ONE(1);

// ------------------------------------------------------------------------------------------- arithmetic mod p = 2^61-1
// Used ONLY as a one-sided filter on the equalities of condition (5): a nonzero residue mod p proves the rational
// residual is nonzero, so the pair fails (5).  Every pair that survives is re-tested exactly.  If a denominator or the
// determinant of (I - P) is 0 mod p the pair goes to the exact path unfiltered.
typedef unsigned long long u64;
static const u64 MP = (1ULL << 61) - 1;
static inline u64 mmul(u64 a, u64 b) { unsigned __int128 z = (unsigned __int128)a * b; u64 lo = (u64)(z & MP), hi = (u64)(z >> 61); u64 r = lo + hi; if (r >= MP) r -= MP; return r; }
static inline u64 madd(u64 a, u64 b) { u64 r = a + b; if (r >= MP) r -= MP; return r; }
static inline u64 msub(u64 a, u64 b) { return a >= b ? a - b : a + MP - b; }
static inline u64 minv(u64 a) {  // extended Euclid; a != 0 mod MP
    long long t = 0, nt = 1; u64 r = MP, nr = a;
    while (nr) { u64 q = r / nr; long long tt = t - (long long)q * nt; t = nt; nt = tt; u64 rr = r - q * nr; r = nr; nr = rr; }
    if (t < 0) t += (long long)MP;
    return (u64)t;
}
static bool MBAD = false;  // set when a denominator vanishes mod p
static u64 tom(const Q& q) {
    u64 n = (u64)((q.n % (ll)MP + (ll)MP) % (ll)MP), d = (u64)(q.d % (ll)MP);
    if (!d) { MBAD = true; return 0; }
    return d == 1 ? n : mmul(n, minv(d));
}

// ------------------------------------------------------------------------------------------- pieces
// CODES = ['..','B0','B1','B2','B3','S0','S1','S2','S3','I1','O1','I3','O3'];  directions 0 up(r-1), 1 W, 2 down(r+1), 3 E
static const char* CODES[13] = {"..", "B0", "B1", "B2", "B3", "S0", "S1", "S2", "S3", "I1", "O1", "I3", "O3"};
static const int I1 = 9, O1 = 10, I3 = 11, O3 = 12, UG = 7;
static inline char kindc(int c) { return CODES[c][0]; }
static inline int oric(int c) { return CODES[c][1] - '0'; }
static int PUSH[13];
static bool ACC[13][4];
static void init_pieces() {
    for (int c = 0; c < 13; c++) {
        PUSH[c] = 0;
        for (int d = 0; d < 4; d++) ACC[c][d] = false;
        if (!c) continue;
        char k = kindc(c); int o = oric(c);
        if (k == 'B' || k == 'O') PUSH[c] = 1 << o;
        if (k == 'S') PUSH[c] = (1 << o) | (1 << ((o + 1) % 4)) | (1 << ((o + 3) % 4));
        for (int d = 0; d < 4; d++) {
            if (k == 'B') ACC[c][d] = o != (d + 2) % 4;
            else if (k == 'S' || k == 'I') ACC[c][d] = o == d;
        }
    }
}
static inline bool pushes(int c, int d) { return (PUSH[c] >> d) & 1; }
static inline bool isS(int c) { return c && kindc(c) == 'S'; }

static int N_, H, W, L, EMAX, NS, NOUT;
static vector<int> INS, OUTS;
static Q TARGET[3];
static bool CTRL_NOX = false, CTRL_DROPCAP = false, CTRL_NOMT = false;
static map<pair<int, int>, int> PIN;  // (x,r) -> code, -1 = free
static bool PIN_F = false, PIN_B = false;
static inline bool pinok(bool side, int x, int r, int c) {
    if (!side) return true;
    auto it = PIN.find({x, r});
    int v = it == PIN.end() ? 0 : it->second;
    return v < 0 || v == c;
}

typedef array<Q, 6> Vec;

// ------------------------------------------------------------------------------------------- serialization (varint)
struct Enc {
    string s;
    void u(unsigned long long v) { while (v >= 128) { s.push_back((char)(v | 128)); v >>= 7; } s.push_back((char)v); }
    void i(ll v) { u(((unsigned long long)v << 1) ^ (unsigned long long)(v >> 63)); }
    void q(const Q& x) { i(x.n); if (x.n) u((unsigned long long)x.d); }
};
struct Dec {
    const unsigned char* p;
    unsigned long long u() { unsigned long long v = 0; int sh = 0; while (*p & 128) { v |= (unsigned long long)(*p & 127) << sh; sh += 7; p++; } v |= (unsigned long long)(*p) << sh; p++; return v; }
    ll i() { unsigned long long v = u(); return (ll)(v >> 1) ^ -(ll)(v & 1); }
    Q q() { Q x; x.n = i(); x.d = x.n ? (ll)u() : 1; return x; }
};

// ------------------------------------------------------------------------------------------- small linear algebra
// inverse of (I - A) for n x n, returns false if singular or any entry < 0
typedef array<array<Q, 9>, 9> Mat;
static bool inv_nonneg(int n, const Mat& M, Mat& inv) {
    if (n > 9) die("matrix too large", 3);
    static thread_local array<array<Q, 18>, 9> A;
    for (int i = 0; i < n; i++) for (int j = 0; j < 2 * n; j++) A[i][j] = Q();
    for (int i = 0; i < n; i++) { for (int j = 0; j < n; j++) A[i][j] = M[i][j]; A[i][n + i] = ONE; }
    for (int c = 0; c < n; c++) {
        int p = -1;
        for (int i = c; i < n; i++) if (A[i][c].n) { p = i; break; }
        if (p < 0) return false;
        swap(A[c], A[p]);
        Q f = A[c][c];
        if (!(f == ONE)) for (int j = 0; j < 2 * n; j++) A[c][j] = A[c][j] / f;
        for (int i = 0; i < n; i++) if (i != c && A[i][c].n) {
            Q g = A[i][c];
            for (int j = 0; j < 2 * n; j++) if (A[c][j].n) A[i][j] = A[i][j] - g * A[c][j];
        }
    }
    for (int i = 0; i < n; i++) for (int j = 0; j < n; j++) { inv[i][j] = A[i][n + j]; if (inv[i][j].n < 0) return false; }
    return true;
}
// reduced row echelon form; rows returned ordered by pivot column (canonical for the row space)
static vector<Vec> rref(vector<Vec> R) {
    vector<Vec> out;
    vector<int> piv;
    for (int col = 0; col < NS; col++) {
        int p = -1;
        for (int i = 0; i < (int)R.size(); i++) if (R[i][col].n) { p = i; break; }
        if (p < 0) continue;
        Vec r = R[p]; R.erase(R.begin() + p);
        Q f = r[col];
        for (int k = 0; k < NS; k++) r[k] = r[k] / f;
        for (auto& rr : R) if (rr[col].n) { Q g = rr[col]; for (int k = 0; k < NS; k++) rr[k] = rr[k] - g * r[k]; }
        for (auto& o : out) if (o[col].n) { Q g = o[col]; for (int k = 0; k < NS; k++) o[k] = o[k] - g * r[k]; }
        out.push_back(r);
        vector<Vec> R2;
        for (auto& rr : R) { bool nz = false; for (int k = 0; k < NS; k++) if (rr[k].n) nz = true; if (nz) R2.push_back(rr); }
        R = R2;
    }
    return out;
}

// ------------------------------------------------------------------------------------------- forward state
// stream labels j: surface r -> r, east tunnel r -> 3+r
struct Def { Q c0; Q b[6]; };
static bool def_less(const Def& a, const Def& b) {
    if (a.c0 != b.c0) return lexless(a.c0, b.c0);
    for (int j = 0; j < 6; j++) if (a.b[j] != b.b[j]) return lexless(a.b[j], b.b[j]);
    return false;
}
static bool def_eq(const Def& a, const Def& b) {
    if (a.c0 != b.c0) return false;
    for (int j = 0; j < 6; j++) if (a.b[j] != b.b[j]) return false;
    return true;
}
struct FS {
    int sw[3], ea[3], chk[3], etd[3];
    Q t[6];
    vector<Vec> V;
    Q B[6][6];  // B[s][j]
    vector<Def> defs;
};
static void fenc(const FS& f, Enc& e) {
    for (int r = 0; r < H; r++) { e.u(f.sw[r]); e.u(f.ea[r]); e.i(f.chk[r]); e.i(f.etd[r]); }
    for (int s = 0; s < NS; s++) e.q(f.t[s]);
    e.u(f.V.size());
    for (auto& v : f.V) for (int s = 0; s < NS; s++) e.q(v[s]);
    for (int s = 0; s < NS; s++) for (int j = 0; j < 6; j++) e.q(f.B[s][j]);
    e.u(f.defs.size());
    for (auto& d : f.defs) { e.q(d.c0); for (int j = 0; j < 6; j++) e.q(d.b[j]); }
}
static void fdec(const unsigned char* p, FS& f) {
    Dec d{p};
    for (int r = 0; r < H; r++) { f.sw[r] = (int)d.u(); f.ea[r] = (int)d.u(); f.chk[r] = (int)d.i(); f.etd[r] = (int)d.i(); }
    for (int s = 0; s < NS; s++) f.t[s] = d.q();
    f.V.resize(d.u());
    for (auto& v : f.V) for (int s = 0; s < NS; s++) v[s] = d.q();
    for (int s = 0; s < 6; s++) for (int j = 0; j < 6; j++) f.B[s][j] = Q();
    for (int s = 0; s < NS; s++) for (int j = 0; j < 6; j++) f.B[s][j] = d.q();
    f.defs.resize(d.u());
    for (auto& df : f.defs) { df.c0 = d.q(); for (int j = 0; j < 6; j++) df.b[j] = d.q(); }
}
static FS fstart() {
    FS f;
    for (int r = 0; r < H; r++) { bool in = count(INS.begin(), INS.end(), r); f.sw[r] = in; f.ea[r] = 0; f.chk[r] = -1; f.etd[r] = -1; }
    for (int s = 0; s < 6; s++) f.t[s] = Q();
    for (int r : INS) f.t[r] = ONE;
    vector<Vec> rows;
    for (int r : INS) { Vec v; for (int q = 0; q < NS; q++) v[q] = Q(q == r ? 1 : 0) - mk(f.t[q].n, (LL)f.t[q].d * N_); rows.push_back(v); }
    f.V = rref(rows);
    for (int s = 0; s < 6; s++) for (int j = 0; j < 6; j++) f.B[s][j] = Q();
    return f;
}
// dense "dict": k[s] coefficient of known slot s, n[j] coefficient of new stream j
struct DV { Q k[6]; Q n[6]; };
static inline void dv_addmul(DV& a, const DV& b, const Q& m) {
    if (!m.n) return;
    for (int s = 0; s < 6; s++) { if (b.k[s].n) a.k[s] = a.k[s] + m * b.k[s]; if (b.n[s].n) a.n[s] = a.n[s] + m * b.n[s]; }
}

struct FCtx { const FS* st; int x; };

static bool fstep(const FS& st, int x, const int* codes, const int (*O)[3], FS& ns) {
    // links
    int nl[3] = {0, 0, 0}; char lk[3][3]; int lr[3][3]; Q share[3];
    for (int r = 0; r < H; r++) {
        int c = codes[r];
        if (!c || c == I1 || c == I3) continue;
        for (int d = 0; d < 4; d++) {
            if (!pushes(c, d)) continue;
            if (d == 1) { if (O[r][0]) { lk[r][nl[r]] = 'W'; lr[r][nl[r]++] = r; } else if (!isS(c)) return false; }
            else if (d == 3) { if (st.ea[r] == 2) { lk[r][nl[r]] = 'E'; lr[r][nl[r]++] = r; } else if (!isS(c)) return false; }
            else {
                int r2 = d == 0 ? r - 1 : r + 1;
                if (r2 >= 0 && r2 < H && codes[r2] && ACC[codes[r2]][d]) { lk[r][nl[r]] = 'V'; lr[r][nl[r]++] = r2; }
                else if (!isS(c)) return false;
            }
        }
        if (!nl[r]) return false;
        share[r] = isS(c) ? mk(1, nl[r]) : ONE;
    }
    vector<int> old;
    for (int r = 0; r < H; r++) if (st.ea[r] == 2) old.push_back(r);
    for (int r = 0; r < H; r++) if (st.etd[r] >= 0) old.push_back(3 + r);
    vector<int> tiles;
    for (int r = 0; r < H; r++) if (codes[r]) tiles.push_back(r);
    int fi[3] = {-1, -1, -1}, ui[6] = {-1, -1, -1, -1, -1, -1}, n = 0;
    for (int r : tiles) fi[r] = n++;
    for (int j : old) ui[j] = n++;
    Mat A{};
    vector<DV> cv(n);
    auto slot_in = [&](int i, int s) {
        cv[i].k[s] = cv[i].k[s] + ONE;
        for (int j : old) { const Q& b = st.B[s][j]; if (b.n) A[i][ui[j]] = A[i][ui[j]] + b; }
    };
    for (int r : tiles) {
        int c = codes[r], i = fi[r];
        if (st.sw[r] == 1) slot_in(i, r);
        if (c == O1) slot_in(i, H + r);
        if (c == O3) cv[i].n[3 + r] = cv[i].n[3 + r] + ONE;
        if (ACC[c][3] && O[r][1] == 2) cv[i].n[r] = cv[i].n[r] + ONE;
        for (int r2 : tiles) for (int q = 0; q < nl[r2]; q++) if (lk[r2][q] == 'V' && lr[r2][q] == r) A[i][fi[r2]] = A[i][fi[r2]] + share[r2];
    }
    for (int j : old) {
        int i = ui[j];
        if (j < 3) { int r = j; if (codes[r] == O3) cv[i].n[3 + r] = cv[i].n[3 + r] + ONE; else A[i][fi[r]] = A[i][fi[r]] + share[r]; }
        else {
            int r = j - 3;
            if (codes[r] == I3) { A[i][fi[r]] = A[i][fi[r]] + ONE; if (O[r][2]) cv[i].n[3 + r] = cv[i].n[3 + r] + ONE; }
            else cv[i].n[3 + r] = cv[i].n[3 + r] + ONE;
        }
    }
    Mat M{}, inv{};
    for (int i = 0; i < n; i++) for (int k = 0; k < n; k++) M[i][k] = Q(i == k ? 1 : 0) - A[i][k];
    if (n && !inv_nonneg(n, M, inv)) return false;
    vector<DV> sol(n);
    for (int i = 0; i < n; i++) for (int k = 0; k < n; k++) if (inv[i][k].n) dv_addmul(sol[i], cv[k], inv[i][k]);
    // new streams
    bool newopen[6] = {false, false, false, false, false, false};
    for (int r = 0; r < H; r++) {
        int c = codes[r];
        ns.ea[r] = ACC[c][3] ? O[r][1] : 0;
        if (ns.ea[r] == 2) newopen[r] = true;
        ns.etd[r] = -1;
        if (c == O3) ns.etd[r] = 0;
        else if (st.etd[r] >= 0) ns.etd[r] = (c == I3 && !O[r][2]) ? -1 : st.etd[r] + 1;
        if (ns.etd[r] >= 0) newopen[3 + r] = true;
    }
    for (int r = 0; r < H; r++) if (ns.etd[r] >= UG) return false;
    int nopen = 0; for (int j = 0; j < 6; j++) nopen += newopen[j];
    if (nopen > EMAX) return false;
    auto known = [&](const DV& dv) { Q s; for (int q = 0; q < NS; q++) if (dv.k[q].n) s = s + dv.k[q] * st.t[q]; return s; };
    vector<Def> nd;
    auto cap = [&](const DV& dv) -> bool {
        Q c0 = known(dv); bool any = false;
        for (int j = 0; j < 6; j++) if (dv.n[j].n) {
            if (dv.n[j].n < 0) die("negative coefficient", 3);
            if (!newopen[j]) die("coef on closed stream", 3);
            any = true;
        }
        if (!any) return cmpq(c0, ONE) <= 0;
        if (cmpq(c0, ONE) >= 0) return false;
        Def d; d.c0 = c0; for (int j = 0; j < 6; j++) d.b[j] = dv.n[j];
        nd.push_back(d); return true;
    };
    auto positive = [&](const DV& dv) { if (sgn(known(dv)) > 0) return true; for (int j = 0; j < 6; j++) if (dv.n[j].n > 0) return true; return false; };
    for (int r : tiles) { if (!positive(sol[fi[r]])) return false; if (!cap(sol[fi[r]])) return false; }
    for (int j : old) if (!positive(sol[ui[j]])) return false;
    for (auto& df : st.defs) {
        Q nc0 = df.c0; Q nb[6]; bool any = false;
        for (int j = 0; j < 6; j++) if (df.b[j].n) {
            if (ui[j] < 0) die("def on non-open stream", 3);
            const DV& dv = sol[ui[j]];
            nc0 = nc0 + df.b[j] * known(dv);
            for (int k = 0; k < 6; k++) if (dv.n[k].n) nb[k] = nb[k] + df.b[j] * dv.n[k];
        }
        for (int k = 0; k < 6; k++) if (nb[k].n) any = true;
        if (!any) { if (cmpq(nc0, ONE) > 0) return false; }
        else { if (cmpq(nc0, ONE) >= 0) return false; Def d; d.c0 = nc0; for (int k = 0; k < 6; k++) d.b[k] = nb[k]; nd.push_back(d); }
    }
    for (int r = 0; r < H; r++) if (newopen[3 + r]) { Def d; d.c0 = Q(); d.b[3 + r] = ONE; nd.push_back(d); }
    // new slots
    DV slot[6];
    for (int r = 0; r < H; r++) {
        int c = codes[r];
        ns.chk[r] = -1; ns.sw[r] = 0;
        if (st.chk[r] >= 0 && c != O1) {
            ns.chk[r] = st.chk[r] + 1;
            slot[H + r].k[H + r] = slot[H + r].k[H + r] + ONE;
            for (int j : old) { const Q& b = st.B[H + r][j]; if (b.n) dv_addmul(slot[H + r], sol[ui[j]], b); }
        }
        if (c == I1) { dv_addmul(slot[H + r], sol[fi[r]], ONE); if (ns.chk[r] < 0) ns.chk[r] = 0; }
        if (ns.chk[r] >= 0) { if (!cap(slot[H + r])) return false; }
        if (c && c != I1 && pushes(c, 1)) {
            if (O[r][0]) { ns.sw[r] = 1; dv_addmul(slot[r], sol[fi[r]], share[r]); }
            else ns.sw[r] = 2;
        }
    }
    for (int s = 0; s < NS; s++) ns.t[s] = known(slot[s]);
    for (int s = 0; s < 6; s++) for (int j = 0; j < 6; j++) ns.B[s][j] = Q();
    for (int s = 0; s < NS; s++) for (int j = 0; j < 6; j++) if (slot[s].n[j].n) {
        if (!newopen[j]) die("slot coef on closed stream", 3);
        ns.B[s][j] = slot[s].n[j];
    }
    vector<Vec> nv;
    for (auto& row : st.V) {
        Vec v;
        for (int s = 0; s < NS; s++) { Q a; for (int q = 0; q < NS; q++) if (slot[s].k[q].n && row[q].n) a = a + slot[s].k[q] * row[q]; v[s] = a; }
        for (int s = NS; s < 6; s++) v[s] = Q();
        nv.push_back(v);
    }
    ns.V = rref(nv);
    // antichain of maximal deferred rows
    sort(nd.begin(), nd.end(), def_less);
    nd.erase(unique(nd.begin(), nd.end(), def_eq), nd.end());
    ns.defs.clear();
    for (size_t a = 0; a < nd.size(); a++) {
        bool dom = false;
        for (size_t b = 0; b < nd.size() && !dom; b++) {
            if (a == b) continue;
            const Def &p = nd[b], &q = nd[a];
            if (cmpq(p.c0, q.c0) < 0) continue;
            bool ge = true;
            for (int j = 0; j < 6; j++) if (q.b[j].n && cmpq(p.b[j], q.b[j]) < 0) { ge = false; break; }
            if (ge) dom = true;
        }
        if (!dom) ns.defs.push_back(nd[a]);
    }
    return true;
}

template <class CB>
static void fsucc(const FS& st, int x, CB cb) {
    bool last = x == 0;
    vector<int> cand[3];
    for (int r = 0; r < H; r++) {
        for (int c = 0; c < 13; c++) {
            bool pE = pushes(c, 3), aW = ACC[c][1];
            if (st.sw[r] == 1 && !aW) continue;
            if (st.sw[r] == 2 && aW) continue;
            if (c == O1 && !(st.chk[r] >= 0 && st.chk[r] + 1 <= UG)) continue;
            if (st.chk[r] >= 0 && c != O1 && st.chk[r] + 1 >= UG) continue;
            if (c == I1 && (!aW || last)) continue;
            if (c == I1 && st.sw[r] != 1) continue;
            if (st.ea[r] == 2 && !pE) continue;
            if (st.ea[r] == 1 && pE) continue;
            if (st.ea[r] == 0 && pE && c && (kindc(c) == 'B' || kindc(c) == 'O')) continue;
            if (c == O3 && !(st.ea[r] == 2 && st.etd[r] < 0)) continue;
            if (c == I3 && !(st.etd[r] >= 0 && st.etd[r] + 1 <= UG && !last)) continue;
            if (st.etd[r] >= 0 && c != I3 && st.etd[r] + 1 >= UG) continue;
            if (!pinok(PIN_F, x, r, c)) continue;
            cand[r].push_back(c);
        }
    }
    int codes[3] = {0, 0, 0};
    function<void(int)> rows = [&](int r) {
        if (r == H) {
            vector<array<int, 3>> ch[3];
            for (int q = 0; q < H; q++) {
                int c = codes[q];
                vector<int> wo = {0}, eo = {0}, mo = {0};
                if (c && c != I1 && pushes(c, 1)) {
                    if (last) wo = {count(OUTS.begin(), OUTS.end(), q) ? 1 : 0};
                    else if (isS(c)) wo = {1, 0};
                    else wo = {1};
                }
                if (ACC[c][3]) {
                    if (last) eo = {1};
                    else if (c == I3) eo = {2};
                    else if (EMAX > 0) eo = {1, 2};
                    else eo = {1};
                }
                if (c == I3) mo = EMAX >= 2 ? vector<int>{0, 1} : vector<int>{0};
                for (int w : wo) for (int e : eo) for (int m : mo) ch[q].push_back({w, e, m});
            }
            int O[3][3];
            function<void(int)> opts = [&](int q) {
                if (q == H) { FS ns; if (fstep(st, x, codes, O, ns)) cb(ns, codes); return; }
                for (auto& o : ch[q]) { O[q][0] = o[0]; O[q][1] = o[1]; O[q][2] = o[2]; opts(q + 1); }
            };
            opts(0);
            return;
        }
        for (int c : cand[r]) { codes[r] = c; rows(r + 1); }
    };
    rows(0);
}

// ------------------------------------------------------------------------------------------- backward state
struct BS {
    int acc[3], pe[3], ook[3], has[3], etw[3];
    Q G[3][6];
    int nv; int vj[6]; Vec vv[6];
    vector<Vec> caps;
    vector<int> pos;  // bitmasks over slots
};
static void benc(const BS& b, Enc& e) {
    for (int r = 0; r < H; r++) { e.u(b.acc[r]); e.u(b.pe[r]); e.i(b.ook[r]); e.u(b.has[r]); e.i(b.etw[r]); }
    for (int k = 0; k < NOUT; k++) for (int s = 0; s < NS; s++) e.q(b.G[k][s]);
    e.u(b.nv);
    for (int a = 0; a < b.nv; a++) { e.u(b.vj[a]); for (int s = 0; s < NS; s++) e.q(b.vv[a][s]); }
    e.u(b.caps.size());
    for (auto& c : b.caps) for (int s = 0; s < NS; s++) e.q(c[s]);
    e.u(b.pos.size());
    for (int m : b.pos) e.u(m);
}
static void bdec(const unsigned char* p, BS& b) {
    Dec d{p};
    for (int r = 0; r < H; r++) { b.acc[r] = (int)d.u(); b.pe[r] = (int)d.u(); b.ook[r] = (int)d.i(); b.has[r] = (int)d.u(); b.etw[r] = (int)d.i(); }
    for (int k = 0; k < NOUT; k++) for (int s = 0; s < NS; s++) b.G[k][s] = d.q();
    b.nv = (int)d.u();
    for (int a = 0; a < b.nv; a++) { b.vj[a] = (int)d.u(); for (int s = 0; s < NS; s++) b.vv[a][s] = d.q(); }
    b.caps.resize(d.u());
    for (auto& c : b.caps) for (int s = 0; s < NS; s++) c[s] = d.q();
    b.pos.resize(d.u());
    for (auto& m : b.pos) m = (int)d.u();
}
static BS bstart() {
    BS b;
    for (int r = 0; r < H; r++) { b.acc[r] = count(OUTS.begin(), OUTS.end(), r) ? 1 : 0; b.pe[r] = 0; b.ook[r] = -1; b.has[r] = 0; b.etw[r] = -1; }
    for (int k = 0; k < NOUT; k++) for (int s = 0; s < 6; s++) b.G[k][s] = Q(s == OUTS[k] ? 1 : 0);
    b.nv = 0;
    return b;
}
static bool vec_less(const Vec& a, const Vec& b) { for (int s = 0; s < NS; s++) if (a[s] != b[s]) return lexless(a[s], b[s]); return false; }
static bool vec_eq(const Vec& a, const Vec& b) { for (int s = 0; s < NS; s++) if (a[s] != b[s]) return false; return true; }
static bool vec_zero(const Vec& a) { for (int s = 0; s < NS; s++) if (a[s].n) return false; return true; }
static int supp(const Vec& a) { int m = 0; for (int s = 0; s < NS; s++) if (a[s].n) m |= 1 << s; return m; }

static bool bstep(const BS& st, int x, const int* codes, const int* pen, BS& ns) {
    (void)x;
    int nl[3] = {0, 0, 0}; char lk[3][3]; int lr[3][3]; Q share[3];
    for (int r = 0; r < H; r++) {
        int c = codes[r];
        if (!c || c == I1 || c == I3) continue;
        for (int d = 0; d < 4; d++) {
            if (!pushes(c, d)) continue;
            if (d == 1) { if (st.acc[r]) { lk[r][nl[r]] = 'W'; lr[r][nl[r]++] = r; } else if (!isS(c)) return false; }
            else if (d == 3) { if (pen[r] == 2) { lk[r][nl[r]] = 'E'; lr[r][nl[r]++] = r; } else if (!isS(c)) return false; }
            else {
                int r2 = d == 0 ? r - 1 : r + 1;
                if (r2 >= 0 && r2 < H && codes[r2] && ACC[codes[r2]][d]) { lk[r][nl[r]] = 'V'; lr[r][nl[r]++] = r2; }
                else if (!isS(c)) return false;
            }
        }
        if (!nl[r]) return false;
        share[r] = isS(c) ? mk(1, nl[r]) : ONE;
    }
    int nook[3], nhas[3]; bool close[3];
    for (int r = 0; r < H; r++) {
        int c = codes[r]; nook[r] = -1; nhas[r] = 0; close[r] = false;
        if (c == O1) { nook[r] = 0; nhas[r] = 0; }
        else if (st.ook[r] >= 0) {
            int nn = st.ook[r] + 1; int h = st.has[r] || c == I1;
            if (nn + 1 > UG) { if (!h) return false; close[r] = true; }
            else { nook[r] = nn; nhas[r] = h; }
        }
    }
    int netw[3];
    for (int r = 0; r < H; r++) {
        int c = codes[r]; netw[r] = -1;
        if (c == O3) netw[r] = -1;
        else if (c == I3) netw[r] = st.etw[r] < 0 ? 0 : st.etw[r] + 1;
        else if (st.etw[r] >= 0) netw[r] = st.etw[r] + 1;
    }
    int nopen = 0;
    for (int r = 0; r < H; r++) nopen += (pen[r] == 2) + (netw[r] >= 0);
    if (nopen > EMAX) return false;
    // old streams = st.vj (already sorted: surface first ascending then tunnels ascending)
    vector<int> tiles;
    for (int r = 0; r < H; r++) if (codes[r]) tiles.push_back(r);
    int fi[3] = {-1, -1, -1}, ui[6] = {-1, -1, -1, -1, -1, -1}, n = 0;
    for (int r : tiles) fi[r] = n++;
    for (int a = 0; a < st.nv; a++) ui[st.vj[a]] = n++;
    Mat A{};
    vector<Vec> C(n);
    for (auto& c : C) for (auto& q : c) q = Q();
    // wA[s][unknown], wC[s][q]
    Mat wA{}; Q wC[6][6];
    for (int r : tiles) {
        int c = codes[r], i = fi[r];
        if (ACC[c][1]) C[i][r] = C[i][r] + ONE;
        if (c == O1) C[i][H + r] = C[i][H + r] + ONE;
        if (st.pe[r] == 2) { if (ui[r] < 0) die("pe without stream", 3); A[i][ui[r]] = A[i][ui[r]] + ONE; }
        if (c == O3) { if (ui[3 + r] < 0) die("O3 without stream", 3); A[i][ui[3 + r]] = A[i][ui[3 + r]] + ONE; }
        for (int r2 : tiles) for (int q = 0; q < nl[r2]; q++) if (lk[r2][q] == 'V' && lr[r2][q] == r) A[i][fi[r2]] = A[i][fi[r2]] + share[r2];
        for (int q = 0; q < nl[r]; q++) if (lk[r][q] == 'W') wA[r][fi[r]] = wA[r][fi[r]] + share[r];
        if (c == I1) wA[H + r][fi[r]] = wA[H + r][fi[r]] + ONE;
    }
    for (int r = 0; r < H; r++) if (st.ook[r] >= 0 && codes[r] != O1 && !close[r]) wC[H + r][H + r] = wC[H + r][H + r] + ONE;
    for (int a = 0; a < st.nv; a++) {
        int i = ui[st.vj[a]];
        const Vec& vj = st.vv[a];
        for (int s = 0; s < NS; s++) {
            if (!vj[s].n) continue;
            for (int u = 0; u < n; u++) if (wA[s][u].n) A[i][u] = A[i][u] + vj[s] * wA[s][u];
            for (int q = 0; q < NS; q++) if (wC[s][q].n) C[i][q] = C[i][q] + vj[s] * wC[s][q];
        }
    }
    Mat M{}, inv{};
    for (int i = 0; i < n; i++) for (int k = 0; k < n; k++) M[i][k] = Q(i == k ? 1 : 0) - A[i][k];
    if (n && !inv_nonneg(n, M, inv)) return false;
    vector<Vec> Z(n);
    for (int i = 0; i < n; i++) {
        for (int q = 0; q < 6; q++) Z[i][q] = Q();
        for (int k = 0; k < n; k++) if (inv[i][k].n) for (int q = 0; q < NS; q++) if (C[k][q].n) Z[i][q] = Z[i][q] + inv[i][k] * C[k][q];
        if (vec_zero(Z[i])) return false;
    }
    Vec w[6];
    for (int s = 0; s < NS; s++) {
        for (int q = 0; q < 6; q++) w[s][q] = q < NS ? wC[s][q] : Q();
        for (int u = 0; u < n; u++) if (wA[s][u].n) for (int q = 0; q < NS; q++) if (Z[u][q].n) w[s][q] = w[s][q] + wA[s][u] * Z[u][q];
    }
    auto through = [&](const Q* row) { Vec o; for (int q = 0; q < 6; q++) o[q] = Q(); for (int s = 0; s < NS; s++) if (row[s].n) for (int q = 0; q < NS; q++) if (w[s][q].n) o[q] = o[q] + row[s] * w[s][q]; return o; };
    for (int k = 0; k < NOUT; k++) {
        Vec g = through(st.G[k]);
        if (vec_zero(g)) return false;
        for (int q = 0; q < 6; q++) ns.G[k][q] = g[q];
    }
    ns.nv = 0;
    for (int r = 0; r < H; r++) if (pen[r] == 2) {
        Vec v; for (int q = 0; q < 6; q++) v[q] = Z[fi[r]][q] * share[r];
        ns.vj[ns.nv] = r; ns.vv[ns.nv++] = v;
    }
    for (int r = 0; r < H; r++) if (netw[r] >= 0) {
        Vec v; for (int q = 0; q < 6; q++) v[q] = Q();
        if (st.etw[r] >= 0 && codes[r] != O3) for (int q = 0; q < NS; q++) v[q] = v[q] + Z[ui[3 + r]][q];
        if (codes[r] == I3) for (int q = 0; q < NS; q++) v[q] = v[q] + Z[fi[r]][q];
        if (vec_zero(v)) return false;
        ns.vj[ns.nv] = 3 + r; ns.vv[ns.nv++] = v;
    }
    vector<Vec> nc;
    for (auto& cr : st.caps) nc.push_back(through(cr.data()));
    for (int r : tiles) nc.push_back(Z[fi[r]]);
    sort(nc.begin(), nc.end(), vec_less);
    nc.erase(unique(nc.begin(), nc.end(), vec_eq), nc.end());
    ns.caps.clear();
    for (size_t a = 0; a < nc.size(); a++) {
        bool dom = false;
        for (size_t b = 0; b < nc.size() && !dom; b++) {
            if (a == b) continue;
            bool ge = true;
            for (int s = 0; s < NS; s++) if (cmpq(nc[b][s], nc[a][s]) < 0) { ge = false; break; }
            if (ge) dom = true;
        }
        if (!dom) ns.caps.push_back(nc[a]);
    }
    int wsup[6];
    for (int s = 0; s < NS; s++) wsup[s] = supp(w[s]);
    vector<int> np;
    for (int S : st.pos) {
        int m = 0;
        for (int s = 0; s < NS; s++) if ((S >> s) & 1) m |= wsup[s];
        if (!m) return false;
        np.push_back(m);
    }
    for (int r : tiles) np.push_back(supp(Z[fi[r]]));
    sort(np.begin(), np.end());
    np.erase(unique(np.begin(), np.end()), np.end());
    ns.pos.clear();
    for (int a : np) {
        bool dom = false;
        for (int b : np) if (b != a && (b & a) == b) { dom = true; break; }
        if (!dom) ns.pos.push_back(a);
    }
    for (int r = 0; r < H; r++) {
        ns.acc[r] = codes[r] && ACC[codes[r]][1] ? 1 : 0;
        ns.pe[r] = pen[r]; ns.ook[r] = nook[r]; ns.has[r] = nhas[r]; ns.etw[r] = netw[r];
    }
    return true;
}

template <class CB>
static void bsucc(const BS& st, int x, CB cb) {
    vector<int> cand[3];
    for (int r = 0; r < H; r++) for (int c = 0; c < 13; c++) {
        if (!pinok(PIN_B, x, r, c)) continue;
        if (st.pe[r] == 2 && !ACC[c][3]) continue;
        if (st.pe[r] == 1 && ACC[c][3]) continue;
        if (pushes(c, 1) && (kindc(c) == 'B' || kindc(c) == 'O') && !st.acc[r]) continue;
        if (c == O1 && st.ook[r] >= 0 && !st.has[r]) continue;
        if (c == I1 && !(st.ook[r] >= 0 && st.ook[r] + 1 <= UG)) continue;
        if (c == O3 && !(st.etw[r] >= 0 && st.etw[r] + 1 <= UG)) continue;
        if (c == I3 && st.pe[r] != 2) continue;
        if (st.etw[r] >= 0 && c != O3 && st.etw[r] + 1 >= UG) continue;
        cand[r].push_back(c);
    }
    int codes[3] = {0, 0, 0}, pen[3] = {0, 0, 0};
    function<void(int)> it = [&](int r) {
        if (r == H) { BS ns; if (bstep(st, x, codes, pen, ns)) cb(ns, codes); return; }
        for (int c : cand[r]) {
            vector<int> eo = {0};
            if (pushes(c, 3)) eo = (kindc(c) == 'B' || kindc(c) == 'O') ? vector<int>{2} : (EMAX > 0 ? vector<int>{1, 2} : vector<int>{1});
            for (int e : eo) { codes[r] = c; pen[r] = e; it(r + 1); }
        }
    };
    it(0);
}

// ------------------------------------------------------------------------------------------- layers
// A layer keeps its encoded states in 64 MB chunks (no per-state std::string), plus for each state the index of its
// parent in the previous layer and the column codes that led to it (the path is rebuilt from these when a hit prints).
static const size_t CHUNK = 64u << 20;
struct Layer {
    vector<unique_ptr<char[]>> chunks; size_t used = 0;     // bytes used in the last chunk
    vector<uint64_t> loc; vector<uint16_t> len;
    vector<uint32_t> par; vector<array<uint8_t, 3>> cod;
    size_t size() const { return loc.size(); }
    string_view get(size_t i) const { return string_view(chunks[loc[i] / CHUNK].get() + loc[i] % CHUNK, len[i]); }
    void push(const string& s, uint32_t p, const int* c) {
        if (s.size() > 65535) die("state too large", 3);
        if (chunks.empty() || used + s.size() > CHUNK) { chunks.emplace_back(new char[CHUNK]); used = 0; }
        memcpy(chunks.back().get() + used, s.data(), s.size());
        loc.push_back((uint64_t)(chunks.size() - 1) * CHUNK + used); len.push_back((uint16_t)s.size()); used += s.size();
        par.push_back(p); array<uint8_t, 3> cc{0, 0, 0}; for (int r = 0; r < H; r++) cc[r] = (uint8_t)c[r]; cod.push_back(cc);
    }
    void pop() { used -= len.back(); loc.pop_back(); len.pop_back(); par.pop_back(); cod.pop_back(); }
    void drop_states() { chunks.clear(); chunks.shrink_to_fit(); loc.clear(); loc.shrink_to_fit(); len.clear(); len.shrink_to_fit(); used = 0; }
};
// open-addressing set of state indices of one layer (exact comparison of the encoded bytes; the hash only routes)
struct IdxSet {
    const Layer* L; vector<uint64_t> slot; size_t n = 0;
    static uint64_t hs(string_view s) { uint64_t h = 1469598103934665603ULL; for (unsigned char c : s) { h ^= c; h *= 1099511628211ULL; } return h ^ (h >> 29); }
    explicit IdxSet(const Layer* l) : L(l), slot(1024, 0) {}
    void grow() { vector<uint64_t> old; old.swap(slot); slot.assign(old.size() * 2, 0); n = 0; for (uint64_t v : old) if (v) ins_raw(v); }
    void ins_raw(uint64_t v) { size_t m = slot.size() - 1, i = (size_t)(hs(L->get((uint32_t)(v >> 32) - 1)) & m); while (slot[i]) i = (i + 1) & m; slot[i] = v; n++; }
    // returns true if state idx (already pushed into L) is new; false if an equal state is present
    bool insert(uint32_t idx) {
        if ((n + 1) * 10 > slot.size() * 6) grow();
        string_view s = L->get(idx); uint64_t h = hs(s); uint32_t h32 = (uint32_t)h; size_t m = slot.size() - 1, i = (size_t)(h & m);
        while (slot[i]) { uint64_t v = slot[i]; if ((uint32_t)v == h32 && L->get((uint32_t)(v >> 32) - 1) == s) return false; i = (i + 1) & m; }
        slot[i] = ((uint64_t)(idx + 1) << 32) | h32; n++; return true;
    }
};
static unsigned long long fnv(string_view s, unsigned long long h) { for (unsigned char c : s) { h ^= c; h *= 1099511628211ULL; } return h; }
static unsigned long long layer_digest(const Layer& Ly) {   // FNV over the sorted encoded states, '\n'-separated
    vector<uint32_t> v(Ly.size()); iota(v.begin(), v.end(), 0);
    sort(v.begin(), v.end(), [&](uint32_t a, uint32_t b) { return Ly.get(a) < Ly.get(b); });
    unsigned long long h = 1469598103934665603ULL;
    for (auto p : v) { h = fnv(Ly.get(p), h); h = fnv(string_view("\n", 1), h); }
    return h;
}
static double T0;
static double now() { return chrono::duration<double>(chrono::steady_clock::now().time_since_epoch()).count() - T0; }
static long rss_mb() { FILE* f = fopen("/proc/self/status", "r"); char line[256]; long v = 0; while (fgets(line, 256, f)) if (!strncmp(line, "VmHWM:", 6)) v = atol(line + 6) / 1024; fclose(f); return v; }

static Layer fnext(const Layer& cur, int x) {
    Layer nx; IdxSet seen(&nx);
    FS st;
    for (size_t i = 0; i < cur.size(); i++) {
        string_view sv = cur.get(i); fdec((const unsigned char*)sv.data(), st);
        fsucc(st, x, [&](const FS& ns, const int* codes) {
            Enc e; fenc(ns, e);
            nx.push(e.s, (uint32_t)i, codes);
            if (!seen.insert((uint32_t)nx.size() - 1)) nx.pop();
        });
    }
    return nx;
}
static Layer bnext(const Layer& cur, int x) {
    Layer nx; IdxSet seen(&nx);
    BS st;
    for (size_t i = 0; i < cur.size(); i++) {
        string_view sv = cur.get(i); bdec((const unsigned char*)sv.data(), st);
        bsucc(st, x, [&](const BS& ns, const int* codes) {
            Enc e; benc(ns, e);
            nx.push(e.s, (uint32_t)i, codes);
            if (!seen.insert((uint32_t)nx.size() - 1)) nx.pop();
        });
    }
    return nx;
}
static Layer sorted_copy(const Layer& Ly, size_t lo = 0, size_t hi = SIZE_MAX, vector<uint32_t>* order = nullptr) {
    // the layer's states sorted by encoded bytes; returns positions lo..hi of that order (copies; parents kept)
    vector<uint32_t> idx;
    if (order && !order->empty()) idx = *order;
    else { idx.resize(Ly.size()); iota(idx.begin(), idx.end(), 0); sort(idx.begin(), idx.end(), [&](uint32_t a, uint32_t b) { return Ly.get(a) < Ly.get(b); }); if (order) *order = idx; }
    hi = min(hi, idx.size());
    Layer o; int c[3];
    for (size_t q = lo; q < hi; q++) { uint32_t i = idx[q]; for (int r = 0; r < 3; r++) c[r] = Ly.cod[i][r]; o.push(string(Ly.get(i)), Ly.par[i], c); }
    return o;
}
// path history: FH[d] = forward layer at depth d (states may be dropped, par/cod kept); BH likewise for the backward
static vector<Layer*> FH, BH;

// ------------------------------------------------------------------------------------------- join (Theorem J)
// backward rows word key
static string brows(const BS& b) { string k; for (int r = 0; r < H; r++) { k.push_back((char)b.acc[r]); k.push_back((char)b.pe[r]); k.push_back((char)(b.ook[r] + 1)); k.push_back((char)b.has[r]); k.push_back((char)(b.etw[r] + 1)); } return k; }
static bool compat_row(int sw, int ea, int chk, int etd, int accb, int pe, int ook, int has, int etw) {
    if (sw == 1 && !accb) return false;
    if (sw == 2 && accb) return false;
    if ((ea == 2) != (pe == 2)) return false;
    if (ea == 1 && pe == 1) return false;
    if (chk >= 0) { if (ook < 0 || chk + ook + 1 > UG) return false; }
    else if (ook >= 0 && !has) return false;
    if ((etd >= 0) != (etw >= 0)) return false;
    if (etd >= 0 && etd + etw + 1 > UG) return false;
    return true;
}
// backward index: rows word -> list of classes; class = (G, Vv) -> members (caps, pos, path)
struct BClass { int nv; int vj[6]; bool bad; u64 Gp[3][6]; vector<u64> Vvp; vector<uint32_t> mem; };  // exact data decoded from BL->st[mem[0]] on demand
struct BRows { vector<BClass> cls; };
static unordered_map<string, BRows> BIDX;
static vector<set<array<int, 5>>> BROWVALS;  // distinct per-row tuples present
static long long BMEMBERS = 0, BCLASSES = 0;

static void build_bindex(const Layer& bl) {
    BROWVALS.assign(H, {});
    unordered_map<string, unordered_map<string, int>> clsmap;
    BS b;
    for (size_t i = 0; i < bl.size(); i++) {
        bdec((const unsigned char*)bl.get(i).data(), b);
        string rk = brows(b);
        for (int r = 0; r < H; r++) BROWVALS[r].insert({b.acc[r], b.pe[r], b.ook[r], b.has[r], b.etw[r]});
        Enc e; for (int k = 0; k < NOUT; k++) for (int s = 0; s < NS; s++) e.q(b.G[k][s]);
        e.u(b.nv); for (int a = 0; a < b.nv; a++) { e.u(b.vj[a]); for (int s = 0; s < NS; s++) e.q(b.vv[a][s]); }
        BRows& R = BIDX[rk];
        auto& cm = clsmap[rk];
        auto it = cm.find(e.s);
        int ci;
        if (it == cm.end()) {
            ci = (int)R.cls.size(); cm[e.s] = ci; R.cls.emplace_back();
            BClass& c = R.cls.back();
            c.nv = b.nv; for (int a = 0; a < b.nv; a++) c.vj[a] = b.vj[a]; c.Vvp.assign(6 * b.nv, 0);
            MBAD = false; for (int k = 0; k < NOUT; k++) for (int s = 0; s < NS; s++) c.Gp[k][s] = tom(b.G[k][s]);
            for (int a = 0; a < b.nv; a++) for (int s = 0; s < NS; s++) c.Vvp[a * 6 + s] = tom(b.vv[a][s]);
            c.bad = MBAD;
            BCLASSES++;
        } else ci = it->second;
        R.cls[ci].mem.push_back((uint32_t)i);
        BMEMBERS++;
    }
}

static bool MODOFF = false;
struct Stats { long long hits_mixed = 0, mod_reject = 0, mod_sing = 0, rowpairs = 0, classpairs = 0, inv_fail = 0, x_fail = 0, mt_fail = 0, mt_pass = 0, memberpairs = 0, hits = 0, hits_e[8] = {0}; long long fstates = 0, fclasses = 0; };
static Stats ST;
static bool MIXEDONLY = false; static int FDEPTH = 0;
static FILE* HITF = nullptr; static long long MAXHITS = 100;
static const Layer* BL = nullptr;

static long long NEMIT = 0;
static void emit_hit(int fdepth, uint32_t fpar, const array<uint8_t, 3>& fcod, uint32_t bid) {
    if (!HITF || NEMIT >= MAXHITS) return;
    NEMIT++;
    vector<vector<int>> g(H, vector<int>(W, 0));
    // forward: the final state sits at depth fdepth (column W - fdepth); walk its parents back to depth 1 (column W-1)
    for (int r = 0; r < H; r++) g[r][W - fdepth] = fcod[r];
    uint32_t p = fpar;
    for (int d = fdepth - 1; d >= 1; d--) { for (int r = 0; r < H; r++) g[r][W - d] = FH[d]->cod[p][r]; p = FH[d]->par[p]; }
    // backward: depth L sits at column L-1
    uint32_t q = bid;
    for (int d = L; d >= 1; d--) { for (int r = 0; r < H; r++) g[r][d - 1] = BH[d]->cod[q][r]; q = BH[d]->par[q]; }
    fprintf(HITF, "box %d %d\n", W, H);
    for (int r = 0; r < H; r++) { for (int x = 0; x < W; x++) fprintf(HITF, "%s%s", x ? " " : "", CODES[g[r][x]]); fprintf(HITF, "\n"); }
    fprintf(HITF, "--\n");
}

// forward batch: rows word -> B key -> (t,V) key -> members (defs, path)
struct FMember { vector<Def> defs; uint32_t par; array<uint8_t, 3> cod; };
struct FTV { Q t[6]; vector<Vec> V; vector<FMember> mem; u64 tp[6]; vector<array<u64, 6>> Vp; bool bad; };
struct FB { Q B[6][6]; vector<FTV> tv; unordered_map<string, int> tvmap; u64 Bp[6][6]; bool bad; };
struct FRows { int sw[3], ea[3], chk[3], etd[3]; vector<FB> bs; unordered_map<string, int> bmap; };

static void join_batch(unordered_map<string, FRows>& FR) {
    for (auto& kv : FR) {
        FRows& fr = kv.second;
        for (auto& fb : fr.bs) for (auto& tv : fb.tv) { ST.fclasses++; (void)tv; }
        // enumerate compatible backward rows words
        vector<vector<array<int, 5>>> opts(H);
        for (int r = 0; r < H; r++) for (auto& bv : BROWVALS[r]) if (compat_row(fr.sw[r], fr.ea[r], fr.chk[r], fr.etd[r], bv[0], bv[1], bv[2], bv[3], bv[4])) opts[r].push_back(bv);
        vector<int> ix(H, 0);
        bool empty = false; for (int r = 0; r < H; r++) if (opts[r].empty()) empty = true;
        if (empty) continue;
        while (true) {
            string rk;
            for (int r = 0; r < H; r++) { auto& v = opts[r][ix[r]]; rk.push_back((char)v[0]); rk.push_back((char)v[1]); rk.push_back((char)(v[2] + 1)); rk.push_back((char)v[3]); rk.push_back((char)(v[4] + 1)); }
            auto it = BIDX.find(rk);
            if (it != BIDX.end()) {
                ST.rowpairs++;
                BRows& br = it->second;
                for (auto& bc : br.cls) {
                    int e = bc.nv; int* J = bc.vj;
                    for (auto& fb : fr.bs) {
                        ST.classpairs++;
                        // fopen subset of J
                        for (int s = 0; s < NS; s++) for (int j = 0; j < 6; j++) if (fb.B[s][j].n) { bool in = false; for (int a = 0; a < e; a++) if (J[a] == j) in = true; if (!in) die("forward stream not open in backward", 3); }
                        // ---- modular prefilter of (5) (skipped under the negative controls)
                        static vector<char> pass; pass.assign(fb.tv.size(), 1);
                        bool usemod = !MODOFF && !CTRL_NOX && !CTRL_DROPCAP && !CTRL_NOMT && !bc.bad && !fb.bad;
                        if (usemod) {
                            u64 Mp[6][6]; bool sing = false;
                            for (int s = 0; s < NS; s++) for (int q = 0; q < NS; q++) Mp[s][q] = s == q;
                            if (e) {
                                u64 A[6][12];
                                for (int a = 0; a < e; a++) for (int c = 0; c < e; c++) { u64 p = 0; for (int s = 0; s < NS; s++) p = madd(p, mmul(bc.Vvp[a * 6 + s], fb.Bp[s][J[c]])); A[a][c] = msub(a == c, p); A[a][e + c] = a == c; }
                                for (int c = 0; c < e && !sing; c++) {
                                    int p = -1; for (int i = c; i < e; i++) if (A[i][c]) { p = i; break; }
                                    if (p < 0) { sing = true; break; }
                                    if (p != c) for (int j = 0; j < 2 * e; j++) swap(A[c][j], A[p][j]);
                                    u64 iv = minv(A[c][c]); for (int j = 0; j < 2 * e; j++) A[c][j] = mmul(A[c][j], iv);
                                    for (int i = 0; i < e; i++) if (i != c && A[i][c]) { u64 g = A[i][c]; for (int j = 0; j < 2 * e; j++) A[i][j] = msub(A[i][j], mmul(g, A[c][j])); }
                                }
                                if (!sing) {
                                    u64 BI[6][6];
                                    for (int s = 0; s < NS; s++) for (int c = 0; c < e; c++) { u64 a0 = 0; for (int a = 0; a < e; a++) a0 = madd(a0, mmul(fb.Bp[s][J[a]], A[a][e + c])); BI[s][c] = a0; }
                                    for (int s = 0; s < NS; s++) for (int q = 0; q < NS; q++) { u64 a0 = Mp[s][q]; for (int c = 0; c < e; c++) a0 = madd(a0, mmul(BI[s][c], bc.Vvp[c * 6 + q])); Mp[s][q] = a0; }
                                }
                            }
                            if (!sing) {
                                u64 gp[3][6], tg[3];
                                for (int k = 0; k < NOUT; k++) { tg[k] = tom(TARGET[k]); for (int q = 0; q < NS; q++) { u64 a0 = 0; for (int s = 0; s < NS; s++) a0 = madd(a0, mmul(bc.Gp[k][s], Mp[s][q])); gp[k][q] = a0; } }
                                bool any = false;
                                for (size_t ti = 0; ti < fb.tv.size(); ti++) {
                                    const FTV& tv = fb.tv[ti];
                                    if (tv.bad) { any = true; continue; }
                                    bool ok = true;
                                    for (int k = 0; k < NOUT && ok; k++) {
                                        u64 a0 = 0; for (int q = 0; q < NS; q++) a0 = madd(a0, mmul(gp[k][q], tv.tp[q]));
                                        if (a0 != tg[k]) { ok = false; break; }
                                        for (auto& v : tv.Vp) { u64 b0 = 0; for (int q = 0; q < NS; q++) b0 = madd(b0, mmul(gp[k][q], v[q])); if (b0) { ok = false; break; } }
                                    }
                                    if (!ok) { pass[ti] = 0; ST.mod_reject++; } else any = true;
                                }
                                if (!any) continue;
                            } else ST.mod_sing++;
                        }
                        static BS bx; bdec((const unsigned char*)BL->get(bc.mem[0]).data(), bx);
                        static vector<BS> bms; bool bms_ok = false;
                        // Bm[s][a]
                        Q Bm[6][6];
                        for (int s = 0; s < NS; s++) for (int a = 0; a < e; a++) Bm[s][a] = fb.B[s][J[a]];
                        Mat inv{};
                        Q Mm[6][6];
                        if (e) {
                            Mat IP{};
                            for (int a = 0; a < e; a++) for (int c = 0; c < e; c++) { Q p; for (int s = 0; s < NS; s++) if (bx.vv[a][s].n && Bm[s][c].n) p = p + bx.vv[a][s] * Bm[s][c]; IP[a][c] = Q(a == c ? 1 : 0) - p; }
                            if (!inv_nonneg(e, IP, inv)) { ST.inv_fail++; continue; }
                        }
                        // M = I + B inv Vv
                        for (int s = 0; s < NS; s++) for (int q = 0; q < NS; q++) Mm[s][q] = Q(s == q ? 1 : 0);
                        if (e && !CTRL_NOMT) {
                            Q BI[6][6];
                            for (int s = 0; s < NS; s++) for (int c = 0; c < e; c++) { Q a0; for (int a = 0; a < e; a++) if (Bm[s][a].n && inv[a][c].n) a0 = a0 + Bm[s][a] * inv[a][c]; BI[s][c] = a0; }
                            for (int s = 0; s < NS; s++) for (int q = 0; q < NS; q++) { Q a0 = Mm[s][q]; for (int c = 0; c < e; c++) if (BI[s][c].n && bx.vv[c][q].n) a0 = a0 + BI[s][c] * bx.vv[c][q]; Mm[s][q] = a0; }
                        }
                        Vec gM[3];
                        for (int k = 0; k < NOUT; k++) for (int q = 0; q < 6; q++) { Q a0; if (q < NS) for (int s = 0; s < NS; s++) if (bx.G[k][s].n && Mm[s][q].n) a0 = a0 + bx.G[k][s] * Mm[s][q]; gM[k][q] = a0; }
                        for (size_t ti = 0; ti < fb.tv.size(); ti++) {
                            if (!pass[ti]) continue;
                            auto& tv = fb.tv[ti];
                            // X = inv * (Vv t)
                            Q X[6];
                            bool ok = true;
                            if (e) {
                                Q Vt[6];
                                for (int a = 0; a < e; a++) { Q a0; for (int s = 0; s < NS; s++) if (bx.vv[a][s].n && tv.t[s].n) a0 = a0 + bx.vv[a][s] * tv.t[s]; Vt[a] = a0; }
                                for (int a = 0; a < e; a++) { Q a0; for (int c = 0; c < e; c++) if (inv[a][c].n && Vt[c].n) a0 = a0 + inv[a][c] * Vt[c]; X[a] = a0; if (sgn(a0) <= 0) ok = false; }
                            }
                            if (!ok) { ST.x_fail++; continue; }
                            // (5)
                            for (int k = 0; k < NOUT && ok; k++) {
                                Q a0; for (int q = 0; q < NS; q++) if (gM[k][q].n && tv.t[q].n) a0 = a0 + gM[k][q] * tv.t[q];
                                if (a0 != TARGET[k]) { ok = false; break; }
                                for (auto& v : tv.V) { Q b0; for (int q = 0; q < NS; q++) if (gM[k][q].n && v[q].n) b0 = b0 + gM[k][q] * v[q]; if (b0.n) { ok = false; break; } }
                            }
                            if (!ok) { ST.mt_fail++; continue; }
                            ST.mt_pass++;
                            Q T[6];
                            for (int s = 0; s < NS; s++) { Q a0 = tv.t[s]; if (!CTRL_NOX) for (int a = 0; a < e; a++) if (Bm[s][a].n) a0 = a0 + Bm[s][a] * X[a]; T[s] = a0; }
                            int Tpos = 0; for (int s = 0; s < NS; s++) if (sgn(T[s]) > 0) Tpos |= 1 << s;
                            Q Xd[6]; for (int a = 0; a < e; a++) Xd[J[a]] = X[a];
                            for (auto& fm : tv.mem) {
                                bool fok = true;
                                for (auto& df : fm.defs) { Q a0 = df.c0; for (int j = 0; j < 6; j++) if (df.b[j].n) a0 = a0 + df.b[j] * Xd[j]; if (cmpq(a0, ONE) > 0) { fok = false; break; } }
                                if (!fok) continue;
                                if (!bms_ok) { bms.resize(bc.mem.size()); for (size_t q = 0; q < bc.mem.size(); q++) bdec((const unsigned char*)BL->get(bc.mem[q]).data(), bms[q]); bms_ok = true; }
                                for (size_t q = 0; q < bc.mem.size(); q++) {
                                    const BS& bm = bms[q];
                                    ST.memberpairs++;
                                    bool bok = true;
                                    for (int S : bm.pos) if (!(S & Tpos)) { bok = false; break; }
                                    if (!bok) continue;
                                    if (!CTRL_DROPCAP) for (auto& c : bm.caps) { Q a0; for (int s = 0; s < NS; s++) if (c[s].n && T[s].n) a0 = a0 + c[s] * T[s]; if (cmpq(a0, ONE) > 0) { bok = false; break; } }
                                    if (!bok) continue;
                                    ST.hits++; ST.hits_e[e]++;
                                    bool hs = false, ht = false; for (int a = 0; a < e; a++) { if (J[a] < 3) hs = true; else ht = true; }
                                    if (hs && ht) ST.hits_mixed++;
                                    if (!MIXEDONLY || (hs && ht)) emit_hit(FDEPTH, fm.par, fm.cod, bc.mem[q]);
                                }
                            }
                        }
                    }
                }
            }
            int r = H - 1;
            while (r >= 0) { if (++ix[r] < (int)opts[r].size()) break; ix[r] = 0; r--; }
            if (r < 0) break;
        }
    }
}
static void add_fstate(unordered_map<string, FRows>& FR, const FS& f, uint32_t par, const int* codes) {
    string rk; for (int r = 0; r < H; r++) { rk.push_back((char)f.sw[r]); rk.push_back((char)f.ea[r]); rk.push_back((char)(f.chk[r] + 1)); rk.push_back((char)(f.etd[r] + 1)); }
    auto it = FR.find(rk);
    if (it == FR.end()) { it = FR.emplace(rk, FRows()).first; for (int r = 0; r < H; r++) { it->second.sw[r] = f.sw[r]; it->second.ea[r] = f.ea[r]; it->second.chk[r] = f.chk[r]; it->second.etd[r] = f.etd[r]; } }
    FRows& fr = it->second;
    Enc eb; for (int s = 0; s < NS; s++) for (int j = 0; j < 6; j++) eb.q(f.B[s][j]);
    auto bi = fr.bmap.find(eb.s);
    int b;
    if (bi == fr.bmap.end()) { b = (int)fr.bs.size(); fr.bmap[eb.s] = b; fr.bs.emplace_back(); for (int s = 0; s < 6; s++) for (int j = 0; j < 6; j++) fr.bs.back().B[s][j] = f.B[s][j];
        MBAD = false; for (int s = 0; s < 6; s++) for (int j = 0; j < 6; j++) fr.bs.back().Bp[s][j] = tom(f.B[s][j]); fr.bs.back().bad = MBAD; }
    else b = bi->second;
    FB& fb = fr.bs[b];
    Enc et; for (int s = 0; s < NS; s++) et.q(f.t[s]); et.u(f.V.size()); for (auto& v : f.V) for (int s = 0; s < NS; s++) et.q(v[s]);
    auto ti = fb.tvmap.find(et.s);
    int t;
    if (ti == fb.tvmap.end()) { t = (int)fb.tv.size(); fb.tvmap[et.s] = t; fb.tv.emplace_back(); for (int s = 0; s < 6; s++) fb.tv.back().t[s] = f.t[s]; fb.tv.back().V = f.V;
        MBAD = false; FTV& z = fb.tv.back(); for (int s = 0; s < 6; s++) z.tp[s] = tom(f.t[s]);
        for (auto& v : f.V) { array<u64, 6> m; for (int s = 0; s < 6; s++) m[s] = tom(v[s]); z.Vp.push_back(m); } z.bad = MBAD; }
    else t = ti->second;
    array<uint8_t, 3> cc{0, 0, 0}; for (int r = 0; r < H; r++) cc[r] = (uint8_t)codes[r];
    fb.tv[t].mem.push_back({f.defs, par, cc});
    ST.fstates++;
}

// ------------------------------------------------------------------------------------------- main
static vector<int> parse_list(const string& s) { vector<int> v; stringstream ss(s); string t; while (getline(ss, t, ',')) v.push_back(stoi(t)); return v; }
static void read_pin(const string& fn) {
    ifstream in(fn); string line; int y = 0;
    while (getline(in, line)) {
        if (line.empty() || line.rfind("box", 0) == 0) continue;
        if (line.rfind("--", 0) == 0) break;
        stringstream ss(line); string tok; int x = 0;
        while (ss >> tok) {
            int c = -2;
            if (tok == "**") c = -1;
            else for (int k = 0; k < 13; k++) if (tok == CODES[k]) c = k;
            if (c == -2) die("bad pin token", 2);
            PIN[{x, y}] = c; x++;
        }
        if (x != W) die("pin width mismatch", 2);
        y++;
    }
    if (y != H) die("pin height mismatch", 2);
}

int main(int argc, char** argv) {
    T0 = 0; T0 = now();
    init_pieces();
    vector<string> a(argv + 1, argv + argc);
    auto opt = [&](const string& k, const string& d) { for (size_t i = 0; i + 1 < a.size(); i++) if (a[i] == k) { string v = a[i + 1]; a.erase(a.begin() + i, a.begin() + i + 2); return v; } return d; };
    auto flag = [&](const string& k) { for (size_t i = 0; i < a.size(); i++) if (a[i] == k) { a.erase(a.begin() + i); return true; } return false; };
    string ins = opt("--in", ""), outs = opt("--out", ""), shard = opt("--shard", ""), pinf = opt("--pin", ""), pside = opt("--pinside", "fb");
    string hitsf = opt("--hits", ""), ctrl = opt("--ctrl", ""), findpin = opt("--findpin", "");
    int shardlayer = stoi(opt("--shardlayer", "0")); long long batch = stoll(opt("--batch", "2000000")); MAXHITS = stoll(opt("--maxhits", "100"));
    int fwdonly = stoi(opt("--fwdonly", "0"));
    bool digests = !flag("--nodigest"); MODOFF = flag("--nomod"); MIXEDONLY = flag("--mixedonly");
    if (a.size() != 5) { printf("usage: aurepc N H W L EMAX [options]\n"); return 2; }
    N_ = stoi(a[0]); H = stoi(a[1]); W = stoi(a[2]); L = stoi(a[3]); EMAX = stoi(a[4]);
    if (H > 3 || H < 1) die("H must be 1..3", 2);
    NS = 2 * H;
    INS = ins.empty() ? vector<int>() : parse_list(ins); OUTS = outs.empty() ? vector<int>() : parse_list(outs);
    if (ins.empty()) for (int r = 0; r < N_; r++) INS.push_back(r);
    if (outs.empty()) for (int r = 0; r < N_; r++) OUTS.push_back(r);
    NOUT = (int)OUTS.size();
    for (int k = 0; k < NOUT; k++) TARGET[k] = ONE;
    if (ctrl == "nox") CTRL_NOX = true; else if (ctrl == "dropcap") CTRL_DROPCAP = true; else if (ctrl == "nomt") CTRL_NOMT = true; else if (!ctrl.empty()) die("bad ctrl", 2);
    if (!pinf.empty()) { read_pin(pinf); PIN_F = pside.find('f') != string::npos; PIN_B = pside.find('b') != string::npos; }
    vector<int> SH; int K = 1;
    if (!shard.empty()) {
        K = stoi(shard.substr(shard.find('/') + 1));
        string ks = shard.substr(0, shard.find('/')); stringstream ss(ks); string it;
        while (getline(ss, it, ',')) {
            size_t dash = it.find('-');
            int a0 = stoi(it.substr(0, dash)), a1 = dash == string::npos ? a0 : stoi(it.substr(dash + 1));
            for (int q = a0; q <= a1; q++) SH.push_back(q);
        }
        for (size_t q = 0; q < SH.size(); q++) if (SH[q] < 0 || SH[q] >= K || (q && SH[q] <= SH[q - 1])) die("bad shard list (must be increasing, within 0..K-1)", 2);
        if (shardlayer < 1 || SH.empty()) die("bad shard", 2);
    } else SH = {0};
    int nfwd = W - L;  // forward columns W-1..L, depths 1..nfwd
    if (K > 1 && shardlayer > nfwd - 1) die("shard layer must lie before the last forward column", 2);
    printf("ARGS N %d H %d W %d L %d EMAX %d in %s out %s shards %s/%d layer %d batch %lld ctrl %s pin %s/%s\n", N_, H, W, L, EMAX, ins.c_str(), outs.c_str(), shard.empty() ? "0" : shard.substr(0, shard.find('/')).c_str(), K, shardlayer, batch, ctrl.empty() ? "-" : ctrl.c_str(), pinf.empty() ? "-" : pinf.c_str(), pside.c_str());
#ifdef AUREPC_SRC
    printf("BUILD aurepc source sha256 %s\n", AUREPC_SRC);
#endif
    if (!hitsf.empty()) HITF = fopen(hitsf.c_str(), "w");
    int zc[3] = {0, 0, 0};
    // ---- backward
    BH.assign(L + 1, nullptr);
    if (!fwdonly) {
        Layer* cur = new Layer; { BS b0 = bstart(); Enc e; benc(b0, e); cur->push(e.s, 0, zc); } BH[0] = cur;
        for (int x = 0; x < L; x++) {
            Layer* nx = new Layer(bnext(*cur, x)); BH[x + 1] = nx; cur->drop_states(); cur = nx;
            long by[8] = {0};
            for (size_t i = 0; i < cur->size(); i++) { BS b; bdec((const unsigned char*)cur->get(i).data(), b); by[min(b.nv, 7)]++; }
            printf("LAYER b %d col %d states %zu open-streams 0:%ld 1:%ld 2:%ld 3+:%ld", x + 1, x, cur->size(), by[0], by[1], by[2], by[3] + by[4] + by[5] + by[6] + by[7]);
            if (digests) printf(" digest %016llx", layer_digest(*cur));
            printf(" t %.1f rss %ld\n", now(), rss_mb()); fflush(stdout);
            if (!cur->size()) break;
        }
        build_bindex(*cur);
        printf("BINDEX members %lld classes %lld rows words %zu t %.1f rss %ld\n", BMEMBERS, BCLASSES, BIDX.size(), now(), rss_mb()); fflush(stdout);
        BL = cur;
    }
    // ---- forward
    FH.assign(nfwd + 1, nullptr);
    Layer* f0 = new Layer; { FS s0 = fstart(); Enc e; fenc(s0, e); f0->push(e.s, 0, zc); } FH[0] = f0;
    auto print_f = [&](int depth, int x, const Layer& Ly, bool dg) {
        long by[8] = {0};
        for (size_t i = 0; i < Ly.size(); i++) { FS f; fdec((const unsigned char*)Ly.get(i).data(), f); int o = 0; for (int r = 0; r < H; r++) o += (f.ea[r] == 2) + (f.etd[r] >= 0); by[min(o, 7)]++; }
        printf("LAYER f %d col %d states %zu open-streams 0:%ld 1:%ld 2:%ld 3+:%ld", depth, x, Ly.size(), by[0], by[1], by[2], by[3] + by[4] + by[5] + by[6] + by[7]);
        if (dg) printf(" digest %016llx", layer_digest(Ly));
        printf(" t %.1f rss %ld\n", now(), rss_mb()); fflush(stdout);
    };
    int S = K > 1 ? shardlayer : 0;
    Layer* cur = f0;
    for (int d = 1; d <= S || (fwdonly && d <= fwdonly && K == 1); d++) {
        Layer* nx = new Layer(fnext(*cur, W - d)); FH[d] = nx; if (cur != f0) cur->drop_states(); cur = nx;
        print_f(d, W - d, *cur, digests);
        if (fwdonly && d >= fwdonly) { printf("FWDONLY stop t %.1f rss %ld\n", now(), rss_mb()); return 0; }
        if (!cur->size()) break;
    }
    Layer* full = cur;  // depth S (or f0 when not sharded)
    vector<uint32_t> order;
    if (!findpin.empty()) {
        if (K == 1) die("--findpin needs --shard and --shardlayer", 2);
        Layer tmp = sorted_copy(*full, 0, 0, &order);
        map<pair<int, int>, int> savep = PIN; bool sf = PIN_F;
        PIN.clear(); read_pin(findpin); PIN_F = true;
        Layer pl; { FS s0 = fstart(); Enc e; fenc(s0, e); pl.push(e.s, 0, zc); }
        for (int d = 1; d <= S; d++) pl = fnext(pl, W - d);
        for (size_t i = 0; i < pl.size(); i++) {
            string_view s = pl.get(i);
            auto itp = lower_bound(order.begin(), order.end(), s, [&](uint32_t a, string_view b) { return full->get(a) < b; });
            long long idx = (itp != order.end() && full->get(*itp) == s) ? (long long)(itp - order.begin()) : -1;
            long long n = (long long)order.size(), sh = -1;
            if (idx >= 0) for (int q = 0; q < K; q++) if (n * q / K <= idx && idx < n * (q + 1) / K) sh = q;
            printf("FINDPIN layer %d index %lld of %lld -> shard %lld of %d\n", S, idx, n, sh, K);
        }
        PIN = savep; PIN_F = sf;
        return 0;
    }
    if (fwdonly) { printf("FWDONLY done t %.1f rss %ld\n", now(), rss_mb()); return 0; }
    long long allhits = 0, alljoined = 0; int ndone = 0;
    for (int k : SH) {
        ST = Stats();
        Layer* sh = full;
        if (K > 1) {
            size_t n = full->size(), lo = n * k / K, hi = n * (k + 1) / K;
            sh = new Layer(sorted_copy(*full, lo, hi, &order)); FH[S] = sh;
            printf("FSHARD %d/%d layer %d states %zu..%zu of %zu digest %016llx t %.1f\n", k, K, S, lo, hi, n, layer_digest(*sh), now()); fflush(stdout);
        }
        Layer* c = sh; vector<Layer*> mine;
        long long nbatches = 0, ftotal = 0;
        for (int d = S + 1; d <= nfwd; d++) {
            int x = W - d;
            if (d < nfwd) {
                Layer* nx = new Layer(fnext(*c, x)); FH[d] = nx; mine.push_back(nx);
                if (c != full && c != f0) c->drop_states();
                c = nx;
                print_f(d, x, *c, digests && K == 1);
                if (!c->size()) break;
            } else {
                FDEPTH = d;
                unordered_map<string, FRows> FR;
                Layer bt; IdxSet* seen = new IdxSet(&bt);
                long long inb = 0;
                auto flush = [&]() {
                    if (!inb) return;
                    nbatches++;
                    join_batch(FR);
                    printf("JBATCH %lld forward states %lld t %.1f rss %ld hits %lld\n", nbatches, inb, now(), rss_mb(), ST.hits); fflush(stdout);
                    FR.clear(); delete seen; bt = Layer(); seen = new IdxSet(&bt); inb = 0;
                };
                FS st;
                for (size_t q = 0; q < c->size(); q++) {
                    fdec((const unsigned char*)c->get(q).data(), st);
                    fsucc(st, x, [&](const FS& ns, const int* codes) {
                        Enc e; fenc(ns, e);
                        bt.push(e.s, (uint32_t)q, codes);
                        if (!seen->insert((uint32_t)bt.size() - 1)) { bt.pop(); return; }
                        add_fstate(FR, ns, (uint32_t)q, codes); inb++; ftotal++;
                    });
                    if (inb >= batch) flush();
                }
                flush();
                delete seen;
                printf("LAYER f %d col %d (last, joined in %lld batches, states per batch deduplicated) states %lld t %.1f\n", d, x, nbatches, ftotal, now());
            }
        }
        printf("JOIN line %d: mod-rejected %lld mod-singular %lld rowword pairs %lld class pairs %lld inv-fail %lld X-fail %lld orth-fail %lld orth-pass %lld member pairs %lld hits %lld by e %lld/%lld/%lld/%lld/%lld/%lld/%lld\n",
               L, ST.mod_reject, ST.mod_sing, ST.rowpairs, ST.classpairs, ST.inv_fail, ST.x_fail, ST.mt_fail, ST.mt_pass, ST.memberpairs, ST.hits, ST.hits_e[0], ST.hits_e[1], ST.hits_e[2], ST.hits_e[3], ST.hits_e[4], ST.hits_e[5], ST.hits_e[6]);
        printf("MIXED hits with a surface east stream and an east tunnel both open at line %d: %lld\n", L, ST.hits_mixed);
        printf("COVERAGE forward states joined %lld in %lld batches, shard %d/%d at layer %d\n", ftotal, nbatches, k, K, S);
        printf("SHARDRESULT %d/%d %s joined %lld hits %lld t %.1f rss %ld\n", k, K, ST.hits ? "FOUND" : "INF", ftotal, ST.hits, now(), rss_mb()); fflush(stdout);
        allhits += ST.hits; alljoined += ftotal; ndone++;
        for (Layer* m : mine) delete m;
        if (sh != full) { delete sh; FH[S] = full; }
    }
    printf("RESULT aurepc N %d H %d W %d L %d EMAX %d shards %d of %d done -> %s joined %lld hits %lld t %.1f maxrss %ld MB\n", N_, H, W, L, EMAX, ndone, (int)SH.size(), allhits ? "FOUND" : "INF", alljoined, allhits, now(), rss_mb());
    if (HITF) fclose(HITF);
    return 0;
}
