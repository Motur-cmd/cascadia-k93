#!/bin/sh
# configversion: f1282bb39c782471bb788ccf8df0bb76
# ~k93/.config/sxmo/hooks/apple,k93ap/sxmo_hook_apps.sh -- k93 device hook:
# the Apps menu.  Two sources, one menu (2026-11-30):
#  1. Sxmo's own Apps list (/usr/share/sxmo/default_hooks, called as is),
#     minus terminal apps (Vim, cmus, ...): no command-line windows from
#     menus; the main menu's Terminal entry is the deliberate way in.
#  2. Every installed app with a .desktop entry, so anything installed shows
#     up by itself: ~/.local/share/applications, /usr/local/share/applications,
#     /usr/share/applications (the first one with a given file name wins, so
#     a copy in ~/.local overrides).  Skipped: Terminal=true, NoDisplay /
#     Hidden, non-Application types, and the X11 / desktop plumbing listed in
#     SKIP.  An app without a .desktop file (jellyfin-mpv-shim) gets one in
#     /usr/local/share/applications.
# Every entry starts the app detached (setsid -f): sxmo_appmenu.sh runs a
# command with eval in the foreground, and a long-running app would hold the
# menu -- and the gesture lock with it.  When nothing is left, the k93
# context-menu hook drops Apps from the main menu.
. sxmo_hook_icons.sh

SKIP=" openbox tint2 tint2conf x11vnc xdg-desktop-portal-gtk org.freedesktop.Xwayland
 geoclue-demo-agent geoclue-where-am-i foot foot-server footclient xterm uxterm conky "

desktop_apps() {
	seen=" "
	for dir in "$HOME/.local/share/applications" /usr/local/share/applications /usr/share/applications; do
		for f in "$dir"/*.desktop; do
			[ -f "$f" ] || continue
			base=$(basename "$f" .desktop)
			case "$seen" in *" $base "*) continue ;; esac
			seen="$seen$base "
			case "$SKIP" in *" $base "*) continue ;; esac
			# the [Desktop Entry] group only
			awk -v icon="$icon_grd" '
				/^\[/ { grp = $0; next }
				grp != "[Desktop Entry]" { next }
				/^Name=/ && name == "" { name = substr($0, 6) }
				/^Exec=/ { exec = substr($0, 6) }
				/^Type=/ { type = substr($0, 6) }
				/^Terminal=/ { term = substr($0, 10) }
				/^(NoDisplay|Hidden)=true/ { hidden = 1 }
				END {
					if (name == "" || exec == "" || hidden || term == "true") exit
					if (type != "" && type != "Application") exit
					gsub(/ +%[a-zA-Z]/, "", exec)   # field codes: %u %U %f %F ...
					sub(/ +--$/, "", exec)
					printf "%s %s ^ 0 ^ setsid -f %s\n", icon, name, exec
				}' "$f"
		done
	done
}

{
	/usr/share/sxmo/default_hooks/sxmo_hook_apps.sh "$@" | grep -v -e 'sxmo_terminal\.sh'
	desktop_apps
} | awk -F ' \\^ ' '!seen[$1]++' | sort -f -t '^' -k 1,1
