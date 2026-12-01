# Licensing

The default for this repository is the **GNU Affero General Public License,
version 3 or later** (`AGPL-3.0-or-later`, text in [`LICENSE`](LICENSE)).
It is a strong copyleft licence. Anyone may use, study, change and share this
work. Anyone who distributes it, or runs a modified version for others over a
network, must pass on the same freedoms, with their source, under the same
licence. Improvements stay public.

Some parts carry a different licence, because they are derived from, or
destined for, projects that have their own:

| Path | Licence | Why |
|------|---------|-----|
| everything not listed below | AGPL-3.0-or-later | original to this project |
| `0003`–`0010-*.patch` (kernel and initramfs patches) | GPL-2.0-only | Linux kernel code ([`LICENSES/GPL-2.0.txt`](LICENSES/GPL-2.0.txt)) |
| `drivers-wip/` | GPL-2.0-only | Linux kernel drivers (audio, NAND/MTD) and their test tools |
| `debug/*.c`, `debug/*.patch` | GPL-2.0-only | trace builds of kernel drivers |
| `nand-k93/` | GPL-2.0-only | derived from Project Cascadia's `tools/nand/` (GPL-2.0) |
| `k93-fixed.py`, `p105-fixed.py`, `patch-ibec-autogo-k93.py` | GPL-2.0-only | derived from Project Cascadia's `patch-ibec-autogo.py` (GPL-2.0) |
| `dts-k93ap.dts` | GPL-2.0 OR MIT | derived from Project Cascadia's `dts/p105ap.dts`, which carries that licence |
| `sxmo/hooks/` | AGPL-3.0-only | modified copies of Sxmo's default hooks (Sxmo is AGPL-3.0-only) |
| `sxmo/tofi/0001-tofi-touch.patch` | MIT | a patch to tofi, which is MIT ([`LICENSES/MIT.txt`](LICENSES/MIT.txt)) |
| `sxmo/apps/jellyfin-mpv-shim/k93-width-480.patch` | GPL-3.0-or-later | a patch to jellyfin-mpv-shim, which is GPL-3.0 |

Copyright: the cascadia-k93 contributors. No Apple code or firmware is
included (see the README).
