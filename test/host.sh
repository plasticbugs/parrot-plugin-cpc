#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Parrot Cart contributors
# Builds test/host.c, the machine alone on a computer: sh test/host.sh OUT [flags]
set -e
R=$(cd "$(dirname "$0")/.." && pwd)
O=$1
shift
${CC:-cc} -std=gnu11 -O2 -Wall -Wextra -DCPC_HOST_PICTURE "$@" -I"$R/src" -I"$R/lib" -I"$R/lib/ay8910" -I"$R/sdk/firmware/revc/sdk" \
    "$R/test/host.c" "$R/src/cpc.c" "$R/src/cpcz80.c" "$R/src/cpcvid.c" "$R/src/cpcsnd.c" "$R/src/fdc.c" "$R/src/dsk.c" "$R/src/typist.c" "$R/src/sna.c" \
    "$R/lib/ay8910/ay8910.c" "$R/lib/ay2sn/ay2sn.c" -lm -o "$O"
