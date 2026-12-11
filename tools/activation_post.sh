#!/bin/bash
# Skeuse - iOS 6.1.4 on iPhone SE (1st gen, A9).
# Copyright (C) 2026  KiwiOnGit
# SPDX-License-Identifier: GPL-2.0-or-later
#
# activation_post.sh handshake <body.plist> <out-prefix>   POST to albert drmHandshake (body as-is)
# activation_post.sh activate  <info.plist> <out-prefix>   POST activation-info (multipart) to deviceActivation
# Sends from this Mac. Run only after the exact body was reviewed (docs/activation_test_plan.md gate 4).
# Writes <out-prefix>.resp.headers and <out-prefix>.resp.body.
set -euo pipefail
MODE="$1"; IN="$2"; OUT="$3"
UA="iOS Device Activator (MobileActivation-182.30.16 built on Dec 15 2016 at 22:54:05)"
case "$MODE" in
handshake)
    curl -sS --max-time 30 -A "$UA" -H "Content-Type: application/x-apple-plist" -H "Accept: application/xml" \
        --data-binary @"$IN" -D "$OUT.resp.headers" -o "$OUT.resp.body" \
        https://albert.apple.com/deviceservices/drmHandshake ;;
activate)
    # field value: the dict's XML without prolog/DOCTYPE/<plist> wrapper (as libideviceactivation sends it)
    T="$(mktemp)"; trap 'rm -f "$T"' EXIT
    plutil -convert xml1 -o - "$IN" | sed -e '1,/<plist version="1.0">/d' -e '/^<\/plist>$/d' > "$T"
    curl -sS --max-time 30 -A "$UA" -F "activation-info=<$T" -D "$OUT.resp.headers" -o "$OUT.resp.body" \
        https://albert.apple.com/deviceservices/deviceActivation ;;
*) echo "usage: $0 handshake|activate <in> <out-prefix>" >&2; exit 2 ;;
esac
head -1 "$OUT.resp.headers"
