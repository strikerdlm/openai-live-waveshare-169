cmake_minimum_required(VERSION 3.20)
set(IDF_TARGET esp32s3)
set(EXTRA_COMPONENT_DIRS
    "sdk/components/live" "sdk/components/live_esp32" "sdk/components/live_peer"
    "$ENV{LIVE_PEER_DEPS_DIR}/mbedtls")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(pocket_live)
