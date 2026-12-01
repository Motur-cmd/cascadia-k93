// The Processes screen: what is running in the session, how much memory and
// CPU each takes, and which can be stopped.
//
// Only the user's own processes are listed (root's cannot be stopped from
// here anyway, and are the system by definition).  Of those, the ones the
// session needs are PROTECTED: shown, dimmed, never stoppable --
//
//   - the home screen itself: this program, its foot window and its launcher
//     (its whole ancestry, so whatever hosts it is covered too), and the
//     helpers it runs (the window watcher's swaymsg);
//   - the session: sway and what it draws with (swaybar, swaybg, Xwayland),
//     the D-Bus buses, superd and the services it supervises (PipeWire,
//     WirePlumber), touch gestures (lisgd), notifications (dunst), the volume
//     overlay (wob), idle handling (swayidle), battery monitoring (upower),
//     accessibility, conky;
//   - every Sxmo or k93 script and the helpers those scripts run (inotifywait,
//     pactl, swaymsg, sleep ...): a protected script's children are protected;
//
// Everything else -- the Jellyfin player, terminals, apps opened from here --
// can be stopped: a polite SIGTERM first, SIGKILL 3 s later if it is still
// there.  Stopping always asks first.
package main

import (
	"fmt"
	"os"
	"path/filepath"
	"sort"
	"strconv"
	"strings"
	"syscall"
	"time"
)

type proc struct {
	pid, ppid int
	name      string
	rssKB     int64
	ticks     int64 // utime + stime
	cpu       float64
	protected bool
	state     byte
}

var protectedNames = map[string]bool{
	"sway": true, "swaybar": true, "swaybg": true, "Xwayland": true, "swayidle": true,
	"swaymsg": true, "dbus-daemon": true, "dbus-run-session": true, "superd": true,
	"pipewire": true, "wireplumber": true, "pipewire-pulse": true, "lisgd": true,
	"wob": true, "dunst": true, "mako": true, "upower": true, "inotifywait": true,
	"pactl": true, "sleep": true, "sxmo_aligned_sleep": true, "conky": true,
	"at-spi-bus-launcher": true, "at-spi2-registryd": true, "wvkbd-mobintl": true,
	"k93-dash": true, "k93-dash-ui": true,
	"bemenu": true, "tofi": true, "geoclue": true, "xdg-desktop-portal": true,
	"xdg-desktop-portal-wlr": true, "xdg-desktop-portal-gtk": true, "gpg-agent": true,
	"ssh-agent": true,
}

var interpreters = map[string]bool{"python3": true, "python": true, "sh": true, "bash": true, "dash": true}

// displayName: the program, or for an interpreter the script it runs
// ("python3 /usr/bin/jellyfin-mpv-shim" is jellyfin-mpv-shim).
func displayName(pid int, comm string) string {
	b, err := os.ReadFile(fmt.Sprintf("/proc/%d/cmdline", pid))
	if err != nil || len(b) == 0 {
		return comm
	}
	args := strings.Split(strings.TrimRight(string(b), "\x00"), "\x00")
	name := filepath.Base(args[0])
	if interpreters[name] {
		for _, a := range args[1:] {
			if a == "-c" || a == "-s" || a == "--" {
				break
			}
			if !strings.HasPrefix(a, "-") {
				return filepath.Base(a)
			}
		}
	}
	return name
}

func isSessionScript(name string) bool {
	return strings.HasPrefix(name, "sxmo") || strings.HasPrefix(name, "k93")
}

// readProcs lists the user's processes, CPU taken from the tick counts of the
// previous sample.
func readProcs(prev map[int]int64, interval time.Duration) ([]proc, map[int]int64) {
	uid := os.Getuid()
	ents, _ := os.ReadDir("/proc")
	byPid := map[int]*proc{}
	ticks := map[int]int64{}
	for _, e := range ents {
		pid, err := strconv.Atoi(e.Name())
		if err != nil {
			continue
		}
		var st syscall.Stat_t
		if syscall.Stat("/proc/"+e.Name(), &st) != nil || int(st.Uid) != uid {
			continue
		}
		b, err := os.ReadFile("/proc/" + e.Name() + "/stat")
		if err != nil {
			continue
		}
		s := string(b)
		lp, rp := strings.IndexByte(s, '('), strings.LastIndexByte(s, ')')
		if lp < 0 || rp < lp {
			continue
		}
		comm := s[lp+1 : rp]
		f := strings.Fields(s[rp+2:]) // f[0] state, f[1] ppid, f[11] utime, f[12] stime, f[21] rss pages
		if len(f) < 22 {
			continue
		}
		p := &proc{pid: pid, state: f[0][0]}
		p.ppid, _ = strconv.Atoi(f[1])
		ut, _ := strconv.ParseInt(f[11], 10, 64)
		stt, _ := strconv.ParseInt(f[12], 10, 64)
		rss, _ := strconv.ParseInt(f[21], 10, 64)
		p.ticks = ut + stt
		p.rssKB = rss * int64(os.Getpagesize()) / 1024
		if p.state == 'Z' {
			continue // finished, waiting for its parent: nothing to stop
		}
		p.name = displayName(pid, comm)
		if old, ok := prev[pid]; ok && interval > 0 {
			p.cpu = float64(p.ticks-old) / 100 / interval.Seconds() * 100 // USER_HZ 100
		}
		ticks[pid] = p.ticks
		byPid[pid] = p
	}

	// protection: by name, then down from protected scripts and services,
	// then up from this program
	for _, p := range byPid {
		if protectedNames[p.name] || isSessionScript(p.name) {
			p.protected = true
		}
	}
	var protect func(p *proc) bool
	seen := map[int]bool{}
	protect = func(p *proc) bool { // a protected script's or service manager's children
		if seen[p.pid] {
			return p.protected
		}
		seen[p.pid] = true
		if par, ok := byPid[p.ppid]; ok && !p.protected {
			if protect(par) && (isSessionScript(par.name) || par.name == "superd" || par.name == "dbus-run-session") {
				p.protected = true
			}
		}
		return p.protected
	}
	for _, p := range byPid {
		protect(p)
	}
	for pid := os.Getpid(); pid > 1; { // this program and everything hosting it
		p, ok := byPid[pid]
		if !ok {
			break
		}
		p.protected = true
		pid = p.ppid
	}
	for _, p := range byPid {
		if p.ppid == os.Getpid() && p.name == "swaymsg" {
			p.protected = true
		}
	}

	out := make([]proc, 0, len(byPid))
	for _, p := range byPid {
		out = append(out, *p)
	}
	// stoppable first, then by memory
	sort.Slice(out, func(i, j int) bool {
		if out[i].protected != out[j].protected {
			return !out[i].protected
		}
		return out[i].rssKB > out[j].rssKB
	})
	return out, ticks
}

// stop: SIGTERM, and SIGKILL if it is still there 3 s later.  Re-checks
// protection against a fresh list first: the pid may have been reused since
// the row was drawn.
func stopProc(pid int, name string) error {
	list, _ := readProcs(nil, 0)
	for _, p := range list {
		if p.pid == pid {
			if p.protected || p.name != name {
				return fmt.Errorf("%s is protected", name)
			}
			if err := syscall.Kill(pid, syscall.SIGTERM); err != nil {
				return err
			}
			go func() {
				time.Sleep(3 * time.Second)
				if b, err := os.ReadFile(fmt.Sprintf("/proc/%d/stat", pid)); err == nil && strings.Contains(string(b), "("+trimComm(name)) {
					_ = syscall.Kill(pid, syscall.SIGKILL)
				}
			}()
			return nil
		}
	}
	return fmt.Errorf("%s is no longer running", name)
}

func trimComm(name string) string {
	if len(name) > 15 {
		return name[:15]
	}
	return name
}

// --- the screen -------------------------------------------------------------

type procScreen struct {
	u       *ui
	list    []proc
	ticks   map[int]int64
	last    time.Time
	top     int
	perPage int
	confirm *proc // the process "Stop …?" is asking about
	stop    chan struct{}
}

func newProcScreen(u *ui) *procScreen { return &procScreen{u: u} }

// enter: sample now and every 2 s while the screen is open, never otherwise.
func (p *procScreen) enter() {
	p.top, p.confirm = 0, nil
	p.list, p.ticks = readProcs(nil, 0)
	p.last = time.Now()
	if p.stop != nil {
		close(p.stop)
	}
	stop := make(chan struct{})
	p.stop = stop
	go func() {
		t := time.NewTicker(2 * time.Second)
		defer t.Stop()
		for {
			select {
			case <-stop:
				return
			case <-t.C:
				p.u.post(func() {
					if p.stop != stop {
						return
					}
					now := time.Now()
					p.list, p.ticks = readProcs(p.ticks, now.Sub(p.last))
					p.last = now
				})
			}
		}
	}()
}

func (p *procScreen) leave() {
	if p.stop != nil {
		close(p.stop)
		p.stop = nil
	}
	p.u.view = ""
}

func (p *procScreen) scroll(d int) {
	p.top = max(0, min(p.top+d, len(p.list)-max(p.perPage, 1)))
}

func fmtMem(kb int64) string {
	if kb >= 1024 {
		return fmt.Sprintf("%d MB", (kb+512)/1024)
	}
	return fmt.Sprintf("%d kB", kb)
}

func (p *procScreen) draw(u *ui, b rect) {
	backW := 12
	u.button("ps:back", rect{b.x + b.w - backW, b.y, backW, 3}, "‹ Back", p.leave)
	n := 0
	for _, x := range p.list {
		if !x.protected {
			n++
		}
	}
	u.text(b.x, b.y+1, b.w-backW-2, clip(fmt.Sprintf("Processes   %d can be stopped · %d protected", n, len(p.list)-n), b.w-backW-2), stTitle)
	top, bottom := b.y+4, b.y+b.h

	if c := p.confirm; c != nil {
		u.text(b.x, top, b.w, clip(fmt.Sprintf("Stop %s (pid %d, %s)?", c.name, c.pid, fmtMem(c.rssKB)), b.w), stPlain)
		u.text(b.x, top+1, b.w, clip("It is asked to quit; forced after 3 seconds if it does not.", b.w), stHint)
		bw := 14
		u.button("ps:yes", rect{b.x, top + 3, bw, 3}, "Stop", func() {
			if err := stopProc(c.pid, c.name); err != nil {
				u.say(err.Error(), 6*time.Second)
			} else {
				u.say("Stopped "+c.name, 5*time.Second)
			}
			p.confirm = nil
		})
		u.button("ps:no", rect{b.x + bw + 2, top + 3, bw, 3}, "Cancel", func() { p.confirm = nil })
		return
	}

	const rowH = 2
	per := (bottom - top) / rowH
	paged := len(p.list) > per
	if paged {
		per = (bottom - top - 3) / rowH
	}
	per = max(per, 1)
	p.perPage = per
	p.top = max(0, min(p.top, len(p.list)-per))
	for i := 0; i < per && p.top+i < len(p.list); i++ {
		x := p.list[p.top+i]
		y := top + i*rowH
		r := rect{b.x, y, b.w, rowH}
		key := fmt.Sprintf("ps:%d", x.pid)
		xx := x
		u.hits = append(u.hits, hit{key: key, r: r, act: func() {
			if xx.protected {
				u.say(xx.name+" is protected: the system needs it", 4*time.Second)
				return
			}
			p.confirm = &xx
		}})
		detail := fmt.Sprintf("pid %d · %s · %.0f%% CPU", x.pid, fmtMem(x.rssKB), x.cpu)
		st, dst, mark, mst := stPlain, stHint, "stop ›", stAction
		if x.protected {
			st, mark, mst = stHint, "protected", stHint
		}
		if u.pressed == key {
			st, dst, mst = stFocus, stFocus, stFocus
			u.fill(r, stFocus)
		}
		mw := runeLen(mark)
		u.text(b.x+1, y, b.w-mw-4, clip(x.name, b.w-mw-4), st)
		u.text(b.x+3, y+1, b.w-6, clip(detail, b.w-6), dst)
		u.text(b.x+b.w-mw-1, y, mw, mark, mst)
	}
	if paged {
		y := bottom - 3
		bw := 16
		page := per
		u.button("ps:prev", rect{b.x, y, bw, 3}, "▲ Previous", func() { p.scroll(-page) })
		u.button("ps:next", rect{b.x + b.w - bw, y, bw, 3}, "▼ Next", func() { p.scroll(page) })
		rng := fmt.Sprintf("%d–%d of %d", p.top+1, min(p.top+per, len(p.list)), len(p.list))
		u.text(b.x+(b.w-runeLen(rng))/2, y+1, runeLen(rng), rng, stHint)
	}
}
