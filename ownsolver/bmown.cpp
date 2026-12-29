// bmown: a tile search solver for Builderment belt layouts (belts, splitters, hops), written for the game.
// Semantics follow bmsolver/model.py (pieces, links, ports) and bmsolver/check.py (exact steady-state flows).
// See TEAM_LOG.md "DESIGN NOTE" for the propagators and why each is sound.
#include <algorithm>
#include <array>
#include <climits>
#include <random>
#include <functional>
#include <deque>
#include <unordered_set>
#include <set>
#include <map>
#include <chrono>
#include <cmath>
#include <cfenv>
#include <sys/wait.h>
#include <unistd.h>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "json.hpp"
#include "rational.hpp"

QCtx qctx;

using namespace std;
typedef uint32_t Mask;

static const int MAXN = 4096;
static const int MAXC = 64;         // commodities
static const int REACH = 7;         // hop reach (exit 1..7 tiles ahead)
static const int DX[4] = {0, -1, 0, 1}, DY[4] = {-1, 0, 1, 0};
static const char KCH[5] = {'B', 'S', 'I', 'O', 'T'};
enum { KB = 0, KS = 1, KI = 2, KO = 3, KT = 4 };     // KT: storage (game id 3011), only with --storage
bool storage_on = false;

static inline int VAL(int k, int o) { return 1 + k * 4 + o; }
static inline int KIND(int v) { return (v - 1) / 4; }
static inline int DIRV(int v) { return (v - 1) % 4; }
static inline Mask BIT(int v) { return (Mask)1 << v; }
static inline int OPP(int d) { return (d + 2) & 3; }
static const Mask BIT_E = 1;
static const int NVMAX = 21;        // values per tile: empty + 4 kinds x 4 directions, + storage T x 4 (--storage)
int NVAL = 17;                       // values in use (21 with --storage)
Mask ALL = (1u << 17) - 1;           // every value in use

Mask PUSH[4], ACC[4];

static void init_masks() {
    for (int d = 0; d < 4; d++) {
        PUSH[d] = BIT(VAL(KB, d)) | BIT(VAL(KO, d)) | BIT(VAL(KS, d)) | BIT(VAL(KS, (d + 3) & 3)) | BIT(VAL(KS, (d + 1) & 3));
        ACC[d] = BIT(VAL(KS, d)) | BIT(VAL(KI, d));
        for (int o = 0; o < 4; o++)
            if (o != OPP(d)) ACC[d] |= BIT(VAL(KB, o));
        if (storage_on) { PUSH[d] |= BIT(VAL(KT, d)); ACC[d] |= BIT(VAL(KT, d)); }   // T d: in from behind only, out ahead
    }
}
// directions value v pushes into (surface)
static inline int push_dirs(int v, int* out) {
    if (v == 0) return 0;
    int k = KIND(v), o = DIRV(v);
    if (k == KB || k == KO || k == KT) { out[0] = o; return 1; }
    if (k == KS) { out[0] = o; out[1] = (o + 1) & 3; out[2] = (o + 3) & 3; return 3; }
    return 0;
}
static inline bool single(Mask m) { return m && !(m & (m - 1)); }
static inline int only(Mask m) { return __builtin_ctz(m); }
static inline int popc(Mask m) { return __builtin_popcount(m); }

// ------------------------------------------------------------------ problem
struct Port { int cell, d; int kind; long long vec[MAXC]; bool live; };   // live: some commodity > 0   // kind 1 in, 2 out

int W, H, N, NC;
long long D;
vector<Port> fixedPorts;
vector<vector<vector<Port>>> portGroups;     // groups -> options -> ports
vector<pair<int, Mask>> fixedTiles;
vector<pair<int, Mask>> premises;     // --premises FILE: root removals "C cell mask" (the --checkreasons child)
struct LeafPrem { int kind, p, d, c, side; long long b; Mask mask; };
vector<vector<pair<int, Mask>>> prem_clauses;   // --premises: link literals as nogoods (set by init_domains)
vector<LeafPrem> leaf_prem;           // --premises: "L kind p d mask" (link literal) and "B kind p d c side b" (flow bound)

// active port layout
int portKind[MAXN][4];
long long portVec[MAXN][4][MAXC];
vector<Port> ins, outs;

static int NBT[MAXN][4][8];            // NBT[p][d][n]: the cell n steps from p in direction d, or -1 (n <= REACH)
static void nb_init() {
    for (int p = 0; p < N; p++) for (int d = 0; d < 4; d++) for (int n = 0; n < 8; n++) {
        int x = p % W + DX[d] * n, y = p / W + DY[d] * n;
        NBT[p][d][n] = x < 0 || y < 0 || x >= W || y >= H ? -1 : y * W + x;
    }
}
static inline int nb(int p, int d) { return NBT[p][d][1]; }
static inline int nbn(int p, int d, int n) { return NBT[p][d][n]; }

// ---- machines (RESEARCH 9.1 a; no arms, no storage, no partial machines). A placement (type, anchor, rotation) that
// fits is a cell Y with values 0/1 after the tiles (cells YC0 .. YC0+NY-1). A machine tile is a tile covered by a Y
// that holds; its tile value is empty. Links: a machine output tile pushes in its output direction (into a piece, a
// machine input or an out port), an input tile accepts only items moving straight in across its input side.
struct MType { int bid, count; long long need[MAXC], make[MAXC]; };
struct Place { int type, ax, ay, o; vector<int> tiles; vector<pair<int, int>> ins; int ot, od; };   // ins: (tile, side)
vector<MType> mtypes;
vector<Place> places;
int NY = 0, YC0 = 0, LIT0 = 0;          // Y cells from YC0 = N, link literals from LIT0 = YC0 + NY
static vector<int> macc[MAXN][4], mpush[MAXN][4], ycover[MAXN];   // Y cells accepting d at q / pushing d from p / covering p
vector<vector<int>> ywatch;             // per Y: the tiles whose local supports read it
bool made[MAXC];                        // some machine type makes commodity c
string geofile;                         // machines.json (default: ../bmsolver/ next to the binary)

// ------------------------------------------------------------------ state
Mask dom[MAXN];
vector<pair<int, Mask>> trail;
long long nodes = 0, fails = 0, leaves = 0, uncertain = 0;
chrono::steady_clock::time_point t0;
double timeout = 60;
bool use_lp = true, use_sat = true, use_bounds = true, lp_split = false;
int lp_every = 1, cdcl_lpevery = 5;
// LP budget, deterministic: work is counted in units (a row term, a cell visited, a watch looked at; a tableau entry
// counts 1/6). The in-search LP runs only while its share of the work is below lp_share + lp_k * the recent leaf rate:
// leaves are the full assignments propagation alone fails to refute, so many of them mean the LP pays its way.
double lp_work = 0, prop_work = 0, leaf_rate = 0, lp_share = 0.1, lp_k = 20;
int lp_gap = 1, lp_tick = 0, lp_gapmax = 24;   // adaptive LP interval; lp_every and cdcl_lpevery apply only with --lpadapt 0
static size_t path_depth();
struct Lit;
extern vector<vector<pair<int, Mask>>> nogoods;
int fail_code = 0;   // which check failed last: 0 local, 1 reach, 2 lb, 3 ub, 4 maxflow, 5 lp
bool lp_nowarm = false;
static bool nogood_prop(bool& changed);
static bool ng_off = false;            // run_check: the widened domains are not on the trail, so watches must not move
int lp_maxvars = 3000;
bool timed_out = false;

// ---- reasons (CDCL mode, --cdcl): every value removal is an event (cell, value) with a decision level and a reason.
// A reason is a list of pairs (cell q, mask M) meaning "the values M had been removed from q", or DEC (implied by
// the decisions up to the event's level: always true, used where no exact explanation is computed), or DECISION.
typedef vector<pair<int, Mask>> Pairs;
bool R_ON = false;
int curlvl = 0;
static int ev_lvl[MAXN * NVMAX], ev_rs[MAXN * NVMAX], ev_rl[MAXN * NVMAX];   // rl: -1 decision, -2 DEC, >= 0 pairs in pool
static int ev_pos[MAXN * NVMAX];          // trail entry that last removed value v of p (-1: removed for good before the trail)
vector<pair<int, Mask>> rpool;
vector<int> evtrail;
vector<int> trail_ev, trail_pool;
bool deciding = false;
// conflict reason of the last failure
bool CR_dec = true;
Pairs CRp;
static signed char saved_phase[MAXN];
// --bin1: every reason of exactly one tile event y seen during search is a valid implication y => x (x: the events it
// removed) under the root facts; kept per root and used by binary minimization like the root probing cache (imp).
bool bin1_on = false;
static std::unordered_map<int, vector<int>> bin1;
static size_t bin1_n = 0;
static inline void bin1_add(int y, int x) {
    if (bin1_n >= 4000000) return;
    auto& v = bin1[y];
    if (v.size() >= 16 || std::find(v.begin(), v.end(), x) != v.end()) return;
    v.push_back(x); bin1_n++;
}
// --checkreasons K (debug): every K-th reasoned restriction and conflict of each rule is kept, and after the search each
// is re-checked from the root in a fresh --dfs child: premises applied (each item (q, M): q lacks M), the consequence
// negated (the cell keeps only the removed values; none for a conflict). A FOUND child means the reason is invalid.
int chk_every = 0, chk_cap = 300;
int chk_corrupt = 0;                   // negative controls: --reasoncorrupt drops one premise item, --reasoncorruptall all
bool in_prop = false;
struct ChkSample { int rule; bool conflict; Pairs prem; int cell; Mask removed; };
vector<ChkSample> chk_samples;
static long long chk_seen[32], chk_taken[32];
static int chk_rule();
static void chk_take(const Pairs& prem, bool conflict, int cell, Mask removed) {
    int r = chk_rule();
    if (chk_seen[r]++ % chk_every || chk_taken[r] >= chk_cap) return;
    chk_taken[r]++;
    chk_samples.push_back({r, conflict, prem, cell, removed});
}
static const char* CHK_NAME[] = {"support", "unit", "count", "c1", "sat", "outsplit", "nogood", "minsplit", "minbranch",
                                 "reach", "flow_lb", "flow_ub", "maxflow", "lp", "lpbounds", "lcg", "other"};
// --witness FILE: a known valid layout of this spec (text grid, two-character codes, '..' empty). Every reason, conflict,
// bound and learned clause is checked against it as it is made (no search): when all its premises hold on the
// witness, its consequence must too, else WITNESSFAIL. Literals read by bmown's own definitions (lit_prop), flows exact
// (leaf_check). An item the witness cannot value (machines, pure-feed literals) makes the check "unknown".
string wit_file;
// --block FILE: layouts that must not be found again (all-solutions driver): grids of H rows of 2W chars, a blank line
// between grids. Each grid becomes the nogood "every tile equals this grid" (an empty tile included).
vector<vector<string>> block_grids;
vector<int> wit;                                   // value per cell (tiles, link literals), -1 unknown
vector<Q> wit_flow;                                // exact flow per bound variable (after lcg_build)
bool wit_ready = false, wit_cap = false;
long long wit_chk[17], wit_live[17], wit_bad[17], wit_unk[17], wit_ng = 0, wit_ngbad = 0, wit_ngunk = 0;   // live: premises hold
long long wit_on[17], wit_onbad[17];               // steps (removals, bounds, fails) taken while the domains still hold the
long long wit_props = 0;                          // propagations (every rule, global checks included) run to
bool wit_assume = false;                           // witness, with or without a reason; assume: a probe or DFS branch
extern vector<long long> fb[2];
static int wit_lastoff = -1;                       // the cell (or -2 - j: bound) that last showed a disagreement
static bool wit_agrees() {                         // every domain and bound still holds the witness
    if (wit_lastoff >= 0 && wit_lastoff < (int)wit.size() && wit[wit_lastoff] >= 0 && !(dom[wit_lastoff] >> wit[wit_lastoff] & 1)) return false;
    for (int c = 0; c < (int)wit.size(); c++) if (wit[c] >= 0 && !(dom[c] >> wit[c] & 1)) { wit_lastoff = c; return false; }
    for (size_t j = 0; j < wit_flow.size() && j < fb[0].size(); j++)
        if (cmpq(wit_flow[j], Q(fb[0][j])) > 0 || cmpq(wit_flow[j], Q(fb[1][j])) < 0) { wit_lastoff = -2 - (int)j; return false; }
    return true;
}
static int wit_item(const pair<int, Mask>& it, bool in) {   // 1 holds, 0 not, -1 unknown; in: nogood item (c in M),
    if (it.first >= 0) {                                    // else a reason item (c lacks M)
        if (it.first >= (int)wit.size() || wit[it.first] < 0) return -1;
        bool has = it.second >> wit[it.first] & 1;
        return in ? has : !has;
    }
    int j = (-1 - it.first) >> 1, side = (-1 - it.first) & 1;
    if (j >= (int)wit_flow.size()) return -1;
    int c = cmpq(wit_flow[j], Q((long long)it.second));
    return side == 0 ? c <= 0 : c >= 0;
}
static int wit_all(const Pairs& ps, bool in) {
    int r = 1;
    for (auto& it : ps) { int s = wit_item(it, in); if (s == 0) return 0; if (s < 0) r = -1; }
    return r;
}
static void wit_fail(const char* what, int r, const Pairs& ps, int cell, long long info) {
    printf("WITNESSFAIL rule %s %s cell %d %lld items", r < 17 ? CHK_NAME[r] : "learned", what, cell, info);
    for (auto& it : ps) printf(" (%d,%llu)", it.first, (unsigned long long)it.second);
    printf("\n");
}
static void wit_check(const Pairs& why, int p, Mask removed) {   // p < 0: a conflict
    int r = chk_rule(), a = wit_all(why, false);
    wit_chk[r]++;
    if (a == 0) return;
    wit_live[r] += a == 1;
    if (p >= 0 && (p >= (int)wit.size() || wit[p] < 0)) { wit_unk[r]++; return; }
    if (p >= 0 && !(removed >> wit[p] & 1)) return;
    if (a < 0) { wit_unk[r]++; return; }
    wit_bad[r]++;
    wit_fail(p < 0 ? "conflict" : "restrict", r, why, p, (long long)removed);
}
static void wit_bound(int j, int side, long long v, const Pairs& why) {
    if (j >= (int)wit_flow.size()) return;
    int r = chk_rule(), c = cmpq(wit_flow[j], Q(v)), a = wit_all(why, false);
    wit_chk[r]++;
    wit_live[r] += a == 1;
    if (a == 0 || (side == 0 ? c <= 0 : c >= 0)) return;
    if (a < 0) { wit_unk[r]++; return; }
    wit_bad[r]++;
    wit_fail(side == 0 ? "bound_hi" : "bound_lo", r, why, j, v);
}
static void wit_clause(const Pairs& ng) {
    int a = wit_all(ng, true);
    wit_ng++;
    if (a < 0) wit_ngunk++;
    if (a == 1) { wit_ngbad++; wit_fail("clause", 17, ng, -1, 0); }
}
static inline bool setdom(int p, Mask m, bool& changed, const Pairs* why = nullptr) {
    if (m == dom[p]) return true;
    if (chk_every && R_ON && why && !deciding && m) chk_take(*why, false, p, dom[p] & ~m);
    if (wit_ready && R_ON && why && !deciding) wit_check(*why, p, dom[p] & ~m);
    if (wit_ready && !deciding && !wit_assume && p < (int)wit.size() && wit_agrees()) {   // a step taken on the witness
        int r = chk_rule();
        wit_on[r]++;
        if (wit[p] >= 0 && !(m >> wit[p] & 1)) { wit_onbad[r]++; wit_fail("removes_witness", r, why ? *why : Pairs(), p, (long long)(dom[p] & ~m)); }
    }
    if (!m) {
        if (R_ON) {
            if (why == nullptr || deciding) CR_dec = true;
            else { CR_dec = false; CRp = *why; CRp.push_back({p, ALL & ~dom[p]}); }
        }
        return false;
    }
    trail_ev.push_back(evtrail.size());
    trail_pool.push_back(rpool.size());
    trail.push_back({p, dom[p]});
    for (Mask r = dom[p] & ~m; r; r &= r - 1) ev_pos[p * NVAL + __builtin_ctz(r)] = trail.size() - 1;
    if (R_ON) {
        int rs = rpool.size(), rl;
        if (deciding) rl = -1;
        else if (why == nullptr) rl = -2;
        else { rl = why->size(); rpool.insert(rpool.end(), why->begin(), why->end()); }
        int b1 = (bin1_on && rl == 1 && (*why)[0].first >= 0 && single((*why)[0].second)) ? (*why)[0].first * NVAL + __builtin_ctz((*why)[0].second) : -1;
        for (Mask r = dom[p] & ~m; r; r &= r - 1) {
            int ev = p * NVAL + __builtin_ctz(r);
            ev_lvl[ev] = curlvl; ev_rs[ev] = rs; ev_rl[ev] = rl;
            evtrail.push_back(ev);
            if (b1 >= 0) bin1_add(b1, ev);
        }
    }
    dom[p] = m;
    if (single(m)) saved_phase[p] = __builtin_ctz(m);
    changed = true;
    return true;
}
// ---- flow bounds (CDCL only): integer bounds fb[0][j] = hi, fb[1][j] = lo per flow variable j. Every change is an
// event (id BEV0 + index into bevs) with a reason, undone through the trail (entries with a negative cell id).
// Atom (aenc(j, side), b) in reasons and nogoods: "hi_j <= b" (side 0) or "lo_j >= b" (side 1). Flows are real,
// so the negation of an atom is strict: bound atoms are not asserted, only used to detect conflicts (but see DS).
struct BEv { int j, side; long long val, old; int lvl, rs, rl; };
vector<BEv> bevs;
vector<long long> fb[2];
vector<vector<int>> fhist[2];          // per variable: its hi / lo events (indices into bevs), oldest first
static const int BEV0 = MAXN * NVMAX;
static inline int aenc(int j, int side) { return -1 - 2 * j - side; }
static pair<int, Mask> hi_item(int j);
// --dstrict S (default 64, 0: off): the spec is scaled by S, so a real bound a is stored as aS, and aS-1 (hi) / aS+1 (lo) read "< a" / "> a".
// The negation of a bound atom is then a bound again, so conflict analysis may stop at a bound UIP and assert it. Exact
// while every row has fewer than S terms (lcg_build turns strictness off otherwise) and every fb write is through setb.
long long DS = 64;
static inline long long offgrid(long long v) { return DS && ((v % DS) + DS) % DS ? 1 : 0; }
static inline long long dnorm(int side, long long v) {             // weaken to the nearest representable bound
    if (!offgrid(v)) return v;
    long long r = ((v % DS) + DS) % DS;
    return side == 0 ? v - r + DS - 1 : v - r + 1;
}
static inline long long lo_rel(int j) { return fb[1][j] - offgrid(fb[1][j]); }   // the bounds without strictness
static inline long long hi_rel(int j) { return fb[0][j] + offgrid(fb[0][j]); }
static inline bool tightens(int j, int side, long long v) { v = dnorm(side, v); return side == 0 ? v < fb[0][j] : v > fb[1][j]; }
static inline bool setb(int j, int side, long long v, const Pairs& why) {
    v = dnorm(side, v);
    long long& cur = fb[side][j];
    if (side == 0 ? v >= cur : v <= cur) return true;
    if (wit_ready) wit_bound(j, side, v, why);
    if (wit_ready && !wit_assume && j < (int)wit_flow.size() && wit_agrees()) {   // a bound set on the witness
        int r = chk_rule(), c = cmpq(wit_flow[j], Q(v));
        wit_on[r]++;
        if (side == 0 ? c > 0 : c < 0) { wit_onbad[r]++; wit_fail("bound_excludes_witness", r, why, j, v); }
    }
    long long other = fb[side ^ 1][j];
    if (side == 0 ? v < other : v > other) {
        CR_dec = false; CRp = why; CRp.push_back(side == 1 ? hi_item(j) : make_pair(aenc(j, 1), (Mask)other));
        return false;
    }
    trail_ev.push_back(evtrail.size());
    trail_pool.push_back(rpool.size());
    trail.push_back({-1 - j, (Mask)side});                        // a bound entry: -1 - j and its side
    fhist[side][j].push_back(bevs.size());
    evtrail.push_back(BEV0 + bevs.size());
    bevs.push_back({j, side, v, cur, curlvl, (int)rpool.size(), (int)why.size()});
    rpool.insert(rpool.end(), why.begin(), why.end());
    cur = v;
    return true;
}
size_t ng_qhead = 0, lcg_qhead = 0, lf_qhead = 0;   // trail entries already seen by nogood_prop / lcg_prop / local_fix
bool lf_all = true;                    // next local_fix checks the supports of every cell
size_t reach_qhead = 0;                // propagate runs reach only after a tile changed since reach_qhead (or reach_all)
bool reach_all = true;
bool ng_rewatch = true;
static inline void undo(size_t to) {
    ng_qhead = min(ng_qhead, to);
    lcg_qhead = min(lcg_qhead, to);
    lf_qhead = min(lf_qhead, to);
    reach_qhead = min(reach_qhead, to);
    if (trail.size() > to) {
        evtrail.resize(trail_ev[to]);
        rpool.resize(trail_pool[to]);
        trail_ev.resize(to);
        trail_pool.resize(to);
    }
    for (; trail.size() > to; trail.pop_back()) {
        if (trail.back().first >= 0) { dom[trail.back().first] = trail.back().second; continue; }
        BEv& e = bevs.back();
        fb[e.side][e.j] = e.old;
        fhist[e.side][e.j].pop_back();
        bevs.pop_back();
    }
}

// ---- machine-aware link ends: "q accepts d" is x_q in ACC[d] or a Y of macc[q][d] holds; "r pushes e" likewise
static inline bool yposs(const vector<int>& ys) { for (int y : ys) if (dom[y] & BIT(1)) return true; return false; }
static inline int ysure(const vector<int>& ys) { for (int y : ys) if (dom[y] == BIT(1)) return y; return -1; }
static inline void yfail(const vector<int>& ys, Pairs& out) { for (int y : ys) out.push_back({y, BIT(1)}); }
static inline bool acc_poss(int q, int d) { return (dom[q] & ACC[d]) || yposs(macc[q][d]); }
static inline bool push_poss(int r, int e) { return (dom[r] & PUSH[e]) || yposs(mpush[r][e]); }
// Unit propagation of the clause "x_q in M, or some y of ys holds", given the premises in why (extended in place).
static bool force_disj(int q, Mask M, const vector<int>& ys, Pairs& why, bool& changed) {
    int n = 0, open = -1;
    for (int y : ys) if (dom[y] & BIT(1)) { n++; open = y; }
    const Pairs* W = R_ON ? &why : nullptr;
    if (n == 0) { if (R_ON) yfail(ys, why); return setdom(q, dom[q] & M, changed, W); }
    if (n == 1 && !(dom[q] & M)) {
        if (R_ON) { why.push_back({q, M}); for (int y : ys) if (y != open) why.push_back({y, BIT(1)}); }
        return setdom(open, BIT(1), changed, W);
    }
    return true;
}

// ------------------------------------------------------------------ local supports
// Is there a possible user of output direction d from tile p (neighbour acceptor or out port)?
static inline bool out_possible(int p, int d) {
    int q = nb(p, d);
    if (q < 0) return portKind[p][d] == 2;
    return acc_poss(q, d);
}
// Possible feeder into p of items moving in direction e (neighbour pusher at p - e, or an in port).
static inline bool in_possible(int p, int e) {
    int r = nb(p, OPP(e));
    if (r < 0) return portKind[p][OPP(e)] == 1;
    return push_poss(r, e);
}
// I d at p: a possible first exit within reach.
static inline bool exit_possible(int p, int d) {
    Mask od = BIT(VAL(KO, d));
    for (int n = 1; n <= REACH; n++) {
        int q = nbn(p, d, n);
        if (q < 0) return false;
        if (dom[q] & od) return true;
    }
    return false;
}
// O d at p: a possible entrance whose first exit could be p.
static inline bool entrance_possible(int p, int d) {
    Mask od = BIT(VAL(KO, d)), id = BIT(VAL(KI, d));
    for (int n = 1; n <= REACH; n++) {
        int r = nbn(p, OPP(d), n);
        if (r < 0) return false;
        if (dom[r] & id) return true;
        if (dom[r] == od) return false;          // a forced exit between catches any entrance further back
    }
    return false;
}

static bool supported(int p, int v) {
    if (v == 0) return true;
    int k = KIND(v), o = DIRV(v);
    switch (k) {
    case KB:
        if (!out_possible(p, o)) return false;
        return in_possible(p, o) || in_possible(p, (o + 1) & 3) || in_possible(p, (o + 3) & 3);
    case KS:
        if (!(out_possible(p, o) || out_possible(p, (o + 1) & 3) || out_possible(p, (o + 3) & 3))) return false;
        return in_possible(p, o);
    case KI:
        return in_possible(p, o) && exit_possible(p, o);
    case KO:
        return out_possible(p, o) && entrance_possible(p, o);
    case KT:                                                   // a belt fed only from behind
        return out_possible(p, o) && in_possible(p, o);
    }
    return false;
}


// Why value v is unsupported at p (mirrors supported()): pairs of (cell, mask removed there). Edges are static.
static void explain_unsupported(int p, int v, Pairs& out) {
    int k = KIND(v), o = DIRV(v);
    auto outfail = [&](int d) { int q = nb(p, d); if (q >= 0) { out.push_back({q, ACC[d]}); yfail(macc[q][d], out); } };
    auto infail = [&](int e) { int r = nb(p, OPP(e)); if (r >= 0) { out.push_back({r, PUSH[e]}); yfail(mpush[r][e], out); } };
    switch (k) {
    case KB:
        if (!out_possible(p, o)) { outfail(o); return; }
        infail(o); infail((o + 1) & 3); infail((o + 3) & 3); return;
    case KS:
        if (!(out_possible(p, o) || out_possible(p, (o + 1) & 3) || out_possible(p, (o + 3) & 3))) {
            outfail(o); outfail((o + 1) & 3); outfail((o + 3) & 3); return;
        }
        infail(o); return;
    case KI:
        if (!in_possible(p, o)) { infail(o); return; }
        for (int n = 1; n <= REACH; n++) { int q = nbn(p, o, n); if (q < 0) break; out.push_back({q, BIT(VAL(KO, o))}); }
        return;
    case KO: {
        if (!out_possible(p, o)) { outfail(o); return; }
        Mask od = BIT(VAL(KO, o)), id = BIT(VAL(KI, o));
        for (int n = 1; n <= REACH; n++) {
            int r = nbn(p, OPP(o), n);
            if (r < 0) break;
            out.push_back({r, id});
            if (dom[r] == od) { out.push_back({r, ALL & ~od}); break; }
        }
        return;
    }
    case KT:
        if (!out_possible(p, o)) { outfail(o); return; }
        infail(o); return;
    }
}

// ------------------------------------------------------------------ unit rules on forced tiles
static bool unit_rules(bool& changed) {
    static Pairs why;                                                   // reason buffers are reused (no allocation)
    why.clear();
    for (int p = 0; p < N; p++) {
        if (!single(dom[p]) || dom[p] == BIT_E) continue;
        int v = only(dom[p]), k = KIND(v), o = DIRV(v);
        const Pairs* W = R_ON ? &why : nullptr;
        auto base = [&]() { why.clear(); why.push_back({p, ALL & ~BIT(v)}); };   // p is forced to v
        // outputs
        if (k == KB || k == KO || k == KT) {
            int q = nb(p, o);
            if (R_ON) base();
            if (q >= 0 && !force_disj(q, ACC[o], macc[q][o], why, changed)) return false;
        } else if (k == KS) {
            int cnt = 0, lastd = -1;
            int ds[3] = {o, (o + 1) & 3, (o + 3) & 3};
            for (int d : ds) if (out_possible(p, d)) { cnt++; lastd = d; }
            if (cnt == 0) return false;
            if (cnt == 1) {
                int q = nb(p, lastd);
                if (R_ON) { base(); for (int d : ds) if (d != lastd) { int t = nb(p, d); if (t >= 0) { why.push_back({t, ACC[d]}); yfail(macc[t][d], why); } } }
                if (q >= 0 && !force_disj(q, ACC[lastd], macc[q][lastd], why, changed)) return false;
            }
        } else if (k == KI) {
            Mask od = BIT(VAL(KO, o));
            int cnt = 0, last = -1;
            for (int n = 1; n <= REACH; n++) {
                int q = nbn(p, o, n);
                if (q < 0) break;
                if (dom[q] & od) { cnt++; last = q; if (dom[q] == od) break; }
            }
            if (cnt == 0) return false;
            if (cnt == 1) {
                if (R_ON) {
                    base();
                    for (int n = 1; n <= REACH; n++) { int q = nbn(p, o, n); if (q < 0 || q == last) break; why.push_back({q, od}); }
                    // cells after `last` are only reached if last is not a forced exit; if it is, forcing it is a no-op
                    bool after = false;
                    for (int n = 1; n <= REACH; n++) { int q = nbn(p, o, n); if (q < 0) break; if (after) why.push_back({q, od}); if (q == last) after = true; }
                }
                if (!setdom(last, od, changed, W)) return false;
            }
        }
        // inputs
        if (k == KO) {
            Mask od = BIT(VAL(KO, o)), id = BIT(VAL(KI, o));
            int cnt = 0, last = -1;
            for (int n = 1; n <= REACH; n++) {
                int r = nbn(p, OPP(o), n);
                if (r < 0) break;
                if (dom[r] & id) { cnt++; last = r; }
                if (dom[r] == od) break;
            }
            if (cnt == 0) return false;
            if (cnt == 1) {
                if (R_ON) {
                    base();
                    for (int n = 1; n <= REACH; n++) {
                        int r = nbn(p, OPP(o), n);
                        if (r < 0) break;
                        if (r != last) why.push_back({r, id});
                        if (dom[r] == od) { why.push_back({r, ALL & ~od}); break; }
                    }
                }
                if (!setdom(last, id, changed, W)) return false;
            }
        } else {
            int es[3], ne = 0;
            if (k == KB) { es[0] = o; es[1] = (o + 1) & 3; es[2] = (o + 3) & 3; ne = 3; }
            else { es[0] = o; ne = 1; }
            int cnt = 0, laste = -1, portfed = 0;
            for (int j = 0; j < ne; j++) {
                int e = es[j];
                int r = nb(p, OPP(e));
                if (r < 0) { if (portKind[p][OPP(e)] == 1) portfed = 1; continue; }
                if (push_poss(r, e)) { cnt++; laste = e; }
            }
            if (!portfed) {
                if (cnt == 0) return false;
                if (cnt == 1) {
                    int r = nb(p, OPP(laste));
                    if (R_ON) { base(); for (int j = 0; j < ne; j++) { int e = es[j]; if (e == laste) continue; int t = nb(p, OPP(e)); if (t >= 0) { why.push_back({t, PUSH[e]}); yfail(mpush[t][e], why); } } }
                    if (!force_disj(r, PUSH[laste], mpush[r][laste], why, changed)) return false;
                }
            }
        }
    }
    return true;
}

// Per machine type, sum of its Y = count. Reasons cite only Y cells: the Ys that hold (at most count) or the Ys that
// are gone (at least count).
static bool count_rules(bool& changed) {
    static Pairs why;
    for (int t = 0; t < (int)mtypes.size(); t++) {
        int one = 0, poss = 0, cnt = mtypes[t].count;
        for (int y = 0; y < NY; y++) if (places[y].type == t) { Mask m = dom[YC0 + y]; one += m == BIT(1); poss += (m & BIT(1)) != 0; }
        if (one < cnt && poss > cnt) continue;
        bool up = poss <= cnt;                                          // the open Ys must hold, else they must go
        why.clear();
        for (int y = 0; y < NY; y++) {
            if (places[y].type != t) continue;
            Mask m = dom[YC0 + y];
            if (up ? !(m & BIT(1)) : m == BIT(1)) why.push_back({YC0 + y, up ? BIT(1) : BIT(0)});
        }
        if (one > cnt || poss < cnt) { if (R_ON) { CR_dec = false; CRp = why; } return false; }
        for (int y = 0; y < NY; y++)
            if (places[y].type == t && !single(dom[YC0 + y]) && !setdom(YC0 + y, up ? BIT(1) : BIT(0), changed, R_ON ? &why : nullptr)) return false;
    }
    return true;
}

// ---- C1 line capacity (--c1; RESEARCH 10.11). Cut the box along a straight line between two rows or columns. The
// net flow crossing it in direction d is the port balance (in - out) of the cells behind the line, since no machine
// makes or takes flow. Each surface link across the line carries at most one belt (D), and so does each hop-channel
// segment across it: all flow in a segment leaves at the lane's next exit (first exit), which pushes at most D. Links
// or channels the other way only lower the net, so at least need = ceil(net / D) of the possible carriers in
// direction d must exist: fewer is a conflict, exactly need forces every surface carrier (each then
// carries more than net - (need - 1) D > 0). Only upper bounds on link flows are used, so this holds for real flows.
struct C1Line { int d; vector<int> from; long long need; };          // from: the cells just behind the line, moving d
static vector<C1Line> c1lines;
bool c1_on = false;
long long c1_fails = 0, c1_forces = 0;
static void c1_init() {
    c1lines.clear();
    if (!c1_on || NY) return;
    for (int d = 0; d < 4; d++) {
        bool hz = DX[d] != 0;
        int len = hz ? W : H, wid = hz ? H : W, sg = hz ? DX[d] : DY[d];
        for (int c = 0; c < len; c++) {
            if (c + sg < 0 || c + sg >= len) continue;
            long long net = 0;
            for (int p = 0; p < N; p++) {
                int k = hz ? p % W : p / W;
                if (sg * (k - c) > 0) continue;                         // ahead of the line
                for (int e = 0; e < 4; e++) for (int q = 0; q < NC; q++)
                    net += portKind[p][e] == 1 ? portVec[p][e][q] : portKind[p][e] == 2 ? -portVec[p][e][q] : 0;
            }
            if (net <= 0) continue;
            C1Line L; L.d = d; L.need = (net + D - 1) / D;
            for (int i = 0; i < wid; i++) L.from.push_back(hz ? i * W + c : c * W + i);
            c1lines.push_back(L);
        }
    }
}
// Is a hop channel in direction d across the line possible in the lane of p (p just behind it)? Else add why not.
static bool c1_chan(int p, int d, Pairs* why) {
    Mask id = BIT(VAL(KI, d)), od = BIT(VAL(KO, d));
    for (int a = 0; a < REACH; a++) {
        int r = nbn(p, OPP(d), a);
        if (r < 0 || !(dom[r] & id)) continue;
        for (int b = 1; a + b <= REACH; b++) { int q = nbn(p, d, b); if (q < 0) break; if (dom[q] & od) return true; }
    }
    if (why) {                                                          // every entrance or exit that could pair is gone
        for (int a = 0; a < REACH; a++) { int r = nbn(p, OPP(d), a); if (r < 0) break; if (!(dom[r] & id)) why->push_back({r, id}); }
        for (int b = 1; b <= REACH; b++) { int q = nbn(p, d, b); if (q < 0) break; if (!(dom[q] & od)) why->push_back({q, od}); }
    }
    return false;
}
static bool c1_rules(bool& changed) {
    static Pairs why;
    for (auto& L : c1lines) {
        int d = L.d;
        long long cap = 0;
        for (int p : L.from) cap += ((dom[p] & PUSH[d]) && (dom[nb(p, d)] & ACC[d])) + c1_chan(p, d, nullptr);
        if (cap > L.need) continue;
        why.clear();
        if (R_ON) for (int p : L.from) {
            int q = nb(p, d);
            if (!(dom[p] & PUSH[d])) why.push_back({p, PUSH[d]});
            else if (!(dom[q] & ACC[d])) why.push_back({q, ACC[d]});
            if (!c1_chan(p, d, nullptr)) c1_chan(p, d, &why);
        }
        if (cap < L.need) { c1_fails++; if (R_ON) { CR_dec = false; CRp = why; } return false; }
        for (int p : L.from) {
            int q = nb(p, d);
            if (!(dom[p] & PUSH[d]) || !(dom[q] & ACC[d])) continue;
            if ((dom[p] & ~PUSH[d]) || (dom[q] & ~ACC[d])) c1_forces++;
            if (!setdom(p, dom[p] & PUSH[d], changed, R_ON ? &why : nullptr)) return false;
            if (!setdom(q, dom[q] & ACC[d], changed, R_ON ? &why : nullptr)) return false;
        }
    }
    return true;
}

// --minsplit K (RESEARCH 18.G2 (ii)): at least K splitter tiles. Fewer than K tiles that can still hold a splitter is a
// conflict; exactly K forces each of them to a splitter. The reason is the tiles that can no longer hold one.
int min_split = 0;
long long ms_fails = 0, ms_forces = 0;
static bool minsplit_rules(bool& changed) {
    static Pairs why;
    static const Mask SPL = BIT(VAL(KS, 0)) | BIT(VAL(KS, 1)) | BIT(VAL(KS, 2)) | BIT(VAL(KS, 3));
    int cnt = 0;
    for (int p = 0; p < N; p++) cnt += (dom[p] & SPL) != 0;
    if (cnt > min_split) return true;
    why.clear();
    if (R_ON) for (int p = 0; p < N; p++) if (!(dom[p] & SPL)) why.push_back({p, SPL});
    if (cnt < min_split) { ms_fails++; if (R_ON) { CR_dec = false; CRp = why; } return false; }
    for (int p = 0; p < N; p++) {
        if (!(dom[p] & SPL) || !(dom[p] & ~SPL)) continue;
        ms_forces++;
        if (!setdom(p, dom[p] & SPL, changed, R_ON ? &why : nullptr)) return false;
    }
    return true;
}

// --minbranch K (RESEARCH 18.U): at least K branching splitter tiles, a splitter with >= 2 of its 3 output sides on a
// tile (or out port) that can accept from it; census s counts only these, as an arity-1 splitter is contracted. Fewer
// than K tiles that can still branch is a conflict; exactly K restricts each to its splitter values that can branch.
// The reason, per tile that cannot branch, is its missing splitter values and, for each splitter value it holds, the
// output sides that cannot accept; a forced tile's reason adds those sides for each of its own splitter values it loses.
int min_branch = 0;
long long mb_fails = 0, mb_forces = 0;
static Mask branch_vals(int p) {          // the splitter values of p that can branch
    Mask ok = 0;
    for (int o = 0; o < 4; o++) {
        if (!(dom[p] & BIT(VAL(KS, o)))) continue;
        int n = out_possible(p, o) + out_possible(p, (o + 1) & 3) + out_possible(p, (o + 3) & 3);
        if (n >= 2) ok |= BIT(VAL(KS, o));
    }
    return ok;
}
static void branch_why(int p, Mask skip, Pairs& why) {   // why p's splitter values outside skip cannot branch
    for (int o = 0; o < 4; o++) {
        Mask v = BIT(VAL(KS, o));
        if (v & skip) continue;
        if (!(dom[p] & v)) { why.push_back({p, v}); continue; }
        for (int d : {o, (o + 1) & 3, (o + 3) & 3}) {
            int q = nb(p, d);
            if (q >= 0 && !acc_poss(q, d)) { why.push_back({q, ACC[d]}); yfail(macc[q][d], why); }
        }
    }
}
static bool minbranch_rules(bool& changed) {
    static Pairs why, wp;
    static Mask okv[MAXN];
    int cnt = 0;
    for (int p = 0; p < N; p++) cnt += (okv[p] = branch_vals(p)) != 0;
    if (cnt > min_branch) return true;
    why.clear();
    if (R_ON) for (int p = 0; p < N; p++) if (!okv[p]) branch_why(p, 0, why);
    if (cnt < min_branch) { mb_fails++; if (R_ON) { CR_dec = false; CRp = why; } return false; }
    for (int p = 0; p < N; p++) {                  // p must branch: the others cannot, nor can p's other splitter values
        if (!okv[p] || !(dom[p] & ~okv[p])) continue;
        mb_forces++;
        if (R_ON) { wp = why; branch_why(p, okv[p] | ~dom[p], wp); }
        if (!setdom(p, dom[p] & okv[p], changed, R_ON ? &wp : nullptr)) return false;
    }
    return true;
}

// ------------------------------------------------------------------ reachability
static int qbuf[MAXN];
static void bfs_fwd(const vector<int>& starts, vector<char>& seen) {
    prop_work += N;
    seen.assign(N, 0);
    int h = 0, t = 0;
    for (int s : starts) if (!seen[s]) { seen[s] = 1; qbuf[t++] = s; }
    while (h < t) {
        int r = qbuf[h++];
        Mask m = dom[r];
        for (int e = 0; e < 4; e++) {
            if (!(m & PUSH[e])) continue;
            int q = nb(r, e);
            if (q >= 0 && !seen[q] && (dom[q] & ACC[e])) { seen[q] = 1; qbuf[t++] = q; }
        }
        for (int d = 0; d < 4; d++) {
            if (!(m & BIT(VAL(KI, d)))) continue;
            Mask od = BIT(VAL(KO, d));
            for (int n = 1; n <= REACH; n++) {
                int q = nbn(r, d, n);
                if (q < 0) break;
                if (dom[q] & od) { if (!seen[q]) { seen[q] = 1; qbuf[t++] = q; } if (dom[q] == od) break; }
            }
        }
    }
}
// bfs_fwd from up to 64 starts at once: bit i of lab[p] says p is reached from s[i]
static void bfs_lanes(const Port* const* s, int ns, vector<uint64_t>& lab) {
    prop_work += N;
    static vector<char> inq;
    lab.assign(N, 0); inq.assign(N, 0);
    int h = 0, cnt = 0;                                              // circular queue in qbuf: no cell twice
    auto add = [&](int q, uint64_t L) {
        if (!(L & ~lab[q])) return;
        lab[q] |= L;
        if (!inq[q]) { inq[q] = 1; qbuf[(h + cnt++) % N] = q; }
    };
    for (int i = 0; i < ns; i++) add(s[i]->cell, 1ULL << i);
    while (cnt) {
        int r = qbuf[h]; h = (h + 1) % N; cnt--; inq[r] = 0;
        Mask m = dom[r];
        uint64_t L = lab[r];
        for (int e = 0; e < 4; e++) {
            if (!(m & PUSH[e])) continue;
            int q = nb(r, e);
            if (q >= 0 && (dom[q] & ACC[e])) add(q, L);
        }
        for (int d = 0; d < 4; d++) {
            if (!(m & BIT(VAL(KI, d)))) continue;
            Mask od = BIT(VAL(KO, d));
            for (int n = 1; n <= REACH; n++) {
                int q = nbn(r, d, n);
                if (q < 0) break;
                if (dom[q] & od) { add(q, L); if (dom[q] == od) break; }
            }
        }
    }
}
static void bfs_bwd(const vector<int>& starts, vector<char>& seen) {
    prop_work += N;
    seen.assign(N, 0);
    int h = 0, t = 0;
    for (int s : starts) if (!seen[s]) { seen[s] = 1; qbuf[t++] = s; }
    while (h < t) {
        int q = qbuf[h++];
        Mask m = dom[q];
        for (int e = 0; e < 4; e++) {
            if (!(m & ACC[e])) continue;
            int r = nb(q, OPP(e));
            if (r >= 0 && !seen[r] && (dom[r] & PUSH[e])) { seen[r] = 1; qbuf[t++] = r; }
        }
        for (int d = 0; d < 4; d++) {
            Mask od = BIT(VAL(KO, d)), id = BIT(VAL(KI, d));
            if (!(m & od)) continue;
            for (int n = 1; n <= REACH; n++) {
                int r = nbn(q, OPP(d), n);
                if (r < 0) break;
                if ((dom[r] & id) && !seen[r]) { seen[r] = 1; qbuf[t++] = r; }
                if (dom[r] == od) break;
            }
        }
    }
}

// Cut explanations: why nothing outside the set S is linked from S (forward) / links into S (backward).
static void cut_fwd(const vector<char>& S, Pairs& out) {
    for (int r = 0; r < N; r++) {
        if (!S[r]) continue;
        for (int e = 0; e < 4; e++) {
            int q = nb(r, e);
            if (q < 0 || S[q]) continue;
            if (!(dom[r] & PUSH[e])) out.push_back({r, PUSH[e]}); else out.push_back({q, ACC[e]});
        }
        for (int d = 0; d < 4; d++) {
            Mask od = BIT(VAL(KO, d)), id = BIT(VAL(KI, d));
            if (!(dom[r] & id)) { out.push_back({r, id}); continue; }
            for (int n = 1; n <= REACH; n++) {
                int q = nbn(r, d, n);
                if (q < 0) break;
                if (!(dom[q] & od)) { if (!S[q]) out.push_back({q, od}); continue; }
                if (dom[q] == od) { out.push_back({q, ALL & ~od}); break; }
            }
        }
    }
}
static void cut_bwd(const vector<char>& S, Pairs& out) {
    for (int q = 0; q < N; q++) {
        if (!S[q]) continue;
        for (int e = 0; e < 4; e++) {
            int r = nb(q, OPP(e));
            if (r < 0 || S[r]) continue;
            if (!(dom[q] & ACC[e])) out.push_back({q, ACC[e]}); else out.push_back({r, PUSH[e]});
        }
        for (int d = 0; d < 4; d++) {
            Mask od = BIT(VAL(KO, d)), id = BIT(VAL(KI, d));
            if (!(dom[q] & od)) { out.push_back({q, od}); continue; }
            for (int n = 1; n <= REACH; n++) {
                int r = nbn(q, OPP(d), n);
                if (r < 0) break;
                if (!S[r] && !(dom[r] & id)) out.push_back({r, id});
                if (dom[r] == od) { out.push_back({r, ALL & ~od}); break; }
            }
        }
    }
}
// Machines in reach: the piece in front of a possible output is a source, a piece that can push into a possible input a
// sink (a machine is a source and a sink of flow, so no path needs to pass through it). Why a placement adds no start
// outside S: its Y is gone, or the end tile cannot take part.
static bool mach_side(const Place& pl, int i, int& r, int& d) {        // i < 0: the output front, else input i's pusher
    if (i < 0) { r = nb(pl.ot, pl.od); d = pl.od; }
    else { r = nb(pl.ins[i].first, pl.ins[i].second); d = OPP(pl.ins[i].second); }
    return r >= 0;
}
static void mach_starts(bool fwd, vector<int>& st) {
    for (int y = 0; y < NY; y++) {
        auto& pl = places[y];
        if (!(dom[YC0 + y] & BIT(1))) continue;
        for (int i = fwd ? -1 : 0; i < (fwd ? 0 : (int)pl.ins.size()); i++) {
            int r, d;
            if (mach_side(pl, i, r, d) && (dom[r] & (fwd ? ACC[d] : PUSH[d]))) st.push_back(r);
        }
    }
}
static void mach_cut(bool fwd, const vector<char>& S, Pairs& out) {
    for (int y = 0; y < NY; y++) {
        auto& pl = places[y];
        for (int i = fwd ? -1 : 0; i < (fwd ? 0 : (int)pl.ins.size()); i++) {
            int r, d;
            if (!mach_side(pl, i, r, d) || S[r]) continue;
            if (dom[YC0 + y] & BIT(1)) out.push_back({r, fwd ? ACC[d] : PUSH[d]}); else out.push_back({YC0 + y, BIT(1)});
        }
    }
}
static bool reach(bool& changed) {
    static vector<int> st;
    static vector<char> f, b;
    static Pairs whyf, whyb;
    st.clear(); whyf.clear(); whyb.clear();
    for (auto& pt : ins) if (pt.live) st.push_back(pt.cell);
    if (NY) mach_starts(true, st);
    bfs_fwd(st, f);
    st.clear();
    for (auto& pt : outs) st.push_back(pt.cell);
    if (NY) mach_starts(false, st);
    bfs_bwd(st, b);
    bool hf = false, hb = false;
    for (int p = 0; p < N; p++) {
        if (f[p] && b[p]) continue;
        if (!(dom[p] & ~BIT_E)) continue;
        const Pairs* W = nullptr;
        if (R_ON) {
            if (!f[p]) { if (!hf) { cut_fwd(f, whyf); if (NY) mach_cut(true, f, whyf); hf = true; } W = &whyf; }
            else { if (!hb) { cut_bwd(b, whyb); if (NY) mach_cut(false, b, whyb); hb = true; } W = &whyb; }
        }
        if (!setdom(p, dom[p] & BIT_E, changed, W)) return false;
    }
    // per input lane: must reach an out; every out must be reached by a lane of each commodity it needs
    static vector<char> got;
    static vector<const Port*> lv;
    static vector<vector<uint64_t>> labs;                            // one per chunk of 64 lanes
    got.assign(outs.size() * NC, 0);
    lv.clear();
    for (auto& ip : ins) if (ip.live) lv.push_back(&ip);
    auto lane = [&](size_t i) { for (int p = 0; p < N; p++) f[p] = labs[i / 64][p] >> (i % 64) & 1; };   // f := lane i's search
    for (size_t i0 = 0; i0 < lv.size(); i0 += 64) {
        if (labs.size() <= i0 / 64) labs.emplace_back();
        bfs_lanes(&lv[i0], (int)min<size_t>(64, lv.size() - i0), labs[i0 / 64]);
    }
    for (size_t i = 0; i < lv.size(); i++) {
        bool any = false;
        for (size_t j = 0; j < outs.size(); j++)
            if (labs[i / 64][outs[j].cell] >> (i % 64) & 1) {
                any = true;
                for (int c = 0; c < NC; c++) if (lv[i]->vec[c] > 0) got[j * NC + c] = 1;
            }
        if (!any && !NY) { if (R_ON) { lane(i); CRp.clear(); cut_fwd(f, CRp); CR_dec = false; } return false; }   // (a lane may end in machines)
    }
    for (size_t j = 0; j < outs.size(); j++)
        for (int c = 0; c < NC; c++)
            if (outs[j].vec[c] > 0 && !got[j * NC + c] && !made[c]) {   // (machines only absorb what they do not make)
                if (R_ON) {
                    CRp.clear(); CR_dec = false;
                    for (size_t i = 0; i < lv.size(); i++) if (lv[i]->vec[c] > 0) { lane(i); cut_fwd(f, CRp); }
                }
                return false;
            }
    return true;
}

// ------------------------------------------------------------------ flow lower bounds (doubles)
static double xs[MAXN][MAXC], xn[MAXN][MAXC], srcv[MAXN][MAXC];

static bool flow_lb() {
    // definite links among forced tiles
    static int lto[MAXN][3], nl[MAXN];
    static double share[MAXN];
    static int sinkd[MAXN][3], ns[MAXN];
    for (int p = 0; p < N; p++) {
        nl[p] = ns[p] = 0; share[p] = 0;
        if (!single(dom[p]) || dom[p] == BIT_E) continue;
        int v = only(dom[p]), k = KIND(v), o = DIRV(v);
        if (k == KI) {
            Mask od = BIT(VAL(KO, o));
            for (int n = 1; n <= REACH; n++) {
                int q = nbn(p, o, n);
                if (q < 0) break;
                if (dom[q] & od) { if (dom[q] == od) lto[p][nl[p]++] = q; break; }
            }
            share[p] = 1;
            continue;
        }
        int ds[3]; int nd = push_dirs(v, ds);
        int poss = 0;
        for (int j = 0; j < nd; j++) {
            int d = ds[j], q = nb(p, d);
            if (q < 0) {
                if (portKind[p][d] == 2) { poss++; sinkd[p][ns[p]++] = d; }
                continue;
            }
            if (dom[q] & ACC[d]) {
                poss++;
                if (single(dom[q])) lto[p][nl[p]++] = q;
            }
        }
        share[p] = poss ? 1.0 / poss : 0;
    }
    for (int p = 0; p < N; p++) for (int c = 0; c < NC; c++) xs[p][c] = srcv[p][c];
    double cap = (double)D * (1 + 1e-9);
    for (int it = 0; it < 4 * N + 10; it++) {
        for (int p = 0; p < N; p++) for (int c = 0; c < NC; c++) xn[p][c] = srcv[p][c];
        for (int p = 0; p < N; p++)
            for (int j = 0; j < nl[p]; j++) {
                int q = lto[p][j];
                for (int c = 0; c < NC; c++) xn[q][c] += xs[p][c] * share[p];
            }
        double diff = 0;
        for (int p = 0; p < N; p++) {
            double tot = 0;
            for (int c = 0; c < NC; c++) { diff = max(diff, xn[p][c] - xs[p][c]); xs[p][c] = xn[p][c]; tot += xs[p][c]; }
            if (tot > cap) return false;
        }
        if (diff < 1e-12 * D) break;
    }
    for (auto& op : outs) {
        int p = op.cell;
        if (!single(dom[p])) continue;
        for (int j = 0; j < ns[p]; j++) {
            if (sinkd[p][j] != op.d) continue;
            for (int c = 0; c < NC; c++)
                if (xs[p][c] * share[p] > op.vec[c] * (1 + 1e-9) + 1e-9) return false;
        }
    }
    return true;
}

// ------------------------------------------------------------------ max-flow relaxation
// Sound relaxation: in any valid layout the real flows route every input's units to the out ports along links
// that are still possible, with at most D per tile (per commodity: at most D minus the other commodities' lower
// bounds). So a max flow below the total demand proves the node infeasible. Splitter equal shares are ignored.
struct Dinic {
    struct E { int to; long long cap; };
    vector<E> es; vector<vector<int>> g; vector<int> lvl, it;
    void init(int n) { es.clear(); g.assign(n, {}); }
    void add(int a, int b, long long c) { g[a].push_back(es.size()); es.push_back({b, c}); g[b].push_back(es.size()); es.push_back({a, 0}); }
    bool bfs(int s, int t) {
        lvl.assign(g.size(), -1); lvl[s] = 0;
        vector<int> q = {s};
        for (size_t h = 0; h < q.size(); h++) for (int id : g[q[h]]) if (es[id].cap > 0 && lvl[es[id].to] < 0) { lvl[es[id].to] = lvl[q[h]] + 1; q.push_back(es[id].to); }
        return lvl[t] >= 0;
    }
    long long dfs(int v, int t, long long f) {
        if (v == t) return f;
        for (int& i = it[v]; i < (int)g[v].size(); i++) {
            E& e = es[g[v][i]];
            if (e.cap > 0 && lvl[e.to] == lvl[v] + 1) {
                long long r = dfs(e.to, t, min(f, e.cap));
                if (r > 0) { e.cap -= r; es[g[v][i] ^ 1].cap += r; return r; }
            }
        }
        return 0;
    }
    long long run(int s, int t, long long need) {
        long long fl = 0;
        while (fl < need && bfs(s, t)) { it.assign(g.size(), 0); long long f; while ((f = dfs(s, t, need - fl)) > 0) fl += f; }
        return fl;
    }
};
static Dinic dn;
static const long long INF = (long long)4e18;
static vector<pair<int, int>> possible_links() {
    vector<pair<int, int>> L;
    for (int r = 0; r < N; r++) {
        Mask m = dom[r];
        if (m == BIT_E) continue;
        for (int e = 0; e < 4; e++) {
            if (!(m & PUSH[e])) continue;
            int q = nb(r, e);
            if (q >= 0 && (dom[q] & ACC[e])) L.push_back({r, q});
        }
        for (int d = 0; d < 4; d++) {
            if (!(m & BIT(VAL(KI, d)))) continue;
            Mask od = BIT(VAL(KO, d));
            for (int n = 1; n <= REACH; n++) {
                int q = nbn(r, d, n);
                if (q < 0) break;
                if (dom[q] & od) { L.push_back({r, q}); if (dom[q] == od) break; }
            }
        }
    }
    return L;
}
// com < 0: all commodities together
static bool maxflow_ok(const vector<pair<int, int>>& L, int com) {
    int S = 2 * N, T = 2 * N + 1;
    dn.init(2 * N + 2);
    for (int p = 0; p < N; p++) {
        if (dom[p] == BIT_E) continue;
        long long cap = D;
        if (com >= 0) {
            double other = 0;
            for (int c = 0; c < NC; c++) if (c != com) other += xs[p][c];
            cap = (long long)ceil(D - other + 1e-6 * D);      // rounded UP (real flows may be fractional), so it
            if (cap < 0) cap = 0;                             // stays a relaxation
        }
        dn.add(2 * p, 2 * p + 1, cap * 1);
    }
    for (auto& l : L) dn.add(2 * l.first + 1, 2 * l.second, INF);
    long long need = 0;
    for (auto& ip : ins) {
        long long v = 0;
        for (int c = 0; c < NC; c++) if (com < 0 || c == com) v += ip.vec[c];
        if (v > 0) dn.add(S, 2 * ip.cell, v);
    }
    for (auto& op : outs) {
        long long v = 0;
        for (int c = 0; c < NC; c++) if (com < 0 || c == com) v += op.vec[c];
        need += v;
        if (v > 0) dn.add(2 * op.cell + 1, T, v);
    }
    return dn.run(S, T, need) >= need;
}
static bool flow_relax() {
    vector<pair<int, int>> L = possible_links();
    if (!maxflow_ok(L, -1)) return false;
    if (NC > 1 && NC <= 8)
        for (int c = 0; c < NC; c++) if (!maxflow_ok(L, c)) return false;
    return true;
}

// ------------------------------------------------------------------ LP relaxation with an exact Farkas certificate
// Variables (all >= 0, per commodity): flow on every possible surface link; underground channel flow u[p][d] from p to
// p+d, entry e[p][d] (I d possible at p), exit x[p][d] (O d possible at p). Rows: conservation at every tile and in
// every channel cell; tile capacity sum_c inflow <= D; forced splitter: all definite outputs carry the same amount of
// each commodity (an out-port output carries exactly its vec), every uncertain output carries at most that amount.
// Every valid layout gives a feasible point (its real flows), so an infeasible LP proves the node infeasible. Floating
// simplex only proposes a dual vector y; the node is pruned only if y, scaled to integers, satisfies A^T z <= 0 and
// b^T z > 0 in exact integer arithmetic (Farkas), so rounding errors can only cost pruning, never soundness.
struct LPRow { vector<pair<int, int>> a; long long b; };   // sparse integer row, sum a x = b
long long lp_calls = 0, lp_prunes = 0, lp_cert_fail = 0, lp_warm = 0;
vector<double> lastsols[MAXC + 1];
int lp_only = -1;     // LP over one commodity only (others enter through their lower bounds in the capacity rows)
static double lp_flow(int key) {
    double t = 0;
    if ((int)lastsols[0].size() == 16 * N * NC) { for (int c = 0; c < NC; c++) t += lastsols[0][key + c * 16 * N]; return t; }
    for (int c = 0; c < NC; c++) if ((int)lastsols[c + 1].size() == 16 * N * NC) t += lastsols[c + 1][key + c * 16 * N];
    return t;
}
// Phase-1 simplex (dense tableau) on rows (sum a x = b, x >= 0; rows are flipped so b >= 0). Returns 1 with a
// feasible point in val, 0 with a proposed Farkas dual y (to be verified exactly by the caller), -1 on failure.
static int phase1(vector<LPRow>& rows, int n, vector<double>& val, vector<double>& y) {
    int m = rows.size();
    // flip rows so b >= 0
    for (auto& r : rows) if (r.b < 0) { r.b = -r.b; for (auto& t : r.a) t.second = -t.second; }
    // slack columns (+1 in exactly one row) start basic; other rows get an artificial (not stored as a column:
    // the dual y is recomputed from the final basis at the end)
    static vector<int> colcount, basis, nzc, posof;
    static vector<char> isart, inbasis;
    static vector<double> T, Bt;
    static vector<double*> R;
    colcount.assign(n, 0);
    for (auto& r : rows) for (auto& t : r.a) colcount[t.first]++;
    int cols = n + 1, RH = n;
    T.assign((size_t)(m + 1) * cols, 0.0);
    auto at = [&](int i, int j) -> double& { return T[(size_t)i * cols + j]; };
    basis.assign(m, 0); isart.assign(m, 1); inbasis.assign(n, 0);
    for (int i = 0; i < m; i++) {
        for (auto& t : rows[i].a) at(i, t.first) += t.second;
        at(i, RH) = (double)rows[i].b;
        basis[i] = -1 - i;
        for (auto& t : rows[i].a)
            if (t.second == 1 && colcount[t.first] == 1 && !inbasis[t.first]) { basis[i] = t.first; isart[i] = 0; inbasis[t.first] = 1; break; }
    }
    for (int i = 0; i < m; i++)                                         // objective row: minus the artificial rows
        if (isart[i]) { for (auto& t : rows[i].a) at(m, t.first) -= t.second; at(m, RH) -= (double)rows[i].b; }
    const double eps = 1e-9;
    lp_work += (double)(m + 1) * cols / 16;
    int iter = 0, maxit = 20 * (m + n);
    while (iter++ < maxit) {
        int ej = -1; double best = -eps;
        for (int j = 0; j < n; j++) if (at(m, j) < best) { best = at(m, j); ej = j; }
        if (ej < 0) break;
        int pi = -1; double br = 0;
        for (int i = 0; i < m; i++) {
            double a2 = at(i, ej);
            if (a2 > eps) { double r = at(i, RH) / a2; if (pi < 0 || r < br - 1e-12 || (r < br + 1e-12 && basis[i] < basis[pi])) { pi = i; br = r; } }
        }
        if (pi < 0) return -1;     // unbounded cannot happen in phase 1; be safe
        double pv = at(pi, ej);
        nzc.clear();
        double* rp = &T[(size_t)pi * cols];
        for (int j = 0; j < cols; j++) if (rp[j] != 0) { rp[j] /= pv; if (fabs(rp[j]) < 1e-14) rp[j] = 0; else nzc.push_back(j); }
        for (int i = 0; i <= m; i++) {
            if (i == pi) continue;
            double* ri = &T[(size_t)i * cols];
            double f = ri[ej];
            if (f == 0) continue;
            lp_work += nzc.size();
            for (int j : nzc) { ri[j] -= f * rp[j]; if (fabs(ri[j]) < 1e-14) ri[j] = 0; }
            ri[ej] = 0;
        }
        basis[pi] = ej;
        lp_work += (cols + m) / 4.0;
    }
    double obj = -at(m, RH);
    if (obj < 1e-7 * D) {
        val.assign(n, 0.0);
        for (int i = 0; i < m; i++) if (basis[i] >= 0) val[basis[i]] = max(0.0, at(i, RH));
        return 1;
    }
    // dual y = c_B B^-1: solve B^T y = c_B (c = 1 for artificials). A basic artificial of row i reads y_i = 1, a basic
    // column with one entry (row i) reads y_i = 0; the other basic columns give a square system in the rest of y
    // (dense Gauss with partial pivoting)
    y.assign(m, 0.0);
    {
        static vector<vector<pair<int, int>>> colent;                   // column -> (row, coefficient), after the flips
        static vector<int> var, eqs;
        static vector<char> known;
        colent.resize(n);
        for (int j = 0; j < n; j++) colent[j].clear();
        for (int i = 0; i < m; i++) for (auto& t : rows[i].a) colent[t.first].push_back({i, t.second});
        known.assign(m, 0); eqs.clear();
        for (int k = 0; k < m; k++) {
            if (basis[k] < 0) { y[-1 - basis[k]] = 1; known[-1 - basis[k]] = 1; }
            else if (colent[basis[k]].size() == 1) known[colent[basis[k]][0].first] = 1;
            else eqs.push_back(basis[k]);
        }
        posof.assign(m, -1); var.clear();
        for (int i = 0; i < m; i++) if (!known[i]) { posof[i] = var.size(); var.push_back(i); }
        int q = var.size();
        lp_work += (double)q * q;
        if ((int)eqs.size() != q) return -1;
        Bt.assign((size_t)q * (q + 1), 0.0);
        R.resize(q);
        for (int k = 0; k < q; k++) {
            R[k] = &Bt[(size_t)k * (q + 1)];
            for (auto& e : colent[eqs[k]]) {
                if (known[e.first]) R[k][q] -= e.second * y[e.first];
                else R[k][posof[e.first]] += e.second;
            }
        }
        for (int c = 0; c < q; c++) {
            int pv = c;
            for (int r = c + 1; r < q; r++) if (fabs(R[r][c]) > fabs(R[pv][c])) pv = r;
            if (fabs(R[pv][c]) < 1e-12) return -1;
            swap(R[c], R[pv]);
            for (int r = 0; r < q; r++) {
                if (r == c || R[r][c] == 0) continue;
                double f = R[r][c] / R[c][c];
                for (int k = c; k <= q; k++) R[r][k] -= f * R[c][k];
            }
        }
        for (int c = 0; c < q; c++) y[var[c]] = R[c][q] / R[c][c];
    }
    return 0;
}
static bool bounds_prop(vector<LPRow>& rows, int n, int nv, int per, const vector<int>& vkey, bool& changed);
static bool lp_check(int maxvars, int mode = 0, bool* bchanged = nullptr) {
    if (mode == 0) lp_calls++;
    int lonly = mode == 0 ? lp_only : -1;
    vector<double>& lastsol = lastsols[lonly + 1];
    int nv = 0;
    vector<LPRow> rows;
    // per tile: surface links
    vector<pair<int, int>> L;   // (r, q) with dir
    vector<int> Ldir;
    for (int r = 0; r < N; r++) {
        Mask m = dom[r];
        if (m == BIT_E) continue;
        for (int e = 0; e < 4; e++) {
            if (!(m & PUSH[e])) continue;
            int q = nb(r, e);
            if (q >= 0 && (dom[q] & ACC[e])) { L.push_back({r, q}); Ldir.push_back(e); }
        }
    }
    // channel cells that can carry flow
    static int uvar[MAXN][4], evar[MAXN][4], xvar[MAXN][4];
    static char ucan[MAXN][4];
    memset(ucan, 0, sizeof(char) * N * 4);
    for (int r = 0; r < N; r++)
        for (int d = 0; d < 4; d++) {
            if (!(dom[r] & BIT(VAL(KI, d)))) continue;
            Mask od = BIT(VAL(KO, d));
            int last = -1;
            for (int n = 1; n <= REACH; n++) {
                int q = nbn(r, d, n);
                if (q < 0) break;
                if (dom[q] & od) { last = n; if (dom[q] == od) break; }
            }
            for (int n = 0; n < last; n++) ucan[nbn(r, d, n)][d] = 1;   // u from r+n d to r+(n+1) d
        }
    int NL = L.size();
    // variable numbering: commodity-major blocks
    int per = 0;
    vector<int> lvar(NL);
    vector<int> vkey;
    for (int i = 0; i < NL; i++) { lvar[i] = per++; vkey.push_back(L[i].first * 4 + Ldir[i]); }
    for (int p = 0; p < N; p++)
        for (int d = 0; d < 4; d++) {
            uvar[p][d] = ucan[p][d] ? per++ : -1;
            if (uvar[p][d] >= 0) vkey.push_back(4 * N + p * 4 + d);
            evar[p][d] = (dom[p] & BIT(VAL(KI, d))) && ucan[p][d] ? per++ : -1;
            if (evar[p][d] >= 0) vkey.push_back(8 * N + p * 4 + d);
            xvar[p][d] = -1;
        }
    for (int p = 0; p < N; p++)
        for (int d = 0; d < 4; d++) {
            if (!(dom[p] & BIT(VAL(KO, d)))) continue;
            int r = nb(p, OPP(d));
            if (r >= 0 && uvar[r][d] >= 0) { xvar[p][d] = per++; vkey.push_back(12 * N + p * 4 + d); }
        }
    nv = per * NC;
    if (nv > maxvars) return true;
    auto V = [&](int base, int c) { return base + c * per; };
    auto skipc = [&](int c) { return lonly >= 0 && c != lonly; };
    // in/out lists per tile
    vector<vector<int>> lin(N), lout(N);
    for (int i = 0; i < NL; i++) { lout[L[i].first].push_back(i); lin[L[i].second].push_back(i); }
    for (int c = 0; c < NC; c++) {
        if (skipc(c)) continue;
        for (int p = 0; p < N; p++) {
            if (dom[p] == BIT_E) continue;
            LPRow row; row.b = 0;
            // inflow - outflow = drain - src
            for (int i : lin[p]) row.a.push_back({V(lvar[i], c), 1});
            for (int d = 0; d < 4; d++) if (xvar[p][d] >= 0) row.a.push_back({V(xvar[p][d], c), 1});
            for (int i : lout[p]) row.a.push_back({V(lvar[i], c), -1});
            for (int d = 0; d < 4; d++) if (evar[p][d] >= 0) row.a.push_back({V(evar[p][d], c), -1});
            long long src = 0, drain = 0;
            for (int d = 0; d < 4; d++) {
                if (portKind[p][d] == 1) src += portVec[p][d][c];
                if (portKind[p][d] == 2) drain += portVec[p][d][c];
            }
            row.b = drain - src;
            if (row.a.empty() && row.b == 0) continue;
            rows.push_back(row);
        }
        // channel conservation at q: u[q-d] + e[q] = u[q] + x[q]
        for (int q = 0; q < N; q++)
            for (int d = 0; d < 4; d++) {
                int r = nb(q, OPP(d));
                int uin = (r >= 0) ? uvar[r][d] : -1;
                LPRow row; row.b = 0;
                if (uin >= 0) row.a.push_back({V(uin, c), 1});
                if (evar[q][d] >= 0) row.a.push_back({V(evar[q][d], c), 1});
                if (uvar[q][d] >= 0) row.a.push_back({V(uvar[q][d], c), -1});
                if (xvar[q][d] >= 0) row.a.push_back({V(xvar[q][d], c), -1});
                if (!row.a.empty()) rows.push_back(row);
            }
    }
    // capacity: sum_c inflow + slack = D - src
    int nslack = 0;
    vector<LPRow> caprows;
    for (int p = 0; p < N; p++) {
        if (dom[p] == BIT_E) continue;
        LPRow row;
        long long src = 0;
        for (int c = 0; c < NC; c++) {
            if (skipc(c)) continue;
            for (int i : lin[p]) row.a.push_back({V(lvar[i], c), 1});
            for (int d = 0; d < 4; d++) if (xvar[p][d] >= 0) row.a.push_back({V(xvar[p][d], c), 1});
            for (int d = 0; d < 4; d++) if (portKind[p][d] == 1) src += portVec[p][d][c];
        }
        row.b = D - src;
        if (lonly >= 0) {         // the other commodities take at least their lower bounds (xs, from flow_lb on these
            double other = 0;     // same domains), rounded in our favour so the row stays a relaxation
            for (int c = 0; c < NC; c++) if (c != lonly) other += xs[p][c];
            row.b = (long long)ceil(D - other + 1e-6 * D) - src;
        }
        if (row.b < 0) return false;
        if (row.a.empty()) continue;
        row.a.push_back({nv + nslack++, 1});
        rows.push_back(row);
    }
    // forced splitters
    for (int p = 0; p < N; p++) {
        if (!single(dom[p]) || KIND(only(dom[p])) != KS || dom[p] == BIT_E) continue;
        int o = DIRV(only(dom[p]));
        int ds[3] = {o, (o + 1) & 3, (o + 3) & 3};
        vector<int> def, unc; int portd = -1;
        for (int d : ds) {
            int q = nb(p, d);
            if (q < 0) { if (portKind[p][d] == 2) portd = d; continue; }
            if (!(dom[q] & ACC[d])) continue;
            int li = -1;
            for (int i : lout[p]) if (L[i].second == q) li = i;
            if (li < 0) continue;
            if (single(dom[q])) def.push_back(li); else unc.push_back(li);
        }
        for (int c = 0; c < NC; c++) {
            if (skipc(c)) continue;
            if (portd >= 0) {
                for (int li : def) { LPRow row; row.a.push_back({V(lvar[li], c), 1}); row.b = portVec[p][portd][c]; rows.push_back(row); }
                for (int li : unc) { LPRow row; row.a.push_back({V(lvar[li], c), 1}); row.a.push_back({nv + nslack++, 1}); row.b = portVec[p][portd][c]; rows.push_back(row); }
            } else if (!def.empty()) {
                for (size_t k = 1; k < def.size(); k++) { LPRow row; row.a.push_back({V(lvar[def[k]], c), 1}); row.a.push_back({V(lvar[def[0]], c), -1}); row.b = 0; rows.push_back(row); }
                for (int li : unc) { LPRow row; row.a.push_back({V(lvar[li], c), 1}); row.a.push_back({V(lvar[def[0]], c), -1}); row.a.push_back({nv + nslack++, 1}); row.b = 0; rows.push_back(row); }
            }
        }
    }
    int n = nv + nslack, m = rows.size();
    if (mode == 1) return bounds_prop(rows, n, nv, per, vkey, *bchanged);
    if (m == 0) return true;
    // warm check: is the last LP solution still feasible here? then nothing to prune
    if (!lp_nowarm && (int)lastsol.size() == 16 * N * NC) {
        vector<double> xv(nv);
        for (int c = 0; c < NC; c++) for (int k = 0; k < per; k++) xv[k + c * per] = lastsol[vkey[k] + c * 16 * N];
        // every key not in this LP must carry zero in the stored solution
        double used = 0, tot = 0;
        for (int k = 0; k < nv; k++) used += xv[k];
        for (double v : lastsol) tot += v;
        bool ok = fabs(used - tot) < 1e-9 * D;
        for (size_t i = 0; ok && i < rows.size(); i++) {
            double lhs = 0; bool hasslack = false;
            for (auto& t : rows[i].a) { if (t.first >= nv) hasslack = true; else lhs += t.second * xv[t.first]; }
            double res = rows[i].b - lhs;
            if (hasslack ? res < -1e-9 * D : fabs(res) > 1e-9 * D) ok = false;
        }
        if (ok) { lp_warm++; return true; }
    }
    if ((long long)m * (n + m) > 4000000) return true;
    // presolve (exact, integer): substitute equality rows a - b = 0 (merge), a + b = 0 (both 0) and single-variable
    // rows +-x = b (fix x). Any x >= 0 solving the original rows gives one of the reduced rows, so a Farkas
    // certificate for the reduced system still proves the node infeasible.
    vector<int> uf(n); for (int j = 0; j < n; j++) uf[j] = j;
    vector<long long> fixv(n, -1);
    function<int(int)> fnd = [&](int a) { while (uf[a] != a) { uf[a] = uf[uf[a]]; a = uf[a]; } return a; };
    vector<char> alive(rows.size(), 1);
    bool pch = true;
    while (pch) {
        pch = false;
        for (size_t i = 0; i < rows.size(); i++) {
            if (!alive[i]) continue;
            LPRow& r = rows[i];
            map<int, long long> acc;
            long long b = r.b;
            for (auto& t : r.a) { int v = fnd(t.first); if (fixv[v] >= 0) b -= (long long)t.second * fixv[v]; else acc[v] += t.second; }
            r.a.clear();
            for (auto& kv : acc) if (kv.second) r.a.push_back({kv.first, (int)kv.second});
            r.b = b;
            if (r.a.empty()) { if (b != 0) return false; alive[i] = 0; pch = true; continue; }
            if (r.a.size() == 1 && abs(r.a[0].second) == 1) {
                long long val = b * r.a[0].second;
                if (val < 0) return false;
                fixv[r.a[0].first] = val; alive[i] = 0; pch = true; continue;
            }
            if (r.a.size() == 2 && b == 0 && abs(r.a[0].second) == 1 && abs(r.a[1].second) == 1) {
                if (r.a[0].second == -r.a[1].second) uf[r.a[1].first] = r.a[0].first;
                else { fixv[r.a[0].first] = 0; fixv[r.a[1].first] = 0; }
                alive[i] = 0; pch = true; continue;
            }
        }
    }
    vector<int> newidx(n, -1);
    int n2 = 0;
    vector<LPRow> rows2;
    for (size_t i = 0; i < rows.size(); i++) if (alive[i]) {
        LPRow r; r.b = rows[i].b;
        map<int, long long> acc;
        for (auto& t : rows[i].a) { int v = fnd(t.first); if (fixv[v] >= 0) r.b -= (long long)t.second * fixv[v]; else acc[v] += t.second; }
        for (auto& kv : acc) if (kv.second) { if (newidx[kv.first] < 0) newidx[kv.first] = n2++; r.a.push_back({newidx[kv.first], (int)kv.second}); }
        if (r.a.empty()) { if (r.b != 0) return false; continue; }
        rows2.push_back(r);
    }
    rows.swap(rows2);
    int n0 = n;
    n = n2; m = rows.size();
    if (m == 0) return true;
    if (getenv("BMLPDBG")) fprintf(stderr, "lp m=%d n=%d nv=%d per=%d NL=%d\n", m, n, nv, per, NL);
    vector<double> val, y;
    int st = phase1(rows, n, val, y);
    if (st < 0) { lp_cert_fail++; return true; }
    if (st == 1) {
        lastsol.assign(16 * N * NC, 0.0);
        for (int v = 0; v < nv && v < n0; v++) {
            int r = fnd(v);
            double x = fixv[r] >= 0 ? (double)fixv[r] : (newidx[r] >= 0 ? val[newidx[r]] : 0.0);
            int k = v % per, c = v / per;
            lastsol[vkey[k] + c * 16 * N] = x;
        }
        return true;
    }
    static const long long Ls[] = {1, 2, 3, 4, 6, 8, 12, 24, 60, 120, 360, 720, 2520, 5040, 27720};
    for (long long Lm : Ls) {
        vector<long long> z(m);
        bool okz = true;
        for (int i = 0; i < m; i++) { double v = y[i] * Lm; if (fabs(v) > 1e15) { okz = false; break; } z[i] = llround(v); }
        if (!okz) continue;
        vector<i128> col(n, 0);
        i128 bz = 0;
        for (int i = 0; i < m; i++) {
            if (!z[i]) continue;
            bz += (i128)z[i] * rows[i].b;
            for (auto& t : rows[i].a) col[t.first] += (i128)z[i] * t.second;
        }
        if (bz <= 0) continue;
        bool good = true;
        for (int j = 0; j < n; j++) if (col[j] > 0) { good = false; break; }
        if (good) { lp_prunes++; return false; }
    }
    lp_cert_fail++;
    return true;
}

// ------------------------------------------------------------------ saturation and full-output rules (exact, integer)
// A tile that certainly receives a full belt (D units) from one feeder can take no other in-link, because every link
// carries a positive amount (every piece carries flow, and a splitter shares its flow over all its used outputs).
// Saturated: an in-port tile whose port brings exactly D; the definite target of a forced belt / exit / entrance that
// is saturated. Then any other possible feeder of that tile must not push into it.
static bool sat_rules(bool& changed) {
    static int satfrom[MAXN];       // -2 not saturated, -1 fed by its in port, else feeder tile
    for (int p = 0; p < N; p++) satfrom[p] = -2;
    for (auto& ip : ins) {
        long long t = 0;
        for (int c = 0; c < NC; c++) t += ip.vec[c];
        if (t == D) satfrom[ip.cell] = -1;
    }
    bool grow = true;
    while (grow) {
        grow = false;
        for (int r = 0; r < N; r++) {
            if (satfrom[r] == -2 || !single(dom[r]) || dom[r] == BIT_E) continue;
            int v = only(dom[r]), k = KIND(v), o = DIRV(v);
            int q = -1;
            if (k == KB || k == KO || k == KT) { q = nb(r, o); if (q >= 0 && !(single(dom[q]) && (dom[q] & ACC[o]))) q = -1; }
            else if (k == KI) {
                Mask od = BIT(VAL(KO, o));
                for (int n = 1; n <= REACH; n++) {
                    int t = nbn(r, o, n);
                    if (t < 0) break;
                    if (dom[t] & od) { if (dom[t] == od) q = t; break; }
                }
            }
            if (q >= 0 && satfrom[q] == -2) { satfrom[q] = r; grow = true; }
        }
    }
    for (int q = 0; q < N; q++) {
        if (satfrom[q] == -2) continue;
        int f = satfrom[q];
        // a full in-port tile with more than one in port is overfull
        if (f == -1) {
            long long t = 0;
            for (int d = 0; d < 4; d++) if (portKind[q][d] == 1) for (int c = 0; c < NC; c++) t += portVec[q][d][c];
            if (t > D) return false;
        } else {
            for (int d = 0; d < 4; d++) if (portKind[q][d] == 1) {
                long long t = 0;
                for (int c = 0; c < NC; c++) t += portVec[q][d][c];
                if (t > 0 && (dom[q] & ~ACC[OPP(d)]) == 0) return false;     // that port feeds it for sure
            }
        }
        for (int e = 0; e < 4; e++) {
            int r = nb(q, OPP(e));
            if (r < 0 || r == f) continue;
            if ((dom[q] & ~ACC[e]) == 0) {                    // q certainly accepts e: r must not push e
                if (!setdom(r, dom[r] & ~PUSH[e], changed)) return false;
            } else if (single(dom[r]) && (dom[r] & PUSH[e])) { // r certainly pushes e: q must not accept e
                if (!setdom(q, dom[q] & ~ACC[e], changed)) return false;
            }
        }
        if (single(dom[q]) && KIND(only(dom[q])) == KO) {
            int d = DIRV(only(dom[q]));
            Mask od = BIT(VAL(KO, d)), id = BIT(VAL(KI, d));
            bool between_possible = false;                    // some tile between could still become O d
            for (int n = 1; n <= REACH; n++) {
                int r = nbn(q, OPP(d), n);
                if (r < 0) break;
                if (r != f && (dom[r] & id) && !between_possible)
                    if (!setdom(r, dom[r] & ~id, changed)) return false;
                if (dom[r] == od) break;
                if (dom[r] & od) between_possible = true;
            }
        }
    }
    return true;
}
// A splitter at an out port sends exactly the port's total t through every used output, so it has at most D / t
// used outputs (its tile carries at most D).
static bool outsplit_rules(bool& changed) {
    for (auto& op : outs) {
        long long t = 0;
        for (int c = 0; c < NC; c++) t += op.vec[c];
        if (t <= 0) continue;
        long long kmax = D / t;
        if (kmax >= 3) continue;
        int p = op.cell;
        for (int o = 0; o < 4; o++) {
            int v = VAL(KS, o);
            if (!(dom[p] & BIT(v))) continue;
            int ds[3] = {o, (o + 1) & 3, (o + 3) & 3};
            bool pushes = false;
            for (int d : ds) if (d == op.d) pushes = true;
            if (!pushes) continue;
            int sure = 0;
            vector<int> maybe;
            for (int d : ds) {
                int q = nb(p, d);
                if (q < 0) { if (portKind[p][d] == 2) sure++; continue; }
                if ((dom[q] & ACC[d]) == 0) continue;
                if ((dom[q] & ~ACC[d]) == 0) sure++; else maybe.push_back(d);
            }
            if (sure > kmax) { if (!setdom(p, dom[p] & ~BIT(v), changed)) return false; continue; }
            if (sure == kmax && dom[p] == BIT(v))
                for (int d : maybe) { int q = nb(p, d); if (!setdom(q, dom[q] & ~ACC[d], changed)) return false; }
        }
    }
    return true;
}
// Upper bounds per commodity (doubles, valid at every iterate from D: a loop can carry more than the input): a tile gets at most its
// source plus what every possible feeder could send (a forced splitter sends at most 1/(certainly used outputs)).
// An out port whose upper bound is below its demand fails.
static double ub[MAXN][MAXC], ubn[MAXN][MAXC];
static bool flow_ub() {
    static double tot[MAXC];
    for (int c = 0; c < NC; c++) { tot[c] = 0; for (auto& ip : ins) tot[c] += ip.vec[c]; }
    static double msh[MAXN];
    for (int r = 0; r < N; r++) {
        msh[r] = 1;
        if (single(dom[r]) && dom[r] != BIT_E && KIND(only(dom[r])) == KS) {
            int o = DIRV(only(dom[r]));
            int ds[3] = {o, (o + 1) & 3, (o + 3) & 3}, sure = 0;
            for (int d : ds) {
                int q = nb(r, d);
                if (q < 0) { if (portKind[r][d] == 2) sure++; continue; }
                if ((dom[q] & ACC[d]) && (dom[q] & ~ACC[d]) == 0) sure++;
            }
            if (sure > 1) msh[r] = 1.0 / sure;
        }
        for (int c = 0; c < NC; c++) ub[r][c] = dom[r] == BIT_E ? 0 : (double)D;   // not min(D, input): loops carry more
    }
    vector<pair<int, int>> L = possible_links();
    for (int it = 0; it < 4 * N + 10; it++) {
        for (int q = 0; q < N; q++) for (int c = 0; c < NC; c++) ubn[q][c] = srcv[q][c];
        for (auto& l : L) for (int c = 0; c < NC; c++) ubn[l.second][c] += ub[l.first][c] * msh[l.first];
        double diff = 0;
        for (int q = 0; q < N; q++) for (int c = 0; c < NC; c++) {
            double v = min(ub[q][c], ubn[q][c]);
            diff = max(diff, ub[q][c] - v);
            ub[q][c] = v;
        }
        if (diff < 1e-9 * D) break;
    }
    for (auto& op : outs) {
        int p = op.cell;
        for (int c = 0; c < NC; c++)
            if (ub[p][c] * (1 + 1e-9) + 1e-9 < op.vec[c]) return false;
    }
    return true;
}

// ---- interval bounds on the LP rows (exact integers: every coefficient is +-1 and every right side an integer, so
// all bounds stay integers; they are valid real bounds for the real flows, which satisfy every row). A link, entry or
// exit whose flow is bounded by 0 for every commodity cannot exist (every link carries a positive amount): filter the
// domains accordingly. lo > hi anywhere: the node is infeasible.
long long bnd_calls = 0, bnd_fails = 0, bnd_filters = 0;
static bool bounds_prop(vector<LPRow>& rows, int n, int nv, int per, const vector<int>& vkey, bool& changed) {
    bnd_calls++;
    vector<long long> lo(n, 0), hi(n, D);
    bool ch = true;
    int it = 0;
    while (ch && it++ < 200) {
        ch = false;
        for (auto& r : rows) {
            long long sl = 0, sh = 0;
            bool unit = true;
            for (auto& t : r.a) {
                if (t.second == 1) { sl += lo[t.first]; sh += hi[t.first]; }
                else if (t.second == -1) { sl -= hi[t.first]; sh -= lo[t.first]; }
                else { unit = false; break; }
            }
            if (!unit) continue;
            if (r.b < sl || r.b > sh) { bnd_fails++; return false; }
            for (auto& t : r.a) {
                int j = t.first;
                long long tl = t.second == 1 ? lo[j] : -hi[j], th = t.second == 1 ? hi[j] : -lo[j];
                long long nl = r.b - (sh - th), nh = r.b - (sl - tl);   // bounds of this term
                long long vl, vh;
                if (t.second == 1) { vl = nl; vh = nh; } else { vl = -nh; vh = -nl; }
                if (vl > lo[j]) { lo[j] = vl; ch = true; }
                if (vh < hi[j]) { hi[j] = vh; ch = true; }
                if (lo[j] > hi[j]) { bnd_fails++; return false; }
            }
        }
    }
    // filtering: keys with zero upper bound in every commodity
    for (int k = 0; k < per; k++) {
        bool zero = true;
        for (int c = 0; c < NC && zero; c++) if (hi[k + c * per] > 0) zero = false;
        if (!zero) continue;
        int key = vkey[k];
        int kind = key / (4 * N), rest = key % (4 * N), cell = rest / 4, d = rest % 4;
        if (kind == 0) {            // surface link cell -> nb(cell, d)
            int q = nb(cell, d);
            if ((dom[cell] & ~PUSH[d]) == 0) { bnd_filters++; if (!setdom(q, dom[q] & ~ACC[d], changed)) return false; }
            else if ((dom[q] & ~ACC[d]) == 0) { bnd_filters++; if (!setdom(cell, dom[cell] & ~PUSH[d], changed)) return false; }
        } else if (kind == 2) {     // entry: I d at cell carries nothing
            if (dom[cell] & BIT(VAL(KI, d))) { bnd_filters++; if (!setdom(cell, dom[cell] & ~BIT(VAL(KI, d)), changed)) return false; }
        } else if (kind == 3) {     // exit: O d at cell gets nothing
            if (dom[cell] & BIT(VAL(KO, d))) { bnd_filters++; if (!setdom(cell, dom[cell] & ~BIT(VAL(KO, d)), changed)) return false; }
        }
    }
    (void)nv;
    return true;
}

// ------------------------------------------------------------------ flow bounds with reasons (CDCL)
// The LP's flow variables over the root domains of the combo (key x commodity, j = k * NC + c) and its rows with
// +-1 coefficients: conservation per tile and per channel cell, capacity per tile, forced-splitter shares. Rows are
// fixed; a variable whose key is no longer possible gets hi = 0. A splitter row holds while its enforcement items
// hold (dom[q] inside M). Integer bounds through +-1 rows with integer right sides stay valid for real flows.
struct FKey { int kind, p, d; };       // 0 link p -> nb(p, d), 1 entry (I d at p), 2 exit (O d at p), 3 channel p -> p+d
struct FRow { vector<pair<int, int>> a; long long b; bool eq; Pairs enf; };
vector<FKey> fkeys;
vector<FRow> frows;
// Link literals: cells N .. NT-1 with values 0 (absent) and 1 (present), one per surface link and channel key,
// defined by the tiles (see lit_prop). Flow existence cites the literal, so a nogood says "no link" in one item.
int NT = 0;
vector<int> key_lit, lit_key;                          // key -> literal cell or -1; literal cell - LIT0 -> key
vector<int> kc0, kkey;                                 // key -> first pure-feed literal or -1; pure-feed literal - first -> key
static inline void ev_init(int c) { memset(ev_lvl + c * NVAL, 0, sizeof(int) * NVAL); memset(ev_pos + c * NVAL, -1, sizeof(int) * NVAL); }
// The reason item for "hi_j <= fb[0][j]". A flow that is 0 because its key is absent cites the absence itself (the
// literal lacks 1, or the tile lacks the entry/exit value), so no "flow <= 0" atom reaches a clause.
static pair<int, Mask> hi_item(int j) {
    int k = j / NC, lit = key_lit[k];
    if (fb[0][j] == 0) {
        if (lit >= 0 && !(dom[lit] & BIT(1))) return {lit, BIT(1)};
        auto& fk = fkeys[k];
        Mask b = fk.kind == 1 ? BIT(VAL(KI, fk.d)) : fk.kind == 2 ? BIT(VAL(KO, fk.d)) : 0;
        if (b && !(dom[fk.p] & b)) return {fk.p, b};
    }
    return {aenc(j, 0), (Mask)fb[0][j]};
}
vector<vector<pair<int, int>>> var_rows;              // (row, sides): rows of a variable and the bound sides (bit 0: hi, bit 1:
                                                      // lo) whose changes can tighten the row: on sum a f <= b, only the end
                                                      // that raises the minimum of a f
vector<vector<int>> cell_keys;                        // keys of a cell
vector<vector<pair<int, Mask>>> cell_rows;            // (row, mask): rows a cell enforces when its domain is within mask
bool lcg_all = true;                                   // next lcg_prop visits every row and key
static vector<double> lcg_x;                           // lcg_lp's last point (per variable)
bool lcg_on = false, use_lcg = true, lcg_lean = true;   // lean: with flow bounds on, skip the checks without reasons (LP excepted)
long long lcg_props = 0, lcg_fails = 0;
// key possible on the current domains (monotone); otherwise why gets the removals that rule it out
static bool key_possible(const FKey& k, Pairs* why) {
    int p = k.p, d = k.d;
    if (k.kind == 0) {
        int q = nb(p, d);
        if (!push_poss(p, d)) { if (why) { why->push_back({p, PUSH[d]}); yfail(mpush[p][d], *why); } return false; }
        if (!acc_poss(q, d)) { if (why) { why->push_back({q, ACC[d]}); yfail(macc[q][d], *why); } return false; }
        return true;
    }
    if (k.kind == 1 || k.kind == 2) {
        Mask b = BIT(VAL(k.kind == 1 ? KI : KO, d));
        if (dom[p] & b) return true;
        if (why) why->push_back({p, b});
        return false;
    }
    // channel p -> p+d: some I d at p - n d (0 <= n < 7) with some O d at p + m d (m >= 1, n + m <= 7)
    Mask bi = BIT(VAL(KI, d)), bo = BIT(VAL(KO, d));
    for (int n = 0; n < REACH; n++) {
        int r = nbn(p, OPP(d), n);
        if (r < 0) break;
        if (!(dom[r] & bi)) continue;
        for (int m = 1; n + m <= REACH; m++) { int q = nbn(p, d, m); if (q < 0) break; if (dom[q] & bo) return true; }
    }
    if (why) {
        for (int n = 0; n < REACH; n++) { int r = nbn(p, OPP(d), n); if (r < 0) break; if (!(dom[r] & bi)) why->push_back({r, bi}); }
        for (int m = 1; m <= REACH; m++) { int q = nbn(p, d, m); if (q < 0) break; if (!(dom[q] & bo)) why->push_back({q, bo}); }
    }
    return false;
}
// Definition of key k's literal c. A surface link (p, d) is present iff p pushes d and q = p + d accepts d. A channel
// (p, d) is present iff some I d at r_n = p - n d (0 <= n < REACH) has an O d at q_m = p + m d (m >= 1, n + m <= REACH),
// which is what key_possible reads. Both ways: the tiles fix c, and a fixed c narrows the tiles.
static bool lit_prop(int k, bool& changed) {
    const Mask F = BIT(0), T = BIT(1);
    int c = key_lit[k], p = fkeys[k].p, d = fkeys[k].d;
    static Pairs why;
    why.clear();
    if ((dom[c] & T) && !key_possible(fkeys[k], &why)) return setdom(c, dom[c] & F, changed, &why);   // reason only if new
    if (fkeys[k].kind == 0) {                                          // ends may be machines (see acc_poss)
        int q = nb(p, d);
        int yp = ysure(mpush[p][d]), yq = ysure(macc[q][d]);
        bool tp = !(dom[p] & ~PUSH[d]), tq = !(dom[q] & ~ACC[d]), cp = tp || yp >= 0, cq = tq || yq >= 0;
        pair<int, Mask> wp = tp ? make_pair(p, ALL & ~PUSH[d]) : make_pair(yp, BIT(0));   // why p surely pushes d
        pair<int, Mask> wq = tq ? make_pair(q, ALL & ~ACC[d]) : make_pair(yq, BIT(0));
        auto none = [&](const vector<int>& ys) { for (int y : ys) if (!setdom(y, dom[y] & BIT(0), changed, &why)) return false; return true; };
        if (cp && cq) { why = {wp, wq}; return setdom(c, dom[c] & T, changed, &why); }
        if (dom[c] == T) { why = {{c, F}}; static Pairs w2; w2 = why; return force_disj(p, PUSH[d], mpush[p][d], why, changed) && force_disj(q, ACC[d], macc[q][d], w2, changed); }
        if (dom[c] == F && cp) { why = {{c, T}, wp}; return setdom(q, dom[q] & ~ACC[d], changed, &why) && none(macc[q][d]); }
        if (dom[c] == F && cq) { why = {{c, T}, wq}; return setdom(p, dom[p] & ~PUSH[d], changed, &why) && none(mpush[p][d]); }
        return true;
    }
    Mask bi = BIT(VAL(KI, d)), bo = BIT(VAL(KO, d));
    int r[REACH], q[REACH], nr = 0, nq = 0;
    while (nr < REACH && nbn(p, OPP(d), nr) >= 0) { r[nr] = nbn(p, OPP(d), nr); nr++; }
    while (nq < REACH && nbn(p, d, nq + 1) >= 0) { q[nq] = nbn(p, d, nq + 1); nq++; }
    auto span = [&](int n) { return min(nq, REACH - n); };              // q_m partners of r_n: m = 1 .. span(n)
    if (dom[c] == F) {                                                   // absent: a certain end rules out the other
        for (int n = 0; n < nr; n++) {
            if (dom[r[n]] != bi) continue;
            why = {{c, T}, {r[n], ALL & ~bi}};
            for (int m = 1; m <= span(n); m++) if (!setdom(q[m - 1], dom[q[m - 1]] & ~bo, changed, &why)) return false;
        }
        for (int m = 1; m <= nq; m++) {
            if (dom[q[m - 1]] != bo) continue;
            why = {{c, T}, {q[m - 1], ALL & ~bo}};
            for (int n = 0; n < nr && n + m <= REACH; n++) if (!setdom(r[n], dom[r[n]] & ~bi, changed, &why)) return false;
        }
    }
    if (dom[c] == T) {                                                   // present: a single possible end must hold
        auto partner = [&](int n) { for (int m = 1; m <= span(n); m++) if (dom[q[m - 1]] & bo) return true; return false; };
        int cnt = 0, only = -1;
        for (int n = 0; n < nr; n++) if ((dom[r[n]] & bi) && partner(n)) cnt++, only = n;
        if (cnt == 1 && dom[r[only]] != bi) {
            why = {{c, F}};
            for (int n = 0; n < nr; n++) {
                if (n == only) continue;
                if (!(dom[r[n]] & bi)) why.push_back({r[n], bi});
                else for (int m = 1; m <= span(n); m++) why.push_back({q[m - 1], bo});
            }
            if (!setdom(r[only], dom[r[only]] & bi, changed, &why)) return false;
        }
        auto rpartner = [&](int m) { for (int n = 0; n < nr && n + m <= REACH; n++) if (dom[r[n]] & bi) return true; return false; };
        cnt = 0; only = -1;
        for (int m = 1; m <= nq; m++) if ((dom[q[m - 1]] & bo) && rpartner(m)) cnt++, only = m;
        if (cnt == 1 && dom[q[only - 1]] != bo) {
            why = {{c, F}};
            for (int m = 1; m <= nq; m++) {
                if (m == only) continue;
                if (!(dom[q[m - 1]] & bo)) why.push_back({q[m - 1], bo});
                else for (int n = 0; n < nr && n + m <= REACH; n++) why.push_back({r[n], bi});
            }
            if (!setdom(q[only - 1], dom[q[only - 1]] & bo, changed, &why)) return false;
        }
    }
    return true;
}
// build on the current (root) domains; false if a row is already infeasible
bool lcg_cuts = true;
static bool lcg_build() {
    fkeys.clear(); frows.clear();
    vector<pair<int, int>> rc;                                         // per row: (cell, commodity) of a balance row, or (-1, -1)
    static int lk[MAXN][4], ek[MAXN][4], xk[MAXN][4], uk[MAXN][4];
    for (int p = 0; p < N; p++) for (int d = 0; d < 4; d++) lk[p][d] = ek[p][d] = xk[p][d] = uk[p][d] = -1;
    for (int p = 0; p < N; p++)
        for (int d = 0; d < 4; d++) {
            FKey k{0, p, d};
            if (nb(p, d) >= 0 && key_possible(k, nullptr)) { lk[p][d] = fkeys.size(); fkeys.push_back(k); }
            k.kind = 3;
            if (key_possible(k, nullptr)) { uk[p][d] = fkeys.size(); fkeys.push_back(k); }
        }
    for (int p = 0; p < N; p++)
        for (int d = 0; d < 4; d++) {
            if ((dom[p] & BIT(VAL(KI, d))) && uk[p][d] >= 0) { ek[p][d] = fkeys.size(); fkeys.push_back({1, p, d}); }
            int r = nb(p, OPP(d));
            if ((dom[p] & BIT(VAL(KO, d))) && r >= 0 && uk[r][d] >= 0) { xk[p][d] = fkeys.size(); fkeys.push_back({2, p, d}); }
        }
    int K = fkeys.size(), NV = K * NC;
    key_lit.assign(K, -1); lit_key.clear(); NT = LIT0;
    for (int k = 0; k < K; k++) {
        if ((fkeys[k].kind == 0 || fkeys[k].kind == 3) && NT < MAXN) { key_lit[k] = NT; lit_key.push_back(k); dom[NT++] = BIT(0) | BIT(1); }
        else if (fkeys[k].kind == 0 && NY) { fprintf(stderr, "too large: machines need a literal per link\n"); exit(2); }
    }
    memset(ev_lvl + LIT0 * NVAL, 0, sizeof(int) * (NT - LIT0) * NVAL);
    memset(ev_pos + LIT0 * NVAL, -1, sizeof(int) * (NT - LIT0) * NVAL);
    for (int s = 0; s < 2; s++) { fb[s].assign(NV, s == 0 ? D : 0); fhist[s].assign(NV, {}); }
    ng_rewatch = true;
    bevs.clear();
    auto J = [&](int k, int c) { return k * NC + c; };
    auto add = [&](FRow& r, int k, int c, int a) { if (k >= 0) r.a.push_back({J(k, c), a}); };
    auto port = [&](int p, int kind, int c) { long long s = 0; for (int d = 0; d < 4; d++) if (portKind[p][d] == kind) s += portVec[p][d][c]; return s; };
    for (int p = 0; p < N; p++)                                        // channel cells (also under empty tiles):
        for (int c = 0; c < NC; c++)                                   // u[p-d] + e[p] = u[p] + x[p]
            for (int d = 0; d < 4; d++) {
                int q = nb(p, OPP(d));
                FRow u{{}, 0, true, {}};
                if (q >= 0) add(u, uk[q][d], c, 1);
                add(u, ek[p][d], c, 1); add(u, uk[p][d], c, -1); add(u, xk[p][d], c, -1);
                if (!u.a.empty()) { frows.push_back(u); rc.push_back({p, c}); }
                if (uk[p][d] >= 0 && (dom[p] & BIT(VAL(KO, d)))) {    // an exit takes the whole channel (first exit)
                    FRow x{{}, 0, false, {{p, BIT(VAL(KO, d))}}};
                    add(x, uk[p][d], c, 1);
                    frows.push_back(x); rc.push_back({-1, -1});
                }
            }
    for (int p = 0; p < N; p++) {
        if (dom[p] == BIT_E) continue;
        Pairs nomach;                                                  // balance and capacity hold unless p is a machine tile
        for (int y : ycover[p]) nomach.push_back({y, BIT(0)});
        FRow cap{{}, D, false, nomach};
        for (int c = 0; c < NC; c++) {
            FRow r{{}, port(p, 2, c) - port(p, 1, c), true, nomach};  // inflow - outflow = drain - src
            for (int d = 0; d < 4; d++) {
                int q = nb(p, OPP(d));
                if (q >= 0) { add(r, lk[q][d], c, 1); add(cap, lk[q][d], c, 1); }
                add(r, xk[p][d], c, 1); add(cap, xk[p][d], c, 1);
                add(r, lk[p][d], c, -1); add(r, ek[p][d], c, -1);
            }
            if (r.a.empty() && (!r.b || nomach.empty())) { if (r.b) return false; } else { frows.push_back(r); rc.push_back({p, c}); }
            cap.b -= port(p, 1, c);
        }
        if (cap.b < 0 && nomach.empty()) return false;
        if (!cap.a.empty() || cap.b < 0) { frows.push_back(cap); rc.push_back({-1, -1}); }
        for (int o = 0; o < 4; o++) {                                  // splitter S o at p: an output that is certainly
            Mask so = BIT(VAL(KS, o));                                 // used carries the share; any other carries the
            if (!(dom[p] & so)) continue;                              // share or nothing
            int ds[3] = {o, (o + 1) & 3, (o + 3) & 3};
            for (int d1 : ds)
                for (int d2 : ds) {
                    if (d1 == d2) continue;
                    bool v1 = nb(p, d1) >= 0, v2 = nb(p, d2) >= 0;
                    if ((v1 ? lk[p][d1] < 0 : portKind[p][d1] != 2) || (v2 ? lk[p][d2] < 0 : portKind[p][d2] != 2)) continue;
                    if (!v1 && !v2) continue;
                    Pairs used = {{v2 ? nb(p, d2) : -1, ACC[d2]}};    // d2 certainly used: a piece there accepts d2,
                    if (v2) for (int y : macc[nb(p, d2)][d2]) used.push_back({y, BIT(1)});   // or a machine input does
                    for (auto& u : used)
                        for (int c = 0; c < NC; c++) {                 // f1 - f2 <= 0, port shares as constants
                            FRow r{{}, 0, false, {{p, so}}};
                            if (v1) add(r, lk[p][d1], c, 1); else r.b -= portVec[p][d1][c];
                            if (v2) { add(r, lk[p][d2], c, -1); r.enf.push_back(u); } else r.b += portVec[p][d2][c];
                            frows.push_back(r); rc.push_back({-1, -1});
                        }
                }
        }
    }
    for (int y = 0; y < NY; y++) {                                     // machine y: inflow = need, outflow = make
        auto& pl = places[y];
        auto& mt = mtypes[pl.type];
        for (int c = 0; c < NC; c++) {
            FRow in{{}, mt.need[c], true, {{YC0 + y, BIT(1)}}};
            for (auto& i : pl.ins) {
                int r = nb(i.first, i.second);
                if (r >= 0) add(in, lk[r][OPP(i.second)], c, 1);
                else if (portKind[i.first][i.second] == 1) in.b -= portVec[i.first][i.second][c];
            }
            frows.push_back(in); rc.push_back({-1, -1});
            if (nb(pl.ot, pl.od) < 0) continue;                        // an out port wanting make (setup_machines)
            FRow out{{}, mt.make[c], true, {{YC0 + y, BIT(1)}}};
            add(out, lk[pl.ot][pl.od], c, 1);
            frows.push_back(out); rc.push_back({-1, -1});
        }
    }
    // pure feeds: per link into a possible machine input and commodity c, a literal K <-> (flow of c > 0) (exact with
    // --dstrict: lo >= 1 reads "> 0"); while a machine takes the link, at most one K holds
    kc0.assign(K, -1); kkey.clear();
    for (int k = 0; k < K && NC > 1; k++) {
        auto& fk = fkeys[k];
        if (fk.kind != 0 || macc[nb(fk.p, fk.d)][fk.d].empty()) continue;
        if (NT + NC > MAXN) { fprintf(stderr, "too large: pure-feed literals\n"); exit(2); }
        kc0[k] = NT;
        for (int c = 0; c < NC; c++) { kkey.push_back(k); ev_init(NT); dom[NT++] = BIT(0) | BIT(1); }
        for (int y : macc[nb(fk.p, fk.d)][fk.d])
            for (int a = 0; a < NC; a++)
                for (int b = a + 1; b < NC; b++) nogoods.push_back({{kc0[k] + a, BIT(1)}, {kc0[k] + b, BIT(1)}, {y, BIT(1)}});
    }
    // cuts: per grid line and commodity, the sum of the balance rows (cell and channel) on one side. Inner links cancel,
    // so the row reads: flow back across the line - flow forward = the ports' net on that side. Interval propagation
    // cannot add rows up, and these sums are what most leaf refutations of the LP combined.
    size_t nb0 = frows.size();
    vector<long long> acc(NV, 0);
    for (int axis = 0; lcg_cuts && !NY && axis < 2; axis++)        // (balance rows under machines do not add up)
        for (int x = 0; x < (axis ? H : W) - 1; x++)
            for (int c = 0; c < NC; c++) {
                FRow r{{}, 0, true, {}};
                vector<int> touched;
                for (size_t i = 0; i < nb0; i++) {
                    if (rc[i].first < 0 || rc[i].second != c || (axis ? rc[i].first / W : rc[i].first % W) > x) continue;
                    for (auto& t : frows[i].a) { if (!acc[t.first]) touched.push_back(t.first); acc[t.first] += t.second; }
                    r.b += frows[i].b;
                }
                bool unit = true;
                for (int j : touched) { if (acc[j]) { unit &= llabs(acc[j]) == 1; r.a.push_back({j, (int)acc[j]}); } acc[j] = 0; }
                if (unit && !r.a.empty()) frows.push_back(r);
            }
    var_rows.assign(NV, {}); cell_keys.assign(LIT0, {}); cell_rows.assign(LIT0, {});
    for (int i = 0; i < (int)frows.size(); i++) {
        for (auto& t : frows[i].a) var_rows[t.first].push_back({i, frows[i].eq ? 3 : t.second > 0 ? 2 : 1});
        for (auto& e : frows[i].enf) cell_rows[e.first].push_back({i, e.second});
    }
    for (int k = 0; k < K; k++) {                                      // cells a key's existence or back-filter reads
        auto& fk = fkeys[k];
        if (fk.kind == 0) {
            int q = nb(fk.p, fk.d);
            cell_keys[fk.p].push_back(k); cell_keys[q].push_back(k);
            for (int y : mpush[fk.p][fk.d]) cell_keys[y].push_back(k);
            for (int y : macc[q][fk.d]) cell_keys[y].push_back(k);
        }
        else if (fk.kind != 3) cell_keys[fk.p].push_back(k);
        else for (int n = -REACH; n <= REACH; n++) {
            int q = n < 0 ? nbn(fk.p, OPP(fk.d), -n) : nbn(fk.p, fk.d, n);
            if (q >= 0) cell_keys[q].push_back(k);
        }
    }
    for (auto& r : frows) if (DS && (long long)r.a.size() >= DS) { fprintf(stderr, "dstrict off: a row has %zu terms\n", r.a.size()); DS = 0; }
    if (NY && !DS) { fprintf(stderr, "machines need --dstrict\n"); exit(2); }
    lcg_all = true; lcg_qhead = 0; lcg_x.clear();
    return true;
}
// Event-driven: trail entries since lcg_qhead queue the keys of a changed cell (existence, back-filter), the rows it
// enforces, and the rows and key of a changed variable. Rows are revisited until no bound moves (or a work cap).
static bool lcg_prop(bool& changed) {
    lcg_props++;
    static vector<int> rq, kq;
    static vector<char> rin, kin;
    rin.resize(frows.size()); kin.resize(fkeys.size());
    auto pushr = [&](int r) { if (!rin[r]) { rin[r] = 1; rq.push_back(r); } };
    auto pushk = [&](int k) { if (!kin[k]) { kin[k] = 1; kq.push_back(k); } };
    auto enforced = [&](const FRow& r) { for (auto& e : r.enf) if (dom[e.first] & ~e.second) return false; return true; };
    auto pushe = [&](int r) { if (enforced(frows[r])) pushr(r); };   // a row not yet enforced is queued when it gets so
    auto fail = [&]() { for (int r : rq) rin[r] = 0; for (int k : kq) kin[k] = 0; rq.clear(); kq.clear(); lcg_fails++; return false; };
    if (lcg_all) {
        for (int r = 0; r < (int)frows.size(); r++) pushr(r);
        for (int k = 0; k < (int)fkeys.size(); k++) pushk(k);
        lcg_all = false;
    }
    static Pairs why;
    // atom of term (j, a) for the lower (lowside) or the upper end of a*f_j, or none if it is the root bound
    auto term_atom = [&](int j, int a, bool lowside, Pairs& w) {
        int side = (a > 0) == lowside ? 1 : 0;
        if (side == 1 ? fb[1][j] > 0 : fb[0][j] < D) w.push_back(side == 1 ? make_pair(aenc(j, 1), (Mask)fb[1][j]) : hi_item(j));
    };
    auto reason = [&](const FRow& r, int skip, bool lowside, Pairs& w) {
        w.clear();
        for (auto& e : r.enf) w.push_back({e.first, ALL & ~e.second});
        for (int t = 0; t < (int)r.a.size(); t++) if (t != skip) term_atom(r.a[t].first, r.a[t].second, lowside, w);
    };
    long long work = 0, cap = 200LL * (frows.size() + 1);               // a cap only costs pruning
    while (true) {
        for (; lcg_qhead < trail.size(); lcg_qhead++) {
            int e = trail[lcg_qhead].first;
            if (e >= LIT0) pushk(e - LIT0 < (int)lit_key.size() ? lit_key[e - LIT0] : kkey[e - LIT0 - lit_key.size()]);
            else if (e >= 0) { for (int k : cell_keys[e]) pushk(k); for (auto& rm : cell_rows[e]) if (!(dom[e] & ~rm.second)) pushe(rm.first); }
            else {
                int j = -1 - e, side = trail[lcg_qhead].second;
                for (auto& rs : var_rows[j]) if (rs.second >> side & 1) pushe(rs.first);
                pushk(j / NC);
            }
        }
        if (!kq.empty()) {
            int k = kq.back(); kq.pop_back(); kin[k] = 0;
            auto& fk = fkeys[k];
            int lit = key_lit[k];
            if (lit >= 0 && !lit_prop(k, changed)) return fail();
            bool live = false;
            for (int c = 0; c < NC; c++) if (fb[0][k * NC + c] > 0) live = true;
            why.clear();
            if (lit >= 0 && live && !(dom[lit] & BIT(1))) {           // existence through the literal: one item
                why.push_back({lit, BIT(1)});
                for (int c = 0; c < NC; c++) if (!setb(k * NC + c, 0, 0, why)) return fail();
                changed = true;
            } else if (lit >= 0) {
                if (!live && fk.kind == 0 && (dom[lit] & BIT(1))) {   // a link that carries nothing is absent
                    for (int c = 0; c < NC; c++) why.push_back({aenc(k * NC + c, 0), 0});
                    if (!setdom(lit, dom[lit] & BIT(0), changed, &why)) return fail();
                }
            } else if (live && !key_possible(fk, &why)) {              // existence: an impossible key carries nothing
                for (int c = 0; c < NC; c++) if (!setb(k * NC + c, 0, 0, why)) return fail();
                changed = true;
            } else if (!live && fk.kind != 3 && key_possible(fk, nullptr)) {   // a key that carries nothing cannot exist
                for (int c = 0; c < NC; c++) why.push_back({aenc(k * NC + c, 0), 0});
                int p = fk.p, d = fk.d;
                bool ok = true;
                if (fk.kind == 0) {
                    int q = nb(p, d);
                    if (!(dom[p] & ~PUSH[d])) { why.push_back({p, ALL & ~PUSH[d]}); ok = setdom(q, dom[q] & ~ACC[d], changed, &why); }
                    else if (!(dom[q] & ~ACC[d])) { why.push_back({q, ALL & ~ACC[d]}); ok = setdom(p, dom[p] & ~PUSH[d], changed, &why); }
                } else ok = setdom(p, dom[p] & ~BIT(VAL(fk.kind == 1 ? KI : KO, d)), changed, &why);
                if (!ok) return fail();
            }
            if (kc0[k] >= 0)
                for (int c = 0; c < NC; c++) {                         // pure-feed literal K <-> flow > 0
                    int kc = kc0[k] + c, j = k * NC + c;
                    size_t tz = trail.size();
                    if (dom[kc] == BIT(0)) { why = {{kc, BIT(1)}}; if (!setb(j, 0, 0, why)) return fail(); }
                    if (dom[kc] == BIT(1)) { why = {{kc, BIT(0)}}; if (!setb(j, 1, 1, why)) return fail(); }
                    if (trail.size() != tz) changed = true;
                    if (!single(dom[kc]) && fb[0][j] == 0) { why = {hi_item(j)}; if (!setdom(kc, BIT(0), changed, &why)) return fail(); }
                    if (!single(dom[kc]) && fb[1][j] >= 1) { why = {{aenc(j, 1), 1}}; if (!setdom(kc, BIT(1), changed, &why)) return fail(); }
                }
            continue;
        }
        if (rq.empty() || work++ > cap) break;
        int ri = rq.back(); rq.pop_back(); rin[ri] = 0;
        auto& r = frows[ri];
        if (!enforced(r)) continue;
        prop_work += r.a.size();
        for (bool again = true; again;) {
            again = false;
            long long sl = 0, sh = 0, wmax = 0;                        // range of sum a f, widest term range
            for (auto& t : r.a) {
                long long lo = fb[1][t.first], hi = fb[0][t.first];
                if (t.second > 0) { sl += lo; sh += hi; } else { sl -= hi; sh -= lo; }
                wmax = max(wmax, hi - lo);
            }
            if (sl > r.b || (r.eq && sh < r.b)) {
                reason(r, -1, sl > r.b, why);
                CR_dec = false; CRp = why;
                return fail();
            }
            if (r.b - sl >= wmax && (!r.eq || sh - r.b >= wmax)) break;   // every term range fits the slack: nothing to tighten
            for (int t = 0; t < (int)r.a.size() && !again; t++) {
                int j = r.a[t].first, a = r.a[t].second;
                long long tl = a > 0 ? fb[1][j] : -fb[0][j], th = a > 0 ? fb[0][j] : -fb[1][j];
                long long up = r.b - (sl - tl), dn = r.eq ? r.b - (sh - th) : tl;   // dn <= a f_j <= up
                bool ok = true;
                size_t tz = trail.size();                                // setb may weaken the bound to nothing new
                if (up < th) { int sd = a > 0 ? 0 : 1; long long v = a > 0 ? up : -up; if (tightens(j, sd, v)) { reason(r, t, true, why); ok = setb(j, sd, v, why); } }
                else if (dn > tl) { int sd = a > 0 ? 1 : 0; long long v = a > 0 ? dn : -dn; if (tightens(j, sd, v)) { reason(r, t, false, why); ok = setb(j, sd, v, why); } }
                if (trail.size() != tz) again = true;
                if (!ok) return fail();
            }
            if (again) changed = true;
        }
    }
    for (int r : rq) rin[r] = 0;
    rq.clear();
    return true;
}

// --flb (RESEARCH 18.O (4), off by default): when lcg_prop fails, look for a flow lower-bound path certificate on the
// current domains and use it as the conflict reason if it has fewer items. Edges are links present in every completion:
//   B d / O d at p, surface link (p, d) literal 1: fraction 1. The literal is defined as "p pushes d and q accepts d"
//     (lit_prop), so with p cited as no splitter all of p's flow takes it. Into an out port off the box: fraction 1;
//   S o at p: each target whose literal is 1 (or an out port) gets >= 1/(a + f), a = such targets, f = open literals;
//     a target whose literal is 0, or that cannot accept (also when ruled out at the root), is cited; an off-box
//     non-port side counts as neither;
//   I d at p: into channel (p, d); a channel reaching cell s goes on when s lacks O d, and out to s when s is O d.
// Sources are the in ports, which bmown's balance rows take unconditionally. Edge ends are fixed tiles, so a reason is a
// partial grid that lbprop.py re-checks (--flbdump). Lower bounds: Kleene x = s + M x from 0 in long double under
// FE_DOWNWARD (built with -frounding-math -ffp-contract=off), all values non-negative, so every iterate is <= the real
// flow. Violations: L1 a tile above D, L2 an out port above its target for one item, L3 a fixed tile with flow whose
// push goes nowhere (its facts cited). Reason: the violated node's backward cone over edges with flow, thinned greedily
// (an edge is dropped when the violation holds without it; cones over 60 edges are kept whole); tile and literal items only.
bool flb_on = false, flb_stats = false;              // --flbstats: the FLB and code-7 learned-clause line without --flb
FILE* flb_dump = nullptr;
long long learned7 = 0, learned7_len = 0;
long long flb_calls = 0, flb_hits = 0, flb_used = 0, flb_items_sum = 0, flb_lcg_sum = 0;
static vector<int> flb_lk, flb_uk;                     // p * 4 + d -> surface / channel key, or -1
static void flb_index() {
    flb_lk.assign(N * 4, -1); flb_uk.assign(N * 4, -1);
    for (int k = 0; k < (int)fkeys.size(); k++) {
        if (fkeys[k].kind == 0) flb_lk[fkeys[k].p * 4 + fkeys[k].d] = k;
        if (fkeys[k].kind == 3) flb_uk[fkeys[k].p * 4 + fkeys[k].d] = k;
    }
}
static int flb_state(int k) {                          // key k: 1 present, 0 absent, -1 open
    if (k < 0) return 0;                               // ruled out at the root
    int l = key_lit[k];
    return l < 0 ? -1 : dom[l] == BIT(1) ? 1 : dom[l] == BIT(0) ? 0 : -1;
}
static string flb_code(int p) {
    if (!single(dom[p])) return "??";
    int v = __builtin_ctz(dom[p]);
    return v == 0 ? string("..") : string(1, KCH[(v - 1) / 4]) + char('0' + (v - 1) % 4);
}
static Pairs flb_pool;                                  // reason items of all edges
// target of p pushing d: 0 off the box at a non-port, 1 accepts (open tile, literal 1: counted, no edge), 2 accepts
// (fixed tile: an edge), 3 an out port, 4 cannot accept, 5 open. A fixed tile is read by its value even when the
// literal disagrees (a conflict state), so every reason holds as a partial grid.
static int flb_target(int p, int d) {
    int q = nb(p, d);
    if (q < 0) return portKind[p][d] == 2 ? 3 : 0;
    int st = flb_state(flb_lk[p * 4 + d]);
    if (single(dom[q])) return dom[q] & ACC[d] ? 2 : 4;
    if (st == 1 || !(dom[q] & ~ACC[d])) return 1;
    if (st == 0 || !(dom[q] & ACC[d])) return 4;
    return 5;
}
static void flb_cite(int p, int d, int c) {          // why target class c (2 or 4) holds; off-box classes need nothing
    int q = nb(p, d), kk = q < 0 ? -1 : flb_lk[p * 4 + d], st = flb_state(kk);
    if (q < 0) return;
    if (c == 2) flb_pool.push_back(st == 1 ? make_pair(key_lit[kk], BIT(0)) : make_pair(q, ALL & ~ACC[d]));
    if (c == 4) flb_pool.push_back(st == 0 && kk >= 0 ? make_pair(key_lit[kk], BIT(1)) : make_pair(q, ACC[d]));   // (ruled out at the root: q cannot accept)
}
struct FlbEdge { int s, t; long double fr; int r0, rn; };   // reason items pool[r0 .. r0 + rn)
static bool flb_find(Pairs& out) {                     // a violation: true, its reason in out
    int K = fkeys.size(), T0 = N + K, NN = T0 + 4 * N;  // nodes: tiles, channel keys, out ports (T0 + p * 4 + d)
    static vector<FlbEdge> E;
    Pairs& pool = flb_pool;
    struct Stuck { int p, r0, rn; };
    static vector<Stuck> stuck;
    E.clear(); pool.clear(); stuck.clear();
    auto fact = [&](int c, Mask m) { pool.push_back({c, m}); };
    auto edge = [&](int s, int t, long double fr, int r0) { E.push_back({s, t, fr, r0, (int)pool.size() - r0}); };
    for (int p = 0; p < N; p++) {
        if (!single(dom[p]) || dom[p] == BIT_E) continue;
        int v = __builtin_ctz(dom[p]), k = (v - 1) / 4, o = (v - 1) % 4, r0 = pool.size();
        if (k == KB || k == KO) {
            Mask bo = BIT(VAL(KB, o)) | BIT(VAL(KO, o));
            int q = nb(p, o), c = flb_target(p, o);
            if (c == 3) { fact(p, ALL & ~bo); edge(p, T0 + p * 4 + o, 1, r0); }
            else if (c == 2) {
                int s0 = pool.size();
                flb_cite(p, o, c);
                bool lit = pool.size() > (size_t)s0 && pool.back().first >= N;
                fact(p, lit ? BIT(VAL(KS, o)) | BIT(VAL(KS, (o + 1) & 3)) | BIT(VAL(KS, (o + 3) & 3)) : ALL & ~bo);
                edge(p, q, 1, r0);
            } else if (c == 0 || c == 4) {              // off the box at a non-port, or a target that cannot accept
                fact(p, ALL & ~bo);
                flb_cite(p, o, c);
                stuck.push_back({p, r0, (int)pool.size() - r0});
            }
        } else if (k == KI) {
            int kk = flb_uk[p * 4 + o];
            if (kk >= 0) { fact(p, ALL & ~dom[p]); edge(p, N + kk, 1, r0); }
        } else if (k == KS) {
            int ds[3] = {o, (o + 1) & 3, (o + 3) & 3}, a = 0, f = 0, tg[3], td[3], nt = 0;
            fact(p, ALL & ~dom[p]);
            for (int d : ds) {
                int c = flb_target(p, d);
                if (c == 4) flb_cite(p, d, c);
                else if (c == 5) f++;
                else if (c) { a++; if (c != 1) tg[nt] = c == 3 ? T0 + p * 4 + d : nb(p, d), td[nt++] = d; }
            }
            int base = pool.size() - r0;
            if (a + f == 0) { stuck.push_back({p, r0, base}); continue; }
            long double fr = 1.0L / (long double)(a + f);
            for (int i = 0; i < nt; i++) {
                int s0 = pool.size();
                for (int j = 0; j < base; j++) pool.push_back(pool[r0 + j]);
                if (tg[i] < N) flb_cite(p, td[i], 2);
                edge(p, tg[i], fr, s0);
            }
        }
    }
    for (int kk = 0; kk < K; kk++) {                   // channel (r, d) reaching cell s
        if (fkeys[kk].kind != 3) continue;
        int d = fkeys[kk].d, s = nb(fkeys[kk].p, d), r0 = pool.size();
        if (s < 0 || !single(dom[s])) continue;
        Mask bo = BIT(VAL(KO, d));
        if (dom[s] == bo) { fact(s, ALL & ~bo); edge(N + kk, s, 1, r0); }
        else if (flb_uk[s * 4 + d] >= 0) { fact(s, bo); edge(N + kk, N + flb_uk[s * 4 + d], 1, r0); }
    }
    static vector<long double> src, x, nx;
    static vector<char> isstuck, use, inc;
    src.assign((size_t)NN * NC, 0);
    for (int p = 0; p < N; p++)
        for (int d = 0; d < 4; d++)
            if (portKind[p][d] == 1) for (int c = 0; c < NC; c++) src[(size_t)p * NC + c] += portVec[p][d][c];
    isstuck.assign(N, 0);
    for (auto& s : stuck) isstuck[s.p] = 1;
    use.assign(E.size(), 1);
    auto viol = [&](int n) {                           // violation kind at node n (1-3), or 0
        long double tot = 0;
        for (int c = 0; c < NC; c++) tot += nx[(size_t)n * NC + c];
        if (n < N) return tot > (long double)D ? 1 : tot > 0 && isstuck[n] ? 3 : 0;
        if (n < T0) return 0;
        int p = (n - T0) / 4, d = (n - T0) % 4;
        for (int c = 0; c < NC; c++) if (nx[(size_t)n * NC + c] > (long double)portVec[p][d][c]) return 2;
        return 0;
    };
    auto run = [&](int want, int& kind) {              // Kleene on the edges in use; the violated node, or -1
        x.assign((size_t)NN * NC, 0);
        for (int it = 0; it < 200; it++) {
            nx = src;
            for (size_t i = 0; i < E.size(); i++)
                if (use[i]) for (int c = 0; c < NC; c++) nx[(size_t)E[i].t * NC + c] += E[i].fr * x[(size_t)E[i].s * NC + c];
            for (int n = want < 0 ? 0 : want; n < (want < 0 ? NN : want + 1); n++)
                if ((kind = viol(n))) return n;
            if (nx == x) break;
            swap(x, nx);
        }
        return -1;
    };
    int kind = 0, bad = run(-1, kind);
    if (bad < 0) return false;
    inc.assign(NN, 0);                                 // backward cone over edges with flow
    inc[bad] = 1;
    for (bool grew = true; grew;) {
        grew = false;
        for (auto& e : E) {
            if (!inc[e.t] || inc[e.s]) continue;
            bool flow = false;
            for (int c = 0; c < NC; c++) flow |= x[(size_t)e.s * NC + c] > 0;
            if (flow) inc[e.s] = 1, grew = true;
        }
    }
    int ncone = 0;
    for (size_t i = 0; i < E.size(); i++) ncone += use[i] = inc[E[i].s] && inc[E[i].t];
    int k2 = 0;
    if (ncone <= 60)
        for (int i = (int)E.size() - 1; i >= 0; i--) {
            if (!use[i]) continue;
            use[i] = 0;
            if (run(bad, k2) != bad || k2 != kind) use[i] = 1;
        }
    else if (run(bad, k2) != bad || k2 != kind) return false;
    map<int, Mask> m;
    for (size_t i = 0; i < E.size(); i++)
        if (use[i]) for (int j = 0; j < E[i].rn; j++) m[pool[E[i].r0 + j].first] |= pool[E[i].r0 + j].second;
    if (kind == 3) for (auto& s : stuck) if (s.p == bad) for (int j = 0; j < s.rn; j++) m[pool[s.r0 + j].first] |= pool[s.r0 + j].second;
    out.assign(m.begin(), m.end());
    if (flb_dump) {                                    // the reason as a partial grid for lbprop.py
        vector<string> g(N, "??");
        for (auto& it : m) {
            if (it.first < N) { g[it.first] = single(dom[it.first]) ? flb_code(it.first) : "..";  continue; }   // open: cited as not accepting
            auto& fk = fkeys[lit_key[it.first - LIT0]];
            int q = nb(fk.p, fk.d);
            g[fk.p] = flb_code(fk.p);
            g[q] = it.second == BIT(1) && !single(dom[q]) ? ".." : flb_code(q);   // an absent link's open end: not accepting
        }
        fprintf(flb_dump, "#\nDEEP flb L%d node %d items %zu\n", kind, bad, out.size());
        for (int y = 0; y < H; y++) { for (int xx = 0; xx < W; xx++) fputs(g[y * W + xx].c_str(), flb_dump); fputc('\n', flb_dump); }
    }
    return true;
}
static void flb_reason() {                             // after a failed lcg_prop: an FLB reason if it is shorter
    if (!R_ON || NY || storage_on) return;
    flb_calls++;
    static Pairs r;
    int mode = fegetround();
    fesetround(FE_DOWNWARD);
    bool hit = flb_find(r);
    fesetround(mode);
    if (!hit) return;
    flb_hits++;
    if (!CR_dec && r.size() >= CRp.size()) return;
    flb_used++; flb_items_sum += r.size(); flb_lcg_sum += CR_dec ? 0 : CRp.size();
    CRp = r; CR_dec = false;
}

// LP over the flow-bound model: the enforced rows on x' = x - lo >= 0, plus x' <= hi - lo as rows. An exactly
// verified Farkas certificate of that system gives the conflict reason (see below).
long long lcglp_calls = 0, lcglp_prunes = 0, lcglp_warm = 0;
static bool lcg_lp() {
    lcglp_calls++;
    int NV = fkeys.size() * NC;
    lp_work += 4.0 * (frows.size() + NV);
    if ((int)lcg_x.size() == NV) {                                      // warm: the last point still fits, nothing to prune
        const double tol = 1e-9 * D;
        bool ok = true;
        for (int j = 0; j < NV && ok; j++) ok = lcg_x[j] >= lo_rel(j) - tol && lcg_x[j] <= hi_rel(j) + tol;
        for (int i = 0; i < (int)frows.size() && ok; i++) {
            auto& r = frows[i];
            bool en = true;
            for (auto& e : r.enf) if (dom[e.first] & ~e.second) en = false;
            if (!en) continue;
            double lhs = 0;
            for (auto& t : r.a) lhs += t.second * lcg_x[t.first];
            ok = r.eq ? fabs(lhs - r.b) <= tol : lhs <= r.b + tol;
        }
        if (ok) { lcglp_warm++; return true; }
    }
    // The LP is built on x' = x - lo over the enforced rows, then presolved: a 2-term equality with unit coefficients
    // x_p + s x_q = c (s = +-1) removes x_p = c - s x_q from every other row when x_p >= 0 then holds by itself (the
    // bounds of x_p move to x_q), repeatedly. Each LP row keeps its combination of the enforced rows (org), so a Farkas
    // certificate of the reduced LP maps back to the enforced rows and is verified exactly on those, as before.
    struct PRow { vector<pair<int, int>> a; long long b; int src; bool eq; vector<pair<int, long long>> org; };
    static vector<PRow> pre;
    static vector<int> col, newc;
    static vector<LPRow> rows;                                          // reused with their capacity
    static vector<vector<pair<int, long long>>*> rorg;                  // per LP row: its enforced-row combination
    static vector<long long> ub;
    static vector<vector<int>> crow;
    static vector<array<long long, 4>> subst;                           // (p, q, c, s): x_p = c - s x_q
    static vector<double> val, y, xv;
    static vector<char> flip, alive, calive;
    const long long INF = LLONG_MAX;
    col.assign(NV, -1);
    int n = 0, np = 0;
    for (int j = 0; j < NV; j++) if (hi_rel(j) > lo_rel(j)) col[j] = n++;
    for (int i = 0; i < (int)frows.size(); i++) {
        auto& r = frows[i];
        bool en = true;
        for (auto& e : r.enf) if (dom[e.first] & ~e.second) en = false;
        if (!en) continue;
        if (np == (int)pre.size()) pre.emplace_back();
        PRow& P = pre[np];
        P.a.clear(); P.org.assign(1, {i, 1}); P.b = r.b; P.src = i; P.eq = r.eq;
        for (auto& t : r.a) { P.b -= t.second * lo_rel(t.first); if (col[t.first] >= 0) P.a.push_back({col[t.first], t.second}); }
        if (P.a.empty()) continue;                                      // lcg_prop has checked it
        np++;
    }
    ub.assign(n, INF);
    for (int j = 0; j < NV; j++) if (col[j] >= 0 && hi_rel(j) < D) ub[col[j]] = hi_rel(j) - lo_rel(j);
    crow.resize(max((int)crow.size(), n));
    for (int j = 0; j < n; j++) crow[j].clear();
    for (int i = 0; i < np; i++) for (auto& t : pre[i].a) crow[t.first].push_back(i);
    alive.assign(np, 1); calive.assign(n, 1); subst.clear();
    vector<int> work;
    for (int i = np - 1; i >= 0; i--) if (pre[i].eq && pre[i].a.size() == 2) work.push_back(i);
    while (!work.empty()) {
        int e = work.back(); work.pop_back();
        PRow& E = pre[e];
        if (!alive[e] || E.a.size() != 2 || abs(E.a[0].second) != 1 || abs(E.a[1].second) != 1) continue;
        int pick = -1;                                                  // which term to remove
        for (int w = 0; w < 2 && pick < 0; w++) {
            int a1 = E.a[w].second, s = a1 * E.a[1 - w].second, p = E.a[w].first;
            long long c = a1 * E.b;
            if (s < 0 ? c >= 0 : c >= 0 && (ub[p] == INF || c <= ub[p])) pick = w;   // no new lower bound on x_q: s < 0,
            // x_p = c + x_q >= 0; s > 0, x_q <= c (the new ub[q]) keeps x_p >= 0 and c <= ub[p] keeps x_p <= ub[p]
        }
        if (pick < 0) continue;
        int p = E.a[pick].first, q = E.a[1 - pick].first, a1 = E.a[pick].second, s = a1 * E.a[1 - pick].second;
        long long c = a1 * E.b;
        if (s < 0) { if (ub[p] != INF) ub[q] = min(ub[q], ub[p] - c); }  // x_q = x_p - c
        else ub[q] = min(ub[q], c);                                     // x_q = c - x_p <= c
        subst.push_back({p, q, c, s});
        alive[e] = 0; calive[p] = 0;
        for (int r : crow[p]) {
            if (r == e || !alive[r]) continue;
            PRow& R = pre[r];
            int k = 0, kq = -1;
            for (int t = 0; t < (int)R.a.size(); t++) if (R.a[t].first == p) k = R.a[t].second;
            if (!k) continue;
            for (int t = 0; t < (int)R.a.size(); t++) if (R.a[t].first == p) { R.a[t] = R.a.back(); R.a.pop_back(); break; }
            for (int t = 0; t < (int)R.a.size(); t++) if (R.a[t].first == q) kq = t;
            if (kq < 0) { R.a.push_back({q, -k * s}); crow[q].push_back(r); }
            else if ((R.a[kq].second -= k * s) == 0) { R.a[kq] = R.a.back(); R.a.pop_back(); }
            R.b -= k * c;
            for (auto& o : E.org) R.org.push_back({o.first, -k * a1 * o.second});
            if (R.org.size() > 64) {                                    // merge repeated frows (long chains)
                sort(R.org.begin(), R.org.end());
                size_t u = 0;
                for (auto& o : R.org) { if (u && R.org[u - 1].first == o.first) R.org[u - 1].second += o.second; else R.org[u++] = o; }
                R.org.resize(u);
                R.org.erase(remove_if(R.org.begin(), R.org.end(), [](const pair<int, long long>& o) { return o.second == 0; }), R.org.end());
            }
            if (R.eq && R.a.size() == 2) work.push_back(r);
        }
    }
    newc.assign(n, -1);
    int nc = 0;
    for (int j = 0; j < n; j++) if (calive[j]) newc[j] = nc++;
    int m = 0, ns = nc;
    rorg.clear();
    auto newrow = [&](long long b) -> LPRow& { if (m == (int)rows.size()) rows.emplace_back(); auto& L = rows[m++]; L.a.clear(); L.b = b; return L; };
    for (int i = 0; i < np; i++) {
        if (!alive[i]) continue;
        PRow& P = pre[i];
        if (P.a.empty() && (P.eq ? P.b == 0 : P.b >= 0)) continue;
        LPRow& L = newrow(P.b);
        for (auto& t : P.a) L.a.push_back({newc[t.first], t.second});
        if (!P.eq) L.a.push_back({ns++, 1});
        rorg.push_back(&P.org);
    }
    for (int j = 0; j < n; j++)
        if (calive[j] && ub[j] != INF) { LPRow& L = newrow(ub[j]); L.a = {{newc[j], 1}, {ns++, 1}}; rorg.push_back(nullptr); }
    rows.resize(m);
    if (m == 0 || (long long)m * (ns + m) > 4000000) return true;
    flip.resize(m);
    for (int i = 0; i < m; i++) flip[i] = rows[i].b < 0;               // phase1 flips these rows in place
    int st = phase1(rows, ns, val, y);
    if (st < 0) return true;
    if (st == 1) {                                                      // keep the point for the value order
        static const int kofs[4] = {0, 8, 12, 4};                     // lp_check's key layout: link, entry, exit, channel
        xv.assign(n, 0.0);
        for (int j = 0; j < n; j++) if (calive[j]) xv[j] = val[newc[j]];
        for (int k = (int)subst.size() - 1; k >= 0; k--) xv[subst[k][0]] = subst[k][2] - subst[k][3] * xv[subst[k][1]];
        auto& ls = lastsols[0];
        ls.assign(16 * N * NC, 0.0);
        lcg_x.assign(NV, 0.0);
        for (int j = 0; j < NV; j++) {
            auto& k = fkeys[j / NC];
            lcg_x[j] = lo_rel(j) + (col[j] >= 0 ? max(0.0, xv[col[j]]) : 0.0);
            ls[kofs[k.kind] * N + k.p * 4 + k.d + (j % NC) * 16 * N] = lcg_x[j];
        }
        return true;
    }
    static const long long Ls[] = {1, 2, 3, 4, 6, 8, 12, 24, 60, 120, 360, 720, 2520, 5040, 27720};
    for (long long Lm : Ls) {
        vector<long long> z(m);
        bool okz = true;
        for (int i = 0; i < m; i++) { double v = y[i] * Lm; if (fabs(v) > 1e15) { okz = false; break; } z[i] = llround(v); }
        if (!okz) continue;
        vector<i128> cs(ns, 0);
        i128 bz = 0;
        for (int i = 0; i < m; i++) {
            if (!z[i]) continue;
            bz += (i128)z[i] * rows[i].b;
            for (auto& t : rows[i].a) cs[t.first] += (i128)z[i] * t.second;
        }
        if (bz <= 0) continue;
        bool good = true;
        for (int j = 0; j < ns && good; j++) if (cs[j] > 0) good = false;
        if (!good) continue;
        // the rows' part alone, w_i = z_i * flip_i (w_i <= 0 on a <= row), mapped back to the enforced rows through each
        // LP row's combination, reads sum_j c_j x_j >= B; it is infeasible when its maximum over the box is below B, so
        // the reason is the enforcement items of the rows with a nonzero weight and only the bounds that maximum uses
        // (hi where c_j > 0, lo where c_j < 0)
        static vector<i128> wf;
        wf.assign(frows.size(), 0);
        for (int i = 0; i < m; i++) {
            if (!z[i] || !rorg[i]) continue;
            i128 w = flip[i] ? -(i128)z[i] : (i128)z[i];
            for (auto& o : *rorg[i]) wf[o.first] += w * o.second;
        }
        vector<i128> c(NV, 0);
        i128 B = 0, U = 0;
        Pairs why;
        bool signs = true;
        for (int f = 0; f < (int)frows.size() && signs; f++) {
            if (!wf[f]) continue;
            auto& r = frows[f];
            if (!r.eq && wf[f] > 0) { signs = false; break; }           // a <= row may only enter with weight <= 0
            B += wf[f] * r.b;
            for (auto& t : r.a) c[t.first] += wf[f] * t.second;
            for (auto& e : r.enf) why.push_back({e.first, ALL & ~e.second});
        }
        if (!signs) continue;
        for (int j = 0; j < NV; j++) U += c[j] * (c[j] > 0 ? hi_rel(j) : lo_rel(j));
        if (U >= B) continue;                                           // the box rows' share does not fit this form
        for (int j = 0; j < NV; j++) {
            if (c[j] > 0 && hi_rel(j) < D) why.push_back(hi_item(j));
            if (c[j] < 0 && lo_rel(j) > 0) why.push_back({aenc(j, 1), (Mask)lo_rel(j)});
        }
        lcglp_prunes++;
        CR_dec = false; CRp = why;
        return false;
    }
    return true;
}

// ------------------------------------------------------------------ propagation fixpoint
// Supports depend on the neighbours and on the cells up to REACH along each line (hops), so only cells near a change
// since lf_qhead are checked again.
int lf_step = 0;   // the local_fix step that ran last (FAIL0SPLIT): 0 support, 1 unit, 2 count, 3 c1, 4 sat, 5 outsplit, 6 nogood, 7 minsplit, 8 minbranch
static bool local_fix() {
    static vector<char> mark;
    static vector<int> todo;
    mark.resize(N);
    auto add = [&](int q) { if (q >= 0 && !mark[q]) { mark[q] = 1; todo.push_back(q); } };
    bool changed = true;
    while (changed) {
        changed = false;
        todo.clear();
        if (lf_all) { for (int p = 0; p < N; p++) add(p); lf_all = false; lf_qhead = trail.size(); }
        for (; lf_qhead < trail.size(); lf_qhead++) {
            int q = trail[lf_qhead].first;
            if (q >= YC0 && q < LIT0) for (int r : ywatch[q - YC0]) add(r);
            if (q < 0 || q >= N) continue;
            for (int d = 0; d < 4; d++) for (int n = 1; n <= REACH; n++) { int r = nbn(q, d, n); if (r < 0) break; add(r); }
        }
        for (int p : todo) mark[p] = 0;
        prop_work += todo.size();
        lf_step = 0;
        for (int p : todo) {
            Mask m = dom[p], nm = 0;
            for (Mask r = m; r; r &= r - 1) {
                int v = __builtin_ctz(r);
                if (supported(p, v)) nm |= BIT(v);
            }
            if (nm == m) continue;
            if (!R_ON) { if (!setdom(p, nm, changed)) return false; continue; }
            for (Mask r = m & ~nm; r; r &= r - 1) {       // one removal per value, each with its own reason
                int v = __builtin_ctz(r);
                static Pairs why;
                why.clear();
                explain_unsupported(p, v, why);
                if (!setdom(p, dom[p] & ~BIT(v), changed, &why)) return false;
            }
        }
        lf_step = 1; if (!unit_rules(changed)) return false;
        lf_step = 2; if (NY && !count_rules(changed)) return false;
        lf_step = 3; if (!c1lines.empty() && !c1_rules(changed)) return false;
        lf_step = 7; if (min_split && !minsplit_rules(changed)) return false;
        lf_step = 8; if (min_branch && !minbranch_rules(changed)) return false;
        bool sr = use_sat && !(lcg_on && lcg_lean) && !NY;   // (the checks without reasons know no machines)
        lf_step = 4; if (sr && !sat_rules(changed)) return false;
        lf_step = 5; if (sr && !outsplit_rules(changed)) return false;
        lf_step = 6; if (!nogoods.empty() && !ng_off && !nogood_prop(changed)) return false;
    }
    return true;
}
static bool propagate_();
static bool propagate() {
    in_prop = true;
    bool ok = propagate_();
    if (wit_ready && !wit_assume) {                    // --witness: a fail while every domain still holds the witness
        int r = chk_rule();
        bool ag = wit_agrees();                        // the end on a state holding the witness
        if (ok && ag) wit_props++;
        if (!ok && ag) { wit_onbad[r]++; wit_fail("fails_on_witness", r, CR_dec ? Pairs() : CRp, -1, 0); }
    }
    in_prop = false;
    return ok;
}

static int chk_rule() { return !in_prop ? 16 : fail_code == 0 ? lf_step : 8 + fail_code; }
static bool propagate_() {
    fail_code = 0;
    while (true) {
        if (!local_fix()) return false;
        bool ch2 = false, due = reach_all;                              // reach reads tiles only: skip it when none changed
        for (size_t t = reach_qhead; t < trail.size() && !due; t++) due = trail[t].first >= 0 && trail[t].first < LIT0;   // tiles, Y
        reach_all = false; reach_qhead = trail.size();
        fail_code = 1;
        if (due && !reach(ch2)) return false;
        fail_code = 0;
        if (ch2) continue;
        if (lcg_on) {
            bool chb = false;
            fail_code = 7;
            if (!lcg_prop(chb)) { if (flb_on) flb_reason(); return false; }
            fail_code = 0;
            if (chb) continue;
        } else if (use_bounds && !NY) {
            bool chb = false;
            fail_code = 6;
            if (!lp_check(lp_maxvars, 1, &chb)) return false;
            fail_code = 0;
            if (chb) continue;
        }
        break;
    }
    if (!(lcg_on && lcg_lean) && !NY) {
        fail_code = 2;
        if (!flow_lb()) return false;
        fail_code = 3;
        if (use_sat && !flow_ub()) return false;
        fail_code = 4;
        if (!flow_relax()) return false;
    }
    fail_code = 5;
    int lpk = R_ON ? cdcl_lpevery : lp_every;     // CDCL: the LP only every k levels (cheap nodes, learning does the rest)
    bool run = lp_gapmax > 0 ? ++lp_tick >= lp_gap : lpk <= 1 || path_depth() % lpk == 0;
    double cap = lp_share + lp_k * leaf_rate;
    if (lcg_on && cap < 1 && lp_work / 6 > cap * (lp_work / 6 + prop_work)) run = false;
    if (use_lp && run && (lcg_on || !NY)) {                          // adaptive: AIMD on the gap between LP calls (prune: halve, else +1)
        lp_tick = 0;
        bool ok = true;
        if (lcg_on) ok = lcg_lp();
        else if (lp_split && NC > 1) {
            for (int c = 0; c < NC && ok; c++) { lp_only = c; ok = lp_check(lp_maxvars); lp_only = -1; }
        } else ok = lp_check(lp_maxvars);
        lp_gap = ok ? min(lp_gapmax, lp_gap + 1) : max(1, lp_gap / 2);
        if (!ok) return false;
    }
    fail_code = 0;
    return true;
}

// ------------------------------------------------------------------ exact leaf check (check.py semantics)
static bool wit_build();
// returns 1 ok, 0 fail, -1 uncertain (overflow)
// Machines (as tests/common.machine_check): the piece in front of a machine output gets make as a source, a piece's push
// into a machine input is one of its outputs (a splitter counts it in its share), and each machine must get exactly
// need from those pushes and from in ports on its input sides, one kind per push.
static int mach_side_at(int y, int q, int d) {                          // y's input at q taking items moving d, or -1
    for (int i = 0; i < (int)places[y].ins.size(); i++) if (places[y].ins[i].first == q && OPP(places[y].ins[i].second) == d) return i;
    return -1;
}
static int leaf_check() {
    vector<int> ym(N, -1);                                              // the placement holding at a tile, or -1
    for (int y = 0; y < NY; y++) if (dom[YC0 + y] == BIT(1)) for (int t : places[y].tiles) ym[t] = y;
    vector<int> idx(N, -1), cells;
    for (int p = 0; p < N; p++) if (dom[p] != BIT_E) { idx[p] = cells.size(); cells.push_back(p); }
    int n = cells.size();
    // outs per tile: link targets (tile index) and sinks (port dirs)
    vector<vector<int>> to(n);
    vector<vector<int>> sinks(n), feeds(n);
    for (int i = 0; i < n; i++) {
        int p = cells[i], v = only(dom[p]), k = KIND(v), o = DIRV(v);
        if (k == KI) {
            for (int s = 1; s <= REACH; s++) {
                int q = nbn(p, o, s);
                if (q < 0) break;
                if (dom[q] == BIT(VAL(KO, o))) { to[i].push_back(idx[q]); break; }
            }
            continue;
        }
        int ds[3]; int nd = push_dirs(v, ds);
        for (int j = 0; j < nd; j++) {
            int d = ds[j], q = nb(p, d);
            if (q < 0) { if (portKind[p][d] == 2) sinks[i].push_back(d); continue; }
            if (dom[q] & ACC[d]) to[i].push_back(idx[q]);
            else if (ym[q] >= 0 && mach_side_at(ym[q], q, d) >= 0) feeds[i].push_back(ym[q]);
        }
    }
    vector<int> nout(n);
    for (int i = 0; i < n; i++) nout[i] = to[i].size() + sinks[i].size() + feeds[i].size();
    vector<vector<long long>> msrc(N);
    vector<pair<int, int>> mfeed;                                       // machine output straight into machine input
    for (int y = 0; y < NY; y++) {
        if (dom[YC0 + y] != BIT(1)) continue;
        auto& pl = places[y];
        auto& mt = mtypes[pl.type];
        int q = nb(pl.ot, pl.od);
        bool any = false;
        for (int c = 0; c < NC; c++) any |= mt.make[c] > 0;
        if (q < 0) { if (portKind[pl.ot][pl.od] != 2) { if (any) return 0; } continue; }   // (port wants make: setup)
        if (ym[q] >= 0 && mach_side_at(ym[q], q, pl.od) >= 0) { mfeed.push_back({y, ym[q]}); continue; }   // into a machine
        if (!(dom[q] & ACC[pl.od])) { if (any) return 0; continue; }   // output not taken
        msrc[q].resize(NC, 0);
        for (int c = 0; c < NC; c++) msrc[q][c] += mt.make[c];
    }
    for (auto& pt : ins)                                                // every in port is accepted
        if (dom[pt.cell] == BIT_E && (ym[pt.cell] < 0 || mach_side_at(ym[pt.cell], pt.cell, OPP(pt.d)) < 0)) return 0;
    for (auto& pt : outs)                                               // every out port is pushed
        if (dom[pt.cell] == BIT_E && (ym[pt.cell] < 0 || places[ym[pt.cell]].ot != pt.cell || places[ym[pt.cell]].od != pt.d)) return 0;
    // exact solve (also decides singular cases exactly)
    qctx.overflow = false;
    vector<vector<Q>> A(n, vector<Q>(n + NC));
    for (int i = 0; i < n; i++) {
        A[i][i] = Q(1);
        int p = cells[i];
        for (int c = 0; c < NC; c++) A[i][n + c] = Q((long long)llround(srcv[p][c]) + (msrc[p].empty() ? 0 : msrc[p][c]));
    }
    for (int i = 0; i < n; i++) {
        int k = KIND(only(dom[cells[i]]));
        Q sh = nout[i] == 0 ? Q(0) : (k == KS ? Q((i128)1, (i128)nout[i]) : Q(1));
        for (int q : to[i]) A[q][i] = subq(A[q][i], sh);
    }
    for (int c = 0; c < n; c++) {
        int piv = -1;
        for (int r = c; r < n; r++) if (!A[r][c].zero()) { piv = r; break; }
        if (piv < 0) return qctx.overflow ? -1 : 0;     // singular: no steady state
        swap(A[c], A[piv]);
        Q inv = divq(Q(1), A[c][c]);
        for (int k2 = c; k2 < n + NC; k2++) A[c][k2] = mulq(A[c][k2], inv);
        for (int r = 0; r < n; r++) {
            if (r == c || A[r][c].zero()) continue;
            Q f = A[r][c];
            for (int k2 = c; k2 < n + NC; k2++) if (!A[c][k2].zero()) A[r][k2] = subq(A[r][k2], mulq(f, A[c][k2]));
        }
        if (qctx.overflow) return -1;
    }
    Q Dq((long long)D);
    for (int i = 0; i < n; i++) {
        Q tot(0);
        for (int c = 0; c < NC; c++) tot = addq(tot, A[i][n + c]);
        if (cmpq(tot, Dq) > 0) return qctx.overflow ? -1 : 0;
        if (tot.n <= 0) return qctx.overflow ? -1 : 0;                        // idle
        if (nout[i] == 0) return qctx.overflow ? -1 : 0;                      // stuck
        int p = cells[i];
        int k = KIND(only(dom[p]));
        Q sh = k == KS ? Q((i128)1, (i128)nout[i]) : Q(1);
        for (int d : sinks[i])
            for (auto& op : outs) if (op.cell == p && op.d == d)
                for (int c = 0; c < NC; c++)
                    if (cmpq(mulq(A[i][n + c], sh), Q((long long)op.vec[c])) != 0) return qctx.overflow ? -1 : 0;
    }
    vector<vector<Q>> got(NY);
    for (int i = 0; i < n; i++) {
        if (feeds[i].empty()) continue;
        Q sh = KIND(only(dom[cells[i]])) == KS ? Q((i128)1, (i128)nout[i]) : Q(1);
        int kinds = 0;
        for (int c = 0; c < NC; c++) kinds += !A[i][n + c].zero();
        if (kinds > 1) return qctx.overflow ? -1 : 0;                    // mixed feed into a machine
        for (int y : feeds[i]) {
            got[y].resize(NC, Q(0));
            for (int c = 0; c < NC; c++) got[y][c] = addq(got[y][c], mulq(A[i][n + c], sh));
        }
    }
    for (auto& mf : mfeed) {
        auto& mk = mtypes[places[mf.first].type].make;
        int kinds = 0;
        for (int c = 0; c < NC; c++) kinds += mk[c] > 0;
        if (kinds > 1) return 0;                                        // mixed feed into a machine
        got[mf.second].resize(NC, Q(0));
        for (int c = 0; c < NC; c++) got[mf.second][c] = addq(got[mf.second][c], Q((long long)mk[c]));
    }
    for (int y = 0; y < NY; y++) {
        if (dom[YC0 + y] != BIT(1)) continue;
        got[y].resize(NC, Q(0));
        for (auto& in : places[y].ins)
            if (nb(in.first, in.second) < 0 && portKind[in.first][in.second] == 1)
                for (int c = 0; c < NC; c++) got[y][c] = addq(got[y][c], Q((long long)portVec[in.first][in.second][c]));
        for (int c = 0; c < NC; c++)
            if (cmpq(got[y][c], Q((long long)mtypes[places[y].type].need[c])) != 0) return qctx.overflow ? -1 : 0;
    }
    if (qctx.overflow) return -1;
    if (!leaf_prem.empty() || wit_cap) {            // --premises / --witness: link and flow items, read on the finished grid
        auto tile_is = [&](int p, int kind, int d) { return p >= 0 && dom[p] == BIT(VAL(kind, d)); };
        auto exit_of = [&](int r, int d) { for (int s = 1; s <= REACH; s++) { int q = nbn(r, d, s); if (q < 0) return -1; if (tile_is(q, KO, d)) return s; } return -1; };
        auto flow = [&](const LeafPrem& L, int c) -> Q {          // the key's exact flow of commodity c, in D units
            int p = L.p, d = L.d;
            if (L.kind == 0) {
                int q = nb(p, d), i = idx[p];
                if (i < 0 || q < 0 || !(dom[p] & PUSH[d]) || !(dom[q] & ACC[d])) return Q(0);
                return KIND(only(dom[p])) == KS ? mulq(A[i][n + c], Q((i128)1, (i128)nout[i])) : A[i][n + c];
            }
            if (L.kind == 1) return tile_is(p, KI, d) ? A[idx[p]][n + c] : Q(0);
            if (L.kind == 2) return tile_is(p, KO, d) ? A[idx[p]][n + c] : Q(0);
            Q t(0);                                                 // channel p -> p+d: an I d at p - k d whose exit is past p
            for (int k = 0; k < REACH; k++) { int r = nbn(p, OPP(d), k); if (r < 0) break; if (tile_is(r, KI, d) && exit_of(r, d) > k) t = addq(t, A[idx[r]][n + c]); }
            return t;
        };
        auto present = [&](int kind, int p, int d) {        // a link literal by lit_prop's definition
            if (kind == 0) { int q = nb(p, d); return q >= 0 && (dom[p] & PUSH[d]) && (dom[q] & ACC[d]); }
            for (int a = 0; a < REACH; a++) {                   // channel: an I d at p - a d, an O d at p + b d, a + b <= REACH
                int r = nbn(p, OPP(d), a);
                if (r < 0) break;
                if (!tile_is(r, KI, d)) continue;
                for (int b = 1; a + b <= REACH; b++) { int q = nbn(p, d, b); if (q < 0) break; if (tile_is(q, KO, d)) return true; }
            }
            return false;
        };
        if (wit_cap) {                                          // --witness: every key's literal and exact flows
            wit_flow.assign(fkeys.size() * NC, Q(0));
            for (size_t k = 0; k < fkeys.size(); k++) {
                auto& fk = fkeys[k];
                for (int c = 0; c < NC; c++) wit_flow[k * NC + c] = flow({fk.kind, fk.p, fk.d, c, 0, 0, 0}, c);
                if (key_lit[k] >= 0 && key_lit[k] < (int)wit.size()) wit[key_lit[k]] = present(fk.kind, fk.p, fk.d);
            }
        }
        for (auto& L : leaf_prem) {
            if (L.c < 0) {                                          // link literal: lacks mask (bit 0 absent, bit 1 present)
                if (L.mask & BIT(present(L.kind, L.p, L.d))) return 0;
            } else {                                                // bound atom: side 0 flow <= b, side 1 flow >= b
                int cmp = cmpq(flow(L, L.c), Q((long long)L.b));
                if (L.side == 0 ? cmp > 0 : cmp < 0) return 0;
            }
        }
        if (qctx.overflow) return -1;
    }
    return 1;
}

// ------------------------------------------------------------------ search
int branch_mode = 1, wmode = 0;
// --grow G (RESEARCH 18.A.2 SF-2, CDCL decisions only; 0 = off, the default): decide first among the open tiles on the
// growth front, by the same activity order, else as usual. 1: fed by an input port or a set piece pushing into the
// tile; 2: next to an output port or a set piece that accepts from the tile (grows back from the outputs); 3: 1 and 2
// on alternate restarts. Branching only: no propagation or learning changes. (--branch is the DFS rule.)
int grow_mode = 0;
bool rnd_on = false;
std::mt19937 rng(12345);
double wdeg[MAXN];
static int choose(int& bestv_order_dir) {                          // DFS branching (CDCL uses VSIDS, see cdcl_solve)
    int best = -1, bestscore = 1 << 30;
    bestv_order_dir = -1;
    for (int p = 0; p < N; p++) {
        if (single(dom[p])) continue;
        int fed = -1;
        for (int e = 0; e < 4 && fed < 0; e++) {
            int r = nb(p, OPP(e));
            if (r < 0) { if (portKind[p][OPP(e)] == 1) fed = e; continue; }
            if (single(dom[r]) && dom[r] != BIT_E && (dom[r] & PUSH[e])) fed = e;
        }
        int score;
        if (branch_mode == 0) score = popc(dom[p]) + (fed >= 0 ? 0 : 100) + ((dom[p] & BIT_E) ? 20 : 0);
        else if (branch_mode == 1) score = (int)(1000.0 * popc(dom[p]) / (1.0 + wdeg[p])) * 64 + (rnd_on ? (int)(rng() & 63) : 0);
        else score = popc(dom[p]);
        if (score < bestscore) { bestscore = score; best = p; bestv_order_dir = fed; }
    }
    return best;
}
int vorder = 3;
static vector<int> value_order(int p, int fed) {
    vector<int> order;
    Mask m = dom[p];
    auto add = [&](int v) { if ((m & BIT(v)) && find(order.begin(), order.end(), v) == order.end()) order.push_back(v); };
    if (vorder == 1) {
        if (fed >= 0) { add(VAL(KS, fed)); add(VAL(KB, fed)); }
        for (int o = 0; o < 4; o++) add(VAL(KS, o));
        for (int o = 0; o < 4; o++) add(VAL(KB, o));
    } else if (vorder == 3 && (lastsols[0].size() || lastsols[1].size())) {
        // LP-guided: prefer the piece whose links agree with the last LP flow through this tile
        auto fl = [&](int key) { return lp_flow(key); };
        double out[4], in[4], tot = 0, ent[4], ex[4];
        for (int e = 0; e < 4; e++) {
            out[e] = fl(p * 4 + e);
            int r = nb(p, OPP(e));
            in[e] = r >= 0 ? fl(r * 4 + e) : 0;
            ent[e] = fl(8 * N + p * 4 + e);
            ex[e] = fl(12 * N + p * 4 + e);
            tot += out[e] + in[e] + ent[e] + ex[e];
        }
        vector<pair<double, int>> sc;
        for (Mask r = m; r; r &= r - 1) {
            int v = __builtin_ctz(r);
            double score;
            if (v == 0) score = -tot;
            else {
                int k = KIND(v), o = DIRV(v);
                double good = 0, bad = 0;
                for (int e = 0; e < 4; e++) {
                    bool pushes = (PUSH[e] & BIT(v)) != 0, acc = (ACC[e] & BIT(v)) != 0;
                    (pushes ? good : bad) += out[e];
                    (acc ? good : bad) += in[e];
                    ((k == KI && e == o) ? good : bad) += ent[e];
                    ((k == KO && e == o) ? good : bad) += ex[e];
                }
                score = good - 2 * bad;
            }
            sc.push_back({-score, v});
        }
        sort(sc.begin(), sc.end());
        for (auto& t : sc) order.push_back(t.second);
        return order;
    } else if (vorder == 2) {
        vector<int> vs;
        for (Mask r = m; r; r &= r - 1) vs.push_back(__builtin_ctz(r));
        shuffle(vs.begin(), vs.end(), rng);
        return vs;
    } else if (fed >= 0) {
        add(VAL(KB, fed)); add(VAL(KB, (fed + 1) & 3)); add(VAL(KB, (fed + 3) & 3));
        add(VAL(KS, fed)); add(VAL(KI, fed));
    } else add(0);
    for (int k = 0; k < (storage_on ? 5 : 4); k++) for (int o = 0; o < 4; o++) add(VAL(k, o));
    add(0);
    return order;
}

bool found = false;
// ---- restarts with nld-nogoods (Lecoutre et al.): when a restart cuts the search, every refuted value x_i != v_i on the
// current branch means the subtree {positive decisions before i, x_i = v_i} was searched completely without success;
// that set is stored as a nogood (it can never hold again). Sound for INFEASIBLE, and complete because restart limits grow.
struct Lit { int p, v; bool pos; };
vector<Lit> path;
static size_t path_depth() { return R_ON ? curlvl : path.size(); }
vector<vector<pair<int, Mask>>> nogoods;
bool use_restarts = false, restart_now = false;
long long restart_limit = 0, fails_at_restart = 0, n_restarts = 0, base_fails = 100;
static long long luby(long long i) {
    long long k = 1;
    while ((1LL << k) - 1 < i + 1) k++;
    while (true) {
        if (i + 1 == (1LL << k) - 1) return 1LL << (k - 1);
        if (i + 1 >= (1LL << (k - 1))) { i -= (1LL << (k - 1)) - 1; k = 1; while ((1LL << k) - 1 < i + 1) k++; }
        else k--;
    }
}
static void record_nogoods() {
    vector<pair<int, Mask>> pos;
    for (auto& l : path) {
        if (l.pos) { pos.push_back({l.p, BIT(l.v)}); continue; }
        vector<pair<int, Mask>> ng = pos;
        ng.push_back({l.p, BIT(l.v)});
        nogoods.push_back(ng);
    }
}
static void note_fail() {
    fails++;
    if (use_restarts && !restart_now && fails - fails_at_restart > restart_limit) {
        restart_now = true;
        record_nogoods();
    }
}
// Item states: 1 holds, 0 cannot hold, 2 open. Cell item (p, M): x_p in M. Bound item: see aenc.
static inline int item_state(const pair<int, Mask>& it) {
    if (it.first >= 0) { Mask m = dom[it.first]; return !(m & it.second) ? 0 : (m & ~it.second) ? 2 : 1; }
    int j = (-1 - it.first) >> 1, side = (-1 - it.first) & 1;
    long long b = it.second;
    if (side == 0) return fb[0][j] <= b ? 1 : fb[1][j] > b ? 0 : 2;
    return fb[1][j] >= b ? 1 : fb[0][j] < b ? 0 : 2;
}
// As a reason: a holding cell item says "the values outside M were removed"; a bound item is its own reason.
static inline pair<int, Mask> item_reason(const pair<int, Mask>& it) { return it.first >= 0 ? make_pair(it.first, ALL & ~it.second) : it; }
// Two watched items per nogood, on items that do not hold (or, failing that, hold since the latest level). A watch
// entry keeps a copy of its item and sits under one value: a cell item (p, M) under a value outside M that is still in
// dom[p] (while it is there the item cannot hold), or, if there is none, under the outside value removed last (any
// backtrack that reopens the item restores that value first); a bound item under its variable. So a nogood is looked
// at only when its watched value is removed or its watched bound tightens. Keys: p * NVAL + v, or NT * NVAL + 2j + side.
struct NWatch { int i; pair<int, Mask> it, blk; };    // blk: another item of the nogood; if it is false, skip
vector<vector<NWatch>> ng_watch;
size_t ng_watched = 0;
static inline int item_key(const pair<int, Mask>& it) { return it.first >= 0 ? it.first : NT + ((-1 - it.first) >> 1); }
static int wkey(const pair<int, Mask>& it) {
    if (it.first < 0) return NT * NVAL + (-1 - it.first);
    int p = it.first, best = 0, bp = -2;
    if (Mask r = dom[p] & ~it.second) return p * NVAL + __builtin_ctz(r);
    for (Mask r = ALL & ~it.second; r; r &= r - 1) {
        int v = __builtin_ctz(r);
        if (ev_pos[p * NVAL + v] > bp) { bp = ev_pos[p * NVAL + v]; best = v; }
    }
    return p * NVAL + best;
}
static int hold_level(const pair<int, Mask>& it) {
    if (it.first >= 0) {
        int l = 0;
        for (Mask r = ALL & ~it.second; r; r &= r - 1) l = max(l, ev_lvl[it.first * NVAL + __builtin_ctz(r)]);
        return l;
    }
    int j = (-1 - it.first) >> 1, side = (-1 - it.first) & 1;
    for (int i : fhist[side][j]) if (side == 0 ? bevs[i].val <= (long long)it.second : bevs[i].val >= (long long)it.second) return bevs[i].lvl;
    return 0;
}
// a nogood whose watches both hold (or its only item): conflict, unit or nothing; shared by attach and the queue
static bool ng_fire(const vector<pair<int, Mask>>& ng, int und, bool& changed);
static bool ng_check(const vector<pair<int, Mask>>& ng, bool& changed) {
    int und = -1, nund = 0;
    for (size_t i = 0; i < ng.size(); i++) {
        int st = item_state(ng[i]);
        if (st == 0) return true;
        if (st == 2) { nund++; und = i; if (nund > 1) return true; }
    }
    return ng_fire(ng, und, changed);
}
// every item but und holds (und = -1: all of them): conflict, or assert the negation of item und
static bool ng_fire(const vector<pair<int, Mask>>& ng, int und, bool& changed) {
    if (und >= 0 && ng[und].first < 0 && !DS) return true;            // bound atoms are asserted only with --dstrict
    static Pairs why;
    why.clear();
    if (R_ON) for (size_t i = 0; i < ng.size(); i++) if ((int)i != und) why.push_back(item_reason(ng[i]));
    if (und < 0) {
        if (R_ON) { CR_dec = false; CRp = why; }
        return false;
    }
    auto& l = ng[und];
    if (l.first < 0) {                                                  // NOT(hi_j <= b) is lo_j >= b+1, NOT(lo_j >= b) is hi_j <= b-1
        int j = (-1 - l.first) >> 1, side = (-1 - l.first) & 1;
        size_t tz = trail.size();
        bool ok = side == 0 ? setb(j, 1, (long long)l.second + 1, why) : setb(j, 0, (long long)l.second - 1, why);
        if (trail.size() != tz) changed = true;
        return ok;
    }
    return setdom(l.first, dom[l.first] & ~l.second, changed, R_ON ? &why : nullptr);
}
static void ng_attach(int i) {
    auto& ng = nogoods[i];
    auto rank = [&](const pair<int, Mask>& it) { return item_state(it) != 1 ? 1 << 30 : hold_level(it); };
    for (int w = 0; w < 2 && w < (int)ng.size(); w++) {
        int best = w;
        for (int k = w + 1; k < (int)ng.size(); k++) if (rank(ng[k]) > rank(ng[best])) best = k;
        swap(ng[w], ng[best]);
    }
    for (int w = 0; w < 2 && w < (int)ng.size(); w++) ng_watch[wkey(ng[w])].push_back({i, ng[w], ng[ng.size() > 1 ? 1 - w : 0]});
}
// erase the nogoods marked in drop and keep the other watches as they are (re-attaching mid-search could break the
// watch invariant); ng_lbd follows the same remap
static vector<int> ng_lbd;                             // per nogood: distinct decision levels when learned (0: keep)
long long conflicts = 0;
static vector<long long> ng_used;
// --cubeseq: per nogood, 1 if it was learned while a leaf's cube was set (its derivation touched a level-1 event, or it
// came from another path than conflict analysis); such nogoods are dropped when the leaf ends
static vector<char> ng_tag;
bool cs_on = false;                                      // --cubeseq (see analyze)
static void ng_erase(const vector<char>& drop) {
    vector<int> to(nogoods.size(), -1);
    size_t w = 0, watched = 0;
    ng_tag.resize(nogoods.size(), cs_on ? 1 : 0);        // nogoods from other paths than analysis: tagged under --cubeseq
    ng_lbd.resize(nogoods.size(), 0); ng_used.resize(nogoods.size(), 0);
    for (size_t i = 0; i < nogoods.size(); i++) {
        if (drop[i]) continue;
        if (i < ng_watched) watched++;
        if (w != i) { nogoods[w] = move(nogoods[i]); ng_lbd[w] = ng_lbd[i]; ng_used[w] = ng_used[i]; ng_tag[w] = ng_tag[i]; }
        to[i] = w++;
    }
    nogoods.resize(w); ng_lbd.resize(w); ng_used.resize(w); ng_tag.resize(w);
    for (auto& wl : ng_watch) {
        size_t k = 0;
        for (auto& e : wl) if (to[e.i] >= 0) wl[k++] = {to[e.i], e.it, e.blk};
        wl.resize(k);
    }
    ng_watched = watched;
}
// the watches under key: an entry whose item does not hold moves to its new key; a watched item that holds looks for
// a replacement, else the nogood is unit or conflicting. Blocker skip (as in MiniSat): if the entry's blocker item is
// false, the nogood is satisfied and the entry stays where it is. The wake runs in the propagate round of the level
// that removed the key value, so the blocker went false at that level or earlier, and any undo that makes it open
// again also restores the key value (whole levels; probing undoes only what its own probe did).
static bool ng_wake(int key, bool& changed) {
    auto& wl = ng_watch[key];
    for (size_t x = 0; x < wl.size();) {
        const auto& c = wl[x].it;
        Mask live = c.first >= 0 ? dom[c.first] & ~c.second : 0;      // outside values left: the item does not hold
        if (live || (c.first < 0 && item_state(c) != 1)) {             // open or false: keep it under a live key
            int nk = live ? c.first * NVAL + __builtin_ctz(live) : wkey(c);
            if (nk != key) { ng_watch[nk].push_back(wl[x]); wl[x] = wl.back(); wl.pop_back(); } else x++;
            continue;
        }
        if (item_state(wl[x].blk) == 0) { x++; continue; }             // blocker false: satisfied (see above)
        int i = wl[x].i;
        auto& ng = nogoods[i];
        int w = ng[0] == wl[x].it ? 0 : (ng.size() > 1 && ng[1] == wl[x].it) ? 1 : -1;   // items never change
        if (w < 0) { wl[x] = wl.back(); wl.pop_back(); continue; }   // stale
        if (item_state(ng[w]) != 1) { x++; continue; }
        int k = 2;
        while (k < (int)ng.size() && item_state(ng[k]) == 1) k++;
        if (k < (int)ng.size()) swap(ng[w], ng[k]);                     // move the watch to an item that does not hold
        int nk = wkey(ng[w]), o = ng.size() > 1 ? 1 - w : -1;
        NWatch e{i, ng[w], ng[o < 0 ? 0 : o]};
        if (nk != key) { ng_watch[nk].push_back(e); wl[x] = wl.back(); wl.pop_back(); }
        else wl[x++] = e;
        if (k < (int)ng.size()) continue;
        int so = o < 0 ? 1 : item_state(ng[o]);                         // items 2.. hold: the other watch decides
        if (so != 0 && (size_t)i < ng_used.size()) ng_used[i] = conflicts;
        if (so != 0 && !ng_fire(ng, so == 2 ? o : -1, changed)) return false;
    }
    return true;
}
static bool nogood_prop(bool& changed) {
    if (ng_rewatch || ng_watched > nogoods.size()) {
        ng_watch.assign(NT * NVAL + 2 * fb[0].size(), {});
        ng_watched = 0; ng_rewatch = false;
    }
    if (ng_watch.size() < NT * NVAL + 2 * fb[0].size()) ng_watch.resize(NT * NVAL + 2 * fb[0].size());
    for (; ng_watched < nogoods.size(); ng_watched++) {
        ng_attach(ng_watched);
        if (!ng_check(nogoods[ng_watched], changed)) return false;
    }
    while (ng_qhead < trail.size()) {
        size_t ti = ng_qhead++;
        int e = trail[ti].first;
        if (e < 0) {                                                    // a bound entry holds -1 - j and its side
            if (!ng_wake(NT * NVAL + 2 * (-1 - e) + trail[ti].second, changed)) return false;
            continue;
        }
        for (Mask r = trail[ti].second & ~dom[e]; r; r &= r - 1) {       // the values this entry removed
            int v = __builtin_ctz(r);
            if (ev_pos[e * NVAL + v] == (int)ti && !ng_wake(e * NVAL + v, changed)) return false;
        }
    }
    return true;
}
// ---- probing (singleton consistency): a value whose assignment fails propagation is removed. Sound because
// propagation is sound. Run at the root of each port combo and at nodes up to --probedepth decisions deep.
long long probes = 0, probe_removed = 0;
int probe_depth = 0;
bool probe_lp = false;
static bool probe_all() {
    bool again = true;
    while (again) {
        again = false;
        for (int p = 0; p < N; p++) {
            if (single(dom[p])) continue;
            for (Mask r = dom[p]; r; r &= r - 1) {
                int v = __builtin_ctz(r);
                if (!(dom[p] & BIT(v))) continue;
                size_t mk = trail.size();
                bool ch = false;
                wit_assume = true; setdom(p, BIT(v), ch); wit_assume = false;
                probes++;
                if ((probes & 7) == 0 && chrono::duration<double>(chrono::steady_clock::now() - t0).count() > timeout) { timed_out = true; undo(mk); return true; }
                bool lp = use_lp; use_lp = probe_lp;                   // the LP per probe costs more than it removes
                bool ok = propagate();
                use_lp = lp;
                undo(mk);
                if (timed_out) return true;
                if (!ok) {
                    probe_removed++;
                    if (path.empty()) nogoods.push_back({{p, BIT(v)}});   // root fact: keep it across restarts
                    if (!setdom(p, dom[p] & ~BIT(v), ch)) return false;
                    if (!propagate()) return false;
                    again = true;
                }
            }
        }
        double el = chrono::duration<double>(chrono::steady_clock::now() - t0).count();
        if (el > timeout) { timed_out = true; return true; }
    }
    return true;
}
// ---- learned nogoods from failing checks (domain generalisation). Every global check (reach, flow LB, flow UB,
// max-flow, LP) is monotone in the domains: if it fails for domains M it fails for any smaller domains (fewer possible
// links, more forced tiles only tighten each relaxation). So when a check fails, we widen the domains cell by cell back
// to the root domains as long as the same check, run directly on the widened domains, still fails. The final widened
// domains M give the nogood NOT(x_p in M_p for all p with M_p != root_p); it holds in every node of this port combo.
bool use_learn = false, learn_lp = true, learn_local = true;
Mask rootdom[MAXN];
bool have_root = false, probed_root = false;
long long learned = 0, learn_checks = 0, learned_len = 0;
size_t max_nogoods = 20000;
static bool run_check(int code) {
    lf_all = true;                     // domains may have been widened directly
    size_t mk = trail.size();
    bool ok = true;
    if (code == 0) { ng_off = true; ok = local_fix(); ng_off = false; }
    else if (code == 1) { bool ch = false; ok = reach(ch); }
    else if (code == 2) ok = flow_lb();
    else if (code == 3) ok = flow_ub();
    else if (code == 4) ok = flow_lb() && flow_relax();
    else if (code == 5) {
        lp_nowarm = true;
        if (lp_split && NC > 1) { ok = flow_lb(); for (int c = 0; c < NC && ok; c++) { lp_only = c; ok = lp_check(lp_maxvars); lp_only = -1; } }
        else ok = lp_check(lp_maxvars);
        lp_nowarm = false;
    }
    else if (code == 6) { bool ch = false; ok = lp_check(lp_maxvars, 1, &ch); }
    undo(mk);
    return ok;
}
static void learn_from_fail(int code) {
    if (!use_learn || !have_root || nogoods.size() >= max_nogoods) return;
    if (code == 0 && !learn_local) return;
    if (code == 5 && !learn_lp) return;
    static Mask snap[MAXN];
    static int psnap[MAXN * NVMAX];                                        // run_check's setdoms overwrite ev_pos
    for (int p = 0; p < N; p++) snap[p] = dom[p];
    memcpy(psnap, ev_pos, sizeof(int) * N * NVAL);
    // the failure state: domains as they are now (the failing check saw exactly these)
    if (run_check(code)) { memcpy(ev_pos, psnap, sizeof(int) * N * NVAL); return; }   // cannot reproduce (should not happen): learn nothing
    vector<int> order;
    for (int p = 0; p < N; p++) if (dom[p] != rootdom[p] && !single(dom[p])) order.push_back(p);
    for (int p = 0; p < N; p++) if (dom[p] != rootdom[p] && single(dom[p])) order.push_back(p);
    int budget = code == 5 ? 24 : 1000;
    // widen in chunks (most cells are irrelevant to a failure); a chunk that breaks the failure is retried cell by cell
    const size_t CH = 6;
    for (size_t a = 0; a < order.size() && budget > 0; a += CH) {
        vector<pair<int, Mask>> saved;
        for (size_t b = a; b < min(order.size(), a + CH); b++) { int p = order[b]; saved.push_back({p, dom[p]}); dom[p] = rootdom[p]; }
        learn_checks++; budget--;
        if (!run_check(code)) continue;          // still fails with the whole chunk widened
        for (auto& sv : saved) dom[sv.first] = sv.second;
        if (saved.size() == 1) continue;
        for (auto& sv : saved) {
            if (budget-- <= 0) break;
            int p = sv.first;
            dom[p] = rootdom[p];
            learn_checks++;
            if (run_check(code)) dom[p] = sv.second;
        }
    }
    vector<pair<int, Mask>> ng;
    for (int p = 0; p < N; p++) if (dom[p] != rootdom[p]) ng.push_back({p, dom[p]});
    for (int p = 0; p < N; p++) dom[p] = snap[p];
    memcpy(ev_pos, psnap, sizeof(int) * N * NVAL);
    nogoods.push_back(ng);
    learned++;
    learned_len += ng.size();
}
long long fail_by_code[8], fail0_split[9];
static void on_prop_fail() {
    int code = fail_code;
    fail_by_code[code]++;
    learn_from_fail(code);
}
// --dupstat (RESEARCH 18.A D-1, counters only): each learned clause is hashed as its sorted (cell, mask) items into a
// set that is never cleared (exact duplicates, H-A1); a clause of tile items only whose bounding box keeps 1 cell off
// every edge is hashed again relative to the box origin (translate duplicates, H-A2), with a histogram of max(w, h).
bool dupstat = false;
long long dup_exact = 0, dup_interior = 0, dup_trans = 0, dup_bbox[10];
static void dup_count(const Pairs& items) {
    static unordered_set<uint64_t> seen, seen_t;
    auto mix = [](uint64_t h, uint64_t x) { h ^= x + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2); return h * 0xff51afd7ed558ccdULL; };
    vector<pair<int, Mask>> v(items.begin(), items.end());
    sort(v.begin(), v.end());
    uint64_t h = 1469598103934665603ULL;
    for (auto& it : v) h = mix(mix(h, (uint64_t)it.first), (uint64_t)it.second);
    if (!seen.insert(h).second) dup_exact++;
    int x0 = W, y0 = H, x1 = -1, y1 = -1;
    for (auto& it : v) {
        if (it.first < 0 || it.first >= N) return;
        int x = it.first % W, y = it.first / W;
        x0 = min(x0, x); x1 = max(x1, x); y0 = min(y0, y); y1 = max(y1, y);
    }
    if (x0 < 1 || y0 < 1 || x1 > W - 2 || y1 > H - 2) return;
    dup_interior++; dup_bbox[min(10, max(x1 - x0, y1 - y0) + 1) - 1]++;
    uint64_t t = 7;
    for (auto& it : v) t = mix(mix(t, (uint64_t)((it.first / W - y0) * 64 + it.first % W - x0)), (uint64_t)it.second);
    if (!seen_t.insert(t).second) dup_trans++;
}
// returns 1 found, 0 subtree exhausted, 2 aborted (timeout or restart)
static int dfs() {
    nodes++;
    if ((nodes & 15) == 0) {
        double el = chrono::duration<double>(chrono::steady_clock::now() - t0).count();
        if (el > timeout) timed_out = true;
    }
    if (timed_out || restart_now) return 2;
    if (!propagate()) { on_prop_fail(); note_fail(); return 0; }
    if (!have_root && path.empty()) { for (int q = 0; q < N; q++) rootdom[q] = dom[q]; have_root = true; }
    if ((int)path.size() < probe_depth || (path.empty() && probe_depth >= 0 && !probed_root)) {
        if (path.empty()) probed_root = true;
        if (!probe_all()) { note_fail(); return 0; }
        if (timed_out) return 2;
    }
    if (getenv("BMDUMP") && nodes % atoi(getenv("BMDUMP")) == 0) {
        fprintf(stderr, "node %lld\n", nodes);
        for (int y = 0; y < H; y++) {
            for (int x = 0; x < W; x++) {
                Mask m = dom[y * W + x];
                if (single(m)) { int v = only(m); if (v) fprintf(stderr, " %c%d  ", KCH[KIND(v)], DIRV(v)); else fprintf(stderr, " ..  "); }
                else fprintf(stderr, " ?%-2d%c", popc(m), (m & BIT_E) ? 'e' : ' ');
            }
            fprintf(stderr, "\n");
        }
    }
    int fed;
    int p = choose(fed);
    if (p < 0) {
        leaves++;
        int r = leaf_check();
        if (r == 1) return 1;
        if (r < 0) uncertain++;
        note_fail();
        return 0;
    }
    vector<int> order = value_order(p, fed);
    size_t mark = trail.size(), pmark = path.size();
    int result = 0;
    for (size_t i = 0; i < order.size(); i++) {
        int v = order[i];
        if (!(dom[p] & BIT(v))) continue;
        bool ch = false;
        size_t m2 = trail.size();
        wit_assume = true; setdom(p, BIT(v), ch); wit_assume = false;
        path.push_back({p, v, true});
        long long f0 = fails;
        int r = dfs();
        if (r == 1) return 1;
        path.pop_back();
        if (wmode == 0) wdeg[p] += (fails - f0) > 0 ? 1 : 0;
        else if (wmode == 1) wdeg[p] += (fails - f0) == 1 ? 1 : 0;
        else wdeg[p] += (fails - f0);
        if (r == 2) { result = 2; break; }
        undo(m2);
        // refute v
        if (!setdom(p, dom[p] & ~BIT(v), ch)) { result = 0; break; }
        path.push_back({p, v, false});
        if (single(dom[p])) {
            r = dfs();
            if (r == 1) return 1;
            result = r;
            break;
        }
        if (!propagate()) { on_prop_fail(); note_fail(); result = 0; break; }
        if (restart_now) { result = 2; break; }
    }
    undo(mark);
    path.resize(pmark);
    return result;
}

// ------------------------------------------------------------------ CDCL search (--cdcl)
// Decisions x_p = v; every removal carries a reason (see setdom); on a conflict, 1-UIP analysis over removal events
// gives a nogood that is asserting after a backjump. Reasons are exact for the local rules (supports, unit rules,
// nogoods, reach cuts) and DEC (= all decisions up to that level) for the rest, which is always valid.
bool use_cdcl = true;              // default: CDCL; --dfs = plain DFS
// --all: every layout, in one search. A find is printed (SOLUTION, the rows, OPTIONS), then it and its top/bottom
// mirror are kept as nogoods for good (lbd 0) and the leaf counts as a conflict on its decisions, so the search goes on.
// STATUS ALLDONE once the port options are exhausted with no uncertain leaf.
bool all_on = false;
long long all_found = 0;
vector<int> all_sel;
static void all_report() {
    printf("SOLUTION %lld\n", ++all_found);
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) { int v = only(dom[y * W + x]); if (v == 0) printf(".."); else printf("%c%d", KCH[KIND(v)], DIRV(v)); }
        printf("\n");
    }
    printf("OPTIONS"); for (int s : all_sel) printf(" %d", s); printf("\n");
    fflush(stdout);
}
long long cdcl_db = 4000;
bool phase_on = false, rglucose = true;    // --phase: phase saving (a cell's last value first); glucose restarts (default; --rluby: Luby only)
vector<signed char> phase_seed;            // --phaseseed GRID (CDCL): a layout's value per tile, always tried first while still in the
                                           // tile's domain (sticky, unlike phase saving); '??' leaves a tile unseeded; implies --phase
string phase_file;
static std::deque<int> lbdq; static std::deque<size_t> trq;
static long long lbdq_sum = 0, lbd_sum = 0, lbd_n = 0; static double trq_sum = 0;
int db_tier2 = 6;                  // --dbtier L: learned nogoods with lbd <= L that propagated since the last reduction stay
long long last_reduce = 0;
bool gexplain = false;   // --gexpl: widened reasons for global failures (fewer conflicts, slower overall)
size_t perm_nogoods = 0;
int minmode = 2;                   // clause minimization: 0 off, 1 simple, 2 recursive (through bound events)
long long min_dropped = 0, bin_dropped = 0, val_checked = 0, val_fail = 0, val_fail_items = 0;
bool checkmin = false;              // --checkmin: validate every minimized clause (debug, slow)
// root implication cache (reprobe): removal event e -> the tile removal events that follow from it at the root
static std::unordered_map<int, vector<int>> imp;
static vector<char> pmark(MAXN * NVMAX, 0);           // removal events queued or probed
static vector<int> probeq;
long long bad_reasons = 0, learned_cdcl = 0, learned_cdcl_len = 0;
vector<pair<int, Mask>> decs;     // decision x_p in S
// --cubeseq FILE LEAVES (RESEARCH 14.1): the leaves of a cube tree in sequence in one search. A leaf's path is set at
// level 1 as decisions (assumptions), never at level 0, so level 0 holds only facts of the spec itself and every
// learned nogood is implied by the spec alone. A conflict at level 1 refutes the leaf. Safe carry-over: a nogood whose
// analysis marked any level-1 event is tagged (cs_tag) and dropped when the leaf ends; level-1 entries of decs are a
// placeholder, and analysis reads the leaf's literals (cs_cur) instead.
static bool cs_tag = false;
vector<array<int, 3>> cs_cur;
static void cs_items(vector<pair<int, Mask>>& out) {     // the leaf's literals as "x_p in S" items
    for (auto& l : cs_cur) out.push_back({l[0], l[2] ? BIT(l[1]) : ALL & ~BIT(l[1])});
}
// VSIDS over literals x_p = v (tiles and link literals): every removal event that conflict analysis marks is bumped
// (bound events are not); activities decay by 0.98 per conflict.
static double vact[MAXN * NVMAX], vbump = 1;
vector<size_t> lvl_mark;
static vector<char> seen_ev;
static inline int ev_level(int ev) { return ev < BEV0 ? ev_lvl[ev] : bevs[ev - BEV0].lvl; }
// 1-UIP over value removals and bound events. Bound atoms are not asserted (see aenc), so resolution goes on past a
// bound event at the current level, except with --dstrict, where a bound UIP asserts its negation.
static void analyze(vector<pair<int, Mask>>& items, int& bj) {
    if (seen_ev.size() < BEV0 + bevs.size()) seen_ev.resize(BEV0 + bevs.size() + 1024, 0);
    vector<int> marked, low;
    static vector<long long> need;                                      // per bound event: the weakest bound needed
    if (need.size() < bevs.size()) need.resize(bevs.size() + 1024);
    int counter = 0;
    bool bad = false;
    cs_tag = false;
    auto mark = [&](int ev) {
        if (ev_level(ev) == 0 || seen_ev[ev]) return false;
        if (cs_on && ev_level(ev) == 1) cs_tag = true;
        seen_ev[ev] = 1; marked.push_back(ev);
        if (ev < BEV0) vact[ev] += vbump;
        if (ev_level(ev) == curlvl) counter++; else low.push_back(ev);
        return true;
    };
    auto bound_event = [&](int q, long long b) {                       // earliest event implying the bound atom,
        int j = (-1 - q) >> 1, side = (-1 - q) & 1;                     // -1: the root bound [0, D]
        for (int i : fhist[side][j]) if (side == 0 ? bevs[i].val <= b : bevs[i].val >= b) return i;
        return -1;
    };
    auto addpair = [&](int q, Mask M) {
        if (q < 0) {
            int j = (-1 - q) >> 1, side = (-1 - q) & 1;
            long long b = M;
            if (side == 0 ? fb[0][j] > b : fb[1][j] < b) { bad = true; return; }
            int i = bound_event(q, b);
            if (i < 0) return;
            int ev = BEV0 + i;
            if (!seen_ev[ev]) need[i] = b;
            else need[i] = side == 0 ? min(need[i], b) : max(need[i], b);
            mark(ev);
            return;
        }
        for (Mask r = M; r; r &= r - 1) {
            int w = __builtin_ctz(r);
            if (dom[q] & BIT(w)) { bad = true; continue; }    // invalid reason: must never happen
            mark(q * NVAL + w);
        }
    };
    auto expand = [&](int rs, int rl) { for (int i = 0; i < rl; i++) addpair(rpool[rs + i].first, rpool[rs + i].second); };
    auto adddec = [&](int L) {
        for (int l = 1; l <= L; l++) {
            if (cs_on && l == 1) { vector<pair<int, Mask>> c; cs_items(c); for (auto& it : c) addpair(it.first, ALL & ~it.second); }
            else addpair(decs[l - 1].first, ALL & ~decs[l - 1].second);
        }
    };
    if (CR_dec) adddec(curlvl); else for (auto& pr : CRp) addpair(pr.first, pr.second);
    int uip = -1; bool uip_dec = false;
    for (int idx = (int)evtrail.size() - 1; idx >= 0 && !bad; idx--) {
        int ev = evtrail[idx];
        if (!seen_ev[ev] || ev_level(ev) != curlvl) continue;
        if (ev >= BEV0 && !(DS && counter == 1)) { counter--; expand(bevs[ev - BEV0].rs, bevs[ev - BEV0].rl); continue; }
        if (counter == 1) { uip = ev; break; }
        if (ev_rl[ev] == -1) { uip_dec = true; break; }
        counter--;
        if (ev_rl[ev] == -2) adddec(curlvl);
        else expand(ev_rs[ev], ev_rl[ev]);
    }
    // minimization. Simple (--minmode 1): drop a lower-level event whose reason items are all events already in the
    // analysis. Recursive (default, --minmode 2): also through reason chains of events outside it, tile and bound
    // events alike (MiniSat's redundancy test, extended to bound atoms). A bound item "hi_j <= b" is covered by the
    // earliest event implying b when that event is already in the analysis (seen); if it stays in the clause as an
    // atom with need[k], need[k] is tightened to <= b so the
    // atom implies b (only committed when the whole test succeeds). Otherwise the earliest event implying b is
    // checked recursively through its own reason, which proves its own value and so b. Later, stronger events never
    // count, not even clause atoms: an atom kept now may still be dropped later through the event under test (a
    // cycle). Events found redundant are marked seen (so later tests reuse them); a failed test unmarks what it marked.
    vector<int> origlow; std::unordered_map<int, long long> origneed;                 // --checkmin: before minimization
    if (checkmin) { origlow = low; for (int ev : low) if (ev >= BEV0) origneed[ev] = need[ev - BEV0]; }
    static vector<char> inlow, poison;                                  // inlow: lower-level event kept in the clause
    if (inlow.size() < seen_ev.size()) { inlow.resize(seen_ev.size(), 0); poison.resize(seen_ev.size(), 0); }
    vector<int> poisoned;
    unsigned levels = 0;                                                // abstract set of the clause's levels
    for (int ev : low) { inlow[ev] = 1; levels |= 1u << (ev_level(ev) & 31); }
    vector<int> rmarks;                                                 // events marked seen by the current test
    vector<pair<int, long long>> tight;                                 // pending need tightenings (event, b)
    long long budget = 0;
    std::function<bool(int, int)> redundant;
    auto covered = [&](int q, long long b, int depth) -> bool {         // the bound item (q, b) at the time of use
        int j = (-1 - q) >> 1, side = (-1 - q) & 1;
        auto& h = fhist[side][j];
        size_t i0 = 0;
        while (i0 < h.size() && !(side == 0 ? bevs[h[i0]].val <= b : bevs[h[i0]].val >= b)) i0++;
        if (i0 == h.size() || bevs[h[i0]].lvl == 0) return true;      // the root bound or a root event
        int k = h[i0];                                                  // the earliest event implying b: set before
        if (seen_ev[BEV0 + k]) {                                        // the event that cites b, so never derived
            if (inlow[BEV0 + k]) {                                      // from it; as a clause atom its need[k] must
                long long nk = need[k];                                 // then imply b
                if (side == 0 ? nk > b : nk < b) tight.push_back({k, b});
            }
            return true;
        }
        return redundant(BEV0 + k, depth + 1);
    };
    redundant = [&](int ev, int depth) -> bool {
        if (ev_level(ev) == 0 || seen_ev[ev]) return true;
        if (poison[ev] || depth > 64 || ++budget > 20000) return false;
        int rs = ev < BEV0 ? ev_rs[ev] : bevs[ev - BEV0].rs, rl = ev < BEV0 ? ev_rl[ev] : bevs[ev - BEV0].rl;
        if (rl < 0 || !(levels >> (ev_level(ev) & 31) & 1)) { poison[ev] = 1; poisoned.push_back(ev); return false; }
        for (int i = 0; i < rl; i++) {
            auto& pr = rpool[rs + i];
            if (pr.first < 0) { if (!covered(pr.first, (long long)pr.second, depth)) { poison[ev] = 1; poisoned.push_back(ev); return false; } continue; }
            for (Mask r = pr.second; r; r &= r - 1) {
                int e2 = pr.first * NVAL + __builtin_ctz(r);
                if (!redundant(e2, depth + 1)) { poison[ev] = 1; poisoned.push_back(ev); return false; }
            }
        }
        seen_ev[ev] = 1; rmarks.push_back(ev);
        return true;
    };
    auto implied = [&](int rs, int rl) {                                // every reason item covered: the event can go
        size_t m0 = rmarks.size();
        tight.clear();
        bool ok = true;
        for (int i = 0; i < rl && ok; i++) {
            auto& pr = rpool[rs + i];
            if (pr.first < 0) {
                if (minmode >= 2) { ok = covered(pr.first, (long long)pr.second, 0); continue; }
                int j = (-1 - pr.first) >> 1, side = (-1 - pr.first) & 1;    // simple: the earliest event itself
                int k = -1;
                for (int x : fhist[side][j]) if (side == 0 ? bevs[x].val <= (long long)pr.second : bevs[x].val >= (long long)pr.second) { k = x; break; }
                if (k < 0 || bevs[k].lvl == 0) continue;
                if (!seen_ev[BEV0 + k]) { ok = false; continue; }
                if (inlow[BEV0 + k] && (side == 0 ? need[k] > (long long)pr.second : need[k] < (long long)pr.second)) tight.push_back({k, (long long)pr.second});
                continue;
            }
            for (Mask r = pr.second; r && ok; r &= r - 1) {
                int e2 = pr.first * NVAL + __builtin_ctz(r);
                if (ev_level(e2) > 0 && !seen_ev[e2]) ok = minmode >= 2 && redundant(e2, 0);
            }
        }
        if (!ok) { for (size_t i = m0; i < rmarks.size(); i++) seen_ev[rmarks[i]] = 0; rmarks.resize(m0); return false; }
        for (auto& t : tight) { int k = t.first; need[k] = bevs[k].side == 0 ? min(need[k], t.second) : max(need[k], t.second); }
        return true;
    };
    if (!bad && minmode) {
        size_t w = 0;
        for (int ev : low) {
            int rs = ev < BEV0 ? ev_rs[ev] : bevs[ev - BEV0].rs, rl = ev < BEV0 ? ev_rl[ev] : bevs[ev - BEV0].rl;
            if (rl >= 0) {
                inlow[ev] = 0;                                          // its own reason must not cite itself as kept
                if (implied(rs, rl)) { min_dropped++; continue; }
                inlow[ev] = 1;
            }
            low[w++] = ev;
        }
        low.resize(w);
    }
    // binary minimization: drop a lower-level tile event implied at the root by the UIP or by a kept event before it
    // (root probing cache, see reprobe). Only events already kept count, so two equivalent events never drop each other.
    if (!bad && minmode && (!imp.empty() || !bin1.empty())) {
        static vector<int> istamp; static int ist = 0;
        if (istamp.size() < (size_t)BEV0) istamp.assign(BEV0, 0);
        ist++;
        auto markimp = [&](int e) { auto it = imp.find(e); if (it != imp.end()) for (int f : it->second) istamp[f] = ist;
            auto jt = bin1.find(e); if (jt != bin1.end()) for (int f : jt->second) istamp[f] = ist; };
        if (uip >= 0 && uip < BEV0) markimp(uip);
        size_t w = 0;
        for (int ev : low) {
            if (ev < BEV0 && istamp[ev] == ist) { inlow[ev] = 0; bin_dropped++; if (cs_on) cs_tag = true; continue; }
            low[w++] = ev;
            if (ev < BEV0) markimp(ev);
        }
        low.resize(w);
    }
    // --checkmin (debug): the final clause must imply every event the analysis found (its original lower-level
    // events with their need[k]). Closure of the kept events, the UIP and the root over the recorded reasons and the
    // root implication cache (imp), to a fixpoint; an original event outside it is a minimization failure.
    if (checkmin && !bad && minmode && (uip >= 0 || uip_dec)) {
        val_checked++;
        std::unordered_set<int> Dt; std::unordered_map<long long, long long> Db;   // key side*1e9+j -> best value
        auto keyb = [](int side, int j) { return (long long)side * 1000000000LL + j; };
        auto rootv = [&](int side, int j) -> long long { auto& h = fhist[side][j]; long long v = h.empty() ? fb[side][j] : bevs[h[0]].old;
            for (int i : h) if (bevs[i].lvl == 0) v = bevs[i].val; return v; };
        auto bsat = [&](int q, long long b) { int j = (-1 - q) >> 1, side = (-1 - q) & 1; long long v = rootv(side, j);
            auto it = Db.find(keyb(side, j)); if (it != Db.end()) v = side == 0 ? min(v, it->second) : max(v, it->second);
            return side == 0 ? v <= b : v >= b; };
        auto addb = [&](int k, long long v) { auto key = keyb(bevs[k].side, bevs[k].j); auto it = Db.find(key);
            if (it == Db.end()) Db[key] = v; else it->second = bevs[k].side == 0 ? min(it->second, v) : max(it->second, v); };
        for (int ev : low) { if (ev < BEV0) Dt.insert(ev); else addb(ev - BEV0, need[ev - BEV0]); }
        if (uip_dec) { for (int ev : evtrail) if (ev < BEV0 && ev_lvl[ev] == curlvl && ev_rl[ev] == -1) Dt.insert(ev); }   // the decision
        else if (uip < BEV0) Dt.insert(uip); else addb(uip - BEV0, bevs[uip - BEV0].val);
        std::unordered_set<int> Dbev;
        bool ch = true;
        while (ch) { ch = false;
            for (int ev : evtrail) {
                if (ev < BEV0 ? Dt.count(ev) : Dbev.count(ev)) continue;
                if (ev_level(ev) == 0) { if (ev < BEV0) Dt.insert(ev); else { Dbev.insert(ev); addb(ev - BEV0, bevs[ev - BEV0].val); } ch = true; continue; }
                int rs = ev < BEV0 ? ev_rs[ev] : bevs[ev - BEV0].rs, rl = ev < BEV0 ? ev_rl[ev] : bevs[ev - BEV0].rl;
                if (ev < BEV0) { bool viaimp = false; for (int e : Dt) { auto it = imp.find(e); if (it != imp.end() && std::find(it->second.begin(), it->second.end(), ev) != it->second.end()) { viaimp = true; break; }
                    auto jt = bin1.find(e); if (jt != bin1.end() && std::find(jt->second.begin(), jt->second.end(), ev) != jt->second.end()) { viaimp = true; break; } } if (viaimp) { Dt.insert(ev); ch = true; continue; } }
                if (rl < 0) continue;
                bool ok = true;
                for (int i = 0; i < rl && ok; i++) { auto& pr = rpool[rs + i];
                    if (pr.first < 0) { ok = bsat(pr.first, (long long)pr.second); continue; }
                    for (Mask r = pr.second; r && ok; r &= r - 1) { int e2 = pr.first * NVAL + __builtin_ctz(r); if (ev_level(e2) > 0 && !Dt.count(e2)) ok = false; } }
                if (!ok) continue;
                ch = true;
                if (ev < BEV0) Dt.insert(ev); else { Dbev.insert(ev); addb(ev - BEV0, bevs[ev - BEV0].val); }
            }
        }
        int nf = 0;
        for (int ev : origlow) {
            if (ev < BEV0) { if (!Dt.count(ev)) nf++; }
            else { auto& B = bevs[ev - BEV0]; if (!bsat(-1 - (2 * B.j + B.side), origneed[ev])) nf++; }
        }
        if (nf) { val_fail++; val_fail_items += nf; }
    }
    for (int ev : low) if (ev < BEV0 && !pmark[ev]) { pmark[ev] = 1; probeq.push_back(ev); }   // probe at the next restart
    for (int ev : low) inlow[ev] = 0;
    for (int ev : poisoned) poison[ev] = 0;
    for (int ev : rmarks) seen_ev[ev] = 0;
    for (int ev : marked) seen_ev[ev] = 0;
    if (bad || (uip < 0 && !uip_dec)) {
        // safe fallback: the nogood of all decisions
        bad_reasons += bad;
        items.clear();
        for (int l = 1; l <= curlvl; l++) { if (cs_on && l == 1) { cs_items(items); cs_tag = true; } else items.push_back(decs[l - 1]); }
        bj = curlvl - 1;
        return;
    }
    static Mask M[MAXN];
    vector<int> cells;
    auto touch = [&](int q) { if (find(cells.begin(), cells.end(), q) == cells.end()) { cells.push_back(q); M[q] = ALL; } };
    items.clear();
    bj = 0;
    static vector<int> bmark;                                           // per atom code -1-c: stamp of this analysis
    static vector<long long> bval;                                      // ... and its tightest needed bound
    static int bstamp = 0;
    vector<int> bcodes;
    if (bmark.size() < 2 * fb[0].size()) { bmark.assign(2 * fb[0].size(), 0); bval.resize(2 * fb[0].size()); }
    bstamp++;
    auto atom = [&](const BEv& e, long long b) {                        // atoms on one code: the conjunction is the stronger
        int code = aenc(e.j, e.side), a = -1 - code;
        if (bmark[a] != bstamp) { bmark[a] = bstamp; bval[a] = b; bcodes.push_back(code); }
        else bval[a] = e.side == 0 ? min(bval[a], b) : max(bval[a], b);
        return code;
    };
    for (int ev : low) {
        bj = max(bj, ev_level(ev));
        if (ev < BEV0) { int q = ev / NVAL; touch(q); M[q] &= ~BIT(ev % NVAL); continue; }
        const BEv& e = bevs[ev - BEV0];
        if (e.rl == 1 && rpool[e.rs].first >= 0) {                     // a bound from one tile item (mostly "link
            auto& pr = rpool[e.rs];                                     // absent"): one resolution step, so the
            touch(pr.first); M[pr.first] &= ~pr.second;                 // clause names the item, not NC atoms
            continue;
        }
        atom(e, need[ev - BEV0]);
    }
    int uq;                                                             // the asserting item: a cell, or (--dstrict) an atom
    if (uip >= BEV0) uq = atom(bevs[uip - BEV0], need[uip - BEV0]);
    else if (uip >= 0) { uq = uip / NVAL; touch(uq); M[uq] &= ~BIT(uip % NVAL); }
    else { uq = decs[curlvl - 1].first; touch(uq); M[uq] &= decs[curlvl - 1].second; }
    for (int q : cells) items.push_back({q, M[q]});
    for (int code : bcodes) items.push_back({code, (Mask)bval[-1 - code]});
    // backjump to the level where the nogood becomes unit: a bound atom may hold earlier than its event
    bj = 0;
    for (auto& it : items) if (it.first != uq) bj = max(bj, hold_level(it));
}
// Exact-enough reason for a failed global check (lb, ub, max-flow, LP, bounds): widen cells back to the root domains
// while the same check still fails on the widened domains (the checks are sound relaxations on any domains, see
// learn_from_fail); the conflict reason is then "the values outside M_p were removed from p" for the narrowed cells.
long long gexpl = 0, gexpl_checks = 0;
static bool explain_global(int code) {
    if (code < 2 || code > 6) return false;
    if (code == 5 && !learn_lp) return false;
    bool saveR = R_ON; R_ON = false;
    static Mask snap[MAXN];
    static int psnap[MAXN * NVMAX];                                        // run_check's setdoms overwrite ev_pos
    for (int p = 0; p < N; p++) snap[p] = dom[p];
    memcpy(psnap, ev_pos, sizeof(int) * N * NVAL);
    if (run_check(code)) { memcpy(ev_pos, psnap, sizeof(int) * N * NVAL); R_ON = saveR; return false; }
    auto widen = [&](const vector<int>& cells) {      // widen to the root domains; keep it only if the check still fails
        vector<pair<int, Mask>> saved;
        for (int p : cells) { saved.push_back({p, dom[p]}); dom[p] = rootdom[p]; }
        gexpl_checks++;
        if (!run_check(code)) return true;
        for (auto& sv : saved) dom[sv.first] = sv.second;
        return false;
    };
    int budget = code == 5 ? 24 : 400;
    vector<int> order;
    for (int p = 0; p < N; p++) if (dom[p] != rootdom[p] && !single(dom[p])) order.push_back(p);
    for (int p = 0; p < N; p++) if (dom[p] != rootdom[p] && single(dom[p])) order.push_back(p);
    const size_t CH = 6;
    for (size_t a = 0; a < order.size() && budget > 0; a += CH) {
        vector<int> chunk(order.begin() + a, order.begin() + min(order.size(), a + CH));
        budget--;
        if (widen(chunk) || chunk.size() == 1) continue;
        for (int p : chunk) { if (budget-- <= 0) break; widen({p}); }
    }
    CRp.clear();
    for (int p = 0; p < N; p++) if (dom[p] != rootdom[p]) CRp.push_back({p, ALL & ~dom[p]});
    for (int p = 0; p < N; p++) dom[p] = snap[p];
    memcpy(ev_pos, psnap, sizeof(int) * N * NVAL);
    R_ON = saveR;
    CR_dec = false;
    gexpl++;
    return true;
}
// ---- root probing at restarts (--reprobe R: at most a share R of the run time, 0 off). Probes, with the LP off:
// removal events that appeared in learned clauses (queue), then assignments x_q = v round robin. A probe sets the
// literal at level 1 and propagates. If that fails, its negation holds at the root and is set there (sound: root
// propagation only uses root facts, and the root only gains facts). If not, the tile removals it implied are cached
// (imp) for binary minimization: an implication found at the root holds at every node. Under --cubeseq it runs at
// level 1, below the leaf's path: a fixed literal is set there with a DEC reason (the path's literals), the cache
// holds only under the path (cleared with the leaf), and a clause it shortens is tagged.
double reprobe_ratio = 0.1, reprobe_time = 0;
double reprobe_det = 0;     // --reprobe-det K: deterministic budget instead of wall clock: at most K probes per conflict
                            // so far (plus K * 1000 at the start), so A/B runs repeat node for node;
                            // with K > 0, --reprobe is ignored (--reprobe 0 no longer turns probing off)
long long rp_probes = 0, rp_fixed = 0;
size_t rp_cursor = 0;
static int reprobe() {                                   // 0: the root fails (INFEASIBLE), 1 done
    auto now = [] { return chrono::duration<double>(chrono::steady_clock::now() - t0).count(); };
    double start = now();
    auto budget = [&] { return reprobe_det > 0 ? rp_probes < reprobe_det * (double)(conflicts + 1000)
                                               : now() - start + reprobe_time <= reprobe_ratio * start + 1e-3; };
    if (reprobe_det > 0 ? !budget() : (reprobe_ratio <= 0 || reprobe_time > reprobe_ratio * start)) return 1;
    int ncell = lcg_on ? NT : N;
    size_t total = (size_t)ncell * NVAL, steps = 0;
    const int B = curlvl;                                // 0; 1 under --cubeseq (the leaf's path), see cs_items
    while (budget()) {
        int q, w; bool assign;
        if (!probeq.empty()) { int e = probeq.back(); probeq.pop_back(); q = e / NVAL; w = e % NVAL; assign = false;
            if (!(dom[q] & BIT(w)) || single(dom[q])) continue; }
        else {
            if (++steps > total) break;
            size_t c = rp_cursor++ % total; q = c / NVAL; w = c % NVAL; assign = true;
            if (q >= ncell || single(dom[q]) || !(dom[q] & BIT(w))) continue;
        }
        rp_probes++;
        size_t mk = trail.size(), evmk = evtrail.size();
        Mask S = assign ? BIT(w) : dom[q] & ~BIT(w);
        curlvl = B + 1; decs.push_back({q, S}); lvl_mark.push_back(mk);
        bool ch = false;
        deciding = true; bool ok = setdom(q, S, ch); deciding = false;
        if (ok) { bool lp = use_lp; use_lp = false; ok = propagate(); use_lp = lp; }
        vector<int> got;
        if (ok && !assign) for (size_t i = evmk; i < evtrail.size(); i++) { int ev = evtrail[i]; if (ev < BEV0 && ev_rl[ev] != -1) got.push_back(ev); }
        undo(mk); decs.resize(B); lvl_mark.resize(B); curlvl = B;
        if (timed_out) break;
        if (ok) { if (!assign) imp[q * NVAL + w] = move(got); continue; }
        rp_fixed++;
        CR_dec = true;
        if (!setdom(q, assign ? dom[q] & ~BIT(w) : BIT(w), ch) || !propagate()) { reprobe_time += now() - start; return 0; }
    }
    reprobe_time += now() - start;
    return 1;
}
// ---- --inproc: learned-nogood inprocessing at restarts (level 0, after reprobe; at most once per 2000 learned).
// Items: tile (p, M) "x_p in M"; atom (code, b) "hi_j <= b" / "lo_j >= b". Item b implies item a only on the same
// key: M_b subset of M_a, or the same atom with a tighter bound (never a tile item to an atom).
// 1. Root simplification: a learned nogood with an item false at the root is satisfied (deleted); an item true at
//    the root is removed (never the last one).
// 2. Subsumption: A subsumes learned B when every item of A is implied by an item of B; B is deleted, a learned A
//    keeps B's lbd and use if better.
// 3. Self-subsuming resolution: A's items all implied by B's but one tile item (p, Ma) where B has (p, Mb).
//    Resolving on x_p gives B's item (p, Mb | Ma) (B and A forbid x_p in Mb and in Ma under B's other items); if
//    that covers p's root domain the item is removed. Subsumers are all nogoods (root-simplified copies), victims
//    learned only; a deleted or strengthened nogood is no subsumer, and B is strengthened at most once per call,
//    so each new B follows from the DB as it stands by one resolution step. The DB is only written after the pass, so with --checkmin every
//    strengthened B is checked RUP against the unchanged DB (its items asserted at level 1 must fail propagation).
// Budget: 2M item comparisons per call (deterministic). --inproc-corrupt (negative control for --checkmin): the
// strengthened item also takes one root value outside Mb | Ma.
bool inproc_on = false, inproc_corrupt = false;
long long ip_calls = 0, ip_rootdel = 0, ip_rootitems = 0, ip_sub = 0, ip_str = 0, ip_strrem = 0, ip_chk = 0, ip_chkfail = 0;
static long long ip_last = 0;
static bool rup_fails(const vector<pair<int, Mask>>& ng) {        // asserting every item fails propagation
    size_t mk = trail.size();
    curlvl = 1; decs.push_back({-1, 0}); lvl_mark.push_back(mk);
    bool ch = false, ok = true;
    deciding = true;
    for (auto& it : ng) {
        if (it.first >= 0) ok = setdom(it.first, dom[it.first] & it.second, ch);
        else { int j = (-1 - it.first) >> 1, side = (-1 - it.first) & 1; ok = setb(j, side, (long long)it.second, {}); }
        if (!ok) break;
    }
    deciding = false;
    if (ok) { bool lp = use_lp; use_lp = false; ok = propagate(); use_lp = lp; }
    undo(mk); decs.clear(); lvl_mark.clear(); curlvl = 0;
    return !ok;
}
static void inprocess() {
    if (learned_cdcl - ip_last < 2000) return;
    ip_last = learned_cdcl; ip_calls++;
    size_t n = nogoods.size();
    ng_lbd.resize(n, 0); ng_used.resize(n, 0);
    auto bykey = [](const pair<int, Mask>& x, const pair<int, Mask>& y) { return x.first < y.first; };
    vector<vector<pair<int, Mask>>> S(n);
    vector<char> del(n, 0), dead(n, 0), mod(n, 0), str(n, 0);   // dead: satisfied at the root (no subsumer either)
    for (size_t i = 0; i < n; i++) {
        auto& c = S[i];
        bool sat = false;
        for (auto& it : nogoods[i]) { int st = item_state(it); if (st == 0) { sat = true; break; } if (st == 2) c.push_back(it); }
        if (sat) { dead[i] = 1; if (i >= perm_nogoods) { del[i] = 1; ip_rootdel++; } continue; }
        if (c.empty()) { dead[i] = 1; continue; }               // every item holds: left to propagation
        if (i >= perm_nogoods && c.size() < nogoods[i].size()) { mod[i] = 1; ip_rootitems += nogoods[i].size() - c.size(); }
        sort(c.begin(), c.end(), bykey);
    }
    std::unordered_map<int, vector<int>> occ;
    for (size_t i = perm_nogoods; i < n; i++) if (!dead[i]) for (auto& it : S[i]) occ[it.first].push_back((int)i);
    vector<size_t> ord;
    for (size_t i = 0; i < n; i++) if (!dead[i]) ord.push_back(i);
    stable_sort(ord.begin(), ord.end(), [&](size_t x, size_t y) { return S[x].size() < S[y].size(); });
    auto implies = [](const pair<int, Mask>& b, const pair<int, Mask>& a) {
        if (a.first >= 0) return (b.second & ~a.second) == 0;
        long long vb = (long long)b.second, va = (long long)a.second;
        return ((-1 - a.first) & 1) == 0 ? vb <= va : vb >= va; };
    long long cmp = 0; const long long CAP = 2000000;
    for (size_t A : ord) {
        if (cmp >= CAP) break;
        if (del[A] || str[A]) continue;
        bool dup = false;                                               // the merge walk needs distinct keys
        for (size_t i = 1; i < S[A].size(); i++) dup |= S[A][i].first == S[A][i - 1].first;
        if (dup) continue;
        const vector<int>* best = nullptr;
        bool none = false;
        for (auto& it : S[A]) { auto f = occ.find(it.first); if (f == occ.end()) { none = true; break; } if (!best || f->second.size() < best->size()) best = &f->second; }
        if (none || !best) continue;
        for (int B : *best) {
            if ((size_t)B == A || del[B] || str[B] || S[B].size() < S[A].size()) continue;
            auto& a = S[A]; auto& b = S[B];
            bool bdup = false;
            for (size_t i = 1; i < b.size(); i++) bdup |= b[i].first == b[i - 1].first;
            if (bdup) continue;
            size_t i = 0, j = 0; int miss = -1; bool ok = true;
            for (; i < a.size() && ok; i++) {
                cmp++;
                while (j < b.size() && b[j].first < a[i].first) j++, cmp++;
                if (j == b.size() || b[j].first != a[i].first) { ok = false; break; }
                if (!implies(b[j], a[i])) { if (a[i].first < 0 || miss >= 0) { ok = false; break; } miss = (int)j; }
            }
            if (!ok) continue;
            if (miss < 0) {
                del[B] = 1; ip_sub++;
                if (A >= perm_nogoods) { ng_lbd[A] = min(ng_lbd[A], ng_lbd[B]); ng_used[A] = max(ng_used[A], ng_used[B]); }
                continue;
            }
            int p = b[miss].first;
            Mask ma = 0; for (auto& it : a) if (it.first == p) ma = it.second;
            Mask nm = b[miss].second | ma;
            if (nm == b[miss].second) continue;
            if (inproc_corrupt) { Mask out = dom[p] & ~nm; if (out) nm |= out & -out; }
            auto nb = b;
            if ((dom[p] & ~nm) == 0) { nb.erase(nb.begin() + miss); ip_strrem++; } else nb[miss].second = nm;
            if (nb.empty()) continue;
            if (checkmin) { ip_chk++; if (!rup_fails(nb)) ip_chkfail++; }
            b = move(nb); mod[B] = str[B] = 1; ip_str++;
        }
    }
    bool any = false;
    for (size_t i = perm_nogoods; i < n; i++) if (mod[i] && !del[i]) { nogoods[i] = S[i]; any = true; }
    if (any) ng_rewatch = true;
    for (size_t i = perm_nogoods; i < n && !any; i++) any = del[i];
    if (any) { ng_erase(del); ng_rewatch = true; }
}
// ---- cube-and-conquer (RESEARCH 10.8). --cubegen N --warm S --out FILE: after S seconds of normal search, at a
// restart (level 0, root facts only), grow a binary tree: each expanded node branches on its open literal of most
// activity, x_p = v (lit [p, v, 1]) and x_p != v ([p, v, 0]); each child is propagated (LP as configured) and a
// failing child stays a leaf marked refuted (an untrusted hint: it is solved like any other leaf). The open leaf with
// the most open values is expanded next, until N open leaves exist. The whole tree goes to FILE. --cube FILE i
// applies leaf i's path as root domain removals after the LCG build and solves normally; its INFEASIBLE holds only
// under those removals (printed as SCOPE). Coverage of the tree is checked outside bmown (tools/longrun/cubecheck.py).
// --cubeflip (RESEARCH 11.4/12.6, root trees of specs equal to their own top-bottom flip with items renamed; cubecheck
// tests that): a node whose path is flip-invariant branches on a tile literal x and then on its flip image x'. Of the
// two mixed cells (x, not x') and (not x, x') only the first is searched; the second is a leaf with "mirror": the
// first's node, closed when every leaf under that node is (a layout in it flips to a layout in the first).
static string sha256(const string& m) {                               // FIPS 180-4, for the cube tree's spec stamp
    static const uint32_t K[64] = {0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
        0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,0xe49b69c1,0xefbe4786,0x0fc19dc6,
        0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,
        0x06ca6351,0x14292967,0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,
        0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,
        0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
    uint32_t h[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    string d = m; d += (char)0x80; while (d.size() % 64 != 56) d += (char)0;
    uint64_t bits = (uint64_t)m.size() * 8; for (int i = 7; i >= 0; i--) d += (char)(bits >> (8 * i));
    auto ror = [](uint32_t x, int n) { return (x >> n) | (x << (32 - n)); };
    for (size_t o = 0; o < d.size(); o += 64) {
        uint32_t w[64];
        for (int i = 0; i < 16; i++) w[i] = (uint32_t)(uint8_t)d[o + 4 * i] << 24 | (uint32_t)(uint8_t)d[o + 4 * i + 1] << 16 | (uint32_t)(uint8_t)d[o + 4 * i + 2] << 8 | (uint8_t)d[o + 4 * i + 3];
        for (int i = 16; i < 64; i++) w[i] = w[i - 16] + (ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3)) + w[i - 7] + (ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10));
        uint32_t a = h[0], b = h[1], c = h[2], e4 = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; i++) {
            uint32_t t1 = hh + (ror(e, 6) ^ ror(e, 11) ^ ror(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
            uint32_t t2 = (ror(a, 2) ^ ror(a, 13) ^ ror(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            hh = g; g = f; f = e; e = e4 + t1; e4 = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += e4; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    char out[65]; for (int i = 0; i < 8; i++) snprintf(out + 8 * i, 9, "%08x", h[i]);
    return out;
}
string spec_path, spec_sha;                                     // the solved spec (cube stamp)
int cube_n = 0; double cube_warm = 120; string cube_out, cube_file; int cube_leaf = -1;
bool cube_flip = false;
vector<array<int, 3>> cube_lits;                       // --cube: the leaf's path
string cs_file; vector<int> cs_leaves; vector<vector<array<int, 3>>> cs_paths;   // --cubeseq: the leaves, their paths
long long cs_dropped = 0, cs_kept = 0;
int cube_nt = -1, cube_ny = -1; long long cube_ds = -1;
struct CNode { int parent; array<int, 3> lit; vector<int> kids; bool refuted; long long open; bool sym; int mirror; };
static bool cube_apply(const vector<array<int, 3>>& lits) {      // at level 1; caller undoes
    bool ch = false, ok = true;
    deciding = true;
    for (auto& l : lits) { ok = setdom(l[0], l[2] ? dom[l[0]] & BIT(l[1]) : dom[l[0]] & ~BIT(l[1]), ch); if (!ok) break; }
    deciding = false;
    return ok && propagate();
}
static void cubegen() {
    int ncell = lcg_on ? NT : N;
    vector<CNode> T{{-1, {-1, -1, -1}, {}, false, 0, cube_flip, -1}};
    auto path = [&](int x) { vector<array<int, 3>> l; for (; T[x].parent >= 0; x = T[x].parent) l.push_back(T[x].lit); reverse(l.begin(), l.end()); return l; };
    auto at1 = [&](int x, bool pick, int& bp, int& bv) {               // open values under node x (-1: refuted)
        size_t mk = trail.size();
        curlvl = 1; decs.push_back({0, dom[0]}); lvl_mark.push_back(mk);
        long long o = -1;
        if (cube_apply(path(x))) {
            o = 0; double best = -1; bp = bv = -1;
            for (int q = 0; q < ncell; q++) {
                o += __builtin_popcount(dom[q]) - 1;
                if (pick && !single(dom[q]) && !(T[x].sym && q >= N)) for (Mask r = dom[q]; r; r &= r - 1) { int w = __builtin_ctz(r); if (vact[q * NVAL + w] > best) { best = vact[q * NVAL + w]; bp = q; bv = w; } }
            }
        }
        undo(mk); decs.clear(); lvl_mark.clear(); curlvl = 0;
        return o;
    };
    int bp, bv;
    T[0].open = at1(0, false, bp, bv);
    auto add = [&](int x, array<int, 3> lit, bool sym, int mirror) {
        T[x].kids.push_back(T.size());
        T.push_back({x, lit, {}, false, 0, sym, mirror});
        int c = T.size() - 1, d1, d2;
        if (mirror < 0) { T[c].open = at1(c, false, d1, d2); T[c].refuted = T[c].open < 0; }
        return c;
    };
    auto fcell = [&](int p) { return (H - 1 - p / W) * W + p % W; };
    auto fval = [&](int v) { return v && DIRV(v) % 2 == 0 ? VAL(KIND(v), 2 - DIRV(v)) : v; };
    int nopen = T[0].open > 0 ? 1 : 0;
    while (nopen < cube_n) {
        int x = -1;
        for (int i = 0; i < (int)T.size(); i++) if (T[i].kids.empty() && !T[i].refuted && T[i].mirror < 0 && T[i].open > 0 && (x < 0 || T[i].open > T[x].open)) x = i;
        if (x < 0) break;
        at1(x, true, bp, bv);
        nopen--;
        size_t t0n = T.size();
        if (bp < 0) T[x].open = 0;
        else if (!T[x].sym || (fcell(bp) == bp && fval(bv) == bv)) { add(x, {bp, bv, 1}, T[x].sym, -1); add(x, {bp, bv, 0}, T[x].sym, -1); }
        else {                                                          // x and its image x': (x, x'), (x, not x'), (not x, not x') kept
            int fp = fcell(bp), fv = fval(bv), a = add(x, {bp, bv, 1}, false, -1), b = add(x, {bp, bv, 0}, false, -1);
            if (fp != bp) { add(a, {fp, fv, 1}, true, -1); a = add(a, {fp, fv, 0}, false, -1); }
            add(b, {fp, fv, 1}, false, a); add(b, {fp, fv, 0}, true, -1);
        }
        for (size_t c = t0n; c < T.size(); c++) nopen += T[c].kids.empty() && !T[c].refuted && T[c].mirror < 0;
    }
    FILE* f = fopen(cube_out.c_str(), "w");
    if (!f) { fprintf(stderr, "cannot write %s\n", cube_out.c_str()); return; }
    fprintf(f, "{\"n\": %d, \"spec\": \"%s\", \"sha256\": \"%s\", \"W\": %d, \"H\": %d, \"NT\": %d, \"NY\": %d, \"DS\": %lld, ",
            cube_n, spec_path.c_str(), spec_sha.c_str(), W, H, NT, NY, DS);
    if (cube_flip) fprintf(f, "\"flip\": true, ");
    if (!cube_file.empty()) {                                           // a re-split: its parent leaf and that leaf's whole path
        fprintf(f, "\"parent_tree\": \"%s\", \"parent_leaf\": %d, \"root_lits\": [", cube_file.c_str(), cube_leaf);
        for (size_t k = 0; k < cube_lits.size(); k++) fprintf(f, "%s[%d, %d, %d]", k ? ", " : "", cube_lits[k][0], cube_lits[k][1], cube_lits[k][2]);
        fprintf(f, "], ");
    }
    fprintf(f, "\"nodes\": [\n");
    vector<int> leaves; int nref = 0, nmir = 0;
    for (int i = 0; i < (int)T.size(); i++) {
        if (T[i].kids.empty()) { leaves.push_back(i); nref += T[i].refuted; nmir += T[i].mirror >= 0; }
        fprintf(f, "  {\"id\": %d, \"parent\": %d, ", i, T[i].parent);
        if (T[i].parent < 0) fprintf(f, "\"lit\": null, "); else fprintf(f, "\"lit\": [%d, %d, %d], ", T[i].lit[0], T[i].lit[1], T[i].lit[2]);
        fprintf(f, "\"children\": [");
        for (size_t k = 0; k < T[i].kids.size(); k++) fprintf(f, "%s%d", k ? ", " : "", T[i].kids[k]);
        fprintf(f, "], \"refuted\": %s", T[i].refuted ? "true" : "false");
        if (T[i].mirror >= 0) fprintf(f, ", \"mirror\": %d", T[i].mirror);
        fprintf(f, "}%s\n", i + 1 < (int)T.size() ? "," : "");
    }
    fprintf(f, "], \"leaves\": [");
    for (size_t k = 0; k < leaves.size(); k++) fprintf(f, "%s%d", k ? ", " : "", leaves[k]);
    fprintf(f, "]}\n");
    fclose(f);
    printf("CUBES nodes %zu leaves %zu refuted %d open %d mirrored %d\n", T.size(), leaves.size(), nref, nopen, nmir);
}
// --dumpdeep N (RESEARCH 10.11 D1): every N restarts, print the deepest state reached since the last print (most tiles
// fixed at a conflict), one row per line, '??' where the tile is still open. Read-only: the search is unchanged.
int dumpdeep = 0;
static int dd_best = -1;
static vector<Mask> dd_dom;
static void dd_note() {
    int f = 0;
    for (int p = 0; p < N; p++) f += single(dom[p]);
    if (f > dd_best) { dd_best = f; dd_dom.assign(dom, dom + N); }
}
static void dd_print() {
    if (dd_best < 0) return;
    printf("DEEP restart %lld conflicts %lld fixed %d open %d\n", n_restarts, conflicts, dd_best, N - dd_best);
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            Mask m = dd_dom[y * W + x];
            if (!single(m)) printf("??");
            else if (!only(m)) printf("..");
            else printf("%c%d", KCH[KIND(only(m))], DIRV(only(m)));
        }
        printf("\n");
    }
    fflush(stdout);
    dd_best = -1;
}
static int cdcl_solve() {
    R_ON = true; curlvl = 0; decs.clear(); lvl_mark.clear();
    imp.clear(); bin1.clear(); bin1_n = 0; probeq.clear(); fill(pmark.begin(), pmark.end(), 0); rp_cursor = 0;   // the cache is per root
    memset(saved_phase, -1, sizeof saved_phase); copy(phase_seed.begin(), phase_seed.end(), saved_phase); lbdq.clear(); trq.clear(); lbdq_sum = lbd_sum = lbd_n = 0; trq_sum = 0;
    last_reduce = conflicts;
    CR_dec = true;
    if (!propagate()) { R_ON = false; return 0; }
    if (probe_depth >= 0) { if (!probe_all()) { R_ON = false; return 0; } if (timed_out) { R_ON = false; return 2; } }
    if (use_lcg && D < (1LL << 31) - 2) {
        if (!lcg_build()) { R_ON = false; return 0; }
        if (!wit_file.empty()) wit_ready = wit_build();
        if (flb_on) flb_index();
        lcg_on = true;
        if (!propagate()) { R_ON = false; return 0; }
    }
    if (!cube_file.empty()) {                                           // --cube: the leaf's root removals
        if (NT != cube_nt || NY != cube_ny || DS != cube_ds) { fprintf(stderr, "cube tree NT %d NY %d DS %lld, this run %d %d %lld: variable layout differs\n", cube_nt, cube_ny, cube_ds, NT, NY, DS); exit(2); }
        bool ch = false;
        for (auto& l : cube_lits) {
            if (l[0] < 0 || l[0] >= (lcg_on ? NT : N) || l[1] < 0 || l[1] >= NVAL) { fprintf(stderr, "cube literal out of range\n"); exit(2); }
            if (!setdom(l[0], l[2] ? dom[l[0]] & BIT(l[1]) : dom[l[0]] & ~BIT(l[1]), ch)) { R_ON = false; return 0; }
        }
        if (!propagate()) { R_ON = false; return 0; }
    }
    for (int q = 0; q < N; q++) rootdom[q] = dom[q];
    have_root = true;
    perm_nogoods = nogoods.size();
    long long db_limit = cdcl_db;
    size_t cs_k = 0, cs_mark0 = trail.size(); double cs_t = 0; long long cs_c0 = conflicts;
    auto el_now = [&]() { return chrono::duration<double>(chrono::steady_clock::now() - t0).count(); };
    auto cs_enter = [&]() -> bool {                                     // the leaf's path as level-1 decisions
        cs_cur = cs_paths[cs_k];
        curlvl = 1; decs.push_back({0, dom[0]}); lvl_mark.push_back(trail.size());   // placeholder: see cs_items
        CR_dec = true;
        return cube_apply(cs_cur);
    };
    auto cs_report = [&](const char* st) {
        double t = el_now();
        size_t z = (lvl_mark.empty() ? trail.size() : lvl_mark[0]) - cs_mark0;
        printf("CUBESEQ leaf %d %s time %.3f conflicts %lld uncertain %lld badreasons %lld lvl0 %zu nogoods %zu (cube %s leaf %d, %zu literals)\n",
               cs_leaves[cs_k], st, t - cs_t, conflicts - cs_c0, uncertain, bad_reasons, z, nogoods.size(), cs_file.c_str(), cs_leaves[cs_k], cs_paths[cs_k].size());
        fflush(stdout);
        cs_t = t; cs_c0 = conflicts;
    };
    // The current leaf is refuted (a conflict at level 1). No backjump goes below level 1 while a leaf is set, so tagged
    // nogoods never fire at level 0 (lvl0 in the report counts level-0 growth during the leaf: must be 0). Level 0 goes
    // back to its state at the leaf's start, the root caches go, the tagged nogoods go, and the untagged ones are
    // re-propagated from scratch. True once the next leaf is set; false when none is left.
    auto cs_refuted = [&]() -> bool {
        while (true) {
            cs_report("INFEASIBLE");
            undo(cs_mark0); decs.clear(); lvl_mark.clear(); curlvl = 0;
            imp.clear(); bin1.clear(); bin1_n = 0; probeq.clear(); fill(pmark.begin(), pmark.end(), 0); rp_cursor = 0;
            ng_tag.resize(nogoods.size(), 1);
            vector<char> drop(nogoods.size(), 0);
            for (size_t i = perm_nogoods; i < nogoods.size(); i++) { if (ng_tag[i]) { drop[i] = 1; cs_dropped++; } else cs_kept++; }
            ng_erase(drop);
            ng_rewatch = true; lf_all = true; reach_all = true; lcg_all = true;
            CR_dec = true;
            if (!propagate()) {                      // the spec with untagged nogoods fails at level 0: every leaf left
                cs_mark0 = trail.size();
                while (++cs_k < cs_paths.size()) cs_report("INFEASIBLE");
                return false;
            }
            cs_mark0 = trail.size();
            if (++cs_k == cs_paths.size()) return false;
            if (cs_enter()) return true;
        }
    };
    if (cs_on) {
        if (NT != cube_nt || NY != cube_ny || DS != cube_ds) { fprintf(stderr, "cube tree NT %d NY %d DS %lld, this run %d %d %lld: variable layout differs\n", cube_nt, cube_ny, cube_ds, NT, NY, DS); exit(2); }
        for (auto& c : cs_paths) for (auto& l : c)
            if (l[0] < 0 || l[0] >= (lcg_on ? NT : N) || l[1] < 0 || l[1] >= NVAL) { fprintf(stderr, "cube literal out of range\n"); exit(2); }
        ng_tag.assign(nogoods.size(), 0);
        if (!cs_enter() && !cs_refuted()) { R_ON = false; return 0; }
    }
    long long k = 0, since = 0, limit = base_fails * luby(k++);
    while (true) {
        nodes++; leaf_rate *= 0.999;
        if ((nodes & 15) == 0 && chrono::duration<double>(chrono::steady_clock::now() - t0).count() > timeout) timed_out = true;
        if (timed_out) { if (cs_on) cs_report("UNKNOWN"); R_ON = false; return 2; }
        int p = -1, v = -1;                                             // the open literal of most activity
        double best = -1;
        for (int q = YC0; q < LIT0; q++)                               // machines first: place the most active open Y
            if (!single(dom[q]) && max(vact[q * NVAL], vact[q * NVAL + 1]) > best) { best = max(vact[q * NVAL], vact[q * NVAL + 1]); p = q; v = 1; }
        int gm = grow_mode == 3 ? 1 + (n_restarts & 1) : grow_mode;
        if (gm && p < 0) for (int q = 0; q < N; q++) {
            if (single(dom[q])) continue;
            bool front = false;
            for (int e = 0; e < 4 && !front; e++) {
                int r = nb(q, gm == 1 ? OPP(e) : e);
                if (r < 0) front = portKind[q][gm == 1 ? OPP(e) : e] == (gm == 1 ? 1 : 2);
                else front = single(dom[r]) && dom[r] != BIT_E && (dom[r] & (gm == 1 ? PUSH[e] : ACC[e]));
            }
            if (front) for (Mask r = dom[q]; r; r &= r - 1) { int w = __builtin_ctz(r); if (vact[q * NVAL + w] > best) { best = vact[q * NVAL + w]; p = q; v = w; } }
        }
        for (int q = p < 0 ? 0 : NT; q < (lcg_on ? NT : N); q++) {
            if (single(dom[q])) continue;
            for (Mask r = dom[q]; r; r &= r - 1) { int w = __builtin_ctz(r); if (vact[q * NVAL + w] > best) { best = vact[q * NVAL + w]; p = q; v = w; } }
        }
        if (phase_on && p >= 0 && saved_phase[p] >= 0 && (dom[p] & BIT(saved_phase[p]))) v = saved_phase[p];   // phase saving
        if (p >= 0 && p < (int)phase_seed.size() && phase_seed[p] >= 0 && (dom[p] & BIT(phase_seed[p]))) v = phase_seed[p];   // sticky seed
        bool conflict = false;
        if (p < 0) {
            leaves++; leaf_rate += 0.001;                               // leaf_rate: leaves per node, decay 0.999
            conflict = true;
            if (lcg_on && !lcg_lp()) fail_by_code[5]++;                // exact reason instead of all decisions
            else {
                int r = leaf_check();
                if (r == 1 && all_on) {
                    all_report();
                    for (int m = 0; m < 2; m++) {
                        vector<pair<int, Mask>> ng;
                        for (int c = 0; c < N; c++) {
                            int v = only(dom[c]), y = c / W;
                            if (m && v) v = VAL(KIND(v), DIRV(v) == 0 ? 2 : DIRV(v) == 2 ? 0 : DIRV(v));
                            ng.push_back({m ? (H - 1 - y) * W + c % W : c, BIT(v)});
                        }
                        ng_lbd.resize(nogoods.size(), 0); ng_used.resize(nogoods.size(), 0); ng_tag.resize(nogoods.size(), 0);
                        ng_lbd.push_back(0); ng_used.push_back(conflicts); ng_tag.push_back(0);
                        nogoods.push_back(ng);
                    }
                    r = 0;
                }
                if (r == 1) { if (cs_on) cs_report("FOUND"); R_ON = false; return 1; }
                if (r < 0) uncertain++;
                CR_dec = true;
            }
        } else {
            Mask S = BIT(v);
            curlvl++; decs.push_back({p, S}); lvl_mark.push_back(trail.size());
            bool ch = false;
            deciding = true; setdom(p, S, ch); deciding = false;
            CR_dec = true;
            if (!propagate()) { conflict = true; fail_by_code[fail_code]++; if (fail_code == 0) fail0_split[lf_step]++; if (chk_every && !CR_dec) { in_prop = true; chk_take(CRp, true, -1, 0); in_prop = false; } if (wit_ready && !CR_dec) { in_prop = true; wit_check(CRp, -1, 0); in_prop = false; } if (CR_dec && gexplain) explain_global(fail_code); }
        }
        while (conflict) {
            conflicts++; fails++; since++;
            if (dumpdeep) dd_note();
            if (cs_on && curlvl <= 1) {                                 // the leaf fails at level 1 (or 0)
                if (!cs_refuted()) { R_ON = false; return 0; }
                conflict = false; since = 0;
                continue;
            }
            if (curlvl == 0) { R_ON = false; return 0; }
            vector<pair<int, Mask>> items; int bj;
            analyze(items, bj);
            if (cs_on && bj == 0) bj = 1;                               // level 0 stays fixed while a leaf is set
            size_t trail_now = trail.size();
            vector<int> ls;                                              // LBD: distinct levels, before the backjump
            for (auto& it : items) ls.push_back(hold_level(it));
            sort(ls.begin(), ls.end());
            int lbd = unique(ls.begin(), ls.end()) - ls.begin();
            undo(lvl_mark[bj]); decs.resize(bj); lvl_mark.resize(bj); curlvl = bj;
            if ((long long)(nogoods.size() - perm_nogoods) >= db_limit) {  // forget half (sound: only weaker)
                vector<size_t> ix;                                       // glue (lbd <= 2) stays; worst lbd, then oldest, go
                ng_lbd.resize(nogoods.size(), 0); ng_used.resize(nogoods.size(), 0);
                size_t ndrop = (nogoods.size() - perm_nogoods) / 2;
                if (db_tier2) {                                          // tiered: lbd <= db_tier2 used since the last
                    for (size_t i = perm_nogoods; i < nogoods.size(); i++)   // reduction also stays; of the rest the
                        if (ng_lbd[i] > 2 && !(ng_lbd[i] <= db_tier2 && ng_used[i] >= last_reduce)) ix.push_back(i);
                    stable_sort(ix.begin(), ix.end(), [](size_t x, size_t y) { return ng_used[x] != ng_used[y] ? ng_used[x] < ng_used[y] : ng_lbd[x] > ng_lbd[y]; });
                    ndrop = ix.size() / 2;                               // least recently used half goes
                    last_reduce = conflicts;
                } else {
                    for (size_t i = perm_nogoods; i < nogoods.size(); i++) if (ng_lbd[i] > 2) ix.push_back(i);
                    stable_sort(ix.begin(), ix.end(), [](size_t x, size_t y) { return ng_lbd[x] > ng_lbd[y]; });
                }
                vector<char> drop(nogoods.size(), 0);
                for (size_t t = 0; t < ix.size() && t < ndrop; t++) drop[ix[t]] = 1;
                ng_erase(drop);
                db_limit += cdcl_db / 4;                                 // grow, so a glue-heavy DB is not sorted every conflict
            }
            ng_lbd.resize(nogoods.size(), 0); ng_used.resize(nogoods.size(), 0);
            ng_lbd.push_back(lbd); ng_used.push_back(conflicts);
            ng_tag.resize(nogoods.size(), cs_on ? 1 : 0); ng_tag.push_back(cs_on && cs_tag);
            if (dupstat) dup_count(items);
            if (wit_ready) wit_clause(items);
            nogoods.push_back(items);
            learned_cdcl++; learned_cdcl_len += items.size();
            if (fail_code == 7) learned7++, learned7_len += items.size();
            vbump /= 0.98;
            if (vbump > 1e100) { for (auto& a : vact) a *= 1e-100; vbump *= 1e-100; }
            bool restart = since > limit;
            if (rglucose) {                           // glucose: recent LBD well above the overall average
                lbd_sum += lbd; lbd_n++;
                lbdq.push_back(lbd); lbdq_sum += lbd; if (lbdq.size() > 50) { lbdq_sum -= lbdq.front(); lbdq.pop_front(); }
                trq.push_back(trail_now); trq_sum += trail_now; if (trq.size() > 5000) { trq_sum -= trq.front(); trq.pop_front(); }
                if (conflicts > 10000 && lbdq.size() == 50 && trq.size() == 5000 && trail_now > 1.4 * trq_sum / 5000.0) { lbdq.clear(); lbdq_sum = 0; }   // block
                restart = lbdq.size() == 50 && lbdq_sum / 50.0 * 0.8 > (double)lbd_sum / lbd_n;
            }
            if (restart && curlvl > 0) {              // restart: back to the root, keep every nogood
                undo(lvl_mark[0]); decs.clear(); lvl_mark.clear(); curlvl = 0;
                since = 0; limit = base_fails * luby(k++); n_restarts++;
                if (dumpdeep && n_restarts % dumpdeep == 0) dd_print();
                lbdq.clear(); lbdq_sum = 0;
                if (cs_on) {                                            // the leaf's path, then probing under it
                    if (!(cs_enter() && reprobe()) && !cs_refuted()) { R_ON = false; return 0; }
                    if (timed_out) { cs_report("UNKNOWN"); R_ON = false; return 2; }
                } else {
                    if (!reprobe()) { R_ON = false; return 0; }
                    if (timed_out) { R_ON = false; return 2; }
                    if (inproc_on) inprocess();
                }
                if (cube_n && chrono::duration<double>(chrono::steady_clock::now() - t0).count() >= cube_warm) { cubegen(); R_ON = false; return 3; }
            }
            CR_dec = true;
            conflict = !propagate();
            if (conflict) { fail_by_code[fail_code]++; if (fail_code == 0) fail0_split[lf_step]++; }
            if (conflict && chk_every && !CR_dec) { in_prop = true; chk_take(CRp, true, -1, 0); in_prop = false; }
            if (conflict && wit_ready && !CR_dec) { in_prop = true; wit_check(CRp, -1, 0); in_prop = false; }
            if (conflict && CR_dec && gexplain) explain_global(fail_code);
        }
    }
}

// ------------------------------------------------------------------ input
// --necessity: local consequences of the necessity-only rules N2, N3 (RESEARCH 18.AH) as nogoods. Each forbids a piece
// that no necessity-only layout can hold; the rules themselves (the least fixed point) are checked by the driver.
//   N2: a splitter with neither side linked (one output, ahead: it is a T or a belt; or none: stuck).
//   N3: a T_o needs a splitter beside it pushing into its side (only a side push is an open side the belt B_o accepts).
//       A corner S_o (ahead and side o+3 not linked) needs a splitter on side o+3 pushing o+1 or ahead pushing o+2;
//       the same mirrored for side o+1.
// An edge with an output port is a link, so a nogood that needs that side unlinked is left out.
//   N4 (with storage): I_o directly behind O_o, with no other I_o behind it within reach of that exit, is an
//       unnecessary hop: the same layout with T_o T_o there (then belts where nothing needs blocking) has the same
//       links and flows in the same box (necform.py).
// --necessity3: the N2 and N3 nogoods only (no N4), for INFEASIBLE claims that rest on the N1-N3 lemma alone.
bool nec_on = false, nec_n4 = true;
static Mask SPUSH(int d) { Mask m = 0; for (int x = 0; x < 4; x++) if (x != OPP(d)) m |= BIT(VAL(KS, x)); return m; }
static void nec_clauses() {
    for (int p = 0; p < N; p++)
        for (int o = 0; o < 4; o++) {
            int sd[2] = {(o + 1) & 3, (o + 3) & 3};
            // item "side d of p is not linked", or false when it is a port
            auto unl = [&](int d, Mask extra, vector<pair<int, Mask>>& ng) {
                int q = nb(p, d);
                if (q < 0) return portKind[p][d] != 2;
                ng.push_back({q, (ALL & ~ACC[d]) & ~extra});
                return true;
            };
            vector<pair<int, Mask>> ng = {{p, BIT(VAL(KS, o))}};               // N2
            if (unl(sd[0], 0, ng) && unl(sd[1], 0, ng)) nogoods.push_back(ng);
            if (storage_on) {                                                   // N3, T_o
                ng = {{p, BIT(VAL(KT, o))}};
                for (int d : sd) { int r = nb(p, OPP(d)); if (r >= 0) ng.push_back({r, ALL & ~SPUSH(d)}); }
                nogoods.push_back(ng);
                int q = nb(p, o);                                               // N4
                if (q >= 0 && nec_n4) {
                    ng = {{p, BIT(VAL(KI, o))}, {q, BIT(VAL(KO, o))}};
                    for (int j = 1; j < REACH; j++) {
                        int r = nbn(p, OPP(o), j);
                        if (r < 0) break;
                        ng.push_back({r, ALL & ~BIT(VAL(KI, o))});
                    }
                    nogoods.push_back(ng);
                }
            }
            for (int k = 0; k < 2; k++) {                                       // N3, corner S_o with output sd[1-k]
                int e = sd[k];                                                  // the unlinked side
                ng = {{p, BIT(VAL(KS, o))}};
                if (unl(o, SPUSH(OPP(o)), ng) && unl(e, SPUSH(OPP(e)), ng)) nogoods.push_back(ng);
            }
        }
}
static Mask code_mask(const JV& c) {
    if (c.t == JV::NUL) return BIT_E;
    string s = c.str;
    if (s == "..") return BIT_E;
    int k = string(storage_on ? "BSIOT" : "BSIO").find(s[0]);
    if (k < 0) { fprintf(stderr, "unknown tile code %s\n", s.c_str()); exit(2); }
    if (s[1] == '?') return BIT(VAL(k, 0)) | BIT(VAL(k, 1)) | BIT(VAL(k, 2)) | BIT(VAL(k, 3));   // "S?": a splitter, any direction
    return BIT(VAL(k, s[1] - '0'));
}
static Port read_port(const JV& a) {
    Port pt;
    int x = a[0].i(), y = a[1].i();
    pt.cell = y * W + x;
    pt.d = a[2].i();
    pt.kind = a[3].str == "in" ? 1 : 2;
    memset(pt.vec, 0, sizeof pt.vec);
    pt.live = false;
    for (size_t c = 0; c < a[4].size(); c++) { pt.vec[c] = a[4][c].i() * (DS ? DS : 1); if (pt.vec[c] > 0) pt.live = true; }
    return pt;
}

static bool setup_ports(const vector<Port>& ports) {
    memset(portKind, 0, sizeof portKind);
    memset(portVec, 0, sizeof portVec);
    ins.clear(); outs.clear();
    for (int p = 0; p < N; p++) for (int c = 0; c < NC; c++) srcv[p][c] = 0;
    for (auto& pt : ports) {
        if (portKind[pt.cell][pt.d]) return false;     // two ports on one edge
        if (nb(pt.cell, pt.d) >= 0) { fprintf(stderr, "port not on the edge\n"); exit(2); }
        portKind[pt.cell][pt.d] = pt.kind;
        memcpy(portVec[pt.cell][pt.d], pt.vec, sizeof pt.vec);
        if (pt.kind == 1) { ins.push_back(pt); for (int c = 0; c < NC; c++) srcv[pt.cell][c] += pt.vec[c]; }
        else outs.push_back(pt);
    }
    return true;
}

// ---- machine geometry (bmsolver/machines.json) and placements
struct MRot { int o; vector<array<int, 2>> tiles; vector<array<int, 3>> ins, outs; };
map<int, vector<MRot>> mgeo;
vector<vector<int>> mrots;                                             // per type: allowed rotations, empty = all
static void load_geometry(const string& file) {
    ifstream f(file);
    if (!f) { fprintf(stderr, "cannot read %s (--machines-json)\n", file.c_str()); exit(2); }
    stringstream ss; ss << f.rdbuf();
    string txt = ss.str();
    JParser jp(txt);
    JV g = jp.parse();
    for (auto& kv : g.obj)
        for (auto& r : kv.second["rots"].arr) {
            MRot m; m.o = r["o"].i();
            for (auto& t : r["tiles"].arr) m.tiles.push_back({(int)t[0].i(), (int)t[1].i()});
            for (auto& t : r["inputs"].arr) m.ins.push_back({(int)t[0].i(), (int)t[1].i(), (int)t[2].i()});
            for (auto& t : r["outputs"].arr) m.outs.push_back({(int)t[0].i(), (int)t[1].i(), (int)t[2].i()});
            mgeo[atoi(kv.first.c_str())].push_back(m);
        }
}
// Every placement that fits on the active ports (model.py: inside, on no fixed tile), less the ones that can never be
// part of a valid layout: an output across the window edge needs an out port there wanting exactly make, and an in
// port straight into an input must carry one kind (pure feed).
static void setup_machines() {
    places.clear(); ywatch.clear();
    for (int p = 0; p < N; p++) { ycover[p].clear(); for (int d = 0; d < 4; d++) { macc[p][d].clear(); mpush[p][d].clear(); } }
    vector<char> fixd(N, 0);
    for (auto& ft : fixedTiles) fixd[ft.first] = 1;
    for (int t = 0; t < (int)mtypes.size(); t++)
        for (auto& r : mgeo[mtypes[t].bid]) {
            if (!mrots[t].empty() && find(mrots[t].begin(), mrots[t].end(), r.o) == mrots[t].end()) continue;
            for (int ay = -4; ay < H + 4; ay++)
                for (int ax = -4; ax < W + 4; ax++) {
                    Place pl{t, ax, ay, r.o, {}, {}, -1, -1};
                    auto cell = [&](int a, int b) { int x = ax + a, y = ay + b; return x < 0 || y < 0 || x >= W || y >= H ? -1 : y * W + x; };
                    bool ok = true;
                    for (auto& tt : r.tiles) { int c = cell(tt[0], tt[1]); if (c < 0 || fixd[c]) ok = false; else pl.tiles.push_back(c); }
                    if (!ok) continue;
                    pl.ot = cell(r.outs[0][0], r.outs[0][1]); pl.od = r.outs[0][2];
                    if (nb(pl.ot, pl.od) < 0) {
                        if (portKind[pl.ot][pl.od] != 2) continue;
                        for (int c = 0; c < NC; c++) if (portVec[pl.ot][pl.od][c] != mtypes[t].make[c]) ok = false;
                    }
                    for (auto& in : r.ins) {
                        int c = cell(in[0], in[1]), s = in[2], kinds = 0;
                        pl.ins.push_back({c, s});
                        if (nb(c, s) < 0 && portKind[c][s] == 1) for (int k = 0; k < NC; k++) kinds += portVec[c][s][k] > 0;
                        if (kinds > 1) ok = false;
                    }
                    if (ok) places.push_back(pl);
                }
        }
    NY = places.size(); LIT0 = YC0 + NY; NT = LIT0;
    if (LIT0 > MAXN) { fprintf(stderr, "too large: %d placements\n", NY); exit(2); }
    for (int y = 0; y < NY; y++) {
        auto& pl = places[y];
        int yc = YC0 + y;
        vector<int> w;
        for (int t : pl.tiles) ycover[t].push_back(yc);
        mpush[pl.ot][pl.od].push_back(yc);
        if (nb(pl.ot, pl.od) >= 0) w.push_back(nb(pl.ot, pl.od));
        for (auto& in : pl.ins) {
            macc[in.first][OPP(in.second)].push_back(yc);
            if (nb(in.first, in.second) >= 0) w.push_back(nb(in.first, in.second));
        }
        ywatch.push_back(w);
    }
}
// Clauses of the machine model, as root nogoods (the nogood DB propagates them with reasons):
// cover: Y -> each of its tiles is empty (so a piece rules Y out) and at most one Y per tile; output: Y -> the tile in
// front accepts the output direction, as a piece or a machine input (gamesim links a machine output straight into a
// machine input); ports: an out port's tile pushes across it, as a piece or a machine output, and an in port's tile
// accepts from it, as a piece or a machine input.
static void machine_clauses() {
    std::set<pair<int, int>> pairs;
    for (int y = 0; y < NY; y++) {
        auto& pl = places[y];
        int yc = YC0 + y;
        for (int t : pl.tiles) {
            nogoods.push_back({{yc, BIT(1)}, {t, ALL & ~BIT_E}});
            for (int z : ycover[t]) if (z > yc) pairs.insert({yc, z});
        }
        int q = nb(pl.ot, pl.od);
        if (q < 0) continue;
        vector<pair<int, Mask>> ng = {{yc, BIT(1)}, {q, ALL & ~ACC[pl.od]}};
        for (int z : macc[q][pl.od]) ng.push_back({z, BIT(0)});
        nogoods.push_back(ng);
    }
    for (auto& pr : pairs) nogoods.push_back({{pr.first, BIT(1)}, {pr.second, BIT(1)}});
    for (int p = 0; p < N; p++)
        for (int d = 0; d < 4; d++) {
            if (nb(p, d) >= 0 || !portKind[p][d]) continue;
            bool out = portKind[p][d] == 2;
            auto& ys = out ? mpush[p][d] : macc[p][OPP(d)];
            if (ys.empty()) continue;
            vector<pair<int, Mask>> ng = {{p, ALL & ~(out ? PUSH[d] : ACC[OPP(d)])}};
            for (int y : ys) ng.push_back({y, BIT(0)});
            nogoods.push_back(ng);
        }
}

static bool init_domains() {
    trail.clear(); trail_ev.clear(); trail_pool.clear(); evtrail.clear(); rpool.clear();
    for (int p = 0; p < N; p++) dom[p] = ALL;
    for (int y = YC0; y < LIT0; y++) dom[y] = BIT(0) | BIT(1);
    bool ch = false;
    for (auto& ft : fixedTiles) if (!setdom(ft.first, dom[ft.first] & ft.second, ch)) return false;
    for (auto& pr : premises) if (!setdom(pr.first, dom[pr.first] & ~pr.second, ch)) return false;   // --premises (checkreasons child)
    prem_clauses.clear();                                   // link items that also prune the child: a link literal, or a
    for (auto& L : leaf_prem) {                             // flow lower bound above 0 (no flow without the key)
        int p = L.p, d = L.d;
        bool present = L.c < 0 ? (L.mask & BIT(0)) != 0 : L.side == 1 && L.b > 0;
        if (!present && !(L.c < 0 && (L.kind == 0 || L.kind == 3))) continue;
        if (L.kind == 1 || L.kind == 2) { if (!setdom(p, dom[p] & BIT(VAL(L.kind == 1 ? KI : KO, d)), ch)) return false; }
        if (L.kind == 0 && nb(p, d) >= 0) {
            if (present) {                                                  // p pushes d, its neighbour accepts
                if (!setdom(p, dom[p] & PUSH[d], ch) || !setdom(nb(p, d), dom[nb(p, d)] & ACC[d], ch)) return false;
            } else prem_clauses.push_back({{p, PUSH[d]}, {nb(p, d), ACC[d]}});   // absent: not both (a nogood item is c in M)
        }
        if (L.kind == 3 && !present) {                                      // channel absent: no straddling I d / O d pair
            for (int n = 0; n < REACH && nbn(p, OPP(d), n) >= 0; n++)
                for (int m = 1; n + m <= REACH && nbn(p, d, m) >= 0; m++)
                    prem_clauses.push_back({{nbn(p, OPP(d), n), BIT(VAL(KI, d))}, {nbn(p, d, m), BIT(VAL(KO, d))}});
            continue;
        }
        if (L.kind == 3)                                                    // channel present: an I d at or behind p and
            for (int side = 0; side < 2; side++) {                          // an O d past p, each within REACH
                Pairs cl;
                Mask v = BIT(VAL(side ? KO : KI, d));
                for (int k = side; k < REACH + side; k++) {
                    int r = side ? nbn(p, d, k) : nbn(p, OPP(d), k);
                    if (r < 0) break;
                    if (dom[r] & v) cl.push_back({r, ALL & ~v});
                }
                if (cl.empty()) return false;
                if (cl.size() == 1) { if (!setdom(cl[0].first, dom[cl[0].first] & v, ch)) return false; }   // (else not all lack v)
                else prem_clauses.push_back(cl);
            }
    }
    for (int p = 0; p < N; p++)
        for (int d = 0; d < 4; d++) {                                  // (a machine there makes the tile empty)
            if (nb(p, d) >= 0) continue;
            if (portKind[p][d] == 2) { if (!setdom(p, dom[p] & (PUSH[d] | (mpush[p][d].empty() ? 0 : BIT_E)), ch)) return false; }
            else if (portKind[p][d] == 1) { if (!setdom(p, dom[p] & (ACC[OPP(d)] | (macc[p][OPP(d)].empty() ? 0 : BIT_E)), ch)) return false; }
        }
    trail.clear(); trail_ev.clear(); trail_pool.clear(); evtrail.clear(); rpool.clear();
    memset(ev_lvl, 0, sizeof(int) * LIT0 * NVAL);
    memset(ev_pos, -1, sizeof(int) * LIT0 * NVAL);
    ng_qhead = 0; ng_rewatch = true; lf_all = true; reach_all = true;
    return true;
}

static bool wit_build() {                              // --witness: tiles from the file; literals and flows once built
    ifstream f(wit_file);
    if (!f) { fprintf(stderr, "--witness: cannot read %s\n", wit_file.c_str()); exit(2); }
    wit.assign(max(NT, N), -1);
    string row;
    for (int y = 0; y < H && getline(f, row); y++)
        for (int x = 0; x < W && 2 * x + 1 < (int)row.size(); x++) {
            JV c; c.t = JV::STR; c.str = row.substr(2 * x, 2);
            wit[y * W + x] = __builtin_ctz(code_mask(c));
        }
    int bad = 0;
    for (int p = 0; p < N; p++) if (wit[p] < 0 || !(dom[p] & BIT(wit[p]))) bad++;
    vector<Mask> sv(dom, dom + N);
    for (int p = 0; p < N; p++) if (wit[p] >= 0) dom[p] = BIT(wit[p]);
    wit_cap = true;
    int ok = leaf_check();
    wit_cap = false;
    copy(sv.begin(), sv.end(), dom);
    int outb = 0;
    for (size_t j = 0; j < wit_flow.size() && j < fb[0].size(); j++)
        if (cmpq(wit_flow[j], Q(fb[0][j])) > 0 || cmpq(wit_flow[j], Q(fb[1][j])) < 0) outb++;
    printf("WITNESS %s: root excludes %d tiles, leaf_check %d, keys %zu, root bounds exclude %d flows\n", wit_file.c_str(), bad, ok,
           fkeys.size(), outb);
    return true;
}
static string chk_time = "5";                                       // --chktime: each child's limit in seconds
// --checkreasons: re-check the kept samples, one child at a time. Per rule: valid (child INFEASIBLE), invalid (FOUND:
// REASONFAIL), unknown (child UNKNOWN within --chktime, never counted as valid), skipped (an item on a pure-feed literal).
// Link-literal and flow-bound items go to the child as leaf filters, read on the finished grid with leaf_check's exact
// flows (not the LCG): such a reason is checked only at complete grids, so its child prunes less and more often ends UNKNOWN.
static void chk_run(int argc, char** argv) {
    static const int NR = 17;
    long long val[NR] = {}, inv[NR] = {}, unk[NR] = {}, skip[NR] = {}, withl[NR] = {}, withb[NR] = {};
    vector<string> base;
    for (int i = 1; i < argc; i++) {
        string a = argv[i];
        if (a == "--checkreasons" || a == "--chkcap" || a == "--chktime" || a == "--timeout" || a == "--premises") { i++; continue; }
        if (a == "--cube") { i += 2; continue; }
        if (a == "--reasoncorrupt" || a == "--reasoncorruptall" || a == "--checkmin" || a == "--dfs") continue;
        base.push_back(a);
    }
    const char* td = getenv("TMPDIR");
    string dir = td && *td ? td : "/tmp";
    int nfail = 0;
    for (size_t k = 0; k < chk_samples.size(); k++) {
        auto& S = chk_samples[k];
        Pairs prem = S.prem;
        if (chk_corrupt == 1 && !prem.empty()) prem.erase(prem.begin() + k % prem.size());
        if (chk_corrupt == 2) prem.clear();
        if (!S.conflict) prem.push_back({S.cell, ALL & ~S.removed});
        string lines; bool skipit = false; int nl = 0, nb2 = 0;
        for (auto& it : prem) {
            int c = it.first;
            if (c >= 0 && c < LIT0) { lines += "C " + to_string(c) + " " + to_string((unsigned long long)it.second) + "\n"; continue; }
            if (c >= LIT0) {                                        // a link literal (a pure-feed literal is skipped)
                if (c - LIT0 >= (int)lit_key.size()) { skipit = true; break; }
                auto& fk = fkeys[lit_key[c - LIT0]]; nl++;
                lines += "L " + to_string(fk.kind) + " " + to_string(fk.p) + " " + to_string(fk.d) + " " + to_string((unsigned long long)(it.second & 3)) + "\n";
                continue;
            }
            int j = (-1 - c) / 2, side = (-1 - c) % 2; auto& fk = fkeys[j / NC]; nb2++;   // the atom held: hi_j <= b or lo_j >= b
            lines += "B " + to_string(fk.kind) + " " + to_string(fk.p) + " " + to_string(fk.d) + " " + to_string(j % NC) + " " + to_string(side) + " " + to_string((long long)it.second) + "\n";
        }
        if (skipit) { skip[S.rule]++; continue; }
        if (nl) withl[S.rule]++;
        if (nb2) withb[S.rule]++;
        string fn = dir + "/bmown_chk_" + to_string(getpid()) + "_" + to_string(k) + ".txt";
        FILE* pf = fopen(fn.c_str(), "w");
        fputs(lines.c_str(), pf);
        fclose(pf);
        vector<string> args = {argv[0]};
        args.insert(args.end(), base.begin(), base.end());
        for (const char* x : {"--dfs", "--timeout", chk_time.c_str(), "--premises"}) args.push_back(x);
        args.push_back(fn);
        int fd[2];
        if (pipe(fd)) { perror("pipe"); exit(2); }
        fflush(stdout);
        pid_t pid = fork();
        if (pid == 0) {
            dup2(fd[1], 1); close(fd[0]); close(fd[1]);
            vector<char*> av; for (auto& x : args) av.push_back((char*)x.c_str()); av.push_back(nullptr);
            execv(argv[0], av.data()); _exit(127);
        }
        close(fd[1]);
        string out; char buf[4096]; ssize_t n;
        while ((n = read(fd[0], buf, sizeof buf)) > 0) out.append(buf, n);
        close(fd[0]);
        int st; waitpid(pid, &st, 0);
        size_t z = out.find("STATUS ");
        string res = z == string::npos ? "NONE" : out.substr(z + 7, out.find('\n', z) - z - 7);
        if (res == "INFEASIBLE") { val[S.rule]++; remove(fn.c_str()); }
        else if (res == "FOUND") {
            inv[S.rule]++; nfail++;
            printf("REASONFAIL rule %s %s cell %d mask %llu premises %zu file %s\n", CHK_NAME[S.rule], S.conflict ? "conflict" : "restrict",
                   S.cell, (unsigned long long)S.removed, prem.size(), fn.c_str());
        } else { unk[S.rule]++; remove(fn.c_str()); }
    }
    for (int r = 0; r < NR; r++)
        if (chk_seen[r]) printf("CHECKREASONS rule %s seen %lld sampled %lld valid %lld invalid %lld unknown %lld skipped %lld (with link items %lld, with bound items %lld)%s\n",
                                CHK_NAME[r], chk_seen[r], chk_taken[r], val[r], inv[r], unk[r], skip[r], withl[r], withb[r], chk_corrupt ? " (corrupted)" : "");
    printf("CHECKREASONS total samples %zu invalid %d\n", chk_samples.size(), nfail);
}

int main(int argc, char** argv) {
    for (int i = 2; i < argc; i++) if (string(argv[i]) == "--storage") { storage_on = true; NVAL = 21; ALL = (1u << 21) - 1; }
    init_masks();
    if (argc < 2) { fprintf(stderr, "usage: bmown spec.json [--timeout S] [--seed N]\n"); return 2; }
    string path = argv[1];
    for (int i = 2; i < argc; i++) {
        string a = argv[i];
        if (a == "--timeout" && i + 1 < argc) timeout = atof(argv[++i]);
        else if (a == "--seed" && i + 1 < argc) { rng.seed(atoi(argv[++i])); rnd_on = true; }
        else if (a == "--vnoise" && i + 1 < argc) {                     // portfolio seed: tie-breaks in the CDCL decision
            std::mt19937 g(atoi(argv[++i]));                                 // order only (tiny initial activities)
            for (auto& x : vact) x = 1e-9 * (g() & 0xffff);
        }
        else if (a == "--nolp") use_lp = false;
        else if (a == "--nocuts") lcg_cuts = false;
        else if (a == "--lpshare" && i + 1 < argc) lp_share = atof(argv[++i]);   // >= 1: no budget
        else if (a == "--lpk" && i + 1 < argc) lp_k = atof(argv[++i]);
        else if (a == "--dstrict" && i + 1 < argc) DS = max(0LL, atoll(argv[++i]));
        else if (a == "--nosat") use_sat = false;
        else if (a == "--nobounds") use_bounds = false;
        else if (a == "--lpsplit") lp_split = true;
        else if (a == "--probedepth" && i + 1 < argc) probe_depth = atoi(argv[++i]);
        else if (a == "--restarts") { use_restarts = true; rnd_on = true; }
        else if (a == "--learn") use_learn = true;
        else if (a == "--clpevery" && i + 1 < argc) cdcl_lpevery = atoi(argv[++i]);
        else if (a == "--cdcl") use_cdcl = true;
        else if (a == "--dfs") use_cdcl = false;
        else if (a == "--probelp") probe_lp = true;
        else if (a == "--gexpl") gexplain = true;
        else if (a == "--nolcg") use_lcg = false;
        else if (a == "--nolean") lcg_lean = false;
        else if (a == "--nomin") minmode = 0;
        else if (a == "--checkmin") checkmin = true;
        else if (a == "--checkreasons" && i + 1 < argc) chk_every = max(1, atoi(argv[++i]));
        else if (a == "--chkcap" && i + 1 < argc) chk_cap = atoi(argv[++i]);
        else if (a == "--chktime" && i + 1 < argc) chk_time = argv[++i];
        else if (a == "--witness" && i + 1 < argc) wit_file = argv[++i];
        else if (a == "--reasoncorrupt") chk_corrupt = 1;
        else if (a == "--reasoncorruptall") chk_corrupt = 2;
        else if (a == "--necessity") nec_on = true;
        else if (a == "--necessity3") nec_on = true, nec_n4 = false;
        else if (a == "--all") all_on = true;
        else if (a == "--block" && i + 1 < argc) {
            ifstream bf(argv[++i]); string l; vector<string> g;
            if (!bf) { fprintf(stderr, "cannot read %s\n", argv[i]); return 2; }
            while (getline(bf, l)) {
                l.erase(remove(l.begin(), l.end(), ' '), l.end());
                if (l.empty()) { if (!g.empty()) block_grids.push_back(g); g.clear(); } else g.push_back(l);
            }
            if (!g.empty()) block_grids.push_back(g);
        }
        else if (a == "--premises" && i + 1 < argc) {
            FILE* pf = fopen(argv[++i], "r"); char t; int c, k, p, d, sd; unsigned long long mk; long long b;
            if (!pf) { fprintf(stderr, "cannot read %s\n", argv[i]); return 2; }
            while (fscanf(pf, " %c", &t) == 1) {
                if (t == 'C' && fscanf(pf, "%d %llu", &c, &mk) == 2) premises.push_back({c, (Mask)mk});
                else if (t == 'L' && fscanf(pf, "%d %d %d %llu", &k, &p, &d, &mk) == 4) leaf_prem.push_back({k, p, d, -1, 0, 0, (Mask)mk});
                else if (t == 'B' && fscanf(pf, "%d %d %d %d %d %lld", &k, &p, &d, &c, &sd, &b) == 6) leaf_prem.push_back({k, p, d, c, sd, b, 0});
                else { fprintf(stderr, "bad premise line in %s\n", argv[i]); return 2; }
            }
            fclose(pf);
        }
        else if (a == "--minmode" && i + 1 < argc) minmode = atoi(argv[++i]);
        else if (a == "--phase") phase_on = true;
        else if (a == "--phaseseed" && i + 1 < argc) { phase_on = true; phase_file = argv[++i]; }
        else if (a == "--rglucose") rglucose = true;
        else if (a == "--rluby") rglucose = false;
        else if (a == "--dbtier" && i + 1 < argc) db_tier2 = atoi(argv[++i]);
        else if (a == "--bin1") bin1_on = true;
        else if (a == "--c1") c1_on = true;
        else if (a == "--flb") flb_on = true;
        else if (a == "--flbstats") flb_stats = true;
        else if (a == "--flbdump" && i + 1 < argc) { flb_on = true; flb_dump = fopen(argv[++i], "w"); }
        else if (a == "--dumpdeep" && i + 1 < argc) dumpdeep = atoi(argv[++i]);
        else if (a == "--inproc") inproc_on = true;
        else if (a == "--cubegen" && i + 1 < argc) cube_n = atoi(argv[++i]);
        else if (a == "--cubeflip") cube_flip = true;
        else if (a == "--warm" && i + 1 < argc) cube_warm = atof(argv[++i]);
        else if (a == "--out" && i + 1 < argc) cube_out = argv[++i];
        else if (a == "--cube" && i + 2 < argc) { cube_file = argv[++i]; cube_leaf = atoi(argv[++i]); }
        else if (a == "--cubeseq" && i + 2 < argc) {                   // FILE LEAVES: "a-b" or "a,b,c"
            cs_file = argv[++i]; string L = argv[++i];
            for (size_t k = 0; k < L.size();) {
                size_t e = L.find(',', k); if (e == string::npos) e = L.size();
                string t = L.substr(k, e - k); size_t d = t.find('-');
                if (d == string::npos) cs_leaves.push_back(atoi(t.c_str()));
                else for (int x = atoi(t.substr(0, d).c_str()); x <= atoi(t.substr(d + 1).c_str()); x++) cs_leaves.push_back(x);
                k = e + 1;
            }
            cs_on = !cs_leaves.empty();
        }
        else if (a == "--inproc-corrupt") inproc_on = inproc_corrupt = true;
        else if (a == "--reprobe-det" && i + 1 < argc) reprobe_det = atof(argv[++i]);
        else if (a == "--reprobe" && i + 1 < argc) reprobe_ratio = atof(argv[++i]);
        else if (a == "--cdcldb" && i + 1 < argc) cdcl_db = atoll(argv[++i]);
        else if (a == "--vorder" && i + 1 < argc) vorder = atoi(argv[++i]);
        else if (a == "--nolearnlp") learn_lp = false;
        else if (a == "--lpevery" && i + 1 < argc) lp_every = atoi(argv[++i]);
        else if (a == "--lpadapt" && i + 1 < argc) lp_gapmax = atoi(argv[++i]);
        else if (a == "--rbase" && i + 1 < argc) base_fails = atoll(argv[++i]);
        else if (a == "--wmode" && i + 1 < argc) wmode = atoi(argv[++i]);
        else if (a == "--branch" && i + 1 < argc) branch_mode = atoi(argv[++i]);
        else if (a == "--grow" && i + 1 < argc) grow_mode = atoi(argv[++i]);
        else if (a == "--dupstat") dupstat = true;
        else if (a == "--storage") {}                                  // read before init_masks (storage pieces T0-T3)
        else if (a == "--minsplit" && i + 1 < argc) min_split = atoi(argv[++i]);
        else if (a == "--minbranch" && i + 1 < argc) min_branch = atoi(argv[++i]);
        else if (a == "--lpmax" && i + 1 < argc) lp_maxvars = atoi(argv[++i]);
        else if (a == "--machines-json" && i + 1 < argc) geofile = argv[++i];
    }
    ifstream f(path);
    stringstream ss; ss << f.rdbuf();
    string txt = ss.str();
    JParser jp(txt);
    JV spec = jp.parse();
    spec_path = path; spec_sha = sha256(txt);
    if (cube_n && cube_out.empty()) { fprintf(stderr, "--cubegen needs --out\n"); return 2; }
    if (cube_flip && (!cube_n || !cube_file.empty())) { fprintf(stderr, "--cubeflip makes root trees only (--cubegen, no --cube)\n"); return 2; }
    // the leaf's path, root first; a re-split tree (made under --cube) first applies its parent leaf's path
    std::function<bool(const string&, int, int)> load_cube = [&](const string& file, int leaf, int depth) {
        ifstream cf(file); stringstream cs; cs << cf.rdbuf(); string ct = cs.str();
        JParser cp(ct); JV tree = cp.parse();
        if (depth > 16) { fprintf(stderr, "cube trees nest too deep\n"); return false; }
        if (!tree.has("sha256") || tree["sha256"].str != spec_sha) { fprintf(stderr, "cube tree %s is for another spec (sha256)\n", file.c_str()); return false; }
        if (cube_nt >= 0 && (tree["NT"].i() != cube_nt || tree["NY"].i() != cube_ny || tree["DS"].i() != cube_ds)) { fprintf(stderr, "nested cube trees differ in layout\n"); return false; }
        cube_nt = tree["NT"].i(); cube_ny = tree["NY"].i(); cube_ds = tree["DS"].i();
        if (tree["W"].i() != spec["W"].i() || tree["H"].i() != spec["H"].i()) { fprintf(stderr, "cube tree box differs\n"); return false; }
        if (all_on) {                                                   // --all lists plain root trees only (auditor A1, A2)
            if (tree.has("parent_tree")) { fprintf(stderr, "--all with --cube takes root trees only: %s is a re-split (parent_tree)\n", file.c_str()); return false; }
            bool mir = tree.has("flip") && tree["flip"].t == JV::BOOL && tree["flip"].b;
            for (size_t k = 0; !mir && tree.has("nodes") && k < tree["nodes"].size(); k++) mir = tree["nodes"][k].has("mirror");
            if (mir) { fprintf(stderr, "--all with --cube takes plain trees only: %s is a --cubeflip tree (its mirror leaves are never listed)\n", file.c_str()); return false; }
        }
        if (!tree.has("leaves") || leaf < 0 || leaf >= (int)tree["leaves"].size()) { fprintf(stderr, "no leaf %d in %s\n", leaf, file.c_str()); return false; }
        if (tree.has("parent_tree")) {
            if (!load_cube(tree["parent_tree"].str, tree["parent_leaf"].i(), depth + 1)) return false;
            auto& rl = tree["root_lits"];
            bool same = rl.size() == cube_lits.size();
            for (size_t k = 0; same && k < rl.size(); k++) same = rl[k][0].i() == cube_lits[k][0] && rl[k][1].i() == cube_lits[k][1] && rl[k][2].i() == cube_lits[k][2];
            if (!same) { fprintf(stderr, "cube tree %s: root_lits differ from its parent leaf's path\n", file.c_str()); return false; }
        }
        vector<array<int, 3>> own;
        for (int x = tree["leaves"][leaf].i(); tree["nodes"][x]["parent"].i() >= 0; x = tree["nodes"][x]["parent"].i()) {
            auto& l = tree["nodes"][x]["lit"];
            own.push_back({(int)l[0].i(), (int)l[1].i(), (int)l[2].i()});
        }
        cube_lits.insert(cube_lits.end(), own.rbegin(), own.rend());
        return true;
    };
    if (!cube_file.empty() && !load_cube(cube_file, cube_leaf, 0)) return 2;
    if (cs_on) {
        if (!cube_file.empty() || cube_n || inproc_on || bin1_on) { fprintf(stderr, "--cubeseq excludes --cube, --cubegen, --inproc and --bin1\n"); return 2; }
        for (int lf : cs_leaves) { cube_lits.clear(); if (!load_cube(cs_file, lf, 0)) return 2; cs_paths.push_back(cube_lits); }
        cube_lits.clear();
    }
    // --all with --cube FILE i lists the layouts of leaf i only (its path as root removals, as for INFEASIBLE). The
    // leaves of a plain root tree (load_cube refuses flip trees and re-splits under --all) split every assignment into
    // exactly one leaf (cubecheck.py), so the leaves' lists together are the box's list; a layout and its mirror may
    // come from two leaves (allsol keeps one per pair).
    if (all_on && (!use_cdcl || cs_on || cube_n)) { fprintf(stderr, "--all needs CDCL and no --cubeseq or --cubegen\n"); return 2; }
    if (cs_on && (spec.has("port_options") || !use_cdcl)) { fprintf(stderr, "cubes need CDCL and fixed ports\n"); return 2; }
    if ((cube_n || !cube_file.empty()) && (spec.has("port_options") || !use_cdcl)) { fprintf(stderr, "cubes need CDCL and fixed ports\n"); return 2; }
    W = spec["W"].i(); H = spec["H"].i(); N = W * H; NT = N; YC0 = LIT0 = N;
    if (N > MAXN) { fprintf(stderr, "too large\n"); return 2; }
    nb_init();
    D = spec["D"].i() * (DS ? DS : 1); NC = spec.has("ncom") ? spec["ncom"].i() : 1;
    if (N > MAXN || NC > MAXC) { fprintf(stderr, "too large\n"); return 2; }
    if (spec.has("ports")) for (auto& a : spec["ports"].arr) fixedPorts.push_back(read_port(a));
    if (spec.has("fixed")) for (auto& a : spec["fixed"].arr) fixedTiles.push_back({(int)(a[1].i() * W + a[0].i()), code_mask(a[2])});
    if (!phase_file.empty()) {                      // text grid, W two-character codes per row ('..' empty)
        ifstream f(phase_file); string row;
        phase_seed.assign(N, -1);
        for (int y = 0; y < H && getline(f, row); y++)
            for (int x = 0; x < W && 2 * x + 1 < (int)row.size(); x++) {
                JV c; c.t = JV::STR; c.str = row.substr(2 * x, 2);
                if (c.str != "??") phase_seed[y * W + x] = __builtin_ctz(code_mask(c));
            }
    }
    if (spec.has("machines") && spec["machines"].size()) {
        if (spec.has("closed_edges") && spec["closed_edges"].b) { fprintf(stderr, "closed_edges is not supported\n"); return 2; }
        if (!use_cdcl || !use_lcg || !DS) { fprintf(stderr, "machines need CDCL, LCG and --dstrict\n"); return 2; }
        if (geofile.empty()) { string a0 = argv[0]; size_t k = a0.rfind('/'); geofile = (k == string::npos ? string(".") : a0.substr(0, k)) + "/../bmsolver/machines.json"; }
        load_geometry(geofile);
        for (auto& m : spec["machines"].arr) {
            MType t{(int)m["bid"].i(), (int)m["count"].i(), {}, {}};
            for (size_t c = 0; c < m["need"].size(); c++) t.need[c] = m["need"][c].i() * DS;
            for (size_t c = 0; c < m["make"].size(); c++) { t.make[c] = m["make"][c].i() * DS; if (t.make[c] > 0) made[c] = true; }
            if (!mgeo.count(t.bid)) { fprintf(stderr, "unknown machine %d\n", t.bid); return 2; }
            if (m.has("partial") && m["partial"].b) { fprintf(stderr, "partial machines are not supported\n"); return 2; }
            for (auto& r : mgeo[t.bid]) if (r.outs.size() != 1 || r.ins.empty()) { fprintf(stderr, "machine %d: one output and some input needed\n", t.bid); return 2; }
            vector<int> rots;
            if (m.has("rots") && m["rots"].t == JV::ARR) for (auto& o : m["rots"].arr) rots.push_back(o.i());
            mtypes.push_back(t); mrots.push_back(rots);
        }
    }
    if (spec.has("port_options"))
        for (auto& g : spec["port_options"].arr) {
            vector<vector<Port>> grp;
            for (auto& opt : g.arr) { vector<Port> o; for (auto& a : opt.arr) o.push_back(read_port(a)); grp.push_back(o); }
            portGroups.push_back(grp);
        }
    t0 = chrono::steady_clock::now();
    vector<int> sel(portGroups.size(), 0);
    bool exhaustive = true, done = false;
    vector<int> foundSel;
    while (!done) {
        vector<Port> ports = fixedPorts;
        for (size_t g = 0; g < portGroups.size(); g++) for (auto& pt : portGroups[g][sel[g]]) ports.push_back(pt);
        if (setup_ports(ports) && (setup_machines(), init_domains())) {
            c1_init();
            nogoods.clear(); ng_lbd.clear(); ng_used.clear(); ng_rewatch = true;
            machine_clauses();
            nogoods.insert(nogoods.end(), prem_clauses.begin(), prem_clauses.end());   // --premises
            for (auto& bg : block_grids) {                                              // --block
                vector<pair<int, Mask>> ng;
                for (int y = 0; y < H && y < (int)bg.size() && ng.size() == (size_t)(y * W); y++) {
                    if ((int)bg[y].size() != 2 * W) break;
                    for (int x = 0; x < W; x++) {
                        string c = bg[y].substr(2 * x, 2);
                        int k = string(storage_on ? "BSIOT" : "BSIO").find(c[0]);
                        if (c == "..") ng.push_back({y * W + x, BIT_E});
                        else if (k >= 0 && c[1] >= '0' && c[1] <= '3') ng.push_back({y * W + x, BIT(VAL(k, c[1] - '0'))});
                        else break;
                    }
                }
                if (ng.size() != (size_t)N || (int)bg.size() != H) { fprintf(stderr, "--block: a grid is not %dx%d tiles\n", W, H); return 2; }
                nogoods.push_back(ng);
            }
            if (nec_on) nec_clauses();
            if (!wit_file.empty()) { wit_flow.clear(); wit_ready = wit_build(); }
            have_root = false; probed_root = false;
            int r = 0;
            long long k = 0;
            all_sel = sel;
            if (use_cdcl) { r = cdcl_solve(); lcg_on = false; }
            if (r == 3) { printf("STATUS CUBES\n"); return 0; }
            while (!use_cdcl) {
                restart_now = false; path.clear();
                restart_limit = base_fails * luby(k++);
                fails_at_restart = fails;
                r = dfs();
                if (r != 2 || timed_out) break;
                n_restarts++;
            }
            if (r == 1) { found = true; foundSel = sel; break; }
            if (timed_out) { exhaustive = false; break; }
        }
        // next combination
        size_t g = 0;
        while (g < sel.size()) { if (++sel[g] < (int)portGroups[g].size()) break; sel[g] = 0; g++; }
        if (g == sel.size()) done = true;
    }
    double el = chrono::duration<double>(chrono::steady_clock::now() - t0).count();
    if (all_on) {
        printf(exhaustive && uncertain == 0 ? "STATUS ALLDONE %lld\n" : "STATUS UNKNOWN %lld\n", all_found);
        if (!cube_file.empty()) printf("SCOPE cube %s leaf %d only (%zu root literals)\n", cube_file.c_str(), cube_leaf, cube_lits.size());
    }
    else if (found) {
        printf("STATUS FOUND\n");
        for (int y = 0; y < H; y++) {
            for (int x = 0; x < W; x++) {
                int v = only(dom[y * W + x]);
                if (v == 0) printf("..");
                else printf("%c%d", KCH[KIND(v)], DIRV(v));
            }
            printf("\n");
        }
        vector<int> ym(N, -1);
        for (int y = 0; y < NY; y++) if (dom[YC0 + y] == BIT(1)) for (int t : places[y].tiles) ym[t] = y;
        int m2m = 0;
        for (int y = 0; y < NY; y++) {
            if (dom[YC0 + y] != BIT(1)) continue;
            printf("MACHINE %d %d %d %d\n", places[y].type, places[y].ax, places[y].ay, places[y].o);
            int q = nb(places[y].ot, places[y].od);
            if (q >= 0 && ym[q] >= 0 && mach_side_at(ym[q], q, places[y].od) >= 0) m2m++;
        }
        if (m2m) printf("UNCONFIRMED %d machine-to-machine links (not confirmed in game)\n", m2m);
        printf("OPTIONS");
        for (int s : foundSel) printf(" %d", s);
        printf("\n");
    } else if (exhaustive && uncertain == 0) {
        printf("STATUS INFEASIBLE\n");
        if (!cube_file.empty()) printf("SCOPE cube %s leaf %d only (%zu root literals)\n", cube_file.c_str(), cube_leaf, cube_lits.size());
        if (cs_on) printf("SCOPE cubeseq %s, the %zu leaves listed above only (carry-over rule: untagged nogoods)\n", cs_file.c_str(), cs_leaves.size());
        if (!mtypes.empty()) printf("SCOPE belts, splitters, undergrounds and whole machines (no arms%s or partial machines), pinned ports, real flows\n", storage_on ? "" : ", storage");
        if (storage_on) printf("SCOPE storage pieces allowed (T: fed from behind only, out ahead)\n");
    }
    else printf("STATUS UNKNOWN\n");
    printf("TIME %.3f NODES %lld FAILS %lld LEAVES %lld UNCERTAIN %lld LP %lld/%lld/%lld/%lld RESTARTS %lld NOGOODS %zu PROBES %lld/%lld LEARNED %lld/%lld BOUNDS %lld/%lld/%lld EXACT\n", el, nodes, fails, leaves, uncertain, lp_calls, lp_prunes, lp_cert_fail, lp_warm, n_restarts, nogoods.size(), probes, probe_removed, learned, learn_checks, bnd_calls, bnd_fails, bnd_filters);
    if (use_cdcl) printf("CDCL conflicts %lld learned %lld avglen %.1f badreasons %lld gexpl %lld/%lld lcg %lld/%lld lp %lld/%lld/%lld mindrop %lld/%lld reprobe %lld/%lld %.1fs\n", conflicts, learned_cdcl, learned_cdcl ? (double)learned_cdcl_len / learned_cdcl : 0.0, bad_reasons, gexpl, gexpl_checks, lcg_props, lcg_fails, lcglp_calls, lcglp_prunes, lcglp_warm, min_dropped, bin_dropped, rp_probes, rp_fixed, reprobe_time);
    if (c1_on) printf("C1 lines %zu fails %lld forces %lld\n", c1lines.size(), c1_fails, c1_forces);
    if (min_split) printf("MINSPLIT %d fails %lld forces %lld (FAIL0SPLIT minsplit %lld)\n", min_split, ms_fails, ms_forces, fail0_split[7]);
    if (min_branch) printf("MINBRANCH %d fails %lld forces %lld (FAIL0SPLIT minbranch %lld)\n", min_branch, mb_fails, mb_forces, fail0_split[8]);
    if (cs_on) printf("CUBESEQ kept %lld dropped %lld\n", cs_kept, cs_dropped);
    if (checkmin) printf("CHECKMIN checked %lld fail %lld items %lld\n", val_checked, val_fail, val_fail_items);
    if (chk_every) chk_run(argc, argv);
    if (inproc_on) printf("INPROC calls %lld rootdel %lld rootitems %lld subsumed %lld strengthened %lld itemsremoved %lld checked %lld fail %lld\n", ip_calls, ip_rootdel, ip_rootitems, ip_sub, ip_str, ip_strrem, ip_chk, ip_chkfail);
    if (flb_on || flb_stats) printf("FLB calls %lld hits %lld used %lld items %.1f lcg %.1f learned7 %lld avglen7 %.1f\n", flb_calls, flb_hits, flb_used, flb_used ? (double)flb_items_sum / flb_used : 0.0, flb_used ? (double)flb_lcg_sum / flb_used : 0.0, learned7, learned7 ? (double)learned7_len / learned7 : 0.0);
    if (flb_dump) fclose(flb_dump);
    if (!wit_file.empty()) {
        for (int r = 0; r < 17; r++)
            if (wit_chk[r] || wit_on[r] || wit_onbad[r])
                printf("WITNESS rule %s checked %lld live %lld fail %lld unknown %lld on_witness %lld fail %lld\n", CHK_NAME[r], wit_chk[r], wit_live[r],
                       wit_bad[r], wit_unk[r], wit_on[r], wit_onbad[r]);
        printf("WITNESS learned %lld fail %lld unknown %lld\n", wit_ng, wit_ngbad, wit_ngunk);
        printf("WITNESS propagations on the witness %lld (flow_lb %s, flow_ub %s)\n", wit_props, use_cdcl && lcg_lean && use_lcg ? "off" : "on",
               use_cdcl && lcg_lean && use_lcg ? "off" : use_sat ? "on" : "off");
    }
    printf("FAILCODES"); for (int i = 0; i < 8; i++) printf(" %lld", fail_by_code[i]); printf("\n");
    if (use_cdcl) printf("FAIL0SPLIT support %lld unit %lld count %lld c1 %lld sat %lld outsplit %lld nogood %lld\n", fail0_split[0], fail0_split[1], fail0_split[2], fail0_split[3], fail0_split[4], fail0_split[5], fail0_split[6]);
    if (dupstat) {
        printf("DUPSTAT learned %lld exact %lld (%.2f%%) interior %lld translate %lld (%.2f%% of interior) bbox", learned_cdcl, dup_exact, learned_cdcl ? 100.0 * dup_exact / learned_cdcl : 0.0, dup_interior, dup_trans, dup_interior ? 100.0 * dup_trans / dup_interior : 0.0);
        for (int i = 0; i < 10; i++) printf(" %d%s:%lld", i + 1, i == 9 ? "+" : "", dup_bbox[i]); printf("\n");
    }
    if (learned) printf("AVG_NOGOOD_LEN %.1f\n", (double)learned_len / learned);
    return 0;
}
