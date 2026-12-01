#!/bin/sh
# build.sh -- build k93-dash-ui for the iPad (32-bit ARM, static) and install
# it.  Run on a machine with Go (raphael: ~/sdk/go, installed 2026-11-30):
#
#   ./build.sh                  build ./k93-dash-ui
#   ./build.sh HOST             build, then install it on the iPad through ssh
#                               HOST (root) and restart the home screen
#
# The launcher (k93-dash) restarts the UI by itself once the old one exits,
# so an install is: copy, then kill the running UI.
set -e
cd "$(dirname "$0")"
export PATH="$HOME/sdk/go/bin:$PATH"
gofmt -l . | sed 's/^/gofmt: /'
go vet ./...
CGO_ENABLED=0 GOOS=linux GOARCH=arm GOARM=7 go build -trimpath -ldflags="-s -w" -o k93-dash-ui .
echo "built k93-dash-ui ($(wc -c < k93-dash-ui) bytes)"
[ -n "$1" ] || exit 0
ssh "$1" 'cat > /usr/local/bin/k93-dash-ui.new && chmod 755 /usr/local/bin/k93-dash-ui.new &&
	mv /usr/local/bin/k93-dash-ui.new /usr/local/bin/k93-dash-ui &&
	{ P=$(pidof k93-dash-ui) && kill $P; true; }' < k93-dash-ui
echo "installed on $1; the home screen restarts in a second"
