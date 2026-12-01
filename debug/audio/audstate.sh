#!/bin/sh
# audstate.sh -- read-only: the audio blocks' state on Linux.  ON THE DEVICE.
r() { printf "  %-22s" "$1"; shift; for a in "$@"; do printf " %s" "$(peek r $a | sed 's/.*: //')"; done; echo; }
r "PS 2e/73 (9c,a0)" 0x3f10109c 0x3f1010a0
r "NCO0 110 114 118" 0x3f100110 0x3f100114 0x3f100118
r "i2s-switch +0 +30" 0x3fa01000 0x3fa01030
r "gpio39 spkr_mute" 0x3fa0009c
