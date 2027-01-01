#!/bin/bash
# Presses random buttons in the PC build and reports crashes: monkeytest.sh RUNS TICKS [OPTIONS]
# The options are the ones of scumm-host, like -n to skip the title and the arrival scene, or -i377 to carry a thing.
cd "$(dirname "$0")/.." || exit 1
mkdir -p build/fuzz
one() {
	mkdir -p "build/fuzz/$1"
	RANDOM=$1
	keys=(A A A R L UP DOWN LEFT RIGHT B START SELECT)
	ev=()
	for ((t = 5; t < $2; t += 3 + RANDOM % 12)); do ev+=("$t-$((t + RANDOM % 10)):${keys[RANDOM % 12]}"); done
	timeout 100 ./build/scumm-host build/mi1/game.bin "build/fuzz/$1" "$2" -t "${@:3}" "${ev[@]}" > "build/fuzz/$1.log" 2>&1
	echo "seed $1: exit $?, rooms $(grep -oE 'room [0-9]+' "build/fuzz/$1.log" | sort -u | grep -oE '[0-9]+' | tr '\n' ' ')$(grep -m1 -E 'FATAL|ERROR|runtime error' "build/fuzz/$1.log")"
}
export -f one
seq "$1" | xargs -P "$(nproc)" -I{} bash -c "one {} $2 ${*:3}"
