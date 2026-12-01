# k93-dash: the home screen

The k93's home screen is a terminal UI, written in Go with
[tcell](https://github.com/gdamore/tcell). It runs full screen in foot, on its
own sway workspace `home`. Its look follows the dryviq-tools style guide:
purple header art, a bold green frame with rules joined to it, red section
headings, blue labels, a yellow status line, and reverse video only on what a
finger is touching.

```
┌───────────────────────────────────────────────────────────────────┐
│  ┏━╸┏━┓┏━┓┏━╸┏━┓╺┳┓╻┏━┓    Time      21:09 Mon 30 Nov             │
│  ┃  ┣━┫┗━┓┃  ┣━┫ ┃┃┃┣━┫    Battery   62% discharging              │
│  ┗━╸╹ ╹┗━┛┗━╸╹ ╹╺┻┛╹╹ ╹    Wi-Fi     HomeWiFi -62dBm             │
│  k93 · iPad 2              Bluetooth on   (… Volume, Mic, Display, │
│                                          Location, Alerts)         │
├───────────────────────────────────────────────────────────────────┤
│ Apps                                                              │
│ ┌──────────────────┐  ┌──────────────────┐  ┌──────────────────┐  │
│ │     Jellyfin     │  │    Processes     │  │     Settings     │  │
│ └──────────────────┘  └──────────────────┘  └──────────────────┘  │
```

It is Go rather than Bash for speed. On this CPU, a Bash repaint of a full
frame took about 1 s, so every tap would have waited a second. tcell repaints
in milliseconds. The UI uses about 9 MB of memory, plus about 8 MB for foot.

## Files

| file | what |
|------|------|
| `main.go` | the frame, the header (art and status), the apps grid, tap and key handling, `--preview` |
| `widgets.go` | rows, tiles, slider, checkbox row, confirm/password panel, `cmd`, `bg` |
| `term.go` | the Terminal screen: one shell on a pty (creack/pty), emulated by hinshun/vt10x, drawn under the header |
| `keyboard.go` | the on-screen keyboard: letters and symbols, shift, backspace, Done, docked above the status line |
| `sway.go` | the window watcher: moves a new window off `home` to workspace 1 and follows it, and returns to `home` when a workspace empties |
| `jellyfin.go` | the Jellyfin screen: browse, search, and cast to jellyfin-mpv-shim |
| `procs.go` | the Processes screen: what is running, and stopping what is safe to stop |
| `settings.go` | the Settings screen: Wi-Fi, Bluetooth, Display, Sound, Time zone, Power |
| `k93-dash` | the launcher, `/usr/local/bin`: foot plus the UI on `home`, restarted if it exits |
| `k93-settings` | `/usr/local/bin`: opens the Settings screen (SIGUSR2); the Sxmo menu runs it |
| `header.txt` | the default header art, `/usr/local/share/k93-dash/`; a `#sub` line is the caption |
| `build.sh` | build for the iPad, and optionally install |

Installed: `/usr/local/bin/{k93-dash,k93-dash-ui,k93-settings}`, plus the
header in `/usr/local/share/k93-dash/`. The session starts it with `exec
k93-dash`, along with `for_window [app_id="k93-dash"] move container to
workspace home`, in `~/.config/sxmo/sway`. To use your own header art, put it
in `~/.config/k93-dash/header.txt`.

On the running UI, `kill -HUP $(pidof k93-dash-ui)` writes the frame on
screen as text, plus a line of state, to `$XDG_RUNTIME_DIR/k93-dash.txt`.
Combined with `evgest` (injected taps), that lets you drive and read the
real screen over ssh.

Signals: SIGUSR1 means Home was pressed with the dashboard in front
(`k93_home.sh`), and goes back to the apps grid. SIGUSR2 opens Settings.

## Build and install

```sh
# on raphael (Go in ~/sdk/go), with this directory copied there
./build.sh                       # vet + build ./k93-dash-ui (ARMv7, static)
./build.sh root@IPAD             # ...and install it; the launcher restarts the UI
```

From the PC, the way this was done:

```sh
tar cf - -C sxmo dash | ssh user@192.168.1.217 'rm -rf ~/k93-dash-build && mkdir ~/k93-dash-build && tar xf - -C ~/k93-dash-build'
ssh user@192.168.1.217 'cat ~/k93-dash-build/dash/k93-dash-ui' |
  ssh user@192.168.1.217 'ssh -o HostKeyAlias=10.55.0.2 root@192.168.1.47 "cat > /usr/local/bin/k93-dash-ui.new && chmod 755 /usr/local/bin/k93-dash-ui.new && mv /usr/local/bin/k93-dash-ui.new /usr/local/bin/k93-dash-ui && kill \$(pidof k93-dash-ui)"'
```

## See a screen without the iPad's screen

There is no screenshot tool on this compositor, so the UI renders a frame as
text instead:

```sh
k93-dash-ui --preview 69x46                     # portrait at font 14
k93-dash-ui --preview 93x33                     # landscape
k93-dash-ui --preview 69x46 jellyfin            # a screen
k93-dash-ui --preview 69x46 procs
k93-dash-ui --preview 69x46 settings:Display    # a Settings page, with its data loaded
k93-dash-ui --preview 69x46 keyboard            # the keyboard up
k93-dash-ui --preview 69x44 term                # a live shell, 2 s after starting
```

## Adding a screen

A screen is a struct with `draw(u *ui, b rect)` and, as needed, `enter`,
`leave`, `key` and `scroll`. `procs.go` is the smallest complete example.

1. **A tile.** Add it to `internal` (sorted in with the apps) or `extras`
   (pinned at the end) in `main.go`: `{Name: "Backup", Screen: "backup"}`.
2. **Open it.** In `ui.open`, create the struct, set `u.view`, and call
   `enter`. Add it to the `switch` in `ui.draw`. Add it to `ui.home` (so Home
   leaves it), `ui.key`, and the wheel handling.
3. **Draw** inside `b`, the region under the header. The usual top is a title
   at `b.y+1` (`stTitle`) and a `‹ Back` button at the top right
   (`u.button(key, rect{b.x+b.w-12, b.y, 12, 3}, "‹ Back", s.back)`). The body
   starts at `b.y+4`.
4. **Widgets** (`widgets.go`):
   * `u.button(key, rect, caption, act)`: boxed when 3 rows tall, `[ … ]` when 1
   * `u.listView(rect, rows, &top, &per)`: two-line rows that page themselves
   * `u.tiles(rect, prefix, names, act)`: a grid of buttons
   * `u.slider(key, rect, value, set)`: tap or drag; − and + step by 5
   * `u.checkRow(key, rect, label, detail, on, act)`
   * `u.drawPanel(&panel{…}, rect)`: a question with buttons, or a password field
5. **Never block the UI goroutine.** Commands, network calls and file scans
   run in `bg(u, work, done)`. `work` runs in a goroutine, and `done` gets the
   result back on the UI goroutine. Use `cmd(timeout, stdin, name, args…)` to
   run a command. `u.say(msg, d)` puts a line on the status line (`0` keeps it
   until replaced).
6. **Text input** uses the home screen's own keyboard (`keyboard.go`): it
   docks above the status line and the screen's body shrinks to fit.
   `u.kbOpen(&kbTarget{insert, back, enter})` brings it up, and
   `u.kbClose()` puts it away (Home also closes it). `enter` is the Done key.
   With `term: true` it adds a row of terminal keys (Esc, Tab, Ctrl, | ~ /,
   and the arrows) and shows Done as ⏎. `special` receives those keys; Ctrl
   is one-shot and applied here.
   A physical keyboard's keys still arrive in the screen's `key`.

Rules carried over from the style guide:
* Colour has one job each. Data is plain.
* Only what is pressed is reverse video.
* Anything that cannot be undone with a tap asks first (`settings.ask`).
* Act on release, over the same target as the press, so a finger that lands
  on the wrong tile can slide off it.
