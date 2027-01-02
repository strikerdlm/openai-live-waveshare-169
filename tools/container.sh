#!/usr/bin/env bash
# /src is a read-only checkout. Only the checked firmware files go to /out.
set -euo pipefail
cd "$(mktemp -d)"
tar -C /src --exclude=.git --exclude=__pycache__ -cf - \
    main sdk tools tests CMakeLists.txt sdkconfig.defaults sdkconfig.defaults.bench sdkconfig.defaults.40mhz \
    partitions.csv dependencies.lock preview.png sound-check.png | tar -xf -
# Git for Windows may have expanded LF in SDK patches. Apply the original LF patches.
sed -i 's/\r$//' sdk/packages/peer/patches/*.patch
python -m pip install --disable-pip-version-check 'idf-component-manager==2.5.2'
bash tools/check.sh
bash tools/build.sh
cmp /src/dependencies.lock dependencies.lock
python -m esptool --chip esp32s3 image_info build/pocket_live.bin
python tools/bundle.py /out
if [[ ${1:-live} == all ]]; then
    for profile in bench-80 bench-40; do
        bash tools/build.sh "$profile"
        cmp /src/dependencies.lock dependencies.lock
        python -m esptool --chip esp32s3 image_info "build-$profile/pocket_live.bin"
        python tools/bundle.py "/out/$profile" --profile "$profile"
    done
fi
