// 18.AE fidx (research): which woabj --fshard part holds a given layout. Regenerates forward layers 1..S exactly as woabj's
// forward loop does (same fsucc, fcanon, insertion-order dedupe, MIRROR on), follows the layout through the canonical frames,
// and prints its layer-S source index si (part = si % K). usage: fidx N H W S grid.txt [--mirror]
#define WOE_NO_MAIN
#include "woe_T.cpp"
int main(int argc, char** argv) {
    init_pieces(); N = atoi(argv[1]); H = atoi(argv[2]); int W = atoi(argv[3]); int S = atoi(argv[4]); NS = 2 * H; EMAX = 6;
    for (int r = 0; r < N; r++) { IN_ROWS.push_back(r); OUT_ROWS.push_back(r); }
    for (int a = 6; a < argc; a++) if (string(argv[a]) == "--mirror") MIRROR = true;
    ifstream f(argv[5]); vector<vector<string>> rows; string ln; while (getline(f, ln)) { istringstream is(ln); vector<string> r; string t; while (is >> t) r.push_back(t); if (!r.empty()) rows.push_back(r); }
    if ((int)rows.size() != H || (int)rows[0].size() != W) die("grid size");
    Arena cur; { bool fl; Key k = fcanon(fstart(), &fl); cur.off.push_back(0); cur.a.insert(cur.a.end(), k.begin(), k.end()); }
    Key pin; { bool fl; pin = fcanon(fstart(), &fl); } int phi = 0;
    for (int i = 0; i < S; i++) {
        int x = W - 1 - i; Arena nx; map<Key, uint32_t> idx;
        for (uint32_t si = 0; si < cur.size(); si++) { FS st = fdecode(cur.at(si));
            fsucc(st, x, [&](const FS& ns, int cw) { bool fl; Key k = fcanon(ns, &fl); if (idx.count(k)) return; idx[k] = nx.size(); nx.off.push_back(nx.a.size()); nx.a.insert(nx.a.end(), k.begin(), k.end()); }); }
        int c[3] = {0, 0, 0}; for (int r = 0; r < H; r++) for (int q = 0; q < 17; q++) if (rows[r][x] == NAME[q]) c[r] = q;
        if (phi) mir_codes(c); int want = 0; for (int r = H - 1; r >= 0; r--) want = want * 17 + c[r];
        FS ps = fdecode(pin.data()); bool got = false; Key np; int nfl = 0;
        fsucc(ps, x, [&](const FS& ns, int cw) { if (cw != want || got) return; bool fl; np = fcanon(ns, &fl); nfl = fl; got = true; });
        if (!got) die("layout column not generated from its state");
        pin = np; phi ^= nfl; auto it = idx.find(pin); if (it == idx.end()) die("pinned state not in layer");
        printf("layer %d col %d states %zu pinned index %u flip %d\n", i + 1, x, nx.size(), it->second, phi); fflush(stdout);
        cur = move(nx);
    }
}
