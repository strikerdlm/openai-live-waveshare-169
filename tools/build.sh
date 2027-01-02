#!/usr/bin/env bash
# Run at the project root in the ESP-IDF 5.5.6 environment.
set -euo pipefail
: "${IDF_PATH:?Activate ESP-IDF first}"
test -f sdk/tools/prepare_peer.py || { echo 'Initialize the sdk submodule first.' >&2; exit 1; }
profile=${1:-live}
case "$profile" in
    live) args=() ;;
    bench-80|bench-40)
        defaults="sdkconfig.defaults;sdkconfig.defaults.bench"
        if [[ $profile == bench-40 ]]; then defaults+=";sdkconfig.defaults.40mhz"; fi
        args=(-B "build-$profile" -D "SDKCONFIG=$PWD/build-$profile/sdkconfig" -D "SDKCONFIG_DEFAULTS=$defaults")
        ;;
    *) echo 'Choose live, bench-80, or bench-40.' >&2; exit 2 ;;
esac
export LIVE_PEER_DEPS_DIR="${LIVE_PEER_DEPS_DIR:-$PWD/.cache/peer}"
python sdk/tools/prepare_peer.py "$LIVE_PEER_DEPS_DIR"
idf.py "${args[@]}" build
