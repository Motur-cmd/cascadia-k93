# nand-k93 -- read-only NAND tools for the k93 (iPad 2, 32 GB)

Cascadia's `tools/nand/` (`nandctl.c`, `ppn.c`, `ppn.h`; untouched copies in
`upstream/`), with the k93's geometry behind `-DPPN_K93` (`k93-changes.diff`):
4 CAUs x 2048 blocks x 256 pages of 8192 + 32 bytes, and `dump`'s bounds
checked against those constants instead of the p105's literals. The opcode
allowlist (read ID, status, PPN get-feature / parameters / data out) is
Cascadia's, unchanged: nothing here programs or erases.

    arm-linux-gnueabihf-gcc-13 -static -Os -Wall -DPPN_K93 -D_FILE_OFFSET_BITS=64 \
        -o nandctl-k93 nandctl.c ppn.c

`backup-reserved.sh` (on the iPad, as root): blocks 0-15 of every CAU on both
buses, boot pages, identification, SHA256SUMS. See K93-PORT-NOTES.md, "Step 2"
and "Step 3".

## nandwr: the write path (k93 only)

`nandwr.c`, built with `-DPPN_K93 -DPPN_WRITE`, erases and programs: erase
`6A ROW D7`, program `8A ROW <data> 17`, then `79` + the status poll -- read
out of the k93's iBEC (K93-PORT-NOTES.md, "Step 4, part 1"). Those opcodes
exist only in a `PPN_WRITE` build; `nandctl` still refuses everything but
Cascadia's read-only list. `ppn_write_ok()` allows CE0 only, blocks 16-2047 of
each CAU (0-15 hold boot, Effaceable, NVRAM, firmware), and every command
needs `--yes`.

    arm-linux-gnueabihf-gcc-13 -static -Os -Wall -DPPN_K93 -DPPN_WRITE         -D_FILE_OFFSET_BITS=64 -o nandwr nandwr.c ppn.c

    nandwr test BUS CE CAU BLK --yes   # save, erase, check, program page 0,
                                       # read back, erase again, check
