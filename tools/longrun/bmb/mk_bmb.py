"""Build bmb.cpp = bmown.cpp (72625f58 or 59274918 = c5f394b) + branching/restart variants behind flags (RESEARCH 18.AH, outside-review items).
Branching only: propagation, learning and every proof rule are unchanged, so FOUND/INFEASIBLE keep bmown's meaning.
  --score vsids   (default) literal VSIDS as in bmown
  --score chb     conflict-history scoring (CHB-lite): a literal's score is an EMA of 1/(conflicts since it last took part
                  in a conflict analysis + 1), step alpha from --chba (default 0.4) down to 0.06 by 1e-6 per conflict.
                  Only conflict participation is rewarded (no reward on plain propagation), hence "lite".
  --score mix     VSIDS + constraint weight: vact/vbump + MIXW * cw[cell]/max cw, cw[cell] += 1 for each learned nogood
                  that mentions the cell (dom/wdeg-like weights on learned nogoods); --mixw (default 1)
  --score impact  VSIDS x (1 + IMPW * (impact/max impact + conflict-follow)), impact = EMA of tiles changed per unit of
                  propagation work after deciding the literal, conflict-follow = EMA of "that decision's propagation
                  failed"; --impw (default 1)
  --rrate         conflict-rate restarts: restart when the fast EMA (1/32) of conflicts per decision exceeds 1.25 x the
                  slow EMA (1/4096), at least 50 conflicts since the last restart (replaces the glucose/Luby test)
python3 -I mk_bmb.py SRC/bmown.cpp OUT/bmb.cpp"""
import sys, hashlib
src, dst = sys.argv[1:3]
s = open(src).read()
BASE = hashlib.sha256(s.encode()).hexdigest()[:8]; print('base bmown.cpp sha256', BASE)   # anchors below assert the code shape
def rep(a, b, n=1):
    global s
    assert s.count(a) == n, (a[:80], s.count(a)); s = s.replace(a, b)
rep("static double vact[MAXN * NVMAX], vbump = 1;\n", r'''static double vact[MAXN * NVMAX], vbump = 1;
int score_mode = 0; bool rrate_on = false;
double mix_w = 1.0, imp_w = 1.0, chb_alpha = 0.4, cw_max = 1, imp_max = 1e-9, cr_fast = 0, cr_slow = 0;
static double chbq[MAXN * NVMAX], cwt[MAXN], impv[MAXN * NVMAX], cfv[MAXN * NVMAX];
static long long chblast[MAXN * NVMAX];
static inline double SCORE(int q, int w) {
    int l = q * NVAL + w;
    switch (score_mode) {
    case 1: return chbq[l];
    case 2: return vact[l] / vbump + mix_w * (q < N ? cwt[q] : 0) / cw_max;
    case 3: return vact[l] / vbump * (1 + imp_w * (impv[l] / imp_max + cfv[l]));
    default: return vact[l];
    }
}
''')
rep("        if (ev < BEV0) vact[ev] += vbump;\n",
    "        if (ev < BEV0) vact[ev] += vbump;\n"
    "        if (ev < BEV0 && score_mode == 1) { double r = 1.0 / (double)(conflicts - chblast[ev] + 1); chbq[ev] = (1 - chb_alpha) * chbq[ev] + chb_alpha * r; chblast[ev] = conflicts; }\n")
rep("if (vact[q * NVAL + w] > best) { best = vact[q * NVAL + w]; p = q; v = w; } }",
    "if (SCORE(q, w) > best) { best = SCORE(q, w); p = q; v = w; } }", 2)
rep("            deciding = true; setdom(p, S, ch); deciding = false;\n",
    "            size_t tr0 = trail.size(); double pw0 = prop_work;\n"
    "            deciding = true; setdom(p, S, ch); deciding = false;\n")
a = "            if (!propagate()) { conflict = true; fail_by_code[fail_code]++; if (fail_code == 0) fail0_split[lf_step]++; if (chk_every && !CR_dec) { in_prop = true; chk_take(CRp, true, -1, 0); in_prop = false; } if (wit_ready && !CR_dec) { in_prop = true; wit_check(CRp, -1, 0); in_prop = false; } if (CR_dec && gexplain) explain_global(fail_code); }\n"
i = s.index("            size_t tr0 = trail.size(); double pw0 = prop_work;\n"); j = s.index(a, i)
assert j - i < 400
s = s[:j + len(a)] + r'''            {
                double x = conflict ? 1 : 0; cr_fast += (x - cr_fast) / 32; cr_slow += (x - cr_slow) / 4096;
                if (score_mode == 3) {
                    int l = p * NVAL + v; double im = (double)(trail.size() - tr0) / (1.0 + prop_work - pw0);
                    impv[l] = 0.7 * impv[l] + 0.3 * im; if (impv[l] > imp_max) imp_max = impv[l];
                    cfv[l] = 0.7 * cfv[l] + 0.3 * x;
                }
            }
''' + s[j + len(a):]
rep("            if (wit_ready) wit_clause(items);\n            nogoods.push_back(items);\n",
    "            if (wit_ready) wit_clause(items);\n"
    "            if (score_mode == 2) for (auto& it : items) if (it.first >= 0 && it.first < N) { cwt[it.first] += 1; if (cwt[it.first] > cw_max) cw_max = cwt[it.first]; }\n"
    "            nogoods.push_back(items);\n")
rep("            vbump /= 0.98;\n", "            vbump /= 0.98;\n            if (chb_alpha > 0.06) chb_alpha -= 1e-6;\n")
rep("                restart = lbdq.size() == 50 && lbdq_sum / 50.0 * 0.8 > (double)lbd_sum / lbd_n;\n            }\n",
    "                restart = lbdq.size() == 50 && lbdq_sum / 50.0 * 0.8 > (double)lbd_sum / lbd_n;\n            }\n"
    "            if (rrate_on) restart = since > 50 && cr_fast > 1.25 * cr_slow;\n")
rep('        else if (a == "--phase") phase_on = true;\n',
    '        else if (a == "--phase") phase_on = true;\n'
    '        else if (a == "--score" && i + 1 < argc) { string m = argv[++i]; score_mode = m == "chb" ? 1 : m == "mix" ? 2 : m == "impact" ? 3 : 0; }\n'
    '        else if (a == "--mixw" && i + 1 < argc) mix_w = atof(argv[++i]);\n'
    '        else if (a == "--impw" && i + 1 < argc) imp_w = atof(argv[++i]);\n'
    '        else if (a == "--chba" && i + 1 < argc) chb_alpha = atof(argv[++i]);\n'
    '        else if (a == "--rrate") rrate_on = true;\n')
rep('    if (min_branch) printf("MINBRANCH',
    '    printf("SCORE mode %d rrate %d mixw %g impw %g chb_alpha_end %g\\n", score_mode, (int)rrate_on, mix_w, imp_w, chb_alpha);\n    if (min_branch) printf("MINBRANCH')
open(dst, 'w').write('// bmb.cpp generated by mk_bmb.py from bmown.cpp sha256 %s\n' % BASE + s)
