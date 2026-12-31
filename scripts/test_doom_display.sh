#!/bin/sh
# Host-only tests. No SDK, game data or connected hardware required.
set -eu
cd "$(dirname "$0")/.."
mkdir -p build
check_display() {
    test_name=$1
    shift
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror "$@" "tests/$test_name.c" -o "build/$test_name"
    "build/$test_name"
    echo "Passed $test_name $*"
}
check_display ep0172_scan_tests -DDOOM_EP0172_FULLSCREEN=0
check_display ep0172_scan_tests -DDOOM_EP0172_FULLSCREEN=1
check_display ep0172_scan_tests -DDOOM_EP0172_FULLSCREEN=1 -DDOOM_EP0172_HIRES=1
check_display ep0172_scan_tests -DDOOM_EP0172_FULLSCREEN=1 -DDOOM_EP0172_HIRES=1 -DDOOM_EP0172_384=1
for mode in 384:0 416:0 480:0 480:1; do
    check_display ep0172_stream_tests -DDOOM_EP0172_FULLSCREEN=1 -DDOOM_EP0172_HIRES=1 \
        -DDOOM_EP0172_STREAM=1 -DEP_RENDER_WIDTH="${mode%:*}" -DDOOM_EP0172_NATIVE="${mode#*:}"
done
