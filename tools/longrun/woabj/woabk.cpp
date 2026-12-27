// 18.AE woabk (revision of woabj de78b8ed; built by mk_woabk.py, the diff is the whole change):
// --rowprune: ROWS-REACHABILITY PRUNE at line L+1. After the backward live set at line L is built, every live state is
//   expanded by one more column (column L, the same bsucc and pin filter) and the distinct backward ROWS WORDS at line L+1
//   are collected (table R). A forward state emitted at line L+1 (the forward layer that places column L+1) is dropped if
//   no word of R is row-compatible with it (the join's own rows predicate, Theorem J (1)). Lemma R (for the auditor):
//   every forward state at line L+1 that extends to a valid in-scope layout is row-compatible with some word of R.
//   --rowtab F loads R from F (written by --rowtabout F; the header binds N, H, in, out, EMAX, L and the pin file);
//   --rowtabcheck recomputes R and dies unless it equals the loaded table. Not allowed with --dropcap/--nomt/--nox/--tout,
//   nor with --classii/--srcshard/--hashlast (they filter the backward set; Lemma D' needs the full live set).
// --nmrecheck R: every R-th integer non-M rejection of the fast path is re-tested on the exact rational path; a
//   disagreement aborts. Printed as NMCOVERAGE.
// --pin: a column whose every row is ** is left free (partial pin).
// Deep-run options (indexed join only): --mirror (forward mirror-canonical; the unmirrored backward live set is closed under
// mirror up to dominance, so it needs no images; --bmirror adds them as a control), --fshard k/K [--fshardlayer S, default 6] (expand only the sources si % K == k of forward layer S; the union over k
// covers every layout; states reachable from several parts are joined in each), --batch B (join the last forward layer in
// parts of at most about B distinct states, never storing all of it), --time T (stop with UNKNOWN, exit 4; never INF).
// 18.AE woabj: the INDEXED open-stream join (work in progress; starts as a copy of woabx.cpp 71ad507c). Mode bcls L: backward class records (--hashout F).
// 18.AE woabx = woab2.cpp + the OPEN-STREAM JOIN: a forward and a backward state join at line L with any number e of
// open east streams crossing L. Per item c: y_c = k_c + B x_c (forward, k_c = known slot flows), x_c = Vv y_c (backward).
// P = Vv B (e x e); accept only if (I - P)^-1 exists and is >= 0; then y_c = M k_c with M = I + B (I-P)^-1 Vv, stream
// totals X = (I-P)^-1 Vv t, slot totals T = t + B X. Exact conditions: rows compatible (stream rows equal on both sides,
// tunnel reach), X_j > 0, every POS mask meets supp(T), M^T U orthogonal to span(V, t), backward caps c.T <= 1, forward
// deferred caps c0 + b.X <= 1. e = 0 gives the woab2 east-free join (M = I). --eastfree restricts to e = 0 (old join).
// NEGATIVE CONTROLS: --nomt (use U instead of M^T U), --nox (slot totals T = t, ignoring the returning stream flow), --dropcap.
// --tout a/b,..: N = 1 and K outputs with these shares: the backward keeps the K output columns G_o EXPLICITLY (not the
// span U) and the join tests (M^T G_o).t = share_o.
// 18.AD woab2 = woab.cpp + backward cap-containment dominance (the wo2 rule badd/cap_contained: within equal
// (rows, U, Vv, POS) a state whose capacity region is contained in another's is dropped; option --nodom turns it off).
// 18.AD: two-ended exact search WITH east links (H <= 3). Research code, not a signed build.
// Forward half = woe.cpp (east streams as virtual inputs). Backward half (this file): east streams as virtual OUTPUTS.
// Backward sweep west -> east. The line between column x-1 (done) and x (next) holds, as in wo2: the column span U of
// (G - mean) over the line's 2H west-moving slots (G[s][o] = share of a unit in slot s that reaches output o), POS masks
// and capacity vectors (expected visits of a tile per unit of each slot). New here: for each OPEN east stream j crossing
// the line (surface at row r, or an east tunnel whose entrances I3 are placed and whose exit O3 is not), the column
// Vv[j][s] = share of a unit in slot s that leaves the placed region through j.
// Column step: a unit entering a column-x tile is routed (a[] over old slots and new streams; b[] = visits of column-x
// tiles). Each old stream j enters the column (surface: at its tile; tunnel: at O3, or passes on). For any quantity q
// given per unit on the old slots: pi = (I - Psi)^-1 (Af q + d), Psi[j][k] = Af[j] . Vv[k], q~ = q + sum_j Vv[j] pi_j,
// new[s] = D[s] . q~ + (direct column-x part). Accepted only if (I - Psi)^-1 >= 0 (same M-matrix rule as the forward).
// Join (Class I): only at a line with NO open east stream on either side; there wo2's exact join applies unchanged
// (the AA1 premises hold at an east-free line: net west flow per item = 1, rows of G sum to 1).
// Modes: woab bcount N H W ncols EMAX [--in] [--out]
//        woab mitm N H W L EMAX [--in] [--out] [--maxhits K] [--pin grid] [--dropcap = NEGATIVE CONTROL: ignore capacities at the join]   join at line L (forward columns W-1..L, backward 0..L-1)
// Every printed GRID must be exact_checked (woe_check.py). No mirror reduction in this file.
#define WOE_NO_MAIN
#include "woe.cpp"

static V6 v6z() { V6 v; return v; }
bool GEXPL = false; vector<Q> TOUTV;
static V6 v6add(const V6& a, const V6& b) { V6 r; for (int i = 0; i < NS; i++) r[i] = add(a[i], b[i]); return r; }
static V6 v6mul(const V6& a, Q s) { V6 r; for (int i = 0; i < NS; i++) r[i] = mul(a[i], s); return r; }
static Q v6dot(const V6& a, const V6& b) { Q s; for (int i = 0; i < NS; i++) if (a[i].n && b[i].n) s = add(s, mul(a[i], b[i])); return s; }
static bool v6zero(const V6& a) { for (int i = 0; i < NS; i++) if (a[i].n) return false; return true; }
static int v6mask(const V6& a) { int m = 0; for (int i = 0; i < NS; i++) if (a[i].n) m |= 1 << i; return m; }

struct BE {
    int acc[3] = {0, 0, 0};      // tile at x-1 accepts W-moving items from x: 0 no, 1 yes, 2 yes and x MUST push W into it
    int pe[3] = {0, 0, 0};       // tile at x-1 pushes E: 0 no, 1 splitter side not accepted (x must not accept from W), 2 OPEN stream
    int ook[3] = {-1, -1, -1}; bool oohas[3] = {false, false, false};   // west tunnel: exit O1 placed west, entrances to come
    int etw[3] = {-1, -1, -1};   // east tunnel group open: columns since its westmost entrance I3
    vector<V6> U; array<V6, 6> Vv{}; vector<int> pos; vector<V6> cap;
};
static vector<int> reduce_pos(vector<int> m) {
    sort(m.begin(), m.end()); m.erase(unique(m.begin(), m.end()), m.end());
    vector<int> o; for (int a : m) { bool dom = false; for (int b : m) if (b != a && (b & a) == b) { dom = true; break; } if (!dom) o.push_back(a); }
    return o;
}
static vector<V6> reduce_cap(const vector<V6>& caps) {
    vector<V6> A;
    for (auto& v : caps) { bool dup = false; for (auto& w : A) { bool same = true; for (int i = 0; i < NS; i++) if (!(v[i] == w[i])) { same = false; break; } if (same) { dup = true; break; } } if (!dup) A.push_back(v); }
    vector<V6> o;
    for (size_t i = 0; i < A.size(); i++) { bool dom = false;
        for (size_t j = 0; j < A.size() && !dom; j++) if (j != i) { bool le = true; for (int q = 0; q < NS; q++) if (cmpq(A[i][q], A[j][q]) > 0) { le = false; break; } if (le) dom = true; }
        if (!dom) o.push_back(A[i]); }
    return o;
}
static Key bkey(const BE& s) {
    Key k; ll w = 0;
    for (int r = 0; r < H; r++) w = w * 4096 + s.acc[r] * 1024 + s.pe[r] * 256 + (s.ook[r] < 0 ? 15 : s.ook[r] * 2 + (s.oohas[r] ? 1 : 0)) * 16 + (s.etw[r] < 0 ? 15 : s.etw[r]);
    k.push_back(w);
    if (GEXPL) { k.push_back(s.U.size()); for (auto& a : s.U) for (int j = 0; j < NS; j++) { k.push_back(a[j].n); k.push_back(a[j].d); } }
    else { auto U = canon_space(s.U); if (U.size() > 2) die("U dim > 2");
    k.push_back(U.size()); for (auto& a : U) for (int j = 0; j < NS; j++) k.push_back(a[j]); }
    size_t nbpos = k.size(); k.push_back(0); ll nb = 0;
    for (int j = 0; j < 6; j++) for (int i = 0; i < NS; i++) if (s.Vv[j][i].n) { k.push_back(j * 6 + i); k.push_back(s.Vv[j][i].n); k.push_back(s.Vv[j][i].d); nb++; }
    k[nbpos] = nb;
    auto P = reduce_pos(s.pos); unsigned long long pb = 0; for (int m : P) pb |= 1ULL << m; k.push_back((ll)pb);
    auto C = reduce_cap(s.cap);
    vector<vector<ll>> cs; for (auto& c : C) { vector<ll> v; for (int i = 0; i < NS; i++) { v.push_back(c[i].n); v.push_back(c[i].d); } cs.push_back(v); }
    sort(cs.begin(), cs.end()); k.push_back(cs.size()); for (auto& v : cs) k.insert(k.end(), v.begin(), v.end());
    return k;
}
static BE bdecode(const ll* k) {
    BE s; size_t p = 0; ll w = k[p++];
    for (int r = H - 1; r >= 0; r--) { int b = w % 4096; w /= 4096; s.acc[r] = b / 1024; s.pe[r] = (b / 256) % 4; int o = (b / 16) % 16, e = b % 16;
        if (o == 15) { s.ook[r] = -1; s.oohas[r] = false; } else { s.ook[r] = o / 2; s.oohas[r] = o & 1; } s.etw[r] = e == 15 ? -1 : e; }
    ll nu = k[p++]; for (ll a = 0; a < nu; a++) { V6 v; for (int j = 0; j < NS; j++) { if (GEXPL) { v[j].n = k[p]; v[j].d = k[p + 1]; p += 2; } else v[j] = mk(k[p++], 1); } s.U.push_back(v); }
    ll nb = k[p++]; for (ll a = 0; a < nb; a++) { ll ji = k[p]; s.Vv[ji / 6][ji % 6].n = k[p + 1]; s.Vv[ji / 6][ji % 6].d = k[p + 2]; p += 3; }
    unsigned long long pb = (unsigned long long)k[p++]; for (int m = 0; m < 64; m++) if (pb >> m & 1) s.pos.push_back(m);
    ll nc = k[p++]; for (ll a = 0; a < nc; a++) { V6 v; for (int i = 0; i < NS; i++) { v[i].n = k[p]; v[i].d = k[p + 1]; p += 2; } s.cap.push_back(v); }
    return s;
}
// mirror image of a backward state (rows r <-> H-1-r; slots and stream ids mirrored as in woe's fmirror)
static BE bmirror(const BE& s) {
    BE m;
    for (int r = 0; r < H; r++) { int q = H - 1 - r; m.acc[r] = s.acc[q]; m.pe[r] = s.pe[q]; m.ook[r] = s.ook[q]; m.oohas[r] = s.oohas[q]; m.etw[r] = s.etw[q]; }
    for (auto& u : s.U) { V6 w; for (int i = 0; i < NS; i++) w[slot_mir(i)] = u[i]; m.U.push_back(w); }
    for (int j = 0; j < 6; j++) if (sid_ok(j)) for (int i = 0; i < NS; i++) m.Vv[sid_mir(j)][slot_mir(i)] = s.Vv[j][i];
    for (int pm : s.pos) { int nm = 0; for (int i = 0; i < NS; i++) if (pm >> i & 1) nm |= 1 << slot_mir(i); m.pos.push_back(nm); }
    for (auto& c : s.cap) { V6 w; for (int i = 0; i < NS; i++) w[slot_mir(i)] = c[i]; m.cap.push_back(w); }
    return m;
}
static BE bstart() {
    BE s;
    for (int r = 0; r < H; r++) s.acc[r] = in_out(r) ? 1 : 0;
    if (GEXPL) { for (int r : OUT_ROWS) { V6 v; v[r] = ONE; s.U.push_back(v); } return s; }
    for (int r = 0; r < H; r++) if (in_out(r)) { V6 v; for (int q = 0; q < NS; q++) v[q] = sub(mk(q == r ? 1 : 0, 1), in_out(q) && q < H ? mk(1, N) : mk(0, 1)); s.U.push_back(v); }
    return s;
}
static bool bfinal(const BE& s) {
    for (int r = 0; r < H; r++) {
        if (s.ook[r] >= 0 && !s.oohas[r]) return false;
        if (s.pe[r] == 2 || s.etw[r] >= 0) return false;
        if (in_in(r) && !s.acc[r]) return false;
        if (!in_in(r) && s.acc[r] == 2) return false;
    }
    for (int j = 0; j < 6; j++) if (!v6zero(s.Vv[j])) return false;
    for (auto& u : s.U) for (int r = 0; r < H; r++) if (in_in(r) && u[r].n) return false;
    V6 t = v6z(); for (int r = 0; r < H; r++) if (in_in(r)) t[r] = ONE;
    int act = v6mask(t);
    for (int m : s.pos) if (!(m & act)) return false;
    for (auto& c : s.cap) if (cmpq(v6dot(c, t), ONE) > 0) return false;
    return true;
}
long BNOTM = 0;
// (I - Psi)^-1 for k x k, false if singular or any entry < 0
static bool minv_nonneg(int k, const vector<vector<Q>>& Psi, vector<vector<Q>>& Mi) {
    vector<vector<Q>> M(k, vector<Q>(2 * k));
    for (int i = 0; i < k; i++) for (int j = 0; j < k; j++) { M[i][j] = sub(i == j ? ONE : Q(), Psi[i][j]); M[i][k + j] = i == j ? ONE : Q(); }
    for (int col = 0; col < k; col++) {
        int piv = -1; for (int i = col; i < k; i++) if (M[i][col].n) { piv = i; break; }
        if (piv < 0) return false;
        swap(M[col], M[piv]); Q p = M[col][col];
        for (int j = 0; j < 2 * k; j++) M[col][j] = dvq(M[col][j], p);
        for (int i = 0; i < k; i++) if (i != col && M[i][col].n) { Q f = M[i][col]; for (int j = 0; j < 2 * k; j++) M[i][j] = sub(M[i][j], mul(f, M[col][j])); }
    }
    Mi.assign(k, vector<Q>(k));
    for (int i = 0; i < k; i++) for (int j = 0; j < k; j++) { Mi[i][j] = M[i][k + j]; if (sgn(Mi[i][j]) < 0) return false; }
    return true;
}
int WG;
template <class F>
static void bsucc(const BE& st, int x, F emit) {
    bool last = x == WG - 1;     // east edge: inputs enter here from the east, nothing east of it accepts
    vector<int> cand[3];
    for (int r = H; r < 3; r++) cand[r] = {0};
    for (int r = 0; r < H; r++) for (int c = 0; c < 13; c++) {
        bool aW = c && ACCD[c][3];                      // accepts E-moving items (from its west side)
        if (st.pe[r] == 1 && aW) continue;
        if (st.pe[r] == 2 && !aW) continue;
        if (c && (KIND[c] == 'B' || KIND[c] == 'O') && PUSHD[c][1] && !st.acc[r]) continue;
        if (st.acc[r] == 2 && !(c && c != I1 && c != I3 && PUSHD[c][1])) continue;
        if (c == I1 && (st.ook[r] < 0 || st.ook[r] + 1 > UG)) continue;
        if (c == O1 && st.ook[r] >= 0 && !st.oohas[r]) continue;
        if (st.ook[r] >= 0 && !st.oohas[r] && c != I1 && st.ook[r] + 1 >= UG) continue;
        if (c == I3 && st.pe[r] != 2) continue;                                   // its only input is from the west
        if (c == O3 && (st.etw[r] < 0 || st.etw[r] + 1 > UG || last)) continue;
        if (st.etw[r] >= 0 && c != O3 && st.etw[r] + 1 >= UG) continue;
        if (c && PUSHD[c][3] && (KIND[c] == 'B' || KIND[c] == 'O') && last) continue;
        if (last && in_in(r) && !(c && ACCD[c][1])) continue;
        cand[r].push_back(c);
    }
    int codes[3];
    for (size_t i0 = 0; i0 < cand[0].size(); i0++) for (size_t i1 = 0; i1 < cand[1].size(); i1++) for (size_t i2 = 0; i2 < cand[2].size(); i2++) {
        codes[0] = cand[0][i0]; codes[1] = cand[1][i1]; codes[2] = cand[2][i2];
        vector<int> eopt[3];   // new pe' per row
        for (int r = 0; r < 3; r++) {
            int c = r < H ? codes[r] : 0;
            if (!c || !PUSHD[c][3]) eopt[r] = {0};
            else if (KIND[c] == 'S') eopt[r] = (last || EMAX == 0) ? vector<int>{1} : vector<int>{1, 2};
            else eopt[r] = {2};
        }
        for (int e0 : eopt[0]) for (int e1 : eopt[1]) for (int e2 : eopt[2]) {
            int npe[3] = {e0, e1, e2};
            struct Out { char k; int r2; };
            vector<Out> outs[3]; bool ok = true;
            for (int r = 0; r < H && ok; r++) {
                int c = codes[r]; if (!c) continue;
                if (c == I1) { outs[r].push_back({'T', r}); continue; }
                if (c == I3) { outs[r].push_back({'U', r}); continue; }
                for (int d = 0; d < 4; d++) {
                    if (!PUSHD[c][d]) continue;
                    if (d == 1) { if (st.acc[r]) outs[r].push_back({'W', r}); else if (KIND[c] != 'S') ok = false; }
                    else if (d == 3) { if (npe[r] == 2) outs[r].push_back({'E', r}); else if (KIND[c] != 'S') ok = false; }
                    else { int r2 = d == 0 ? r - 1 : r + 1;
                        if (r2 >= 0 && r2 < H && codes[r2] && ACCD[codes[r2]][d]) outs[r].push_back({'V', r2});
                        else if (KIND[c] != 'S') ok = false; }
                }
                if (outs[r].empty()) ok = false;
            }
            if (!ok) continue;
            // routing a (old slots XK.., new streams XN..) and visits b (column-x tiles), resolved bottom-up (no vertical cycle)
            XV a[3]; array<Q, 3> b[3]; bool have[3] = {false, false, false};
            for (int it = 0; it <= H; it++) {
                bool ch = false;
                for (int r = 0; r < H; r++) {
                    if (!codes[r] || have[r]) continue;
                    bool ready = true; for (auto& o : outs[r]) if (o.k == 'V' && !have[o.r2]) ready = false;
                    if (!ready) continue;
                    Q sh = KIND[codes[r]] == 'S' ? mk(1, (ll)outs[r].size()) : ONE;
                    XV v; array<Q, 3> bv{}; bv[r] = ONE;
                    for (auto& o : outs[r]) {
                        if (o.k == 'W') v[XK + r] = add(v[XK + r], sh);
                        else if (o.k == 'T') v[XK + H + r] = add(v[XK + H + r], sh);
                        else if (o.k == 'E') v[XN + r] = add(v[XN + r], sh);
                        else if (o.k == 'U') v[XN + 3 + r] = add(v[XN + 3 + r], sh);
                        else { v = xadd(v, xmul(a[o.r2], sh)); for (int q = 0; q < 3; q++) bv[q] = add(bv[q], mul(b[o.r2][q], sh)); }
                    }
                    a[r] = v; b[r] = bv; have[r] = true; ch = true;
                }
                if (!ch) break;
            }
            bool allh = true; for (int r = 0; r < H; r++) if (codes[r] && !have[r]) allh = false;
            if (!allh) continue;
            bool vin[3] = {false, false, false};
            for (int r = 0; r < H; r++) for (auto& o : outs[r]) if (o.k == 'V') vin[o.r2] = true;
            // new slots: where a unit in new slot s goes (D old part, Dn new-stream part, Dv visits)
            XV Dx[6]; array<Q, 3> Dv[6]; bool slotlive[6] = {false, false, false, false, false, false};
            BE ns;
            for (int r = 0; r < H && ok; r++) {
                int c = codes[r];
                int nacc = (c && ACCD[c][1]) ? 1 : 0;
                bool other = vin[r] || c == O1 || c == O3 || (st.pe[r] == 2 && c && ACCD[c][3]);
                if (c && !other) { if (!nacc) { ok = false; break; } nacc = 2; }
                if (nacc) { Dx[r] = a[r]; Dv[r] = b[r]; slotlive[r] = true; }
                int nk = -1; bool nh = false;
                if (c == O1) { nk = 0; nh = false; Dx[H + r] = a[r]; Dv[H + r] = b[r]; slotlive[H + r] = true; }
                else if (st.ook[r] >= 0) {
                    nk = st.ook[r] + 1; nh = st.oohas[r] || c == I1; Dx[H + r] = xe(XK + H + r); Dv[H + r] = {}; slotlive[H + r] = true;
                    if (nk + 1 > UG) { if (!nh) { ok = false; break; } nk = -1; nh = false; Dx[H + r] = XV(); slotlive[H + r] = false; }
                }
                ns.acc[r] = nacc; ns.pe[r] = npe[r]; ns.ook[r] = nk; ns.oohas[r] = nh;
                ns.etw[r] = c == O3 ? -1 : c == I3 ? (st.etw[r] >= 0 ? st.etw[r] + 1 : 0) : (st.etw[r] >= 0 ? st.etw[r] + 1 : -1);
            }
            if (!ok) continue;
            int ne = 0; for (int r = 0; r < H; r++) ne += (ns.pe[r] == 2) + (ns.etw[r] >= 0);
            if (ne > EMAX) continue;
            // old open streams
            vector<int> J; for (int r = 0; r < H; r++) { if (st.pe[r] == 2) J.push_back(r); if (st.etw[r] >= 0) J.push_back(3 + r); }
            int k = J.size();
            vector<V6> Af(k); vector<XV> dn(k); vector<array<Q, 3>> dv(k);
            for (int i = 0; i < k; i++) {
                int id = J[i];
                if (id < 3) { int r = id; for (int q = 0; q < NS; q++) Af[i][q] = a[r][XK + q]; dn[i] = a[r]; for (int q = 0; q < NS; q++) dn[i][XK + q] = Q(); dv[i] = b[r]; }
                else { int r = id - 3; Af[i] = v6z(); dn[i] = XV(); dv[i] = {};
                    if (codes[r] == O3) { Q sh = ONE; for (auto& o : outs[r]) if (o.k == 'V') die("O3 vertical"); dn[i][XN + r] = sh; dv[i] = b[r]; }
                    else dn[i][XN + 3 + r] = ONE; }
            }
            vector<vector<Q>> Mi;
            if (k) {
                vector<vector<Q>> Psi(k, vector<Q>(k));
                for (int i = 0; i < k; i++) for (int j = 0; j < k; j++) Psi[i][j] = v6dot(Af[i], st.Vv[J[j]]);
                if (!minv_nonneg(k, Psi, Mi)) { BNOTM++; continue; }
            }
            // generic map: (q over old slots, d per old stream, direct part per new slot) -> vector over new slots
            auto mapq = [&](const V6& q, const vector<Q>& d, const array<Q, 6>& direct) {
                vector<Q> rhs(k); for (int i = 0; i < k; i++) rhs[i] = add(v6dot(Af[i], q), d[i]);
                vector<Q> pi(k); for (int i = 0; i < k; i++) { Q s; for (int j = 0; j < k; j++) s = add(s, mul(Mi[i][j], rhs[j])); pi[i] = s; }
                V6 qt = q; for (int i = 0; i < k; i++) if (pi[i].n) qt = v6add(qt, v6mul(st.Vv[J[i]], pi[i]));
                V6 out; for (int s = 0; s < NS; s++) { if (!slotlive[s]) continue; Q v = direct[s]; for (int q2 = 0; q2 < NS; q2++) if (Dx[s][XK + q2].n && qt[q2].n) v = add(v, mul(Dx[s][XK + q2], qt[q2])); out[s] = v; }
                return out;
            };
            vector<Q> zk(k); array<Q, 6> zd{};
            for (auto& u : st.U) ns.U.push_back(mapq(u, zk, zd));
            for (auto& c : st.cap) { V6 m = mapq(c, zk, zd); if (v6zero(m)) { ok = false; break; } ns.cap.push_back(m); }
            if (!ok) continue;
            for (int r = 0; r < H && ok; r++) if (codes[r]) {
                vector<Q> d(k); for (int i = 0; i < k; i++) d[i] = dv[i][r];
                array<Q, 6> dir{}; for (int s = 0; s < NS; s++) if (slotlive[s]) dir[s] = Dv[s][r];
                V6 m = mapq(v6z(), d, dir); if (v6zero(m)) { ok = false; break; }
                ns.cap.push_back(m); ns.pos.push_back(v6mask(m));
            }
            if (!ok) continue;
            for (int n = 0; n < 6 && ok; n++) {
                bool open = n < 3 ? (n < H && ns.pe[n] == 2) : (n - 3 < H && ns.etw[n - 3] >= 0);
                vector<Q> d(k); for (int i = 0; i < k; i++) d[i] = dn[i][XN + n];
                array<Q, 6> dir{}; for (int s = 0; s < NS; s++) if (slotlive[s]) dir[s] = Dx[s][XN + n];
                V6 m = mapq(v6z(), d, dir);
                if (!open) { if (!v6zero(m)) die("flow into a stream that is not open"); continue; }
                if (v6zero(m)) { ok = false; break; }
                ns.Vv[n] = m; ns.pos.push_back(v6mask(m));
            }
            if (!ok) continue;
            for (int pm : st.pos) {
                V6 q = v6z(); for (int i = 0; i < NS; i++) if (pm >> i & 1) q[i] = ONE;
                V6 m = mapq(q, zk, zd); int nm = v6mask(m);
                if (!nm) { ok = false; break; }
                ns.pos.push_back(nm);
            }
            if (!ok) continue;
            for (auto& c : ns.cap) for (int i = 0; i < NS; i++) if (sgn(c[i]) < 0) die("negative cap coefficient");
            int cw = 0; for (int r = H - 1; r >= 0; r--) cw = cw * 13 + codes[r];
            emit(ns, cw);
        }
    }
}

// ---- exact integer helpers for the indexed join (checked: any overflow sets *ov and the caller falls back to rationals) ----
static inline i128 cmul(i128 a, i128 b, bool* ov) { i128 r; if (__builtin_mul_overflow(a, b, &r)) { *ov = true; return 0; } return r; }
static inline i128 cadd(i128 a, i128 b, bool* ov) { i128 r; if (__builtin_add_overflow(a, b, &r)) { *ov = true; return 0; } return r; }
static i128 idet(const vector<vector<i128>>& A, bool* ov) {   // Laplace expansion, n <= 5
    int n = A.size(); if (n == 0) return 1; if (n == 1) return A[0][0];
    if (n == 2) return cadd(cmul(A[0][0], A[1][1], ov), -cmul(A[0][1], A[1][0], ov), ov);
    i128 d = 0;
    for (int c = 0; c < n; c++) { if (!A[0][c]) continue; vector<vector<i128>> m(n - 1, vector<i128>(n - 1));
        for (int i = 1; i < n; i++) for (int j = 0, jj = 0; j < n; j++) if (j != c) m[i - 1][jj++] = A[i][j];
        i128 t = cmul(A[0][c], idet(m, ov), ov); d = cadd(d, (c & 1) ? -t : t, ov); if (*ov) return 0; }
    return d;
}
static vector<vector<i128>> iadj(const vector<vector<i128>>& A, bool* ov) {   // adj(A)[i][j] = (-1)^(i+j) det(A without row j, column i)
    int n = A.size(); vector<vector<i128>> R(n, vector<i128>(n));
    if (n == 1) { R[0][0] = 1; return R; }
    for (int i = 0; i < n; i++) for (int j = 0; j < n; j++) { vector<vector<i128>> m(n - 1, vector<i128>(n - 1));
        for (int a = 0, aa = 0; a < n; a++) { if (a == j) continue; for (int b = 0, bb = 0; b < n; b++) if (b != i) m[aa][bb++] = A[a][b]; aa++; }
        i128 d = idet(m, ov); R[i][j] = ((i + j) & 1) ? -d : d; }
    return R;
}
static i128 iabs(i128 a) { return a < 0 ? -a : a; }
#ifndef WOABK_SRC
#define WOABK_SRC "unset"
#endif
int main(int argc, char** argv) {
    printf("BUILD woabk source sha256 %s (compile with -DWOABK_SRC=...; the run script prints the binary sha)\n", WOABK_SRC);
    init_pieces();
    if (argc < 7) die("usage: see header");
    string mode = argv[1]; N = atoi(argv[2]); H = atoi(argv[3]); int W = atoi(argv[4]); NS = 2 * H; WG = W;
    int ai = 5; int L = atoi(argv[ai++]); EMAX = atoi(argv[ai++]);
    bool rowprune = false, rowtabcheck = false; string rowtabf, rowtabout; long NMR = 0, nnm = 0, nnmr = 0, rpemit = 0, rpdrop = 0; int RPX = -1;
    long maxhits = 50; bool bcountonly = mode == "bcount"; string pin; bool dropcap = false, allpairs = false, dropwest0 = false, mirror = false, bmirror_on = false, bmirchk = false; long BATCH = 0, FSHk = 0, FSHK = 1; double TLIM = 1e18; long RECHK = 0, nfastfail = 0, nrechk = 0; int FSHL = 6; bool dummy_ = false, nodom = false, hashlast = false, eastfree = false, nomt = false, nox = false, xstats = false; int CII = 0; long SK = 0, SKN = 1; string hashout;
    for (int r = 0; r < N; r++) { IN_ROWS.push_back(r); OUT_ROWS.push_back(r); }
    for (; ai < argc; ai++) { string a = argv[ai];
        if (a == "--in") IN_ROWS = parse(argv[++ai]); else if (a == "--out") OUT_ROWS = parse(argv[++ai]);
        else if (a == "--maxhits") maxhits = atol(argv[++ai]); else if (a == "--pin") pin = argv[++ai]; else if (a == "--dropcap") dropcap = true; else if (a == "--allpairs") allpairs = true; else if (a == "--mirror") mirror = true; else if (a == "--bmirror") bmirror_on = true; else if (a == "--bmirrorcheck") bmirchk = true; else if (a == "--batch") BATCH = atol(argv[++ai]); else if (a == "--time") TLIM = atof(argv[++ai]); else if (a == "--recheck") RECHK = atol(argv[++ai]); else if (a == "--fshardlayer") FSHL = atoi(argv[++ai]); else if (a == "--fshard") { string v = argv[++ai]; FSHk = stol(v.substr(0, v.find('/'))); FSHK = stol(v.substr(v.find('/') + 1)); if (FSHK < 1 || FSHk < 0 || FSHk >= FSHK) die("fshard"); } else if (a == "--dropwest0") dropwest0 = true; else if (a == "--nodom") nodom = true; else if (a == "--eastfree") eastfree = true; else if (a == "--nomt") nomt = true; else if (a == "--xstats") xstats = true; else if (a == "--nox") nox = true; else if (a == "--tout") { string v = argv[++ai]; stringstream ss(v); string t; while (getline(ss, t, ',')) { size_t sl = t.find('/'); TOUTV.push_back(sl == string::npos ? mk(stoll(t), 1) : mk(stoll(t.substr(0, sl)), stoll(t.substr(sl + 1)))); } GEXPL = true; } else if (a == "--hashlast") hashlast = true; else if (a == "--classii") CII = atoi(argv[++ai]); else if (a == "--srcshard") { string v = argv[++ai]; SK = stol(v.substr(0, v.find('/'))); SKN = stol(v.substr(v.find('/') + 1)); if (SKN < 1 || SK < 0 || SK >= SKN) die("srcshard"); } else if (a == "--hashout") hashout = argv[++ai]; else if (a == "--rowprune") rowprune = true; else if (a == "--rowtab") rowtabf = argv[++ai]; else if (a == "--rowtabout") rowtabout = argv[++ai]; else if (a == "--rowtabcheck") rowtabcheck = true; else if (a == "--nmrecheck") NMR = atol(argv[++ai]); else die("unknown option"); }
    vector<int> PINC;
    if (!pin.empty()) { ifstream f(pin); vector<vector<string>> rows; string ln; while (getline(f, ln)) { istringstream is(ln); vector<string> r; string t; while (is >> t) r.push_back(t); if (!r.empty()) rows.push_back(r); }
        if ((int)rows.size() != H || (int)rows[0].size() != W) die("pin grid size");
        PINC.assign(W, 0); for (int x = 0; x < W; x++) { int c[3] = {0, 0, 0}; bool freec = true; for (int r = 0; r < H; r++) freec &= rows[r][x] == "**"; if (freec) { PINC[x] = -1; continue; } for (int r = 0; r < H; r++) { bool f2 = false; for (int q = 0; q < 13; q++) if (rows[r][x] == NAME[q]) { c[r] = q; f2 = true; } if (!f2) die("pin: piece outside the model"); }
            int w = 0; for (int r = H - 1; r >= 0; r--) w = w * 13 + c[r]; PINC[x] = w; } }
    auto T0 = chrono::steady_clock::now(); auto el = [&]() { return chrono::duration<double>(chrono::steady_clock::now() - T0).count(); };
    // backward layers 1..L
    vector<vector<Rec>> brec(1); brec[0].push_back({0, 0, 0});
    Arena bcur; { Key k = bkey(bstart()); bcur.off.push_back(0); bcur.a.insert(bcur.a.end(), k.begin(), k.end()); }
    for (int x = 0; x < L; x++) {
        Arena nx; vector<Rec> nr;
        auto hf = [&](uint32_t id) { size_t h = 1469598103934665603ULL; const ll* p = nx.at(id); size_t Ln = nx.len(id); for (size_t q = 0; q < Ln; q++) h ^= (size_t)p[q] + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2); return h; };
        auto ef = [&](uint32_t u, uint32_t v) { size_t Ln = nx.len(u); return Ln == nx.len(v) && !memcmp(nx.at(u), nx.at(v), Ln * sizeof(ll)); };
        unordered_set<uint32_t, decltype(hf), decltype(ef)> idx(1024, hf, ef);
        long byE[8] = {0};
        if (hashlast && x == L - 1) {   // count the last layer by distinct 128-bit key hashes (no dominance there: an UPPER bound on live states)
            vector<pair<uint64_t, uint64_t>> hs[2];
            for (uint32_t si = 0; si < bcur.size(); si++) { if ((long)(si % SKN) != SK) continue; BE st = bdecode(bcur.at(si));
                bsucc(st, x, [&](const BE& ns, int cw) { Key k = bkey(ns); uint64_t h1 = 1469598103934665603ULL, h2 = 0x9e3779b97f4a7c15ULL;
                    for (ll v : k) { h1 = (h1 ^ (uint64_t)v) * 1099511628211ULL; h2 = (h2 ^ ((uint64_t)v + 0x632be59bd9b4e019ULL)) * 0xff51afd7ed558ccdULL; h2 ^= h2 >> 29; }
                    int e = 0; for (int r = 0; r < H; r++) e += (ns.pe[r] == 2) + (ns.etw[r] >= 0); hs[e ? 1 : 0].push_back({h1, h2}); }); }
            size_t n[2]; for (int q = 0; q < 2; q++) { sort(hs[q].begin(), hs[q].end()); n[q] = unique(hs[q].begin(), hs[q].end()) - hs[q].begin(); }
            if (!hashout.empty()) { FILE* fo = fopen(hashout.c_str(), "wb"); if (!fo) die("hashout"); for (int q = 0; q < 2; q++) { uint64_t m = n[q]; fwrite(&m, 8, 1, fo); fwrite(hs[q].data(), 16, n[q], fo); } fclose(fo); }
            printf("SRCSHARD %ld/%ld\n", SK, SKN);
            printf("BLAYER-HASHED b %d col %d distinct states %zu (0-open %zu, open %zu; before dominance) rejected(non-M %ld) t %.1f\n", x + 1, x, n[0] + n[1], n[0], n[1], BNOTM, el());
            return 0;
        }
        for (uint32_t si = 0; si < bcur.size(); si++) {
            BE st = bdecode(bcur.at(si));
            bsucc(st, x, [&](const BE& ns, int cw) {
                if (!PINC.empty() && PINC[x] >= 0 && cw != PINC[x]) return;
                if (CII > 0 && x + 1 >= CII) { bool op = false; for (int r = 0; r < H; r++) op |= ns.pe[r] == 2 || ns.etw[r] >= 0; if (!op) return; }
                Key k = bkey(ns); uint32_t id = nx.size(); nx.off.push_back(nx.a.size()); nx.a.insert(nx.a.end(), k.begin(), k.end());
                if (!idx.insert(id).second) { nx.a.resize(nx.off.back()); nx.off.pop_back(); return; }
                int e = 0; for (int r = 0; r < H; r++) e += (ns.pe[r] == 2) + (ns.etw[r] >= 0); byE[e]++;
                nr.push_back({si, (uint16_t)cw, (uint8_t)((e > 0 || (brec.back()[si].flip & 2)) ? 2 : 0)});   // flip bit 2: the stored chain crosses a line with an open east stream
            });
        }
        size_t before = nx.size();
        if (!nodom) {   // cap-containment dominance within equal key prefix (everything before the cap list)
            auto capoff = [&](const ll* k) { size_t p = 1; ll nu = k[p++]; p += nu * NS * (GEXPL ? 2 : 1); ll nb = k[p++]; p += 3 * nb; p++; return p; };
            unordered_map<string, vector<uint32_t>> grp;
            for (uint32_t i = 0; i < nx.size(); i++) { const ll* k = nx.at(i); size_t co = capoff(k); grp[string((const char*)k, co * sizeof(ll))].push_back(i); }
            vector<char> alive(nx.size(), 1);
            auto capsOf = [&](uint32_t i) { const ll* k = nx.at(i); size_t p = capoff(k); ll nc = k[p++]; vector<V6> C; for (ll a = 0; a < nc; a++) { V6 v; for (int q = 0; q < NS; q++) { v[q].n = k[p]; v[q].d = k[p + 1]; p += 2; } C.push_back(v); } return C; };
            // region(A) subset of region(B): every constraint b of B is implied by some a of A with b <= a componentwise
            auto contained = [&](const vector<V6>& A, const vector<V6>& B) { for (auto& b : B) { bool f = false; for (auto& a : A) { bool le = true; for (int q = 0; q < NS; q++) if (cmpq(b[q], a[q]) > 0) { le = false; break; } if (le) { f = true; break; } } if (!f) return false; } return true; };
            for (auto& kv : grp) { auto& L = kv.second; if (L.size() < 2) continue; vector<vector<V6>> C; for (uint32_t i : L) C.push_back(capsOf(i));
                for (size_t a = 0; a < L.size(); a++) { if (!alive[L[a]]) continue; for (size_t b = 0; b < L.size(); b++) if (b != a && alive[L[b]] && contained(C[a], C[b])) { alive[L[a]] = 0; break; } } }
            Arena cp; vector<Rec> cr; for (uint32_t i = 0; i < nx.size(); i++) if (alive[i]) { cp.off.push_back(cp.a.size()); cp.a.insert(cp.a.end(), nx.at(i), nx.at(i) + nx.len(i)); cr.push_back(nr[i]); }
            for (int e = 0; e < 8; e++) byE[e] = 0;
            for (uint32_t i = 0; i < cp.size(); i++) { BE ns = bdecode(cp.at(i)); int e = 0; for (int r = 0; r < H; r++) e += (ns.pe[r] == 2) + (ns.etw[r] >= 0); byE[e]++; }
            nx = move(cp); nr = move(cr);
        }
        printf("BLAYER b %d col %d (before dominance %zu) states %zu  open-streams 0:%ld 1:%ld 2:%ld 3+:%ld  rejected(non-M %ld) t %.1f\n", x + 1, x, before, nx.size(), byE[0], byE[1], byE[2], byE[3] + byE[4] + byE[5] + byE[6], BNOTM, el());
        fflush(stdout);
        idx.clear(); brec.push_back(nr); bcur = move(nx);
        if (bcur.size() == 0) break;
    }
    auto wordc = [&](int w, int* c) { for (int r = 0; r < H; r++) { c[r] = w % 13; w /= 13; } };
    auto print_grid = [&](map<pair<int, int>, int>& g) {
        printf("GRID woab\n"); for (int r = 0; r < H; r++) { for (int xx = 0; xx < W; xx++) { auto it = g.find({xx, r}); printf("%s%s", xx ? " " : "", it == g.end() ? ".." : NAME[it->second]); } printf("\n"); } printf("END\n");
    };
    auto bchain = [&](int layer, uint32_t si, map<pair<int, int>, int>& g) { for (int kk = layer; kk >= 1; kk--) { Rec rc = brec[kk][si]; int c[3]; wordc(rc.codes, c); for (int r = 0; r < H; r++) if (c[r]) g[{kk - 1, r}] = c[r]; si = rc.par; } };
    if (bcountonly) {
        long nf = 0;
        if ((int)brec.size() - 1 == W) for (uint32_t si = 0; si < bcur.size(); si++) if (bfinal(bdecode(bcur.at(si)))) { nf++; if (nf <= maxhits) { map<pair<int, int>, int> g; bchain(W, si, g); print_grid(g); } }
        if ((int)brec.size() - 1 == W) printf("RESULT bwd-full N %d H %d W %d EMAX %d finals %ld -> %s t %.1f\n", N, H, W, EMAX, nf, nf ? "FOUND" : "INF", el());
        return 0;
    }
    if (mode == "bcls") {   // class records of the backward layer L: {rows word, hash(rows, open-stream Vv), hash(that, canon U), e}
        auto mix = [](unsigned long long z) { z += 0x9E3779B97F4A7C15ULL; z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL; z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL; return z ^ (z >> 31); };
        vector<array<unsigned long long, 4>> cls;
        for (uint32_t bi = 0; bi < bcur.size(); bi++) { const ll* k = bcur.at(bi); BE b = bdecode(k); int e = 0; unsigned long long b1 = mix(0xB0B0ULL ^ (unsigned long long)k[0]);
            for (int j = 0; j < 6; j++) { bool op = j < 3 ? (j < H && b.pe[j] == 2) : (j - 3 < H && b.etw[j - 3] >= 0); if (!op) continue; e++;
                b1 = mix(b1 ^ (unsigned long long)(100 + j)); for (int s2 = 0; s2 < NS; s2++) { b1 = mix(b1 ^ (unsigned long long)b.Vv[j][s2].n); b1 = mix(b1 + (unsigned long long)b.Vv[j][s2].d); } }
            auto U = canon_space(b.U); unsigned long long b2 = mix(b1 ^ 0x5157ULL ^ U.size()); for (auto& u : U) for (int j = 0; j < NS; j++) b2 = mix(b2 ^ (unsigned long long)u[j]);
            cls.push_back({(unsigned long long)k[0], b1, b2, (unsigned long long)e}); }
        sort(cls.begin(), cls.end()); cls.erase(unique(cls.begin(), cls.end()), cls.end());
        if (!hashout.empty()) { FILE* f = fopen(hashout.c_str(), "wb"); if (!f) die("clsout"); fwrite(cls.data(), sizeof(cls[0]), cls.size(), f); fclose(f); }
        printf("BCLS line %d states %zu distinct (rows, Vv, U) records %zu t %.1f\n", L, bcur.size(), cls.size(), el()); return 0;
    }
    // ---- rows-reachability table R at line L+1 (woabk) ----
    vector<array<int, 15>> RT; unordered_map<int, vector<int>> RTB; unordered_map<ll, bool> RTC;
    if ((rowprune || !rowtabf.empty() || !rowtabout.empty()) && mode == "mitm" && (int)brec.size() - 1 == L) {
        if (dropcap || nomt || nox || GEXPL) die("--rowprune with a negative control or --tout");
        if (CII > 0 || SKN > 1 || hashlast) die("--rowprune/--rowtab with an option that filters the backward set (--classii, --srcshard, --hashlast)");
        if (L + 1 >= W) die("--rowprune needs L + 1 < W");
        string pinb; if (!pin.empty()) { ifstream pf(pin); stringstream ss; ss << pf.rdbuf(); pinb = ss.str(); }
        unsigned long long ph = 1469598103934665603ULL; for (unsigned char ch : pinb) ph = (ph ^ ch) * 1099511628211ULL;
        string inst = "N" + to_string(N) + " H" + to_string(H) + " EMAX" + to_string(EMAX) + " L" + to_string(L) + " in"; for (int r : IN_ROWS) inst += "," + to_string(r); inst += " out"; for (int r : OUT_ROWS) inst += "," + to_string(r);
        { char b[40]; snprintf(b, sizeof b, " pin%016llx", ph); inst += b; }
        auto computeR = [&]() { set<ll> ws; for (uint32_t si = 0; si < bcur.size(); si++) { BE st = bdecode(bcur.at(si));
                bsucc(st, L, [&](const BE& ns, int cw) { if (!PINC.empty() && PINC[L] >= 0 && cw != PINC[L]) return; ws.insert(bkey(ns)[0]); }); }
            return ws; };
        set<ll> ws; string how;
        if (!rowtabf.empty()) { ifstream rf(rowtabf); string h; getline(rf, h); if (h != "ROWTAB v1 " + inst) die("--rowtab: header does not match this instance");
            ll w; while (rf >> w) ws.insert(w); how = "loaded";
            if (rowtabcheck) { if (computeR() != ws) die("--rowtabcheck: loaded table differs from the recomputed one"); how = "loaded, recomputed equal"; } }
        else { ws = computeR(); how = "computed"; }
        if (!rowtabout.empty()) { FILE* fo = fopen(rowtabout.c_str(), "w"); if (!fo) die("rowtabout"); fprintf(fo, "ROWTAB v1 %s\n", inst.c_str()); for (ll w : ws) fprintf(fo, "%lld\n", w); fclose(fo); }
        long nmir = 0;
        for (ll w : ws) { array<int, 15> b{}; ll v = w;
            for (int r = H - 1; r >= 0; r--) { int q = v % 4096; v /= 4096; int o = (q / 16) % 16, e = q % 16; b[5 * r] = q / 1024; b[5 * r + 1] = (q / 256) % 4; b[5 * r + 2] = o == 15 ? -1 : o / 2; b[5 * r + 3] = o == 15 ? 0 : (o & 1); b[5 * r + 4] = e == 15 ? -1 : e; }
            int pat = 0; for (int r = 0; r < H; r++) pat |= (b[5 * r + 1] == 2 ? 1 : 0) << r | (b[5 * r + 4] >= 0 ? 1 : 0) << (3 + r);
            RTB[pat].push_back(RT.size()); RT.push_back(b);
            ll wm = 0, vv = w; vector<ll> per(H); for (int r = H - 1; r >= 0; r--) { per[r] = vv % 4096; vv /= 4096; } for (int r = 0; r < H; r++) wm = wm * 4096 + per[H - 1 - r]; nmir += ws.count(wm) ? 0 : 1; }
        RPX = rowprune ? L + 1 : -1;
        printf("ROWTAB line %d rows words %zu (%s; %s; mirror images missing %ld) t %.1f\n", L + 1, ws.size(), how.c_str(), inst.c_str(), nmir, el()); fflush(stdout);
    }
    // the join's rows predicate (Theorem J (1)) of a forward state against a table word; cached per forward rows word
    auto rowok = [&](const FS& f) {
        ll fw = 0; for (int r = 0; r < H; r++) fw = fw * 1024 + f.sw[r] * 256 + f.ea[r] * 64 + (f.chk[r] < 0 ? 7 : f.chk[r]) * 8 + (f.etd[r] < 0 ? 7 : f.etd[r]);
        auto ci = RTC.find(fw); if (ci != RTC.end()) return ci->second;
        int pat = 0; for (int r = 0; r < H; r++) pat |= (f.ea[r] == 2 ? 1 : 0) << r | (f.etd[r] >= 0 ? 1 : 0) << (3 + r);
        bool res = false; auto bi = RTB.find(pat);
        if (bi != RTB.end()) for (int id : bi->second) { const array<int, 15>& b = RT[id]; bool okc = true;
            for (int r = 0; r < H && okc; r++) {
                int sw = f.sw[r], acc = b[5 * r], pe = b[5 * r + 1], ook = b[5 * r + 2], oohas = b[5 * r + 3], etw = b[5 * r + 4];
                if (sw == 1 && !acc) okc = false;
                else if (sw == 2 && acc) okc = false;
                else if (acc == 2 && sw != 1) okc = false;
                else if ((f.ea[r] == 2) != (pe == 2)) okc = false;
                else if (f.ea[r] == 1 && pe == 1) okc = false;
                else if ((f.etd[r] >= 0) != (etw >= 0)) okc = false;
                else if (f.etd[r] >= 0 && f.etd[r] + etw + 1 > UG) okc = false;
                else if (f.chk[r] >= 0) { if (ook < 0 || f.chk[r] + ook + 1 > UG) okc = false; }
                else if (ook >= 0 && !oohas) okc = false;
            }
            if (okc) { res = true; break; } }
        RTC[fw] = res; return res; };
    if ((int)brec.size() - 1 != L) { printf("RESULT mitm N %d H %d W %d L %d EMAX %d: hits 0 -> INF at this line (backward layer empty) t %.1f\n", N, H, W, L, EMAX, el()); return 0; }
    // forward layers W-1 .. L (W-L columns)
    MIRROR = mirror;
    if (mirror) { if (GEXPL) die("--tout with --mirror"); for (int r : IN_ROWS) if (!in_in(H - 1 - r)) die("mirror needs symmetric rows"); for (int r : OUT_ROWS) if (!in_out(H - 1 - r)) die("mirror needs symmetric rows"); }
    if (allpairs && (mirror || BATCH || FSHK > 1)) die("--allpairs runs without --mirror, --batch and --fshard");
    if (GEXPL && (N != 1 || TOUTV.size() != OUT_ROWS.size())) die("--tout needs N = 1 and one share per output row");
    struct FMem { uint32_t fi; FS f; };
        struct WGr { vector<array<ll, 6>> Wc; vector<uint32_t> mem; };
        struct FCl { ll rows; FS rep; vector<int> J; vector<WGr> wg; map<vector<ll>, uint32_t> wix; i128 dB = 1; vector<array<i128, 6>> Bh; bool intok = true; long double Bmax = 0, Wmax = 0; };
        struct UGr { vector<V6> U; vector<array<ll, 6>> Uc; vector<uint32_t> mem; };
        struct VCl { ll rows; vector<int> J; vector<UGr> ug; map<vector<ll>, uint32_t> uix; i128 dV = 1; vector<array<i128, 6>> Vh; bool intok = true; long double Vmax = 0, Umax = 0; };
    // ---- backward side of the indexed join, built once ----
    vector<BE> bs; vector<ll> brw; vector<uint32_t> borig; vector<char> bmir; vector<VCl> vcl; unordered_map<ll, vector<uint32_t>> vbyrows; vector<unsigned long long> bposb;
    struct BRw { ll w; const BE* b; const vector<uint32_t>* vcs; };
    unordered_map<int, vector<BRw>> bypat;
    if (allpairs) { for (uint32_t bi = 0; bi < bcur.size(); bi++) bs.push_back(bdecode(bcur.at(bi))); }
    else {
        // backward members: the live states (member q: state bs[q], rows word brw[q], original index borig[q], bmir[q]).
        // With --mirror the forward is mirror-canonical and its partner may be the mirror image of a backward state. The backward
        // search here is NOT mirror-reduced, so for an instance with symmetric rows the mirror image of every reachable backward
        // state is itself reachable and hence dominated by a live state: the live set already suffices. --bmirror adds the mirror
        // images anyway (a redundant control; hits then repeat).
        for (uint32_t bi = 0; bi < bcur.size(); bi++) { bs.push_back(bdecode(bcur.at(bi))); brw.push_back(bcur.at(bi)[0]); borig.push_back(bi); bmir.push_back(0); }
        long nbself = 0;
        if (bmirchk) {   // control: is the live set closed under mirror up to dominance? (image key live, or region-contained in a live state with the same key prefix)
            auto capoff = [&](const ll* k) { size_t p = 1; ll nu = k[p++]; p += nu * NS * (GEXPL ? 2 : 1); ll nb = k[p++]; p += 3 * nb; p++; return p; };
            unordered_map<string, vector<uint32_t>> pre; unordered_set<string> full;
            for (uint32_t bi = 0; bi < bcur.size(); bi++) { const ll* k = bcur.at(bi); full.insert(string((const char*)k, bcur.len(bi) * sizeof(ll))); pre[string((const char*)k, capoff(k) * sizeof(ll))].push_back(bi); }
            long exact = 0, dom = 0, miss = 0;
            for (uint32_t bi = 0; bi < bcur.size(); bi++) { Key km = bkey(bmirror(bs[bi]));
                if (full.count(string((const char*)km.data(), km.size() * sizeof(ll)))) { exact++; continue; }
                auto it = pre.find(string((const char*)km.data(), capoff(km.data()) * sizeof(ll))); bool f = false;
                if (it != pre.end()) { BE mb = bdecode(km.data()); for (uint32_t o : it->second) { bool all = true;
                        for (auto& c2 : bs[o].cap) { bool imp = false; for (auto& c1 : mb.cap) { bool le = true; for (int q2 = 0; q2 < NS; q2++) if (cmpq(c2[q2], c1[q2]) > 0) { le = false; break; } if (le) { imp = true; break; } } if (!imp) { all = false; break; } }
                        if (all) { f = true; break; } } }
                if (f) dom++; else miss++; }
            printf("BMIRRORCHECK live %zu: mirror image live %ld, dominated by a live state %ld, NOT covered %ld\n", (size_t)bcur.size(), exact, dom, miss); fflush(stdout);
        }
        if (bmirror_on) for (uint32_t bi = 0; bi < bcur.size(); bi++) { Key km = bkey(bmirror(bs[bi])); size_t Ln = bcur.len(bi);
            if (km.size() == Ln && !memcmp(km.data(), bcur.at(bi), Ln * sizeof(ll))) { nbself++; continue; }   // symmetric state: its image is itself
            bs.push_back(bdecode(km.data())); brw.push_back(km[0]); borig.push_back(bi); bmir.push_back(1); }
        map<vector<ll>, uint32_t> vcix; bposb.assign(bs.size(), 0);
        for (uint32_t q = 0; q < bs.size(); q++) {
            const BE& b = bs[q]; ll rw = brw[q];
            for (int m : b.pos) bposb[q] |= 1ULL << m;
            vector<int> J; for (int r = 0; r < H; r++) if (b.pe[r] == 2) J.push_back(r); for (int r = 0; r < H; r++) if (b.etw[r] >= 0) J.push_back(3 + r);
            for (int j = 0; j < 6; j++) if (!v6zero(b.Vv[j]) && find(J.begin(), J.end(), j) == J.end()) die("Vv on a stream that is not open");
            vector<ll> ck{rw}; for (int j : J) { ck.push_back(100 + j); for (int s2 = 0; s2 < NS; s2++) { ck.push_back(b.Vv[j][s2].n); ck.push_back(b.Vv[j][s2].d); } }
            auto it = vcix.find(ck); uint32_t c;
            if (it == vcix.end()) { c = vcl.size(); vcix[ck] = c; VCl x; x.rows = rw; x.J = J; vcl.push_back(x); vbyrows[rw].push_back(c); } else c = it->second;
            vector<ll> uk; for (auto& u : b.U) for (int s2 = 0; s2 < NS; s2++) { uk.push_back(u[s2].n); uk.push_back(u[s2].d); }
            auto& C = vcl[c]; auto jt = C.uix.find(uk); uint32_t g;
            if (jt == C.uix.end()) { g = C.ug.size(); C.uix[uk] = g; UGr y; y.U = b.U; C.ug.push_back(y); } else g = jt->second;
            C.ug[g].mem.push_back(q);
        }
        for (auto& Vc : vcl) { bool ov = false; const BE& vb = bs[Vc.ug[0].mem[0]]; i128 L = 1; for (int j : Vc.J) for (int s2 = 0; s2 < NS; s2++) if (vb.Vv[j][s2].n) { i128 d = vb.Vv[j][s2].d; L = cmul(L / g128(L, d), d, &ov); }
            Vc.dV = L; Vc.Vh.assign(Vc.J.size(), {}); for (size_t k2 = 0; k2 < Vc.J.size(); k2++) for (int s2 = 0; s2 < NS; s2++) { Q v = vb.Vv[Vc.J[k2]][s2]; Vc.Vh[k2][s2] = v.n ? cmul(v.n, L / v.d, &ov) : 0; Vc.Vmax = max(Vc.Vmax, (long double)iabs(Vc.Vh[k2][s2])); }
            if (!GEXPL) for (auto& g : Vc.ug) for (auto& u : g.U) for (int j = 0; j < NS; j++) { if (u[j].d != 1) die("U not integer"); Vc.Umax = max(Vc.Umax, (long double)llabs(u[j].n)); }
            Vc.intok = !ov; }
        // rows index: backward rows words grouped by their open-stream pattern (rows compatibility forces equal patterns)
        for (auto& kv : vbyrows) { const BE* b = &bs[vcl[kv.second[0]].ug[0].mem[0]]; int pat = 0; for (int r = 0; r < H; r++) pat |= (b->pe[r] == 2 ? 1 : 0) << r | (b->etw[r] >= 0 ? 1 : 0) << (3 + r); bypat[pat].push_back({kv.first, b, &kv.second}); }
        for (auto& Vc : vcl) { map<vector<ll>, uint32_t>().swap(Vc.uix); }
        bcur = Arena();   // the backward keys are no longer needed (chains use brec)
        printf("BINDEX backward members %zu (live %zu, mirror images %zu, self-symmetric %ld): Vv classes %zu, rows words %zu t %.1f\n", bs.size(), (size_t)brec[L].size(), bs.size() - brec[L].size(), nbself, vcl.size(), vbyrows.size(), el()); fflush(stdout);
    }
    auto bchainm = [&](uint32_t q, map<pair<int, int>, int>& g) { uint32_t si = borig[q]; for (int kk = L; kk >= 1; kk--) { Rec rc = brec[kk][si]; int c[3]; wordc(rc.codes, c); if (bmir[q]) mir_codes(c); for (int r = 0; r < H; r++) if (c[r]) g[{kk - 1, r}] = c[r]; si = rc.par; } };
    long hits = 0, byEh[8] = {0}, cpairs[8] = {0}, cnotm = 0, nfallback = 0, ntrans = 0, northo = 0, orthpass = 0, mtests = 0, xzero = 0, dropped0 = 0, nbatch = 0, fjoined = 0;
    unordered_map<ll, vector<const vector<uint32_t>*>> ccache;
    vector<vector<Rec>> frec(1); frec[0].push_back({0, 0, 0});
    Arena fcur; { bool fl; Key k = fcanon(fstart(), &fl); fcur.off.push_back(0); fcur.a.insert(fcur.a.end(), k.begin(), k.end()); }
    int fcols = W - L; if (FSHK > 1 && FSHL >= fcols) die("--fshard layer must be below the last forward layer");
    // forward chain in the stored frame: flip bit 1 = this state was mirrored when canonicalised (the same frame walk as woe_deep)
    auto fchain = [&](uint32_t si, map<pair<int, int>, int>& g) { int phi = 0; for (int kk = fcols; kk >= 1; kk--) { Rec rc = frec[kk][si]; int c[3]; wordc(rc.codes, c); int php = phi ^ (rc.flip & 1); if (php) mir_codes(c); for (int r = 0; r < H; r++) if (c[r]) g[{W - kk, r}] = c[r]; phi = php; si = rc.par; } };
    // the indexed join of the forward states now in fcur (last layer; frec.back() holds their records) with the backward members
    auto timeup = [&]() { if (el() <= TLIM) return; printf("RESULT mitm N %d H %d W %d L %d EMAX %d: UNKNOWN (time limit %.0f s reached; partial coverage, never INF) hits so far %ld t %.1f\n", N, H, W, L, EMAX, TLIM, hits, el()); fflush(stdout); exit(4); };
    auto ijoin = [&]() {
        nbatch++; fjoined += fcur.size();
        vector<FS> fs(fcur.size()); vector<FCl> fcl; map<vector<ll>, uint32_t> fcix;
        long fdrop = 0;
        for (uint32_t fi = 0; fi < fcur.size(); fi++) {
            const ll* k = fcur.at(fi); FS f = fdecode(k); fs[fi] = f;
            vector<int> J; for (int r = 0; r < H; r++) if (f.ea[r] == 2) J.push_back(r); for (int r = 0; r < H; r++) if (f.etd[r] >= 0) J.push_back(3 + r);
            if (eastfree && (!J.empty() || !f.defs.empty())) { fdrop++; continue; }
            vector<ll> ck{k[0]}; for (int j : J) { ck.push_back(100 + j); for (int s2 = 0; s2 < NS; s2++) { ck.push_back(f.B[s2][j].n); ck.push_back(f.B[s2][j].d); } }
            for (int s2 = 0; s2 < NS; s2++) for (int j = 0; j < 6; j++) if (f.B[s2][j].n && find(J.begin(), J.end(), j) == J.end()) die("B on a stream that is not open");
            auto it = fcix.find(ck); uint32_t c;
            if (it == fcix.end()) { c = fcl.size(); fcix[ck] = c; FCl x; x.rows = k[0]; x.rep = f; x.J = J; fcl.push_back(x); } else c = it->second;
            vector<V6> Wsp = f.V; Wsp.push_back(f.t); auto Wc = canon_space(Wsp);
            vector<ll> wk; for (auto& w : Wc) wk.insert(wk.end(), w.begin(), w.end());
            auto& C = fcl[c]; auto jt = C.wix.find(wk); uint32_t g;
            if (jt == C.wix.end()) { g = C.wg.size(); C.wix[wk] = g; C.wg.push_back({Wc, {}}); } else g = jt->second;
            C.wg[g].mem.push_back(fi);
        }
        for (auto& C : fcl) { bool ov = false; i128 L = 1; for (int j : C.J) for (int s2 = 0; s2 < NS; s2++) if (C.rep.B[s2][j].n) { i128 d = C.rep.B[s2][j].d; L = cmul(L / g128(L, d), d, &ov); }
            C.dB = L; C.Bh.assign(C.J.size(), {}); for (size_t k2 = 0; k2 < C.J.size(); k2++) for (int s2 = 0; s2 < NS; s2++) { Q b = C.rep.B[s2][C.J[k2]]; C.Bh[k2][s2] = b.n ? cmul(b.n, L / b.d, &ov) : 0; C.Bmax = max(C.Bmax, (long double)iabs(C.Bh[k2][s2])); }
            C.intok = !ov; for (auto& g : C.wg) for (auto& w : g.Wc) for (int j = 0; j < NS; j++) C.Wmax = max(C.Wmax, (long double)llabs(w[j])); }
        size_t nwg = 0, nug = 0; for (auto& c : fcl) nwg += c.wg.size(); for (auto& c : vcl) nug += c.ug.size();
        printf("JOININDEX batch %ld forward states %zu: B classes %zu, W groups %zu | backward states %zu: Vv classes %zu, U groups %zu, rows words %zu t %.1f\n",
               nbatch, fcur.size() - fdrop, fcl.size(), nwg, bs.size(), vcl.size(), nug, vbyrows.size(), el()); fflush(stdout);
        size_t ncl = 0;
        for (auto& C : fcl) {
            if ((++ncl & 63) == 0) timeup();
            auto cit = ccache.find(C.rows);
            if (cit == ccache.end()) {
                vector<const vector<uint32_t>*> ok; const FS& f = C.rep; int pat = 0; for (int r = 0; r < H; r++) pat |= (f.ea[r] == 2 ? 1 : 0) << r | (f.etd[r] >= 0 ? 1 : 0) << (3 + r);
                auto pit = bypat.find(pat);
                if (pit != bypat.end()) for (auto& br : pit->second) { const BE& b = *br.b; bool okc = true;
                    for (int r = 0; r < H && okc; r++) {
                        int sw = f.sw[r], acc = b.acc[r];
                        if (sw == 1 && !acc) okc = false;
                        else if (sw == 2 && acc) okc = false;
                        else if (acc == 2 && sw != 1) okc = false;
                        else if ((f.ea[r] == 2) != (b.pe[r] == 2)) okc = false;
                        else if (f.ea[r] == 1 && b.pe[r] == 1) okc = false;
                        else if ((f.etd[r] >= 0) != (b.etw[r] >= 0)) okc = false;
                        else if (f.etd[r] >= 0 && f.etd[r] + b.etw[r] + 1 > UG) okc = false;
                        else if (f.chk[r] >= 0) { if (b.ook[r] < 0 || f.chk[r] + b.ook[r] + 1 > UG) okc = false; }
                        else if (b.ook[r] >= 0 && !b.oohas[r]) okc = false;
                    }
                    if (okc) ok.push_back(br.vcs); }
                cit = ccache.emplace(C.rows, ok).first;
            }
            const vector<int>& J = C.J; int e = J.size(); const FS& fr = C.rep;
            for (auto* vl : cit->second) for (uint32_t vc : *vl) {
                VCl& Vc = vcl[vc]; if (Vc.J != J) die("open-stream pattern mismatch between compatible rows");
                cpairs[e]++;
                const BE& vb = bs[Vc.ug[0].mem[0]];
                vector<vector<Q>> Mi; bool haveMi = false;
                auto getMi = [&]() { if (haveMi) return true; vector<vector<Q>> P(e, vector<Q>(e));
                    for (int i = 0; i < e; i++) for (int k2 = 0; k2 < e; k2++) { Q sm; for (int s2 = 0; s2 < NS; s2++) if (vb.Vv[J[i]][s2].n && fr.B[s2][J[k2]].n) sm = add(sm, mul(vb.Vv[J[i]][s2], fr.B[s2][J[k2]])); P[i][k2] = sm; }
                    haveMi = true; return e == 0 || minv_nonneg(e, P, Mi); };
                // FAST PATH (exact integers): A = dV dB I - Vh Bh^T (= dV dB (I - P)), g = gcd(A), A' = A / g.
                // (I-P)^-1 = (dV dB / g) adj(A') / det(A') >= 0  <=>  det(A') != 0 and adj(A')[i][j] det(A') >= 0 for all i, j.
                // M^T u . w = 0  <=>  g det(A') (u.w) + eta_u . gam_w = 0, eta_u = adj(A')^T (Bh^T u), gam_w = Vh w.
                auto nmrej = [&]() { cnotm++; nnm++; if (NMR && nnm % NMR == 0) { if (getMi()) die("NMRECHECK: integer non-M but rational M-matrix"); nnmr++; } };
                bool fast = !GEXPL && C.intok && Vc.intok; i128 gdet = 1; vector<vector<i128>> adj;
                if (fast && e) { bool ov = false; vector<vector<i128>> A(e, vector<i128>(e)); i128 D = cmul(Vc.dV, C.dB, &ov), g = 0;
                    for (int i = 0; i < e; i++) for (int k2 = 0; k2 < e; k2++) { i128 sm = 0; for (int s2 = 0; s2 < NS; s2++) if (Vc.Vh[i][s2] && C.Bh[k2][s2]) sm = cadd(sm, cmul(Vc.Vh[i][s2], C.Bh[k2][s2], &ov), &ov); A[i][k2] = cadd(i == k2 ? D : 0, -sm, &ov); g = g128(g, A[i][k2]); }
                    if (!ov && g == 0) { nmrej(); continue; }   // I - P = 0: singular
                    if (!ov) { for (auto& r : A) for (auto& a : r) a /= g; i128 dt = idet(A, &ov); if (!ov) adj = iadj(A, &ov);
                        if (!ov) { if (dt == 0) { nmrej(); continue; } bool nn = true; for (auto& r : adj) for (auto a : r) if ((a < 0 && dt > 0) || (a > 0 && dt < 0)) nn = false;
                            if (!nn) { nmrej(); continue; } gdet = cmul(g, dt, &ov); } }
                    if (!ov) { // overflow-free bound for the per-(u, w) evaluation. Bh[k][s] = dB * B[s][J[k]] (e x NS), so bt = Bh u = Bh-matrix^T u in
                        // the theorem's orientation and eta = adj^T bt. Every intermediate of the loop below is at most max(t1 + t2, eta, gam, bet) in
                        // absolute value: |u.w| <= NS Umax Wmax, |bt_k| <= NS Bmax Umax = bet, |eta_k| <= e amax bet, |gam_k| <= NS Vmax Wmax,
                        // |v| <= t1 + e eta gam. The gate requires all of them <= 1e36 (computed in long double from exact integers; the relative
                        // rounding is below 1e-17, far inside the margin to 2^127 = 1.7e38), so no i128 operation of the loop can overflow.
                        long double am = 0; for (auto& r : adj) for (auto a : r) am = max(am, (long double)iabs(a));
                        long double t1 = (long double)iabs(gdet) * NS * Vc.Umax * C.Wmax, bet = NS * Vc.Umax * C.Bmax, eta = e * bet * am, gam = NS * Vc.Vmax * C.Wmax, t2 = e * eta * gam;
                        if (t1 + t2 > 1e36L || eta > 1e36L || gam > 1e36L || bet > 1e36L) ov = true; }
                    if (ov) { fast = false; nfallback++; } }
                if (!fast && !getMi()) { cnotm++; continue; }
                auto mt = [&](const V6& u) { if (nomt) return u; vector<Q> rr(e); for (int k2 = 0; k2 < e; k2++) { Q sm; for (int s2 = 0; s2 < NS; s2++) if (u[s2].n && fr.B[s2][J[k2]].n) sm = add(sm, mul(u[s2], fr.B[s2][J[k2]])); rr[k2] = sm; }
                    V6 o = u; for (int i = 0; i < e; i++) { Q z; for (int k2 = 0; k2 < e; k2++) z = add(z, mul(Mi[k2][i], rr[k2])); if (z.n) o = v6add(o, v6mul(vb.Vv[J[i]], z)); } return o; };
                vector<vector<array<i128, 5>>> gam; if (fast && e && !nomt) { gam.resize(C.wg.size()); for (size_t g2 = 0; g2 < C.wg.size(); g2++) for (auto& w : C.wg[g2].Wc) { array<i128, 5> gv{}; for (int k2 = 0; k2 < e; k2++) { i128 sm = 0; for (int s2 = 0; s2 < NS; s2++) sm += Vc.Vh[k2][s2] * (i128)w[s2]; gv[k2] = sm; } gam[g2].push_back(gv); } }
                for (auto& Ug : Vc.ug) {
                    ntrans++;
                    vector<V6> Up; vector<array<ll, 6>> Upc; vector<array<i128, 5>> eta; vector<array<ll, 6>> Ui;
                    if (fast) { for (auto& u : Ug.U) { array<ll, 6> a{}; for (int j = 0; j < NS; j++) a[j] = u[j].n; Ui.push_back(a);
                            if (e && !nomt) { array<i128, 5> bt{}, et{}; for (int k2 = 0; k2 < e; k2++) { i128 sm = 0; for (int s2 = 0; s2 < NS; s2++) sm += C.Bh[k2][s2] * (i128)a[s2]; bt[k2] = sm; }
                                for (int k3 = 0; k3 < e; k3++) { i128 sm = 0; for (int k2 = 0; k2 < e; k2++) sm += adj[k2][k3] * bt[k2]; et[k3] = sm; } eta.push_back(et); } } }
                    else { for (auto& u : Ug.U) Up.push_back(mt(u)); if (!GEXPL) Upc = canon_space(Up); }
                    for (size_t g2 = 0; g2 < C.wg.size(); g2++) { auto& Wg = C.wg[g2];
                        northo++;
                        if (fast) { bool orth = true;
                            for (size_t a = 0; a < Ui.size() && orth; a++) for (size_t b2 = 0; b2 < Wg.Wc.size(); b2++) { i128 uw = 0; for (int j = 0; j < NS; j++) uw += (i128)Ui[a][j] * Wg.Wc[b2][j];
                                i128 v = (e && !nomt) ? gdet * uw : uw; if (e && !nomt) for (int k2 = 0; k2 < e; k2++) v += eta[a][k2] * gam[g2][b2][k2];
                                if (v) { orth = false; break; } }
                            if (!orth && RECHK && (++nfastfail % RECHK) == 0) {   // --recheck R: every R-th integer FAIL is re-tested on the exact rational path
                                if (!getMi()) die("integer and rational M-matrix tests disagree (recheck)");
                                vector<V6> Up2; for (auto& u : Ug.U) Up2.push_back(mt(u)); auto Uc2 = canon_space(Up2); bool o2 = true;
                                for (auto& u : Uc2) { for (auto& wv : Wg.Wc) { i128 sm = 0; for (int j = 0; j < NS; j++) sm += (i128)u[j] * wv[j]; if (sm) { o2 = false; break; } } if (!o2) break; }
                                if (o2) die("RECHECK: integer orthogonality FAIL but rational PASS"); nrechk++; }
                            if (!orth) continue;
                            if (!getMi()) die("integer and rational M-matrix tests disagree"); }
                        else if (!GEXPL) { bool orth = true;
                            for (auto& u : Upc) { for (auto& wv : Wg.Wc) { i128 sm = 0; for (int j = 0; j < NS; j++) sm += (i128)u[j] * wv[j]; if (sm) { orth = false; break; } } if (!orth) break; }
                            if (!orth) continue; }
                        orthpass++;
                        for (uint32_t fi : Wg.mem) {
                            const FS& f = fs[fi];
                            if (GEXPL) { bool okg = true; for (size_t o = 0; o < Up.size() && okg; o++) if (!(v6dot(Up[o], f.t) == TOUTV[o])) okg = false; if (!okg) continue; }
                            vector<Q> X(e); bool xp = true;
                            for (int i = 0; i < e; i++) { Q sm; for (int k2 = 0; k2 < e; k2++) sm = add(sm, mul(Mi[i][k2], v6dot(vb.Vv[J[k2]], f.t))); X[i] = sm; if (sgn(sm) <= 0) xp = false; }
                            if (!xp) { xzero += Ug.mem.size(); continue; }
                            V6 T = f.t; if (!nox) for (int k2 = 0; k2 < e; k2++) for (int s2 = 0; s2 < NS; s2++) if (f.B[s2][J[k2]].n) T[s2] = add(T[s2], mul(f.B[s2][J[k2]], X[k2]));
                            int act = v6mask(T); unsigned long long Dact = 0; for (int m = 0; m < 64; m++) if (!(m & act)) Dact |= 1ULL << m;
                            bool dcap = true; if (!dropcap) for (auto& d : f.defs) { Q v = d.c0; for (int i = 0; i < e; i++) if (d.b[J[i]].n) v = add(v, mul(d.b[J[i]], X[i])); for (int j = 0; j < 6; j++) if (d.b[j].n && find(J.begin(), J.end(), j) == J.end()) die("def on a stream not open at the line"); if (cmpq(v, ONE) > 0) { dcap = false; break; } }
                            if (!dcap) continue;
                            bool fEast = frec.back()[fi].flip & 2;
                            for (uint32_t q : Ug.mem) {
                                mtests++;
                                if (bposb[q] & Dact) continue;
                                const BE& b = bs[q]; bool cap = true;
                                if (!dropcap) for (auto& c : b.cap) if (cmpq(v6dot(c, T), ONE) > 0) { cap = false; break; }
                                if (!cap) continue;
                                if (dropwest0 && e == 0 && !fEast && !(brec[L][borig[q]].flip & 2)) { dropped0++; continue; }
                                hits++; byEh[e]++;
                                if (hits <= maxhits) { map<pair<int, int>, int> g; fchain(fi, g); bchainm(q, g); print_grid(g); }
                            }
                        }
                    }
                }
            }
        }
    };
    for (int i = 0; i < fcols; i++) {
        int x = W - 1 - i; Arena nx; vector<Rec> nr;
        auto hf = [&](uint32_t id) { size_t h = 1469598103934665603ULL; const ll* p = nx.at(id); size_t Ln = nx.len(id); for (size_t q = 0; q < Ln; q++) h ^= (size_t)p[q] + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2); return h; };
        auto ef = [&](uint32_t u, uint32_t v) { size_t Ln = nx.len(u); return Ln == nx.len(v) && !memcmp(nx.at(u), nx.at(v), Ln * sizeof(ll)); };
        unordered_set<uint32_t, decltype(hf), decltype(ef)> idx(1024, hf, ef);
        bool lastl = i == fcols - 1 && !allpairs;
        for (uint32_t si = 0; si < fcur.size(); si++) {
            if ((si & 255) == 0) timeup();
            if (FSHK > 1 && i == FSHL && (long)(si % FSHK) != FSHk) continue;   // --fshard: expand only this part of forward layer FSHL
            if (lastl && BATCH && (long)nx.size() >= BATCH) {   // --batch: join the collected part of the last layer now
                Arena keep = move(fcur); idx.clear(); frec.push_back(nr); fcur = move(nx); ijoin();
                frec.pop_back(); nx = Arena(); nr.clear(); fcur = move(keep); }
            FS st = fdecode(fcur.at(si));
            fsucc(st, x, [&](const FS& ns, int cw) {
                if (!PINC.empty() && PINC[x] >= 0 && cw != PINC[x]) return;
                if (x == RPX) { rpemit++; if (!rowok(ns)) { rpdrop++; return; } }
                bool fl; Key k = fcanon(ns, &fl); uint32_t id = nx.size(); nx.off.push_back(nx.a.size()); nx.a.insert(nx.a.end(), k.begin(), k.end());
                if (!idx.insert(id).second) { nx.a.resize(nx.off.back()); nx.off.pop_back(); return; }
                int e = 0; for (int r = 0; r < H; r++) e += (ns.ea[r] == 2) + (ns.etd[r] >= 0);
                nr.push_back({si, (uint16_t)cw, (uint8_t)((fl ? 1 : 0) | ((e > 0 || (frec.back()[si].flip & 2)) ? 2 : 0))});
            });
        }
        if (lastl) { idx.clear(); frec.push_back(nr); fcur = move(nx); ijoin(); printf("FLAYER f %d col %d (last, joined in %ld batches; states per batch deduplicated) t %.1f\n", i + 1, x, nbatch, el()); fflush(stdout); break; }
        printf("FLAYER f %d col %d states %zu t %.1f\n", i + 1, x, nx.size(), el()); fflush(stdout);
        idx.clear(); frec.push_back(nr); fcur = move(nx);
        if (fcur.size() == 0) break;
    }
    if (!allpairs) {
        printf("IJOIN line %d: class pairs by e %ld/%ld/%ld/%ld/%ld, non-M class pairs %ld, transforms %ld, orth tests %ld (pass %ld), member tests %ld, zero-stream member pairs %ld, dropped west-only e0 %ld, rational-fallback class pairs %ld, hits by e %ld/%ld/%ld/%ld/%ld\n",
               L, cpairs[0], cpairs[1], cpairs[2], cpairs[3], cpairs[4], cnotm, ntrans, northo, orthpass, mtests, xzero, dropped0, nfallback, byEh[0], byEh[1], byEh[2], byEh[3], byEh[4]);
        printf("RESULT mitm N %d H %d W %d L %d EMAX %d: hits %ld -> %s t %.1f\n", N, H, W, L, EMAX, hits, hits ? "CANDIDATES (exact_check each grid)" : (eastfree ? "no east-free join at line L" : dropwest0 ? "INF (open-stream join at line L, scope EMAX; e=0 west-only pairs left to the signed west-only search)" : "INF (open-stream join at line L, scope EMAX)"), el());
        printf("COVERAGE forward states joined %ld in %ld batches, fshard %ld/%ld at layer %d; integer orth FAILs %ld, rechecked rationally %ld (all agreed)\n", fjoined, nbatch, FSHk, FSHK, FSHL, nfastfail, nrechk);
        printf("NMCOVERAGE integer non-M rejections %ld, rechecked rationally %ld (all agreed)\n", nnm, nnmr);
        if (RPX >= 0) printf("ROWPRUNE line %d: forward emits %ld, dropped %ld (no row-compatible table word)\n", RPX, rpemit, rpdrop);
        return 0;
    }
    if ((int)frec.size() - 1 != fcols) { printf("RESULT mitm N %d H %d W %d L %d EMAX %d: hits 0 -> INF at this line (forward layer empty) t %.1f\n", N, H, W, L, EMAX, el()); return 0; }
    long pairs = 0, byEp[8] = {0}, notm = 0; hits = 0; xzero = 0; for (auto& z : byEh) z = 0;
    for (uint32_t fi = 0; fi < fcur.size(); fi++) {
        FS f = fdecode(fcur.at(fi));
        vector<int> J; for (int r = 0; r < H; r++) { if (f.ea[r] == 2) J.push_back(r); } for (int r = 0; r < H; r++) if (f.etd[r] >= 0) J.push_back(3 + r);
        int e = J.size();
        if (eastfree && (e || !f.defs.empty())) continue;
        vector<V6> Wsp = f.V; Wsp.push_back(f.t); auto Wc = canon_space(Wsp);
        for (size_t q = 0; q < bs.size(); q++) {
            const BE& b = bs[q]; bool okc = true;
            for (int r = 0; r < H && okc; r++) {
                int sw = f.sw[r], acc = b.acc[r];
                if (sw == 1 && !acc) okc = false;
                else if (sw == 2 && acc) okc = false;
                else if (acc == 2 && sw != 1) okc = false;
                else if ((f.ea[r] == 2) != (b.pe[r] == 2)) okc = false;
                else if (f.ea[r] == 1 && b.pe[r] == 1) okc = false;
                else if ((f.etd[r] >= 0) != (b.etw[r] >= 0)) okc = false;
                else if (f.etd[r] >= 0 && f.etd[r] + b.etw[r] + 1 > UG) okc = false;
                else if (f.chk[r] >= 0) { if (b.ook[r] < 0 || f.chk[r] + b.ook[r] + 1 > UG) okc = false; }
                else if (b.ook[r] >= 0 && !b.oohas[r]) okc = false;
            }
            if (!okc) continue;
            pairs++; byEp[e]++;
            // P = Vv B, Mi = (I - P)^-1 >= 0
            vector<vector<Q>> P(e, vector<Q>(e)), Mi;
            for (int i = 0; i < e; i++) for (int k2 = 0; k2 < e; k2++) { Q sm; for (int s2 = 0; s2 < NS; s2++) if (b.Vv[J[i]][s2].n && f.B[s2][J[k2]].n) sm = add(sm, mul(b.Vv[J[i]][s2], f.B[s2][J[k2]])); P[i][k2] = sm; }
            if (e && !minv_nonneg(e, P, Mi)) { notm++; continue; }
            vector<Q> X(e); for (int i = 0; i < e; i++) { Q sm; for (int k2 = 0; k2 < e; k2++) sm = add(sm, mul(Mi[i][k2], v6dot(b.Vv[J[k2]], f.t))); X[i] = sm; }
            bool xp = true; for (int i = 0; i < e; i++) if (sgn(X[i]) <= 0) xp = false;
            if (!xp) { xzero++; continue; }
            V6 T = f.t; if (!nox) for (int k2 = 0; k2 < e; k2++) for (int s2 = 0; s2 < NS; s2++) if (f.B[s2][J[k2]].n) T[s2] = add(T[s2], mul(f.B[s2][J[k2]], X[k2]));
            int act = v6mask(T);
            bool pos = true; for (int m : b.pos) if (!(m & act)) { pos = false; break; }
            if (!pos) continue;
            // M^T u = u + sum_i z_i Vv[J[i]],  z = Mi^T (B^T u)
            auto mt = [&](const V6& u) { if (nomt) return u; vector<Q> rr(e); for (int k2 = 0; k2 < e; k2++) { Q sm; for (int s2 = 0; s2 < NS; s2++) if (u[s2].n && f.B[s2][J[k2]].n) sm = add(sm, mul(u[s2], f.B[s2][J[k2]])); rr[k2] = sm; }
                V6 o = u; for (int i = 0; i < e; i++) { Q z; for (int k2 = 0; k2 < e; k2++) z = add(z, mul(Mi[k2][i], rr[k2])); if (z.n) o = v6add(o, v6mul(b.Vv[J[i]], z)); } return o; };
            bool orth = true;
            if (GEXPL) { for (size_t o = 0; o < b.U.size() && orth; o++) { V6 g = mt(b.U[o]); if (!(v6dot(g, f.t) == TOUTV[o])) orth = false; } }
            else for (auto& u : b.U) { V6 uq = mt(u); for (auto& w : Wc) { Q s2; for (int j = 0; j < NS; j++) if (uq[j].n && w[j]) s2 = add(s2, mul(uq[j], mk(w[j], 1))); if (s2.n) { orth = false; break; } } if (!orth) break; }
            if (!orth) continue;
            bool cap = true;
            if (!dropcap) { for (auto& c : b.cap) if (cmpq(v6dot(c, T), ONE) > 0) { cap = false; break; }
                for (auto& d : f.defs) { Q v = d.c0; for (int i = 0; i < e; i++) if (d.b[J[i]].n) v = add(v, mul(d.b[J[i]], X[i])); for (int j = 0; j < 6; j++) if (d.b[j].n && find(J.begin(), J.end(), j) == J.end()) die("def on a stream not open at the line"); if (cmpq(v, ONE) > 0) { cap = false; break; } } }
            if (!cap) continue;
            hits++; byEh[e]++;
            if (hits <= maxhits) { map<pair<int, int>, int> g; fchain(fi, g); bchain(L, q, g); print_grid(g); }
        }
    }
    printf("JOIN line %d: forward %zu, backward %zu, compatible pairs by e %ld/%ld/%ld/%ld, non-M %ld, zero-stream %ld, hits by e %ld/%ld/%ld/%ld\n", L, fcur.size(), bs.size(), byEp[0], byEp[1], byEp[2], byEp[3], notm, xzero, byEh[0], byEh[1], byEh[2], byEh[3]);
    printf("RESULT mitm N %d H %d W %d L %d EMAX %d: hits %ld -> %s t %.1f\n", N, H, W, L, EMAX, hits, hits ? "CANDIDATES (exact_check each grid)" : (eastfree ? "no east-free join at line L" : "INF (open-stream join at line L, scope EMAX)"), el());
}
