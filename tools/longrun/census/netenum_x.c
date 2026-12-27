/* netenum_x: census/netenum_c with exact arithmetic (RESEARCH 18.G2 (i)). The flow solve and every pruning test use
   exact rationals (__int128 numerator/denominator, reduced; a part over 2^62 aborts with exit 3), not doubles with a tolerance, so a
   network is pruned only when the test fails exactly. Everything else (rules, order, canonical form) is netenum_c's.
   Exhaustive N:M balancing-network enumerator (flow level, merge trees collapsed). Same rules as netcensus.py:
   n inputs (rate r = min(1, m/n)), S splitters (2- or 3-way), m outputs; every arc -> one sink; no self slot;
   no splitter with all slots into one sink; every splitter input <= 1 belt; output b gets exactly 1/m of each input.
   BFS discovery labelling + sorted targets within an arc group; prune with partial-flow lower bounds.
   Prints raw solutions "k: ... | t: ..." (t codes: j for splitter j, S+b for output b).
   usage: netenum_c n m S [timeout_s] [maxk] [shard K i depth d [sub K2 i2 depth d2]] [countprefixes d]
   shard: keep only the search prefixes at depth d (calls of rec(d), in DFS order) with index = i mod K; sub splits a
   shard the same way at a deeper depth d2. A network can be found in several shards under different labels, so shard
   output lines end with " | c: <canonical key>" and the census is the union of the shards' distinct keys.
   countprefixes d: count the prefixes at depth d and stop.
*/
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include <time.h>

#define MAXS 12
#define MAXN 8
#define MAXA (MAXN + 3 * MAXS)
static int n, m, S, maxk = 3;
static double r;
static int K[MAXS];
static int qtype[MAXA], qa[MAXA], qslot[MAXA], qlen;
static int tgt[MAXA];
static int disc, odisc;
static double cnt[MAXS][MAXS], Bin[MAXS][MAXN];
static double ocin[MAXN][MAXN];   /* ocin[b][i] input arcs into output b */
static double ocs[MAXN][MAXS];    /* slots of splitter l into output b */
static double Y[MAXS][MAXN];
static long long nodes = 0, nsol = 0;
static double deadline;
static int timed_out = 0;
static int shK = 0, shI, shD, subK = 0, subI, subD, cpD = -1;
static long long pc1 = 0, pc2 = 0;
#define EPS 1e-9

typedef __int128 I;
typedef struct { I p, q; } Q;                       /* p / q, q > 0, gcd 1 */
static I gcdi(I a, I b) { if (a < 0) a = -a; if (b < 0) b = -b; while (b) { I t = a % b; a = b; b = t; } return a; }
static const I LIM = (I)1 << 62;                  /* inputs below 2^62: every product < 2^124, every sum of two < 2^125 */
static Q mk(I p, I q) {
    if (q < 0) { p = -p; q = -q; }
    I g = gcdi(p, q); if (g > 1) { p /= g; q /= g; }
    if (p > LIM || -p > LIM || q > LIM) { fprintf(stderr, "netenum_x: rational overflow\n"); exit(3); }
    Q r = {p, q}; return r;
}
static Q qi(long long v) { return mk(v, 1); }
static Q add(Q a, Q b) { return mk(a.p * b.q + b.p * a.q, a.q * b.q); }
static Q sub(Q a, Q b) { return mk(a.p * b.q - b.p * a.q, a.q * b.q); }
static Q mul(Q a, Q b) { return mk(a.p * b.p, a.q * b.q); }
static Q dvd(Q a, Q b) { return mk(a.p * b.q, a.q * b.p); }
static int cmpq(Q a, Q b) { I l = a.p * b.q, r = b.p * a.q; return l < r ? -1 : l > r; }
static Q YQ[MAXS][MAXN];
static long long ci(double v) { return (long long)llround(v); }   /* the count arrays hold small integers */

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

static int flows(void) {
    int d = disc;
    static Q A[MAXS][MAXS + MAXN];
    for (int j = 0; j < d; j++) {
        for (int l = 0; l < d; l++) A[j][l] = sub(qi(j == l), mk(ci(cnt[j][l]), K[l]));
        for (int i = 0; i < n; i++) A[j][d + i] = qi(ci(Bin[j][i]));
    }
    for (int c = 0; c < d; c++) {
        int p = c;
        while (p < d && A[p][c].p == 0) p++;
        if (p == d) return 0;                    /* singular, exactly */
        if (p != c) for (int x = 0; x < d + n; x++) { Q t = A[c][x]; A[c][x] = A[p][x]; A[p][x] = t; }
        Q pv = A[c][c];
        for (int x = c; x < d + n; x++) A[c][x] = dvd(A[c][x], pv);
        for (int rr = 0; rr < d; rr++) if (rr != c && A[rr][c].p != 0) {
            Q f = A[rr][c];
            for (int x = c; x < d + n; x++) A[rr][x] = sub(A[rr][x], mul(f, A[c][x]));
        }
    }
    Q rq = n > m ? mk(m, n) : qi(1);
    for (int j = 0; j < d; j++) {
        Q tot = qi(0);
        for (int i = 0; i < n; i++) {
            Q v = A[j][d + i];
            if (v.p < 0) return 0;
            YQ[j][i] = v; tot = add(tot, v);
        }
        if (tot.p == 0) return 0;               /* every discovered splitter is fed: must carry flow */
        if (cmpq(mul(rq, tot), qi(1)) > 0) return 0;
    }
    return 1;
}

static int outs_ok(int exact) {
    Q lim = mk(1, m);
    for (int b = 0; b < m; b++)
        for (int i = 0; i < n; i++) {
            Q t = qi(ci(ocin[b][i]));
            for (int l = 0; l < disc; l++) if (ocs[b][l] != 0) t = add(t, mk(ci(ocs[b][l]) * YQ[l][i].p, YQ[l][i].q * K[l]));
            int c = cmpq(t, lim);
            if (exact ? c != 0 : c > 0) return 0;
        }
    return 1;
}


/* ---------- canonical form: BFS relabelling, branch over orders of new labels within a group, keep min ---------- */
static int CS_lab[MAXS], CO_lab[MAXN];   /* original splitter/output -> canonical label (-1 none) */
static int best[MAXA + MAXS + 8], cur[MAXA + MAXS + 8], bestlen, have_best;
static int gtg[MAXS + 1][3 * MAXN + 3], gsz[MAXS + 1];   /* group g: 0 = inputs, 1+j = splitter j (original) */
static int c_ns, c_no, c_order[MAXS];   /* canonical label -> original splitter */

static int cmp_int(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }

static void canon_rec(int gi, int clen);
/* process group of canonical splitter gi-1 (gi = 0: inputs) */
static void canon_group(int gi, int clen, int *news, int nn, int *newo, int no, int depth_s, int depth_o) {
    /* permute new splitters then new outputs (simple recursive permutation by choosing next) */
    if (depth_s < nn) {
        for (int x = depth_s; x < nn; x++) {
            int t = news[x]; news[x] = news[depth_s]; news[depth_s] = t;
            CS_lab[news[depth_s]] = c_ns; c_order[c_ns] = news[depth_s]; c_ns++;
            canon_group(gi, clen, news, nn, newo, no, depth_s + 1, depth_o);
            c_ns--; CS_lab[news[depth_s]] = -1;
            t = news[x]; news[x] = news[depth_s]; news[depth_s] = t;
        }
        return;
    }
    if (depth_o < no) {
        for (int x = depth_o; x < no; x++) {
            int t = newo[x]; newo[x] = newo[depth_o]; newo[depth_o] = t;
            CO_lab[newo[depth_o]] = c_no; c_no++;
            canon_group(gi, clen, news, nn, newo, no, nn, depth_o + 1);
            c_no--; CO_lab[newo[depth_o]] = -1;
            t = newo[x]; newo[x] = newo[depth_o]; newo[depth_o] = t;
        }
        return;
    }
    /* all labelled: write sorted labels of this group */
    int g = gi == 0 ? 0 : 1 + c_order[gi - 1];
    int tmp[3 * MAXN + 3];
    for (int x = 0; x < gsz[g]; x++) { int t = gtg[g][x]; tmp[x] = t < S ? CS_lab[t] : S + CO_lab[t - S]; }
    qsort(tmp, gsz[g], sizeof(int), cmp_int);
    int c2 = clen;
    if (gi > 0) cur[c2++] = 100 + K[c_order[gi - 1]];
    for (int x = 0; x < gsz[g]; x++) cur[c2++] = tmp[x];
    /* prune: compare prefix with best */
    if (have_best) {
        for (int x = 0; x < c2; x++) {
            if (cur[x] < best[x]) break;
            if (cur[x] > best[x]) return;
        }
    }
    canon_rec(gi + 1, c2);
}

static void canon_rec(int gi, int clen) {
    if (gi > S) {
        if (!have_best || memcmp(cur, best, clen * sizeof(int)) < 0) {   /* lexicographic (same length always) */
            int lt = 0;
            if (!have_best) lt = 1;
            else for (int x = 0; x < clen; x++) { if (cur[x] != best[x]) { lt = cur[x] < best[x]; break; } }
            if (lt) { memcpy(best, cur, clen * sizeof(int)); bestlen = clen; have_best = 1; }
        }
        return;
    }
    int g = gi == 0 ? 0 : 1 + c_order[gi - 1];
    int news[MAXS], nn = 0, newo[MAXN], no = 0;
    for (int x = 0; x < gsz[g]; x++) {
        int t = gtg[g][x];
        if (t < S) { if (CS_lab[t] < 0) { int dup = 0; for (int y = 0; y < nn; y++) if (news[y] == t) dup = 1; if (!dup) news[nn++] = t; } }
        else { if (CO_lab[t - S] < 0) { int dup = 0; for (int y = 0; y < no; y++) if (newo[y] == t - S) dup = 1; if (!dup) newo[no++] = t - S; } }
    }
    canon_group(gi, clen, news, nn, newo, no, 0, 0);
}

static void canonical(void) {
    for (int g = 0; g <= S; g++) gsz[g] = 0;
    for (int a = 0; a < qlen; a++) {
        int g = qtype[a] == 0 ? 0 : 1 + qa[a];
        gtg[g][gsz[g]++] = tgt[a];
    }
    for (int j = 0; j < S; j++) CS_lab[j] = -1;
    for (int b = 0; b < m; b++) CO_lab[b] = -1;
    c_ns = 0; c_no = 0; have_best = 0;
    canon_rec(0, 0);
}

/* ---------- hash set of canonical forms ---------- */
static int *hs_keys = NULL; static long long hs_cap = 0, hs_n = 0; static int hs_len = 0;
static unsigned long long hsh(int *k, int len) { unsigned long long h = 1469598103934665603ULL; for (int i = 0; i < len; i++) { h ^= (unsigned)k[i] + 0x9e3779b9; h *= 1099511628211ULL; } return h; }
static int hs_insert(int *k, int len);
static void hs_grow(void) {
    long long oc = hs_cap; int *ok = hs_keys;
    hs_cap = oc ? oc * 2 : 1 << 16;
    hs_keys = malloc(sizeof(int) * hs_cap * (hs_len + 1));
    for (long long i = 0; i < hs_cap; i++) hs_keys[i * (hs_len + 1)] = 0;
    hs_n = 0;
    for (long long i = 0; i < oc; i++) if (ok[i * (hs_len + 1)]) hs_insert(ok + i * (hs_len + 1) + 1, hs_len);
    free(ok);
}
static int hs_insert(int *k, int len) {   /* 1 if new */
    if (hs_len == 0) hs_len = len;
    if (hs_n * 2 >= hs_cap) hs_grow();
    unsigned long long h = hsh(k, len) % hs_cap;
    while (hs_keys[h * (hs_len + 1)]) {
        if (memcmp(hs_keys + h * (hs_len + 1) + 1, k, sizeof(int) * len) == 0) return 0;
        h = (h + 1) % hs_cap;
    }
    hs_keys[h * (hs_len + 1)] = 1; memcpy(hs_keys + h * (hs_len + 1) + 1, k, sizeof(int) * len); hs_n++;
    return 1;
}
static long long ndistinct = 0;

static int val(int t) { return t; }   /* splitters 0..S-1, outputs S..S+m-1 */

static void emit(void) {
    nsol++;
    canonical();
    int FL = n + 4 * S;
    for (int x = bestlen; x < FL; x++) best[x] = -1;
    if (!hs_insert(best, FL)) return;
    ndistinct++;
    printf("k:");
    for (int j = 0; j < S; j++) printf(" %d", K[j]);
    printf(" | t:");
    for (int a = 0; a < qlen; a++) printf(" %d", tgt[a]);
    if (shK) { printf(" | c:"); for (int x = 0; x < FL; x++) printf(" %d", best[x]); }
    printf("\n");
}

static void rec(int pos) {
    nodes++;
    if ((nodes & 4095) == 0 && now() > deadline) timed_out = 1;
    if (timed_out) return;
    if (pos == cpD) { pc1++; return; }
    if (shK && pos == shD && pc1++ % shK != shI) return;
    if (subK && pos == subD && pc2++ % subK != subI) return;
    if (pos == qlen) {
        if (disc == S && odisc == m && flows() && outs_ok(1)) emit();
        return;
    }
    /* remaining-arc budget: undiscovered outputs need an arc each */
    int lo = -1;
    if (pos > 0) {
        int same = (qtype[pos] == 0 && qtype[pos - 1] == 0) ||
                   (qtype[pos] == 1 && qtype[pos - 1] == 1 && qa[pos] == qa[pos - 1]);
        if (same) lo = val(tgt[pos - 1]);
    }
    int last_slot = qtype[pos] == 1 && qslot[pos] == K[qa[pos]] - 1;
    int first_val = last_slot ? val(tgt[pos - qslot[pos]]) : -2;
    int cands[MAXS + MAXN + 2], nc = 0;
    for (int j = 0; j < disc; j++) cands[nc++] = j;
    if (disc < S) cands[nc++] = disc;
    for (int b = 0; b < odisc; b++) cands[nc++] = S + b;
    if (odisc < m) cands[nc++] = S + odisc;
    for (int ci = 0; ci < nc; ci++) {
        int t = cands[ci];
        if (val(t) < lo) continue;
        if (qtype[pos] == 1 && t == qa[pos]) continue;
        if (last_slot && val(t) == first_val) continue;
        if (t < S) {
            int j = t, isnew = (j == disc);
            if (isnew) disc++;
            if (qtype[pos] == 0) Bin[j][qa[pos]] += 1; else cnt[j][qa[pos]] += 1;
            tgt[pos] = t;
            int a_lo = isnew ? 2 : 0, a_hi = isnew ? maxk : 0;
            for (int ar = a_lo; ar <= a_hi; ar++) {
                if (isnew) {
                    K[j] = ar;
                    for (int sl = 0; sl < ar; sl++) { qtype[qlen] = 1; qa[qlen] = j; qslot[qlen] = sl; qlen++; }
                }
                if (flows() && outs_ok(0)) rec(pos + 1);
                if (isnew) { qlen -= ar; K[j] = 0; }
            }
            if (qtype[pos] == 0) Bin[j][qa[pos]] -= 1; else cnt[j][qa[pos]] -= 1;
            if (isnew) disc--;
        } else {
            int b = t - S, isnew = (b == odisc);
            if (isnew) odisc++;
            if (qtype[pos] == 0) ocin[b][qa[pos]] += 1; else ocs[b][qa[pos]] += 1;
            tgt[pos] = t;
            if (flows() && outs_ok(0)) rec(pos + 1);
            if (qtype[pos] == 0) ocin[b][qa[pos]] -= 1; else ocs[b][qa[pos]] -= 1;
            if (isnew) odisc--;
        }
    }
}

int main(int argc, char **argv) {
    n = atoi(argv[1]); m = atoi(argv[2]); S = atoi(argv[3]);
    double tmo = argc > 4 ? atof(argv[4]) : 600;
    int ai = 4;
    if (argc > ai && strchr("0123456789.", argv[ai][0])) tmo = atof(argv[ai++]);
    if (argc > ai && strchr("0123456789", argv[ai][0])) maxk = atoi(argv[ai++]);
    for (; ai < argc; ai++) {
        if (!strcmp(argv[ai], "shard") && ai + 4 < argc && !strcmp(argv[ai + 3], "depth")) {
            shK = atoi(argv[ai + 1]); shI = atoi(argv[ai + 2]); shD = atoi(argv[ai + 4]); ai += 4;
        } else if (!strcmp(argv[ai], "sub") && ai + 4 < argc && !strcmp(argv[ai + 3], "depth")) {
            subK = atoi(argv[ai + 1]); subI = atoi(argv[ai + 2]); subD = atoi(argv[ai + 4]); ai += 4;
        } else if (!strcmp(argv[ai], "countprefixes") && ai + 1 < argc) {
            cpD = atoi(argv[++ai]);
        } else { fprintf(stderr, "netenum_x: bad argument %s\n", argv[ai]); return 2; }
    }
    if ((shK && (shK < 1 || shI < 0 || shI >= shK || shD < 1)) || (subK && (!shK || subK < 1 || subI < 0 || subI >= subK || subD <= shD))) {
        fprintf(stderr, "netenum_x: bad shard (needs 0 <= i < K, depth >= 1; sub needs a shard and a deeper depth)\n"); return 2;
    }
    r = (double)m / n; if (r > 1) r = 1;
    for (int i = 0; i < n; i++) { qtype[i] = 0; qa[i] = i; qslot[i] = 0; }
    qlen = n;
    deadline = now() + tmo;
    double t0 = now();
    rec(0);
    fprintf(stderr, "# n=%d m=%d S=%d distinct=%lld raw=%lld nodes=%lld time=%.1f status=%s\n", n, m, S, ndistinct, nsol, nodes,
            now() - t0, timed_out ? "TIMEOUT" : "COMPLETE");
    if (cpD >= 0) { printf("# prefixes %d %lld nodes %lld time %.1f status %s\n", cpD, pc1, nodes, now() - t0, timed_out ? "TIMEOUT" : "COMPLETE"); return 0; }
    printf("# status %s distinct %lld raw %lld nodes %lld time %.1f", timed_out ? "TIMEOUT" : "COMPLETE", ndistinct, nsol, nodes, now() - t0);
    if (shK) printf(" shard %d %d depth %d prefixes %lld", shK, shI, shD, pc1);
    if (subK) printf(" sub %d %d depth %d prefixes %lld", subK, subI, subD, pc2);
    printf("\n");
    return 0;
}
