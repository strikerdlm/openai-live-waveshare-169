#!/usr/bin/env bash
set -euo pipefail
cmake -S tests -B build-host -G Ninja -DCMAKE_BUILD_TYPE=Debug -DSANITIZE=ON
cmake --build build-host
ctest --test-dir build-host --output-on-failure
python -m unittest discover -s tests -v
python tools/preview.py build-host build-host/preview.png build-host/sound-check.png
cmp sound-check.png build-host/sound-check.png
cmp preview.png build-host/preview.png
cmake -S sdk -B build-sdk -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build-sdk -j 4
ctest --test-dir build-sdk --output-on-failure
