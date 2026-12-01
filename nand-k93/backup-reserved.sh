#!/bin/sh
# backup-reserved.sh -- (on the k93, as root) back up the part of the NAND
# that is unique to this iPad, read-only, before Linux takes the rest.
#
# The flash partition table (block 0) says: boot 0, Effaceable 1, NVRAM 2-7,
# firmware 8-15, and syscfg / diag / the bad-block table inside block 0; iOS's
# FTL is 16-8191. Whichever way ndrG's block numbers map onto (CAU, block),
# blocks 0-15 of EVERY CAU on both buses is a superset of 0-15: 2 buses x 4
# CAUs x 16 blocks x 256 pages x 8224 bytes = 269 MB.
#
# Writes, into $OUT (default /root/nand-backup, on the NFS root = raphael):
#   fmi<B>-cau<C>-blk0-15.bin   raw pages as the bus delivers them (8224 B)
#   fmi<B>-cau<C>-blk0-15.bin.st one PPN status byte per page
#   fmi<B>-bootpage<P>.bin      block 0 pages 0-1, boot format, BCH dropped
#   id.txt                      registers, READ ID, firmware, parameters
#   SHA256SUMS
# Uses nandctl-k93 (nand-k93/, -DPPN_K93): read-only opcodes only.
set -eu
NC=${NC:-/root/nandctl-k93}
OUT=${OUT:-/root/nand-backup}
mkdir -p "$OUT"
cd "$OUT"
log() { echo "$(date +%T) $*"; }

log "identification -> id.txt"
{
	echo "# k93 NAND identification, $(date)"
	"$NC" regs
	for b in 0 1; do "$NC" readid $b 0; done
	"$NC" ppninfo
	for b in 0 1; do "$NC" params $b 0; done
} > id.txt 2>&1

for b in 0 1; do
	for p in 0 1; do
		log "FMI$b boot page $p"
		"$NC" bootpage $b 0 $p "fmi$b-bootpage$p.bin" 2>&1 | tail -1
	done
done

for b in 0 1; do
	for c in 0 1 2 3; do
		f="fmi$b-cau$c-blk0-15.bin"
		log "FMI$b CAU$c blocks 0-15 -> $f"
		"$NC" dump $b 0 $c 0 16 "$f" 2>&1 | tail -1
		bad=$(od -A n -t x1 -v "$f.st" | tr ' ' '\n' | grep -v -c -E '^(40)?$' || true)
		log "  pages with status other than 0x40: $bad (0x49 = erased)"
	done
done

log "checksums"
sha256sum *.bin *.st id.txt > SHA256SUMS
log "done: $(du -sh "$OUT" | cut -f1) in $OUT"
