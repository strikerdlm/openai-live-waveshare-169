#!/usr/bin/env bash
# Run at the project root in the ESP-IDF 5.5.6 environment.
set -euo pipefail
: "${IDF_PATH:?Activate ESP-IDF first}"
test -f sdk/tools/prepare_peer.py || { echo 'Initialize the sdk submodule first.' >&2; exit 1; }
export LIVE_PEER_DEPS_DIR="${LIVE_PEER_DEPS_DIR:-$PWD/.cache/peer}"
python sdk/tools/prepare_peer.py "$LIVE_PEER_DEPS_DIR"
idf.py build
