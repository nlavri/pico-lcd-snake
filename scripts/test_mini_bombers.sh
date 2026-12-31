#!/usr/bin/env bash
# Run from the repository root. Set SANITIZE=1 for memory checks.
set -euo pipefail
out=build/mini-bombers-tests
mkdir -p "$out"
flags=(-std=c11 -O2 -Iapps/mini_bombers -Ifirmware/apps/system -Iplatform/include -Iui)
if [[ $(uname) == Darwin ]]; then
    flags+=(-Wl,-dead_strip)
else
    flags+=(-ffunction-sections -fdata-sections -Wl,--gc-sections)
fi
if [[ ${SANITIZE:-0} == 1 ]]; then
    flags+=(-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all)
fi
run_test() {
    local name=$1
    shift
    "${CC:-cc}" "${flags[@]}" "$@" -lm -o "$out/$name"
    "$out/$name"
    echo "$name passed"
}
game=apps/mini_bombers/mini_bombers_game.c
arena=apps/mini_bombers/arena.c
for size in 0x200000 0x400000; do
    run_test "save-$size" -DPICO_FLASH_SIZE_BYTES=$size tests/mini_bombers_save_tests.c
done
run_test game tests/mini_bombers_game_tests.c "$game"
run_test gear tests/mini_bombers_gear_tests.c "$game"
run_test arena tests/mini_bombers_arena_tests.c "$game" "$arena"
run_test ui tests/ui_tests.c ui/ui.c
for smp in 0 1; do
    run_test "views-$smp" -DAPP_ENABLE_SMP=$smp tests/mini_bombers_views_tests.c \
        "$game" "$arena" apps/mini_bombers/{mini_bombers_app,mine_menu}.c platform/display_primitives.c
done
