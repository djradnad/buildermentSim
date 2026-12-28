"""(score v2: surface and spill as in solver/own/score_like.py, trapped tiles; B blocks supersets-or-equal in v2 terms)
Build bmp.cpp = bmown.cpp + --dom FILE (RESEARCH 18.AH Pareto enumeration of john's space score).
The space score (solver/own/score_pareto.py): surface = tiles with a piece; under = (tile, axis) from each entrance to its
paired exit (first same-direction exit ahead), ends included; spill = a splitter push side that is not an output port
and lands on an empty tile or outside the box (key: the tile id, or N + 4*tile + side outside).
--dom FILE holds sets, each "B" or "S", then lines "surf ids", "under t:a ...", "spill keys", then "end".
  B (block): no layout whose three sets are supersets-or-equal of the set's: a conflict (with reasons) once every surf
    tile is surely non-empty, every under item surely covered and every spill item surely spilled into; when all but
    one surf tile are sure (and the rest of the set), that tile is forced empty.
  S (subset, at most one): every set must be a subset of the given one: at the root, tiles outside surf are emptied and
    I/O values whose (tile, axis) is outside under are removed; a conflict once a coverage or spill outside the set
    is sure.
"Sure" = from fixed tile values only, so every check is exact at a leaf. Branching and the rest of bmown unchanged.
python3 -I mk_bmp.py SRC/bmown.cpp OUT/bmp.cpp"""
import sys, hashlib
src, dst = sys.argv[1:3]
s = open(src).read()
BASE = hashlib.sha256(s.encode()).hexdigest()[:8]; print('base bmown.cpp sha256', BASE)
def rep(a, b, n=1):
    global s
    assert s.count(a) == n, (a[:80], s.count(a)); s = s.replace(a, b)
rep("// ------------------------------------------------------------------ reachability\n", r'''// --dom FILE (RESEARCH 18.AH): Pareto enumeration over (surface, under, spill); see mk_bmp.py
struct DomSet { char mode; vector<int> surf; vector<int> under; vector<int> spill; };   // under: t*2+axis
vector<DomSet> domsets;
bool pareto_on = false, pareto_mirror = false, raw_dom = false;   // raw_dom: --rawdom, the raw planes of score_v3.raw (no trapped tiles)
int UKM = 2;                                           // under key t*UKM + (axis, or direction with --rawdom: score v4 lanes)
int dom_S = -1;                                        // index of the S set, or -1
vector<char> s_under_ok, s_spill_ok;
long long dom_fails = 0, dom_forces = 0, dom_sfails = 0;
static vector<int> cov_ent, spl_src;                   // per under key: entrance tile giving sure coverage, or -1;
static vector<int> spl_q;                              // per spill key: splitter tile p, or -1 (and its in-box tile)
static void dom_scan() {
    cov_ent.assign(UKM * N, -1); spl_src.assign(5 * N, -1);
    for (int p = 0; p < N; p++) {
        if (!single(dom[p]) || dom[p] == BIT_E) continue;
        int v = only(dom[p]), k = KIND(v), o = DIRV(v);
        if (k == KI) {
            Mask od = BIT(VAL(KO, o));
            for (int n = 1; n <= REACH; n++) {
                int q = nbn(p, o, n);
                if (q < 0) break;
                if (dom[q] == od) {
                    for (int m = 0; m <= n; m++) { int t = nbn(p, o, m); int uk = t * UKM + (UKM == 4 ? o : o % 2); if (cov_ent[uk] < 0) cov_ent[uk] = p; }
                    break;
                }
                if (dom[q] & od) break;                // exit not sure: coverage unknown
            }
        } else if (k == KS) {
            for (int e : {o, (o + 1) & 3, (o + 3) & 3}) {
                int q = nb(p, e);
                if (q < 0) { if (portKind[p][e] != 2) spl_src[N + 4 * p + e] = p; }
                else if (dom[q] == BIT_E && spl_src[q] < 0) spl_src[q] = p;
            }
        }
    }
}
static void cov_why(int key, Pairs& why) {              // the entrance, its exit and the tiles between (no exit there)
    int p = cov_ent[key], o = DIRV(only(dom[p]));
    Mask od = BIT(VAL(KO, o));
    why.push_back({p, ALL & ~dom[p]});
    for (int n = 1; n <= REACH; n++) {
        int q = nbn(p, o, n);
        if (dom[q] == od) { why.push_back({q, ALL & ~od}); break; }
        why.push_back({q, od});
    }
}
static void spl_why(int key, Pairs& why) {
    int p = spl_src[key];
    why.push_back({p, ALL & ~dom[p]});
    if (key < N) why.push_back({key, ALL & ~BIT_E});
}
// score v2 (solver/own/score_like.py): an empty tile whose 4 neighbours all hold a piece is "trapped": it counts as
// surface, and a spill into it is free. surf_sure: t is surely in surface' (non-empty, or its 4 neighbours are).
static bool surf_sure(int t, Pairs* why) {
    if (!(dom[t] & BIT_E)) { if (why) why->push_back({t, BIT_E}); return true; }
    if (raw_dom) return false;
    for (int d = 0; d < 4; d++) { int n = nb(t, d); if (n < 0 || (dom[n] & BIT_E)) return false; }
    if (why) for (int d = 0; d < 4; d++) why->push_back({nb(t, d), BIT_E});
    return true;
}
static int untrapped(int q) {            // -2: q on the edge (never trapped); n: a surely empty neighbour; -1: not sure
    for (int d = 0; d < 4; d++) { int n = nb(q, d); if (n < 0) return -2; }
    for (int d = 0; d < 4; d++) { int n = nb(q, d); if (dom[n] == BIT_E) return n; }
    return -1;
}
static bool spill_sure(int k, Pairs* why) {          // a sure spill into k that is not into a trapped tile
    if (spl_src[k] < 0) return false;
    if (k < N && raw_dom) { if (why) spl_why(k, *why); return true; }
    if (k < N) { int n = untrapped(k); if (n == -1) return false; if (why) { spl_why(k, *why); if (n >= 0) why->push_back({n, ALL & ~BIT_E}); } return true; }
    if (why) spl_why(k, *why);
    return true;
}
static bool dom_rules(bool& changed) {
    static Pairs why;
    dom_scan();
    if (dom_S >= 0) {
        for (int key = 0; key < 2 * N && UKM == 2; key++) if (cov_ent[key] >= 0 && !s_under_ok[key]) {
            dom_sfails++; if (R_ON) { why.clear(); cov_why(key, why); CR_dec = false; CRp = why; } return false; }
        for (int key = 0; key < 5 * N; key++) if (!s_spill_ok[key] && spill_sure(key, nullptr)) {
            dom_sfails++; if (R_ON) { why.clear(); spill_sure(key, &why); CR_dec = false; CRp = why; } return false; }
    }
    for (auto& D : domsets) {
        if (D.mode != 'B') continue;
        bool ok = true;
        for (int k : D.under) if (cov_ent[k] < 0) { ok = false; break; }
        if (!ok) continue;
        for (int k : D.spill) if (!spill_sure(k, nullptr) && !(raw_dom && k < N && surf_sure(k, nullptr))) { ok = false; break; }
        if (!ok) continue;
        for (int t : D.surf) if (!surf_sure(t, nullptr)) { ok = false; break; }
        if (!ok) continue;
        dom_fails++;
        if (R_ON) {
            why.clear();
            for (int k : D.under) cov_why(k, why);
            for (int k : D.spill) { if (spill_sure(k, nullptr)) spill_sure(k, &why); else surf_sure(k, &why); }
            for (int t : D.surf) surf_sure(t, &why);
            CR_dec = false; CRp = why;
        }
        return false;
    }
    return true;
}

// ------------------------------------------------------------------ reachability
''')
rep("                if (r == 1 && all_on) {\n                    all_report();\n",
    "                if (r == 1 && (all_on || pareto_on)) {\n                    all_report();\n"
    "                    if (pareto_on) pareto_leaf();\n")
rep("// ------------------------------------------------------------------ reachability\n", r'''// --pareto: at every find, block it and every layout whose sets are supersets-or-equal of its own (B set),
// and with --pmirror also of its top/bottom mirror's (symmetric ports only); the search goes on as with --all.
static void pareto_leaf() {
    dom_scan();
    for (int m = 0; m < (pareto_mirror ? 2 : 1); m++) {
        auto mt = [&](int t) { return m ? (H - 1 - t / W) * W + t % W : t; };
        DomSet D; D.mode = 'B';
        for (int t = 0; t < N; t++) if (surf_sure(t, nullptr)) D.surf.push_back(mt(t));
        for (int k = 0; k < UKM * N; k++) if (cov_ent[k] >= 0) { int d = k % UKM; if (m && UKM == 4 && d % 2 == 0) d = 2 - d; D.under.push_back(mt(k / UKM) * UKM + d); }
        for (int k = 0; k < 5 * N; k++) if (spill_sure(k, nullptr)) {
            if (k < N) D.spill.push_back(mt(k));
            else { int p = (k - N) / 4, e = (k - N) % 4; if (m && e % 2 == 0) e = 2 - e; D.spill.push_back(N + 4 * mt(p) + e); }
        }
        domsets.push_back(D);
    }
}

// ------------------------------------------------------------------ reachability
''')
rep("        lf_step = 8; if (min_branch && !minbranch_rules(changed)) return false;\n",
    "        lf_step = 8; if (min_branch && !minbranch_rules(changed)) return false;\n"
    "        lf_step = 8; if (!domsets.empty() && !dom_rules(changed)) return false;\n")
rep('        else if (a == "--all") all_on = true;\n', r'''        else if (a == "--all") all_on = true;
        else if (a == "--pareto") pareto_on = true;
        else if (a == "--pmirror") pareto_mirror = true;
        else if (a == "--rawdom") raw_dom = true, UKM = 4;
        else if (a == "--dom" && i + 1 < argc) {
            ifstream df(argv[++i]); string tok;
            if (!df) { fprintf(stderr, "cannot read %s\n", argv[i]); return 2; }
            DomSet cur; bool in = false; string sect;
            while (df >> tok) {
                if (tok == "B" || tok == "S") { cur = DomSet(); cur.mode = tok[0]; in = true; sect = ""; }
                else if (tok == "end") { if (cur.mode == 'S') { if (UKM == 4) { fprintf(stderr, "--dom: no S set with --rawdom\n"); return 2; } if (dom_S >= 0) { fprintf(stderr, "--dom: one S set at most\n"); return 2; } dom_S = domsets.size(); } domsets.push_back(cur); in = false; }
                else if (tok == "surf" || tok == "under" || tok == "spill") sect = tok;
                else if (in && sect == "surf") cur.surf.push_back(stoi(tok));
                else if (in && sect == "under") { size_t c = tok.find(':'); cur.under.push_back(stoi(tok.substr(0, c)) * UKM + stoi(tok.substr(c + 1))); }
                else if (in && sect == "spill") cur.spill.push_back(stoi(tok));
                else { fprintf(stderr, "--dom: bad token %s\n", tok.c_str()); return 2; }
            }
        }
''')
rep("            if (nec_on) nec_clauses();\n", r'''            if (nec_on) nec_clauses();
            if (dom_S >= 0) {                                   // --dom S: root restrictions
                auto& D = domsets[dom_S];
                s_under_ok.assign(2 * N, 0); s_spill_ok.assign(5 * N, 0);
                vector<char> sf(N, 0);
                for (int t : D.surf) sf[t] = 1;
                for (int k : D.under) s_under_ok[k] = 1;
                for (int k : D.spill) s_spill_ok[k] = 1;
                bool empty_dom = false;
                for (int t = 0; t < N; t++) {
                    if (!sf[t]) dom[t] &= BIT_E;
                    for (int d = 0; d < 4; d++) if (!s_under_ok[t * 2 + d % 2]) dom[t] &= ~(BIT(VAL(KI, d)) | BIT(VAL(KO, d)));
                    if (!dom[t]) empty_dom = true;
                }
                if (empty_dom) { printf("DOMSETS %zu root empty domain\nSTATUS INFEASIBLE\n", domsets.size()); return 0; }
            }
''')
rep('    if (min_branch) printf("MINBRANCH',
    '    if (!domsets.empty()) printf("DOMSETS %zu S %d fails %lld sfails %lld forces %lld\\n", domsets.size(), dom_S, dom_fails, dom_sfails, dom_forces);\n    if (min_branch) printf("MINBRANCH')
rep('    if (all_on) printf(exhaustive && uncertain == 0 ? "STATUS ALLDONE %lld\\n"', '    if (all_on || pareto_on) printf(exhaustive && uncertain == 0 ? "STATUS ALLDONE %lld\\n"')
rep('    if (all_on && (!use_cdcl', '    if ((all_on || pareto_on) && (!use_cdcl')
# BMP_NGDUMP=FILE (clause mining, RESEARCH 18.AH): every CDCL-learned clause of <= 8 items that are all tile facts
# (cell < N, "cell in M") is written as "NG W H c:mask ..." when learned (before any database reduction).
rep("            if (wit_ready) wit_clause(items);\n            nogoods.push_back(items);\n",
    "            if (wit_ready) wit_clause(items);\n"
    "            { static FILE* ngf = getenv(\"BMP_NGDUMP\") ? fopen(getenv(\"BMP_NGDUMP\"), \"a\") : nullptr;\n"
    "              if (ngf && items.size() <= 8) { bool tiles = true; for (auto& it : items) tiles &= it.first < N;\n"
    "                if (tiles) { fprintf(ngf, \"NG %d %d\", W, H); for (auto& it : items) fprintf(ngf, \" %d:%llu\", it.first, (unsigned long long)it.second); fputc('\\n', ngf); } } }\n"
    "            nogoods.push_back(items);\n")
open(dst, 'w').write('// bmp.cpp generated by mk_bmp.py from bmown.cpp sha256 %s\n' % BASE + s)
