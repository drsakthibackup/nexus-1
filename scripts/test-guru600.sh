#!/usr/bin/env bash
set -euo pipefail
python3 tools/prepare_guru.py "$1" "$2"
test_bin=$(mktemp)
trap 'rm -f "$test_bin"' EXIT
cc -std=c11 -O2 -Wall -Wextra -Werror -fwrapv -fno-strict-aliasing \
   -fsanitize=address,undefined -fno-sanitize=shift-base -fno-sanitize-recover=all -no-pie \
   -I"$2/firmware/dock" -I"$2/modules/guru600" tests/guru600_test.c -o "$test_bin"
"$test_bin"
