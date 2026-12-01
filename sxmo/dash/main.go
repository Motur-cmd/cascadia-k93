// k93-dash -- the k93 (iPad 2) home screen: a terminal UI in the dryviq-tools
// style (see STYLE.md in that repository), full screen in foot, on its own sway
// workspace "home".
//
//	┌──────────────────────────────────────────────┐
//	│ header art (purple)   Time …     Wi-Fi …      │
//	│ subtitle (dim)        Battery …  Jellyfin …   │
//	├──────────────────────────────────────────────┤
//	│ Apps                       (or a screen:     │
//	│ ┌────────┐ ┌────────┐       Jellyfin)        │
//	│ │  App   │ │  App   │                        │
//	│ status line (yellow)                         │
//	└──────────────────────────────────────────────┘
//
// Why Go and not the Bash dashboard it imitates: on this CPU (two Cortex-A9
// cores, Alpine's armv6 bash) a Bash repaint of an 85x32 frame took ~1 s, so
// every tap would have waited a second (measured 2026-11-30). tcell diffs the
// frame and writes only changed cells.
//
// Touch: foot reports a tap as a mouse button press/release when the program
// has mouse tracking on, so a tap is a click here.  Anything tappable acts on
// RELEASE over the same target it was pressed on, like a GUI button: a finger
// that lands on the wrong tile can slide off it.
//
// Nothing that forks or touches the network runs on the UI goroutine: the
// status panel, the app list, Jellyfin and the sway window watcher run in
// goroutines and hand their results over as events.  Painting only reads.
package main

import (
	"bufio"
	"fmt"
	"os"
	"os/exec"
	"os/signal"
	"path/filepath"
	"regexp"
	"sort"
	"strconv"
	"strings"
	"syscall"
	"time"

	"github.com/gdamore/tcell/v2"
)

// --- palette: one job per colour (STYLE.md, Part 1) -------------------------

var (
	stPlain  = tcell.StyleDefault
	stBrand  = tcell.StyleDefault.Foreground(tcell.PaletteColor(5))            // purple: the header art only
	stFrame  = tcell.StyleDefault.Foreground(tcell.PaletteColor(2)).Bold(true) // structure
	stAction = tcell.StyleDefault.Foreground(tcell.PaletteColor(2))            // buttons
	stSect   = tcell.StyleDefault.Foreground(tcell.PaletteColor(1))            // section heading
	stTitle  = tcell.StyleDefault.Foreground(tcell.PaletteColor(4)).Bold(true) // screen title
	stLabel  = tcell.StyleDefault.Foreground(tcell.PaletteColor(12))           // field label
	stStatus = tcell.StyleDefault.Foreground(tcell.PaletteColor(3))            // status line
	stHint   = tcell.StyleDefault.Dim(true)                                    // secondary text
	stFocus  = tcell.StyleDefault.Reverse(true)                                // the one focused / pressed element
)

// --- apps ---------------------------------------------------------------------

// An app is a command, or one of the dashboard's own screens (Screen set).
type app struct {
	Name, Cmd, Screen string
}

var desktopDirs = []string{
	filepath.Join(os.Getenv("HOME"), ".local/share/applications"),
	"/usr/local/share/applications",
	"/usr/share/applications",
}

// The drawer's rules (X11 and desktop plumbing; terminals -- Terminal has its
// own button), plus what this screen does itself or does not want as a tile:
// mpv is the player Jellyfin drives, not an app; the shim is driven by the
// Jellyfin screen.
var skip = map[string]bool{
	"openbox": true, "tint2": true, "tint2conf": true, "x11vnc": true,
	"xdg-desktop-portal-gtk": true, "org.freedesktop.Xwayland": true,
	"geoclue-demo-agent": true, "geoclue-where-am-i": true, "foot": true,
	"foot-server": true, "footclient": true, "xterm": true, "uxterm": true, "conky": true,
	"mpv": true, "jellyfin-mpv-shim": true,
}

// Jellyfin sorts in with the installed apps; Settings and Terminal are pinned
// at the end.
var internal = []app{{Name: "Jellyfin", Screen: "jellyfin"}, {Name: "Processes", Screen: "procs"}}
var extras = []app{
	{Name: "Settings", Screen: "settings"},
	{Name: "Terminal", Screen: "term"},
}

var fieldCode = regexp.MustCompile(` +%[a-zA-Z]`)

func loadApps() []app {
	seen := map[string]bool{}
	apps := append([]app{}, internal...)
	for _, d := range desktopDirs {
		ents, err := os.ReadDir(d)
		if err != nil {
			continue
		}
		for _, e := range ents {
			base, ok := strings.CutSuffix(e.Name(), ".desktop")
			if !ok || seen[base] {
				continue
			}
			seen[base] = true // the first directory with a name wins, even when skipped
			if skip[base] {
				continue
			}
			kv := readDesktop(filepath.Join(d, e.Name()))
			if t := kv["Type"]; t != "" && t != "Application" {
				continue
			}
			if kv["Terminal"] == "true" || kv["NoDisplay"] == "true" || kv["Hidden"] == "true" ||
				kv["Name"] == "" || kv["Exec"] == "" {
				continue
			}
			cmd := strings.TrimSuffix(fieldCode.ReplaceAllString(kv["Exec"], ""), " --")
			apps = append(apps, app{Name: kv["Name"], Cmd: cmd})
		}
	}
	sort.Slice(apps, func(i, j int) bool { return strings.ToLower(apps[i].Name) < strings.ToLower(apps[j].Name) })
	return append(apps, extras...)
}

// The [Desktop Entry] group only: actions groups repeat Name= and Exec=.
func readDesktop(path string) map[string]string {
	kv := map[string]string{}
	f, err := os.Open(path)
	if err != nil {
		return kv
	}
	defer f.Close()
	group := ""
	sc := bufio.NewScanner(f)
	for sc.Scan() {
		line := strings.TrimSpace(sc.Text())
		if strings.HasPrefix(line, "[") {
			group = line
			continue
		}
		k, v, ok := strings.Cut(line, "=")
		if group != "[Desktop Entry]" || !ok {
			continue
		}
		if _, dup := kv[strings.TrimSpace(k)]; !dup {
			kv[strings.TrimSpace(k)] = strings.TrimSpace(v)
		}
	}
	return kv
}

// spawn starts a command in its own session, so it outlives the dashboard (a
// respawn must not take the apps with it).  It opens on THIS workspace, under
// the dashboard's eyes: the window watcher (sway.go) moves the window to
// workspace 1 as it appears and follows it.  Switching first showed the empty
// desktop for the seconds an app takes to start.
func spawn(command string, nice bool) error {
	argv := []string{"sh", "-c", command}
	if nice {
		argv = append([]string{"nice", "-n", "10"}, argv...)
	}
	cmd := exec.Command(argv[0], argv[1:]...)
	cmd.SysProcAttr = &syscall.SysProcAttr{Setsid: true}
	if err := cmd.Start(); err != nil {
		return err
	}
	go cmd.Wait() // reap it
	return nil
}

// --- status panel -------------------------------------------------------------

// Everything Sxmo's top bar shows (sxmo_hook_statusbar.sh: time, battery,
// network, audio, notifications), plus what the iPad has and the bar does not
// say: Bluetooth, brightness, location.  Read off the UI goroutine.
type status struct {
	Battery, WiFi, Bluetooth, Volume, Mic, Brightness, Location, Alerts string
}

func run(name string, args ...string) string {
	out, _ := exec.Command(name, args...).Output()
	return string(out)
}

// "Volume: 0.29" / "Volume: 0.29 [MUTED]" (wpctl, PipeWire's own tool: no
// pactl round trip, no Sxmo script to source)
func wpVolume(target string) (int, bool, bool) {
	f := strings.Fields(run("wpctl", "get-volume", target))
	if len(f) < 2 {
		return 0, false, false
	}
	v, err := strconv.ParseFloat(f[1], 64)
	return int(v*100 + 0.5), strings.Contains(strings.Join(f, " "), "MUTED"), err == nil
}

func readStatus() status {
	var s status
	cap := readTrim("/sys/class/power_supply/battery/capacity")
	st := strings.ToLower(readTrim("/sys/class/power_supply/battery/status"))
	switch {
	case cap == "":
		s.Battery = "unknown"
	case st == "" || st == "unknown":
		s.Battery = cap + "%"
	default:
		s.Battery = cap + "% " + st
	}

	s.WiFi = "off"
	link := run("iw", "dev", "wlan0", "link")
	ssid, sig := "", ""
	for _, l := range strings.Split(link, "\n") {
		l = strings.TrimSpace(l)
		if v, ok := strings.CutPrefix(l, "SSID: "); ok {
			ssid = v
		}
		if v, ok := strings.CutPrefix(l, "signal: "); ok {
			sig = strings.ReplaceAll(v, " ", "")
		}
	}
	switch {
	case ssid != "":
		s.WiFi = strings.TrimSpace(ssid + " " + sig)
	case strings.Contains(link, "Not connected"):
		s.WiFi = "not connected"
	}

	s.Bluetooth = "off"
	if strings.Contains(run("bluetoothctl", "show"), "Powered: yes") {
		s.Bluetooth = "on"
		var names []string
		for _, l := range strings.Split(strings.TrimSpace(run("bluetoothctl", "devices", "Connected")), "\n") {
			if f := strings.SplitN(l, " ", 3); len(f) == 3 && f[0] == "Device" {
				names = append(names, f[2])
			}
		}
		if len(names) > 0 {
			s.Bluetooth = strings.Join(names, ", ")
		}
	}

	if v, muted, ok := wpVolume("@DEFAULT_AUDIO_SINK@"); !ok {
		s.Volume = "no audio"
	} else if muted {
		s.Volume = "muted"
	} else {
		s.Volume = fmt.Sprintf("%d%%", v)
	}
	if _, muted, ok := wpVolume("@DEFAULT_AUDIO_SOURCE@"); !ok {
		s.Mic = "none"
	} else if muted {
		s.Mic = "muted"
	} else {
		s.Mic = "on"
	}

	s.Brightness = "?"
	if m, _ := filepath.Glob("/sys/class/backlight/*"); len(m) > 0 {
		cur, _ := strconv.Atoi(readTrim(m[0] + "/brightness"))
		top, _ := strconv.Atoi(readTrim(m[0] + "/max_brightness"))
		if top > 0 {
			s.Brightness = fmt.Sprintf("%d%%", (cur*100+top/2)/top)
		}
	}

	// geoclue is started on demand by apps that ask where they are
	s.Location = "off"
	if exec.Command("pgrep", "-x", "geoclue").Run() == nil {
		s.Location = "in use"
	}

	dir := os.Getenv("SXMO_NOTIFDIR")
	if dir == "" {
		dir = filepath.Join(os.Getenv("HOME"), ".local/share/sxmo/notifications")
	}
	n := 0
	if ents, err := os.ReadDir(dir); err == nil {
		n = len(ents)
	}
	s.Alerts = "none"
	if n > 0 {
		s.Alerts = fmt.Sprint(n)
	}
	return s
}

func readTrim(p string) string {
	b, _ := os.ReadFile(p)
	return strings.TrimSpace(string(b))
}

// --- drawing primitives -------------------------------------------------------

type rect struct{ x, y, w, h int }

func (r rect) has(x, y int) bool { return x >= r.x && x < r.x+r.w && y >= r.y && y < r.y+r.h }

// A tap target, rebuilt on every paint.  Keyed by name, not position, so the
// target a finger is down on survives a repaint (the clock ticking, say).
type hit struct {
	key  string
	r    rect
	act  func()
	tap  func(x int) // instead of act: a tap that needs where it landed (a slider)
	drag func(x int) // the finger moving while down on it (a slider)
}

type ui struct {
	s      tcell.Screen
	header []string
	sub    string
	apps   []app
	st     status
	view   string // "" (the apps grid), "jellyfin" or "procs"
	jf     *jellyfin
	ps     *procScreen
	set    *settings

	kb      *kbTarget // the on-screen keyboard's target; nil = keyboard down
	kbShift bool
	kbSyms  bool
	kbCtrl  bool
	term    *termScreen

	msg    string // the status line; replaces, never stacks
	msgGen int

	hits    []hit
	pressed string // the target a finger is down on
	focus   int    // keyboard focus in the apps grid, -1 = none shown
	cols    int    // the grid's columns at the last paint (keyboard moves)
	nApps   int    // tiles shown at the last paint
}

func (u *ui) text(x, y, max int, s string, st tcell.Style) int {
	n := 0
	for _, r := range s {
		if max >= 0 && n >= max {
			break
		}
		u.s.SetContent(x+n, y, r, nil, st)
		n++
	}
	return n
}

func (u *ui) fill(r rect, st tcell.Style) {
	for y := r.y; y < r.y+r.h; y++ {
		for x := r.x; x < r.x+r.w; x++ {
			u.s.SetContent(x, y, ' ', nil, st)
		}
	}
}

func (u *ui) hline(y, x0, x1 int, st tcell.Style) {
	for x := x0; x <= x1; x++ {
		u.s.SetContent(x, y, '─', nil, st)
	}
}

func (u *ui) box(r rect, st tcell.Style) {
	x1, y1 := r.x+r.w-1, r.y+r.h-1
	u.hline(r.y, r.x+1, x1-1, st)
	u.hline(y1, r.x+1, x1-1, st)
	for y := r.y + 1; y < y1; y++ {
		u.s.SetContent(r.x, y, '│', nil, st)
		u.s.SetContent(x1, y, '│', nil, st)
	}
	u.s.SetContent(r.x, r.y, '┌', nil, st)
	u.s.SetContent(x1, r.y, '┐', nil, st)
	u.s.SetContent(r.x, y1, '└', nil, st)
	u.s.SetContent(x1, y1, '┘', nil, st)
}

// A rule across the frame fuses with it: ├───┤, never a line beside a line.
func (u *ui) rule(y, w int) {
	u.hline(y, 1, w-2, stFrame)
	u.s.SetContent(0, y, '├', nil, stFrame)
	u.s.SetContent(w-1, y, '┤', nil, stFrame)
}

func runeLen(s string) int { return len([]rune(s)) }

func clip(s string, n int) string {
	if n <= 0 {
		return ""
	}
	if r := []rune(s); len(r) > n {
		if n == 1 {
			return "…"
		}
		return string(r[:n-1]) + "…"
	}
	return s
}

// button: boxed (h >= 3) or compact "[ Caption ]" (h 1), caption centred.
// Registers itself as a tap target.
func (u *ui) button(key string, r rect, caption string, act func()) {
	u.hits = append(u.hits, hit{key: key, r: r, act: act})
	hot := u.pressed == key
	inner := r.w - 2
	if r.h < 3 {
		inner = r.w - 4
	}
	if inner < 1 {
		return
	}
	caption = clip(caption, inner)
	padL := (inner - runeLen(caption)) / 2
	body := strings.Repeat(" ", padL) + caption + strings.Repeat(" ", inner-padL-runeLen(caption))
	if r.h < 3 {
		st := stAction
		if hot {
			st = stFocus
		}
		u.text(r.x, r.y, r.w, "[ "+body+" ]", st)
		return
	}
	u.box(r, stAction)
	st := stPlain
	if hot {
		st = stFocus
	}
	u.fill(rect{r.x + 1, r.y + 1, inner, r.h - 2}, st)
	u.text(r.x+1, r.y+r.h/2, inner, body, st)
}

// --- layout + paint -------------------------------------------------------------

// header paints the art and the status, beside the art or under it --
// whichever takes fewer rows (rows are what landscape is short of) -- in as
// many columns as fit.  It returns the first row below the header's rule.
func (u *ui) header_(w int) int {
	items := [][2]string{
		{"Time", time.Now().Format("15:04 Mon 2 Jan")},
		{"Battery", u.st.Battery},
		{"Wi-Fi", u.st.WiFi},
		{"Bluetooth", u.st.Bluetooth},
		{"Volume", u.st.Volume},
		{"Mic", u.st.Mic},
		{"Display", u.st.Brightness},
		{"Location", u.st.Location},
		{"Alerts", u.st.Alerts},
	}
	artW := runeLen(u.sub)
	for _, l := range u.header {
		artW = max(artW, runeLen(l))
	}
	artH := len(u.header)
	if u.sub != "" {
		artH++
	}
	const labelW, valW = 10, 18 // a value longer than this is clipped
	colW := labelW + valW + 2

	y := 1
	for _, l := range u.header {
		u.text(3, y, w-4, l, stBrand)
		y++
	}
	if u.sub != "" {
		u.text(3, y, w-4, u.sub, stHint)
	}

	layout := func(avail int) (cols, rows int) {
		cols = max(1, min(len(items), avail/colW))
		return cols, (len(items) + cols - 1) / cols
	}
	besideX := 3 + artW + 4
	bCols, bRows := layout(w - 2 - besideX)
	uCols, uRows := layout(w - 5)
	x0, y0, cols, rows, height := besideX, 1, bCols, bRows, max(artH, bRows)
	if w-2-besideX < colW || artH+uRows < height {
		x0, y0, cols, rows, height = 3, 1+artH, uCols, uRows, artH+uRows
	}
	cw := (w - 2 - x0) / cols
	for i, it := range items {
		x, yy := x0+(i/rows)*cw, y0+i%rows
		u.text(x, yy, labelW, it[0], stLabel)
		u.text(x+labelW, yy, cw-labelW-1, clip(it[1], min(valW, cw-labelW-1)), stPlain)
	}
	u.rule(1+height, w)
	return 2 + height
}

func (u *ui) draw() {
	s := u.s
	s.Clear()
	u.hits = u.hits[:0]
	w, h := s.Size()
	if w < 30 || h < 14 {
		u.text(0, 0, w, "window too small", stHint)
		s.Show()
		return
	}
	u.box(rect{0, 0, w, h}, stFrame)
	y := u.header_(w)
	msgRow := h - 2 // the status line, just above the frame's bottom edge
	body := rect{2, y, w - 4, msgRow - y}
	kbTop := -1
	if u.kb != nil && msgRow-u.kbHeight()-y >= 6 {
		kbTop = msgRow - u.kbHeight()
		body.h = kbTop - y
	}
	switch {
	case u.view == "jellyfin" && u.jf != nil:
		u.jf.draw(u, body)
	case u.view == "procs" && u.ps != nil:
		u.ps.draw(u, body)
	case u.view == "settings" && u.set != nil:
		u.set.draw(u, body)
	case u.view == "term" && u.term != nil:
		u.term.draw(u, body)
	default:
		u.drawApps(body)
	}
	if kbTop >= 0 { // after the screen: the keyboard's lines join the frame
		u.drawKeyboard(kbTop, w)
	}
	if u.msg != "" {
		u.text(2, msgRow, w-3, clip(u.msg, w-4), stStatus)
	}
	s.Show()
}

func (u *ui) drawApps(b rect) {
	u.text(b.x, b.y, b.w, "Apps", stSect)
	top := b.y + 1
	space := b.y + b.h - top

	cols := max(2, min(4, b.w/18))
	bw := (b.w - (cols-1)*2) / cols
	n := len(u.apps)
	gridRows := (n + cols - 1) / cols
	// Degrade, don't overflow: boxed with a gap row, boxed, compact double
	// spaced, compact -- whichever first fits.
	bh, step := 3, 4
	switch {
	case gridRows*4-1 <= space:
	case gridRows*3 <= space:
		step = 3
	case gridRows*2-1 <= space:
		bh, step = 1, 2
	default:
		bh, step = 1, 1
	}
	u.cols, u.nApps = cols, 0
	for i, a := range u.apps {
		r := rect{b.x + (i%cols)*(bw+2), top + (i/cols)*step, bw, bh}
		if r.y+r.h > b.y+b.h {
			break // still too many: the rest stay off screen rather than over the status line
		}
		a := a
		key := fmt.Sprintf("app:%s", a.Name)
		if i == u.focus {
			u.pressed = key // keyboard focus shows the same way as a press
		}
		u.button(key, r, a.Name, func() { u.open(a) })
		u.nApps++
	}
}

// --- actions ----------------------------------------------------------------------

func (u *ui) say(msg string, d time.Duration) {
	u.msg = msg
	u.msgGen++
	gen := u.msgGen
	if d > 0 {
		time.AfterFunc(d, func() { u.s.PostEvent(&evClearMsg{time.Now(), gen}) })
	}
}

func (u *ui) open(a app) {
	if a.Screen == "jellyfin" {
		if u.jf == nil {
			u.jf = newJellyfin(u)
		}
		u.view = "jellyfin"
		u.jf.enter()
		return
	}
	if a.Screen == "term" {
		if u.term == nil {
			u.term = newTermScreen(u)
		}
		u.view = "term"
		u.term.enter()
		return
	}
	if a.Screen == "settings" {
		if u.set == nil {
			u.set = newSettings(u)
		}
		u.view = "settings"
		u.set.enter()
		return
	}
	if a.Screen == "procs" {
		if u.ps == nil {
			u.ps = newProcScreen(u)
		}
		u.view = "procs"
		u.ps.enter()
		return
	}
	if err := spawn(a.Cmd, false); err != nil {
		u.say("Could not open "+a.Name+": "+err.Error(), 6*time.Second)
		return
	}
	u.say("Opening "+a.Name+"…", 20*time.Second) // cleared when its window comes up
}

// home: the Home button pressed while the dashboard is in front (SIGUSR1 from
// k93_home.sh) -- back to the apps grid.
func (u *ui) home() {
	u.kbClose()
	if u.view == "jellyfin" {
		u.jf.leave()
	}
	if u.view == "procs" {
		u.ps.leave()
	}
	if u.view == "settings" {
		u.set.leave()
	}
	if u.view == "term" {
		u.term.leave() // the shell keeps running
	}
	u.view = ""
	u.focus = -1
	u.pressed = ""
}

// --- events ---------------------------------------------------------------------

type evStatus struct {
	when time.Time
	st   status
	apps []app
}

func (e *evStatus) When() time.Time { return e.when }

type evClearMsg struct {
	when time.Time
	gen  int
}

func (e *evClearMsg) When() time.Time { return e.when }

type evRelease struct{ when time.Time }

func (e *evRelease) When() time.Time { return e.when }

// evFunc runs a function on the UI goroutine: how goroutines hand results over.
type evFunc struct {
	when time.Time
	f    func()
}

func (e *evFunc) When() time.Time { return e.when }

func (u *ui) post(f func()) { u.s.PostEvent(&evFunc{time.Now(), f}) }

func (u *ui) at(x, y int) *hit {
	for i := range u.hits {
		if u.hits[i].r.has(x, y) {
			return &u.hits[i]
		}
	}
	return nil
}

func (u *ui) key(ev *tcell.EventKey) {
	switch u.view {
	case "jellyfin":
		u.jf.key(ev)
		return
	case "settings":
		u.set.key(ev)
		return
	case "term":
		u.term.key(ev)
		return
	case "procs":
		switch ev.Key() {
		case tcell.KeyUp:
			u.ps.scroll(-1)
		case tcell.KeyDown:
			u.ps.scroll(1)
		case tcell.KeyEscape:
			u.ps.leave()
		}
		return
	}
	cols := max(u.cols, 1)
	move := func(d int) {
		if u.focus < 0 {
			u.focus = 0
		} else if f := u.focus + d; f >= 0 && f < u.nApps {
			u.focus = f
		}
	}
	switch ev.Key() {
	case tcell.KeyLeft:
		move(-1)
	case tcell.KeyRight:
		move(1)
	case tcell.KeyUp:
		move(-cols)
	case tcell.KeyDown:
		move(cols)
	case tcell.KeyEnter:
		if u.focus >= 0 && u.focus < len(u.apps) {
			u.open(u.apps[u.focus])
		}
	case tcell.KeyEscape:
		u.focus = -1
	}
	u.pressed = ""
}

func main() {
	if len(os.Args) == 3 && os.Args[1] == "--preview" {
		preview(os.Args[2], "")
		return
	}
	if len(os.Args) == 4 && os.Args[1] == "--preview" {
		preview(os.Args[2], os.Args[3])
		return
	}
	s, err := tcell.NewScreen()
	if err != nil {
		fmt.Fprintln(os.Stderr, "k93-dash:", err)
		os.Exit(1)
	}
	if err := s.Init(); err != nil {
		fmt.Fprintln(os.Stderr, "k93-dash:", err)
		os.Exit(1)
	}
	defer s.Fini()
	// drag events too: a slider follows the finger
	s.EnableMouse(tcell.MouseButtonEvents | tcell.MouseDragEvents)
	s.HideCursor()

	u := &ui{s: s, focus: -1}
	u.header, u.sub = loadHeader()
	u.apps = loadApps()
	u.st = readStatus()

	// The status panel and the app list, refreshed off the UI goroutine. Ten
	// seconds keeps the clock's minute close enough without waking the CPU
	// for nothing; a newly installed app appears within that time too.
	go func() {
		for range time.Tick(10 * time.Second) {
			s.PostEvent(&evStatus{time.Now(), readStatus(), loadApps()})
		}
	}()
	go watchWindows(u)

	// SIGUSR1: Home pressed with the dashboard in front (k93_home.sh).
	// SIGUSR2: open Settings (k93-settings, the Sxmo menu's Settings entry).
	// SIGHUP: write the frame on screen as text to $XDG_RUNTIME_DIR/k93-dash.txt
	// (no screenshot tool works on this compositor), with the state behind it.
	sigs := make(chan os.Signal, 1)
	signal.Notify(sigs, syscall.SIGUSR1, syscall.SIGUSR2, syscall.SIGHUP)
	go func() {
		for sg := range sigs {
			if sg == syscall.SIGHUP {
				u.post(u.dump)
				continue
			}
			if sg == syscall.SIGUSR2 {
				u.post(func() {
					u.home()
					for _, a := range extras {
						if a.Screen == "settings" {
							u.open(a)
						}
					}
				})
			} else {
				u.post(u.home)
			}
		}
	}()

	u.draw()
	for {
		switch ev := s.PollEvent().(type) {
		case nil:
			return
		case *tcell.EventResize:
			s.Sync()
		case *evStatus:
			u.st, u.apps = ev.st, ev.apps
		case *evClearMsg:
			if ev.gen == u.msgGen {
				u.msg = ""
			}
		case *evRelease:
			u.pressed = ""
		case *evFunc:
			ev.f()
		case *tcell.EventMouse:
			x, y := ev.Position()
			btn := ev.Buttons()
			switch {
			case btn&(tcell.WheelUp|tcell.WheelDown) != 0:
				d := 3
				if btn&tcell.WheelUp != 0 {
					d = -3
				}
				switch u.view {
				case "jellyfin":
					u.jf.scroll(d)
				case "procs":
					u.ps.scroll(d)
				case "settings":
					u.set.scroll(d)
				}
			case btn&tcell.Button1 != 0:
				if u.pressed == "" { // the press
					u.focus = -1 // touch in use: no keyboard focus on screen
					if h := u.at(x, y); h != nil {
						u.pressed = h.key
						if h.drag != nil {
							h.drag(x)
						}
					}
				} else { // moving while down: only a slider cares
					for i := range u.hits {
						if u.hits[i].key == u.pressed && u.hits[i].drag != nil {
							u.hits[i].drag(x)
						}
					}
				}
			case u.pressed != "": // the release
				h := u.at(x, y)
				if h != nil && h.key == u.pressed {
					act, tap := h.act, h.tap
					// keep the target reversed a moment: the tap was seen
					time.AfterFunc(200*time.Millisecond, func() { s.PostEvent(&evRelease{time.Now()}) })
					if tap != nil {
						tap(x)
					} else if act != nil {
						act()
					}
				} else if h == nil || h.drag == nil {
					u.pressed = ""
				}
			}
		case *tcell.EventKey:
			if ev.Key() == tcell.KeyCtrlL {
				s.Sync()
			} else {
				u.key(ev)
			}
			// No quit key: this is the home screen.  Its launcher (k93-dash)
			// restarts it if it ever exits.
		}
		u.draw()
	}
}

// dump writes the frame on screen as text, then a line of state.
func (u *ui) dump() {
	w, h := u.s.Size()
	var b strings.Builder
	for y := 0; y < h; y++ {
		var line strings.Builder
		for x := 0; x < w; x++ {
			r, _, _, _ := u.s.GetContent(x, y)
			if r == 0 {
				r = ' '
			}
			line.WriteRune(r)
		}
		b.WriteString(strings.TrimRight(line.String(), " ") + "\n")
	}
	fmt.Fprintf(&b, "size %dx%d view=%q keyboard=%v pressed=%q hits=%d msg=%q\n",
		w, h, u.view, u.kb != nil, u.pressed, len(u.hits), u.msg)
	dir := os.Getenv("XDG_RUNTIME_DIR")
	if dir == "" {
		dir = "/tmp"
	}
	_ = os.WriteFile(filepath.Join(dir, "k93-dash.txt"), []byte(b.String()), 0o644)
}

// The header art: the user's own if there is one, else the installed default.
// A line starting "#sub " is the subtitle (dim), so the art file carries its
// own caption.
func loadHeader() ([]string, string) {
	for _, p := range []string{
		filepath.Join(os.Getenv("HOME"), ".config/k93-dash/header.txt"),
		"/usr/local/share/k93-dash/header.txt",
	} {
		b, err := os.ReadFile(p)
		if err != nil {
			continue
		}
		var art []string
		sub := ""
		for _, l := range strings.Split(strings.TrimRight(string(b), "\n"), "\n") {
			if v, ok := strings.CutPrefix(l, "#sub "); ok {
				sub = v
				continue
			}
			art = append(art, strings.TrimRight(l, " "))
		}
		return art, sub
	}
	return []string{"k93"}, ""
}

// preview renders one frame headlessly and prints it as text -- the
// counterpart of dryviq-tools' gui/preview: no terminal, so it works over ssh
// and its output can be diffed.
//
//	k93-dash-ui --preview 69x46            the apps grid
//	k93-dash-ui --preview 69x46 jellyfin   the Jellyfin screen (top level)
//	k93-dash-ui --preview 69x46 procs      the Processes screen
//	k93-dash-ui --preview 69x46 settings:Display   a Settings page
func preview(size, view string) {
	var w, h int
	if _, err := fmt.Sscanf(size, "%dx%d", &w, &h); err != nil {
		fmt.Fprintln(os.Stderr, "usage: k93-dash-ui --preview COLSxROWS [jellyfin]")
		os.Exit(2)
	}
	s := tcell.NewSimulationScreen("UTF-8")
	if err := s.Init(); err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	s.SetSize(w, h)
	u := &ui{s: s, focus: -1}
	u.header, u.sub = loadHeader()
	u.apps, u.st = loadApps(), readStatus()
	if page, ok := strings.CutPrefix(view, "settings"); ok {
		u.set = newSettings(u)
		u.view = "settings"
		u.set.enter()
		if page = strings.TrimPrefix(page, ":"); page != "" {
			u.set.open(page)
		}
		// let the page's background loads land (they post events)
		time.AfterFunc(6*time.Second, func() { s.PostEvent(&evRelease{time.Now()}) })
	loop:
		for {
			switch ev := s.PollEvent().(type) {
			case *evFunc:
				ev.f()
			case *evRelease, nil:
				break loop
			}
		}
	}
	if view == "term" {
		u.term = newTermScreen(u)
		u.view = "term"
		u.term.enter()
		u.draw() // sets the shell's size
		time.AfterFunc(2*time.Second, func() { s.PostEvent(&evRelease{time.Now()}) })
	tl:
		for {
			switch ev := s.PollEvent().(type) {
			case *evFunc:
				ev.f()
			case *evRelease, nil:
				break tl
			}
		}
	}
	if view == "keyboard" {
		u.kbOpen(&kbTarget{insert: func(string) {}})
	}
	if view == "procs" {
		u.ps = newProcScreen(u)
		u.view = "procs"
		u.ps.list, _ = readProcs(nil, 0)
	}
	if view == "jellyfin" {
		u.jf = newJellyfin(u)
		u.view = "jellyfin"
		items, err := u.jf.srv.top()
		u.jf.layers = []layer{{title: "Jellyfin", items: items, err: err}}
	}
	u.draw()
	cells, cw, ch := s.GetContents()
	for y := 0; y < ch; y++ {
		var b strings.Builder
		for x := 0; x < cw; x++ {
			if r := cells[y*cw+x].Runes; len(r) > 0 {
				b.WriteRune(r[0])
			} else {
				b.WriteRune(' ')
			}
		}
		fmt.Println(strings.TrimRight(b.String(), " "))
	}
	s.Fini()
}
