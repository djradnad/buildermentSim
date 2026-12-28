"""18.AH: woabj_T.cpp / woabk_T.cpp -> *_A.cpp, EDGE-KEEPING join (env ALLE=1): every solve, not one per state pair.
States stay deduplicated on both sides; every (parent, column word[, flip]) edge into a kept state is recorded, path
counts are propagated, and each join hit (f, b) stands for cntF(f) x cntB(b) layouts, all valid (the state is the whole
interface to the rest of the layout on its side: the dedup lemma). The layouts are printed (up to --maxhits) by walking
every forward path (in the stored mirror frame, flips composed as in fchain) and every backward path.
ALLE=1 requires --nodom (a dominated backward state carries its own layouts) and refuses --bmirror. The ALLE line reports
hit pairs, layouts (path products), printed layouts and the stored extra edges.
Usage: python3 -I mk_alle.py IN.cpp OUT.cpp"""
import sys
src = open(sys.argv[1]).read()
def rep(a, b):
    global src
    assert src.count(a) == 1, a[:100]; src = src.replace(a, b)
rep('long BNOTM = 0;', 'long BNOTM = 0;\nstatic const bool ALLE = getenv("ALLE") && atoi(getenv("ALLE"));   // 18.AH edge-keeping join\n'
    'struct EdgeF { uint32_t child, par, word; uint8_t fl; };')
# backward: keep duplicate edges
rep('    vector<vector<Rec>> brec(1); brec[0].push_back({0, 0, 0});',
    '    vector<vector<Rec>> brec(1); brec[0].push_back({0, 0, 0});\n    vector<vector<EdgeF>> EXB(W + 2), EXF(W + 2);\n'
    '    if (ALLE && !nodom) die("ALLE=1 needs --nodom"); if (ALLE && bmirror_on) die("ALLE=1 refuses --bmirror");')
rep('                Key k = bkey(ns); uint32_t id = nx.size(); nx.off.push_back(nx.a.size()); nx.a.insert(nx.a.end(), k.begin(), k.end());\n'
    '                if (!idx.insert(id).second) { nx.a.resize(nx.off.back()); nx.off.pop_back(); return; }',
    '                Key k = bkey(ns); uint32_t id = nx.size(); nx.off.push_back(nx.a.size()); nx.a.insert(nx.a.end(), k.begin(), k.end());\n'
    '                { auto ins = idx.insert(id); if (!ins.second) { if (ALLE) EXB[x + 1].push_back({*ins.first, si, (uint32_t)cw, 0}); nx.a.resize(nx.off.back()); nx.off.pop_back(); return; } }')
# backward path counts and parent lists, once the backward layers are built
rep('    if (bcountonly) {',
    '    vector<vector<long double>> cntB(1, vector<long double>(1, 1)); vector<vector<vector<pair<uint32_t, uint32_t>>>> parB(1);\n'
    '    if (ALLE) for (size_t k = 1; k < brec.size(); k++) { parB.emplace_back(brec[k].size()); cntB.emplace_back(brec[k].size(), 0);\n'
    '        for (uint32_t q = 0; q < brec[k].size(); q++) parB[k][q].push_back({brec[k][q].par, brec[k][q].codes});\n'
    '        for (auto& e : EXB[k]) parB[k][e.child].push_back({e.par, e.word});\n'
    '        for (uint32_t q = 0; q < brec[k].size(); q++) for (auto& pe : parB[k][q]) cntB[k][q] += cntB[k - 1][pe.first]; }\n'
    '    if (bcountonly) {')
# forward: keep duplicate edges (with the canonicalisation flip of this emission)
rep('                bool fl; Key k = fcanon(ns, &fl); uint32_t id = nx.size(); nx.off.push_back(nx.a.size()); nx.a.insert(nx.a.end(), k.begin(), k.end());\n'
    '                if (!idx.insert(id).second) { nx.a.resize(nx.off.back()); nx.off.pop_back(); return; }',
    '                bool fl; Key k = fcanon(ns, &fl); uint32_t id = nx.size(); nx.off.push_back(nx.a.size()); nx.a.insert(nx.a.end(), k.begin(), k.end());\n'
    '                { auto ins = idx.insert(id); if (!ins.second) { if (ALLE) EXF[i + 1].push_back({*ins.first, si, (uint32_t)cw, (uint8_t)(fl ? 1 : 0)}); nx.a.resize(nx.off.back()); nx.off.pop_back(); return; } }')
rep('                frec.pop_back(); nx = Arena(); nr.clear(); fcur = move(keep); }',
    '                frec.pop_back(); nx = Arena(); nr.clear(); fcur = move(keep); EXF[i + 1].clear(); }')
# forward counts / parents (all layers below the last once, the last layer per batch), and the enumeration
rep('    auto ijoin = [&]() {',
    '    vector<vector<long double>> cntF(1, vector<long double>(1, 1)); vector<vector<vector<array<uint32_t, 3>>>> parF(1);\n'
    '    long double alle_paths = 0; long alle_printed = 0; size_t alle_edges = 0;\n'
    '    auto fcounts = [&]() {   // layers 1..frec.size()-1; the last one is rebuilt for every batch\n'
    '        size_t top = frec.size() - 1; while (cntF.size() > top) { cntF.pop_back(); parF.pop_back(); }\n'
    '        for (size_t k = cntF.size(); k <= top; k++) { parF.emplace_back(frec[k].size()); cntF.emplace_back(frec[k].size(), 0);\n'
    '            for (uint32_t q = 0; q < frec[k].size(); q++) parF[k][q].push_back({frec[k][q].par, frec[k][q].codes, (uint32_t)(frec[k][q].flip & 1)});\n'
    '            for (auto& e : EXF[k]) parF[k][e.child].push_back({e.par, e.word, e.fl});\n'
    '            alle_edges = 0; for (size_t kk = 1; kk <= top; kk++) alle_edges += EXF[kk].size();\n'
    '            for (uint32_t q = 0; q < frec[k].size(); q++) for (auto& pe : parF[k][q]) cntF[k][q] += cntF[k - 1][pe[0]]; } };\n'
    '    int FWw[64], FWm[64], BWw[64];\n'
    '    auto alle_enum = [&](uint32_t fi, uint32_t bq) {\n'
    '        function<void(int, uint32_t)> wb = [&](int kk, uint32_t si) {\n'
    '            if (alle_printed >= maxhits) return;\n'
    '            if (kk == 0) { map<pair<int, int>, int> g; int c[3];\n'
    '                for (int k2 = 1; k2 <= fcols; k2++) { wordc(FWw[k2], c); if (FWm[k2]) mir_codes(c); for (int r = 0; r < H; r++) if (c[r]) g[{W - k2, r}] = c[r]; }\n'
    '                for (int k2 = 1; k2 <= L; k2++) { wordc(BWw[k2], c); for (int r = 0; r < H; r++) if (c[r]) g[{k2 - 1, r}] = c[r]; }\n'
    '                alle_printed++; print_grid(g); return; }\n'
    '            for (auto& pe : parB[kk][si]) { BWw[kk] = pe.second; wb(kk - 1, pe.first); } };\n'
    '        function<void(int, uint32_t, int)> wf = [&](int kk, uint32_t si, int phi) {\n'
    '            if (alle_printed >= maxhits) return;\n'
    '            if (kk == 0) { wb(L, bq); return; }\n'
    '            for (auto& pe : parF[kk][si]) { int php = phi ^ (int)pe[2]; FWw[kk] = pe[1]; FWm[kk] = php; wf(kk - 1, pe[0], php); } };\n'
    '        wf(fcols, fi, 0); };\n'
    '    auto ijoin = [&]() {\n        if (ALLE) fcounts();')
rep('                                if (hits <= maxhits) { map<pair<int, int>, int> g; fchain(fi, g); bchainm(q, g); print_grid(g); }',
    '                                if (ALLE) { alle_paths += cntF[fcols][fi] * cntB[L][borig[q]]; alle_enum(fi, borig[q]); }\n'
    '                                else if (hits <= maxhits) { map<pair<int, int>, int> g; fchain(fi, g); bchainm(q, g); print_grid(g); }')
rep('    if (!allpairs) {\n',
    '    if (ALLE) { size_t eb = 0; for (auto& v : EXB) eb += v.size(); printf("ALLE hit pairs %ld, layouts (path products) %.0Lf, printed %ld (maxhits %ld), extra edges forward %zu (last batch incl.) backward %zu\\n", hits, alle_paths, alle_printed, maxhits, alle_edges, eb); }\n'
    '    if (!allpairs) {\n')
open(sys.argv[2], 'w').write('// GENERATED by mk_alle.py (18.AH edge-keeping join, env ALLE=1)\n' + src)
