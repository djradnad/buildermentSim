# 18.AH edge-keeping join build, regenerated from the frozen sources (bash build.sh OUTDIR):
#   woe.cpp e8a37c8b --mk_woe_T.py--> woe_T.cpp ; woabk.cpp 43f4e3f0 --mk_woabj_T.py--> woabk_T.cpp --mk_alle.py--> woabk_T_A.cpp
set -e; D=$(cd "$(dirname "$0")/.." && pwd); O=$1; mkdir -p $O
python3 -I $D/mk_woe_T.py $D/woe.cpp $O/woe_T.cpp
python3 -I $D/mk_woabj_T.py $D/woabk.cpp $O/woabk_T.cpp
python3 -I $D/mk_alle.py $O/woabk_T.cpp $O/woabk_T_A.cpp
for f in woe_T.cpp woabk_T.cpp woabk_T_A.cpp; do cmp $O/$f $(dirname "$0")/$f; done
g++ -O2 -std=c++17 -o $O/woabk_T_A $O/woabk_T_A.cpp
sha256sum $O/*.cpp $O/woabk_T_A
