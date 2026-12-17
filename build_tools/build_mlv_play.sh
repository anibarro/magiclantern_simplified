#!/bin/bash
# Build mlv_play (MLP test builds) for the EOS M 2.0.2 and check its imports.
set -euo pipefail
cd "$(dirname "$0")/.."
B=platform/EOSM.202/build_mlp
mkdir -p "$B"
python3 build_tools/test_mlp_render.py
make -C modules/raw_video/mlv_play -j1 CONFIG_QEMU=n CONFIG_DEBUGMSG=0 2>&1 | tee "$B/module-build.log"
# Standard core only for import checking; never packaged or installed.
make -C platform/EOSM.202 -j2 CONFIG_QEMU=n CONFIG_DEBUGMSG=0 \
  build/EOSM_202.sym > "$B/stock-core-check.log" 2>&1
SYM=platform/EOSM.202/build/EOSM_202.sym
missing=0
for f in $(cat modules/raw_video/mlv_play/build/mlv_play.dep); do
  # lossless_decompress_raw comes from silent.mo, which mlv_play already needed
  [ "$f" = lossless_decompress_raw ] && continue
  grep -q "[[:space:]]$f\$" "$SYM" || { echo "missing import: $f"; missing=1; }
done
[ $missing = 0 ] || exit 1
cp modules/raw_video/mlv_play/build/mlv_play.mo "$B/"
(cd "$B" && rm -f mlv_play-mlp.zip && mkdir -p ML/modules && cp mlv_play.mo ML/modules/ && zip -q -r mlv_play-mlp.zip ML && rm -rf ML)
echo "Module: $B/mlv_play.mo  package: $B/mlv_play-mlp.zip (copy ML/modules/mlv_play.mo to the card)"
