#!/usr/bin/env python3
"""Make scripts/add-apk-packages.sh run without Docker.

Upstream runs apk-unpack.py inside the build image purely to get python3,
readelf and a network in one place -- nothing target-arch is executed. On a
Linux host that already has all three, the container is pure overhead, and
installing Docker on a k3s node to get it is not worth the risk.

This rewrites the docker invocation to call apk-unpack.py directly, mapping
the container's /cascadia back to $ROOT.
"""
import sys

PATH = sys.argv[1] if len(sys.argv) > 1 else "scripts/add-apk-packages.sh"

IMAGE_LINE = 'IMAGE="$IMAGE" bash "$ROOT/cascadia" image >/dev/null'
NATIVE = (
    'python3 "$ROOT/scripts/apk-unpack.py" \\\n'
    '    "${REPOS[@]}" --dest "$ROOT/$WORK" \\\n'
    '    --rootfs "$ROOT/build/initramfs-root" "$@"'
)


def main():
    src = open(PATH, encoding="utf-8").read()

    if 'apk-unpack.py" \\' in src:
        print("already patched")
        return

    if IMAGE_LINE not in src:
        raise SystemExit("could not find the docker image build line")
    src = src.replace(IMAGE_LINE, "# native build: docker image step skipped")

    start = src.find("docker run --rm")
    if start < 0:
        raise SystemExit("could not find the docker run invocation")
    tail = src.find('"$@"', start)
    if tail < 0:
        raise SystemExit("could not find the end of the docker invocation")
    end = tail + len('"$@"')

    src = src[:start] + NATIVE + src[end:]
    open(PATH, "w", encoding="utf-8").write(src)
    print("patched: apk-unpack.py now runs natively")


if __name__ == "__main__":
    main()
