#!/bin/sh
# revealTxKey, exportSignedKeyImages, receivedOutputs and signMessage against monero-wallet-rpc on regtest:
# see proofs.py. Needs MONERO_C (logos-monero-nix's monero-c prefix), JSON_INC (nlohmann_json's
# include dir), and monerod and monero-wallet-rpc on PATH; CXX defaults to c++. Works in
# ./wallet-proofs.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
CXX=${CXX:-c++}
W=$PWD/wallet-proofs
rm -rf "$W"; mkdir -p "$W"

"$CXX" -std=c++17 -O1 -DMONERO_C_VERSION=\"test\" -I"$ROOT/src" -I"$MONERO_C/include" -I"$JSON_INC" \
  "$ROOT/src/wallet_runtime.cpp" "$ROOT/src/address_check.cpp" "$HERE/driver.cpp" \
  -L"$MONERO_C/lib" -lmonero_wallet2_api_c -Wl,-rpath,"$MONERO_C/lib" -lpthread -o "$W/driver"
python3 -I "$HERE/proofs.py" "$W" "$W/driver"
