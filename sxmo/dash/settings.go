// The Settings screen: Wi-Fi, Bluetooth, Display, Sound, Time zone, Power --
// a screen of the home screen (it replaced a GTK Settings app, 2026-11-30).  Same tools underneath: k93-wifi (doas),
// bluetoothctl, sxmo_bluetoothtoggle.sh (doas), brightnessctl,
// sxmo_rotate.sh, sxmo_jobs.sh (autorotate), wpctl, setup-timezone (doas),
// sxmo_state.sh, sxmo_power.sh.
//
// Every command runs off the UI goroutine; the status line says what is
// happening and then how it went.  Anything that cannot be undone with a tap
// (forget a network, remove a device, restart, power off) asks first.
//
// Opened by its tile, or from anywhere by `k93-settings` (the Sxmo menu's
// Settings entry): SIGUSR2 to this program, which comes to the front with
// this screen.
package main

import (
	"fmt"
	"os"
	"path/filepath"
	"regexp"
	"sort"
	"strconv"
	"strings"
	"time"

	"github.com/gdamore/tcell/v2"
)

const backlight = "apple-pmu-wled"

var wifiCmd = []string{"doas", "/usr/local/sbin/k93-wifi"}

type wifiNet struct {
	ssid                    string
	dbm                     int
	secured, saved, current bool
}

type btDev struct {
	mac, name         string
	paired, connected bool
}

type settings struct {
	u     *ui
	page  string // "" = the list of pages
	panel *panel
	top   int
	per   int

	// Wi-Fi
	wifiStatus string
	current    string
	nets       []wifiNet
	scanning   bool
	// Bluetooth
	btOn     bool
	btLoaded bool
	devs     []btDev
	btBusy   bool
	// Display
	bright, pendBright int
	autorot, idle      bool
	// Sound
	vol, mic           int
	volMuted, micMuted bool
	pendVol, pendMic   int
	// Time zone
	region string
}

var settingsPages = []string{"Wi-Fi", "Bluetooth", "Display", "Sound", "Time zone", "Power"}

func newSettings(u *ui) *settings { return &settings{u: u, pendBright: -1, pendVol: -1, pendMic: -1} }

func (s *settings) enter() { s.page, s.panel, s.top = "", nil, 0 }

func (s *settings) leave() {
	if s.panel != nil && s.panel.password {
		s.u.kbClose()
	}
	s.panel = nil
	s.u.view = ""
}

func (s *settings) back() {
	switch {
	case s.panel != nil:
		if s.panel.password {
			s.u.kbClose()
		}
		s.panel = nil
	case s.page == "Time zone" && s.region != "":
		s.region, s.top = "", 0
	case s.page != "":
		s.page, s.top = "", 0
	default:
		s.leave()
	}
}

func (s *settings) open(page string) {
	s.page, s.top, s.panel = page, 0, nil
	switch page {
	case "Wi-Fi":
		s.wifiRefresh(true)
	case "Bluetooth":
		s.btRefresh()
	case "Display":
		s.displayRefresh()
	case "Sound":
		s.soundRefresh()
	case "Time zone":
		s.region = ""
	}
}

func (s *settings) scroll(d int) { s.top = max(0, s.top+d) }

func (s *settings) key(ev *tcell.EventKey) {
	if p := s.panel; p != nil && p.password {
		switch ev.Key() {
		case tcell.KeyRune:
			p.pw += string(ev.Rune())
		case tcell.KeyBackspace, tcell.KeyBackspace2:
			if r := []rune(p.pw); len(r) > 0 {
				p.pw = string(r[:len(r)-1])
			}
		case tcell.KeyEnter:
			if p.pw != "" {
				p.submit(p.pw)
			}
		case tcell.KeyEscape:
			s.back()
		}
		return
	}
	switch ev.Key() {
	case tcell.KeyUp:
		s.scroll(-1)
	case tcell.KeyDown:
		s.scroll(1)
	case tcell.KeyEscape, tcell.KeyBackspace, tcell.KeyBackspace2:
		s.back()
	}
}

// --- drawing ------------------------------------------------------------------

func (s *settings) draw(u *ui, b rect) {
	backW := 12
	u.button("st:back", rect{b.x + b.w - backW, b.y, backW, 3}, "‹ Back", s.back)
	btnW := backW
	if s.panel == nil && (s.page == "Wi-Fi" || s.page == "Bluetooth") {
		act := func() { s.wifiRefresh(true) }
		if s.page == "Bluetooth" {
			act = s.btScan
		}
		u.button("st:scan", rect{b.x + b.w - 2*backW - 2, b.y, backW, 3}, "Scan", act)
		btnW = 2*backW + 2
	}
	title := "Settings"
	if s.page != "" {
		title += " › " + s.page
	}
	if s.region != "" && s.page == "Time zone" {
		title += " › " + s.region
	}
	u.text(b.x, b.y+1, b.w-btnW-2, clip(title, b.w-btnW-2), stTitle)
	body := rect{b.x, b.y + 4, b.w, b.h - 4}

	if s.panel != nil {
		u.drawPanel(s.panel, body)
		return
	}
	switch s.page {
	case "":
		u.tiles(body, "st:page", settingsPages, func(i int) { s.open(settingsPages[i]) })
	case "Wi-Fi":
		s.drawWifi(u, body)
	case "Bluetooth":
		s.drawBluetooth(u, body)
	case "Display":
		s.drawDisplay(u, body)
	case "Sound":
		s.drawSound(u, body)
	case "Time zone":
		s.drawTime(u, body)
	case "Power":
		s.drawPower(u, body)
	}
}

func (s *settings) ask(title, body, yes string, act func()) {
	s.panel = &panel{title: title, body: body, buttons: []panelBtn{
		{yes, func() { s.panel = nil; act() }},
		{"Cancel", func() { s.panel = nil }},
	}}
}

// --- Wi-Fi ------------------------------------------------------------------------

func bars(dbm int) string {
	switch {
	case dbm >= -55:
		return "▂▄▆█"
	case dbm >= -67:
		return "▂▄▆_"
	case dbm >= -78:
		return "▂▄__"
	}
	return "▂___"
}

func (s *settings) wifiRefresh(scan bool) {
	u := s.u
	bg(u, func() string {
		_, out, _ := cmd(30*time.Second, "", wifiCmd[0], append(wifiCmd[1:], "status")...)
		return strings.TrimSpace(out)
	}, func(out string) {
		if ssid, ip, ok := strings.Cut(out, "\t"); ok {
			s.current, s.wifiStatus = ssid, "Connected to "+ssid+" · "+ip
		} else {
			s.current, s.wifiStatus = "", "Not connected ("+strings.ToLower(out)+")"
		}
	})
	if !scan || s.scanning {
		return
	}
	s.scanning = true
	u.say("Scanning for networks…", 0)
	bg(u, func() []wifiNet {
		_, out, _ := cmd(40*time.Second, "", wifiCmd[0], append(wifiCmd[1:], "scan")...)
		var nets []wifiNet
		for _, l := range strings.Split(out, "\n") {
			p := strings.Split(l, "\t")
			if len(p) != 4 || p[0] == "" {
				continue
			}
			d, err := strconv.Atoi(p[1])
			if err != nil {
				continue
			}
			nets = append(nets, wifiNet{ssid: p[0], dbm: d, secured: p[2] == "1", saved: p[3] == "1"})
		}
		return nets
	}, func(nets []wifiNet) {
		s.scanning = false
		s.nets = nets
		if len(nets) == 0 {
			u.say("No networks found: tap Scan to look again", 6*time.Second)
		} else if strings.HasPrefix(u.msg, "Scanning") {
			u.say("", 0)
		}
	})
}

func (s *settings) drawWifi(u *ui, b rect) {
	u.text(b.x, b.y, b.w, clip(s.wifiStatus, b.w), stPlain)
	nets := append([]wifiNet{}, s.nets...)
	sort.SliceStable(nets, func(i, j int) bool { // the connected one first
		return nets[i].ssid == s.current && nets[j].ssid != s.current
	})
	var rows []listRow
	for _, n := range nets {
		n := n
		n.current = n.ssid == s.current
		var bits []string
		if n.current {
			bits = append(bits, "connected")
		}
		if n.saved {
			bits = append(bits, "saved")
		}
		if n.secured {
			bits = append(bits, "secured")
		} else {
			bits = append(bits, "open")
		}
		rows = append(rows, listRow{key: "wf:" + n.ssid, name: bars(n.dbm) + "  " + n.ssid,
			detail: strings.Join(bits, " · "), mark: "›", act: func() { s.wifiActions(n) }})
	}
	if len(rows) == 0 && s.scanning {
		u.text(b.x, b.y+2, b.w, "Scanning…", stHint)
		return
	}
	u.listView(rect{b.x, b.y + 2, b.w, b.h - 2}, rows, &s.top, &s.per)
}

func (s *settings) wifiActions(n wifiNet) {
	var btns []panelBtn
	if !n.current {
		btns = append(btns, panelBtn{"Connect", func() {
			if n.secured && !n.saved {
				s.panel = &panel{title: "Join " + n.ssid, body: "Type the password; Done joins.",
					password: true}
				s.panel.submit = func(pw string) { s.u.kbClose(); s.panel = nil; s.wifiConnect(n.ssid, pw) }
				s.panel.buttons = []panelBtn{
					{"Join", func() {
						if s.panel.pw != "" {
							s.panel.submit(s.panel.pw)
						}
					}},
					{"Cancel", func() { s.u.kbClose(); s.panel = nil }},
				}
				p := s.panel
				s.u.kbOpen(&kbTarget{
					insert: func(t string) { p.pw += t },
					back: func() {
						if r := []rune(p.pw); len(r) > 0 {
							p.pw = string(r[:len(r)-1])
						}
					},
					enter: func() {
						if p.pw != "" {
							p.submit(p.pw)
						}
					},
				})
				return
			}
			s.panel = nil
			s.wifiConnect(n.ssid, "")
		}})
	}
	if n.saved {
		btns = append(btns, panelBtn{"Forget", func() {
			s.ask("Forget "+n.ssid+"?", "Its password is removed; joining again asks for it.", "Forget", func() {
				s.u.say("Forgetting "+n.ssid+"…", 0)
				bg(s.u, func() string {
					_, out, e := cmd(30*time.Second, "", wifiCmd[0], append(wifiCmd[1:], "forget", n.ssid)...)
					return strings.TrimSpace(out + e)
				}, func(msg string) {
					s.u.say(msg, 6*time.Second)
					s.wifiRefresh(true)
					s.u.refreshStatus()
				})
			})
		}})
	}
	btns = append(btns, panelBtn{"Cancel", func() { s.panel = nil }})
	detail := fmt.Sprintf("Signal %d dBm", n.dbm)
	if n.current {
		detail = "Connected · " + detail
	}
	s.panel = &panel{title: n.ssid, body: detail, buttons: btns}
}

func (s *settings) wifiConnect(ssid, pw string) {
	s.u.say("Joining "+ssid+"… (up to 25 s)", 0)
	bg(s.u, func() string {
		_, out, e := cmd(60*time.Second, pw+"\n", wifiCmd[0], append(wifiCmd[1:], "connect", ssid)...)
		return strings.TrimSpace(out + e)
	}, func(msg string) {
		if msg == "" {
			msg = "done"
		}
		s.u.say(msg, 8*time.Second)
		s.wifiRefresh(false)
		time.AfterFunc(2*time.Second, func() { s.u.post(func() { s.wifiRefresh(true) }) })
		s.u.refreshStatus()
	})
}

// --- Bluetooth --------------------------------------------------------------------

var btOK = regexp.MustCompile(`(?i)successful|succeeded|success|device has been removed`)
var unnamed = regexp.MustCompile(`^[0-9A-F]{2}(-[0-9A-F]{2}){5}$`)

func btLoad() (bool, []btDev) {
	_, rf, _ := cmd(6*time.Second, "", "rfkill", "list", "bluetooth", "-no", "SOFT")
	_, show, _ := cmd(6*time.Second, "", "bluetoothctl", "show")
	on := strings.HasPrefix(strings.TrimSpace(rf), "unblocked") && strings.Contains(show, "Powered: yes")
	if !on {
		return false, nil
	}
	_, list, _ := cmd(15*time.Second, "", "bluetoothctl", "devices")
	var devs []btDev
	re := regexp.MustCompile(`^Device ([0-9A-F:]{17}) (.*)$`)
	for _, l := range strings.Split(list, "\n") {
		m := re.FindStringSubmatch(strings.TrimSpace(l))
		if m == nil || unnamed.MatchString(m[2]) {
			continue
		}
		_, info, _ := cmd(15*time.Second, "", "bluetoothctl", "info", m[1])
		field := func(k string) string {
			if f := regexp.MustCompile(`(?m)^\s*` + k + `: (.*)$`).FindStringSubmatch(info); f != nil {
				return strings.TrimSpace(f[1])
			}
			return ""
		}
		name := field("Alias")
		if name == "" {
			name = m[2]
		}
		devs = append(devs, btDev{mac: m[1], name: name, paired: field("Paired") == "yes", connected: field("Connected") == "yes"})
	}
	sort.Slice(devs, func(i, j int) bool {
		a, b := devs[i], devs[j]
		if a.connected != b.connected {
			return a.connected
		}
		if a.paired != b.paired {
			return a.paired
		}
		return strings.ToLower(a.name) < strings.ToLower(b.name)
	})
	return true, devs
}

type btResult struct {
	on   bool
	devs []btDev
}

func (s *settings) btRefresh() {
	bg(s.u, func() btResult { on, d := btLoad(); return btResult{on, d} }, func(r btResult) {
		s.btOn, s.devs, s.btLoaded = r.on, r.devs, true
	})
}

func (s *settings) btScan() {
	if !s.btOn || s.btBusy {
		return
	}
	s.btBusy = true
	s.u.say("Scanning for 12 s… put the device in pairing mode", 0)
	bg(s.u, func() btResult {
		cmd(20*time.Second, "", "bluetoothctl", "--timeout", "12", "scan", "on")
		on, d := btLoad()
		return btResult{on, d}
	}, func(r btResult) {
		s.btBusy = false
		s.btOn, s.devs = r.on, r.devs
		s.u.say("", 0)
	})
}

func (s *settings) btToggle() {
	if s.btBusy {
		return
	}
	want := !s.btOn
	s.btBusy = true
	verb := "off"
	if want {
		verb = "on"
	}
	s.u.say("Turning Bluetooth "+verb+"…", 0)
	bg(s.u, func() btResult {
		cmd(30*time.Second, "", "doas", "sxmo_bluetoothtoggle.sh", verb)
		on, d := btLoad()
		return btResult{on, d}
	}, func(r btResult) {
		s.btBusy = false
		s.btOn, s.devs = r.on, r.devs
		s.u.say("Bluetooth is "+map[bool]string{true: "on", false: "off"}[r.on], 4*time.Second)
		s.u.refreshStatus()
	})
}

func (s *settings) btAct(d btDev, verb, doing, done string, timeout time.Duration, extra ...string) {
	s.u.say(doing, 0)
	bg(s.u, func() bool {
		_, out, e := cmd(timeout, "", "bluetoothctl", append(extra, verb, d.mac)...)
		return btOK.MatchString(out + e)
	}, func(ok bool) {
		if ok {
			s.u.say(d.name+": "+done, 5*time.Second)
		} else {
			s.u.say(d.name+": "+verb+" failed", 6*time.Second)
		}
		time.AfterFunc(2*time.Second, func() { s.u.post(s.btRefresh) })
		s.u.refreshStatus()
	})
}

func (s *settings) drawBluetooth(u *ui, b rect) {
	detail := "This iPad has Bluetooth 2.1 (no Bluetooth LE)"
	if !s.btLoaded {
		detail = "…"
	}
	u.checkRow("bt:power", rect{b.x, b.y, b.w, 2}, "Bluetooth", detail, s.btOn, s.btToggle)
	if !s.btOn {
		return
	}
	var rows []listRow
	for _, d := range s.devs {
		d := d
		st := "not paired"
		if d.connected {
			st = "connected"
		} else if d.paired {
			st = "paired"
		}
		rows = append(rows, listRow{key: "bt:" + d.mac, name: d.name, detail: st, mark: "›", act: func() { s.btActions(d) }})
	}
	if len(rows) == 0 {
		u.text(b.x, b.y+3, b.w, clip("No devices yet. Put one in pairing mode, then tap Scan.", b.w), stHint)
		return
	}
	u.text(b.x, b.y+3, b.w, "Devices", stSect)
	u.listView(rect{b.x, b.y + 4, b.w, b.h - 4}, rows, &s.top, &s.per)
}

func (s *settings) btActions(d btDev) {
	var btns []panelBtn
	switch {
	case d.connected:
		btns = append(btns, panelBtn{"Disconnect", func() {
			s.panel = nil
			s.btAct(d, "disconnect", "Disconnecting…", "disconnected", 25*time.Second)
		}})
	case d.paired:
		btns = append(btns, panelBtn{"Connect", func() {
			s.panel = nil
			s.btAct(d, "connect", "Connecting…", "connected", 35*time.Second)
		}})
	default:
		btns = append(btns, panelBtn{"Pair", func() {
			s.panel = nil
			s.btAct(d, "pair", "Pairing… confirm on the device if it asks", "paired", 45*time.Second, "--agent", "NoInputNoOutput")
		}})
	}
	if d.paired {
		btns = append(btns, panelBtn{"Remove", func() {
			s.ask("Remove "+d.name+"?", "It has to be paired again to use it.", "Remove", func() {
				s.btAct(d, "remove", "Removing…", "removed", 25*time.Second)
			})
		}})
	}
	btns = append(btns, panelBtn{"Cancel", func() { s.panel = nil }})
	s.panel = &panel{title: d.name, body: d.mac, buttons: btns}
}

// --- Display ----------------------------------------------------------------------

func cacheDir() string {
	base := os.Getenv("XDG_CACHE_HOME")
	if base == "" {
		base = filepath.Join(os.Getenv("HOME"), ".cache")
	}
	return filepath.Join(base, "sxmo")
}

type dispState struct {
	bright        int
	autorot, idle bool
}

func (s *settings) displayRefresh() {
	bg(s.u, func() dispState {
		var d dispState
		d.bright = 100
		if _, out, _ := cmd(5*time.Second, "", "brightnessctl", "-m", "-d", backlight); out != "" {
			if f := strings.Split(strings.TrimSpace(out), ","); len(f) > 3 {
				if v, err := strconv.Atoi(strings.TrimSuffix(f[3], "%")); err == nil {
					d.bright = v
				}
			}
		}
		rc, _, _ := cmd(5*time.Second, "", "sxmo_jobs.sh", "running", "autorotate", "-q")
		d.autorot = rc == 0
		_, err := os.Stat(filepath.Join(cacheDir(), "sxmo.noidle"))
		d.idle = err != nil
		return d
	}, func(d dispState) { s.bright, s.autorot, s.idle = d.bright, d.autorot, d.idle })
}

// setBright: applied at most every 150 ms while a finger drags the bar.
func (s *settings) setBright(v int) {
	v = max(5, v) // never fully dark: the screen would look off
	s.bright = v
	if s.pendBright >= 0 {
		s.pendBright = v
		return
	}
	s.pendBright = v
	time.AfterFunc(150*time.Millisecond, func() {
		s.u.post(func() {
			v := s.pendBright
			s.pendBright = -1
			_ = spawn(fmt.Sprintf("brightnessctl -q -d %s set %d%%", backlight, v), false)
			s.u.refreshStatus()
		})
	})
}

func (s *settings) drawDisplay(u *ui, b rect) {
	y := b.y
	u.text(b.x, y, b.w, "Brightness", stLabel)
	u.slider("ds:bright", rect{b.x, y + 1, b.w, 3}, s.bright, s.setBright)
	y += 5
	u.text(b.x, y, b.w, "Rotation", stLabel)
	y++
	u.checkRow("ds:auto", rect{b.x, y, b.w, 2}, "Auto-rotate", "Turn the screen with the iPad", s.autorot, func() {
		s.autorot = !s.autorot
		if s.autorot {
			_ = spawn("sxmo_jobs.sh start autorotate sxmo_autorotate.sh", false)
		} else {
			_ = spawn("sxmo_jobs.sh stop autorotate", false)
		}
	})
	y += 3
	rots := [][2]string{{"Normal", "rotnormal"}, {"Upside down", "rotinvert"}, {"Left", "rotleft"}, {"Right", "rotright"}}
	var names []string
	for _, r := range rots {
		names = append(names, r[0])
	}
	y += u.tiles(rect{b.x, y, b.w, 7}, "ds:rot", names, func(i int) {
		_ = spawn("sxmo_rotate.sh "+rots[i][1], false)
		if s.autorot {
			u.say("Auto-rotate is on: it turns the screen back with the iPad", 5*time.Second)
		}
	}) + 2
	u.text(b.x, y, b.w, "Screen", stLabel)
	u.checkRow("ds:idle", rect{b.x, y + 1, b.w, 2}, "Turn the screen off when idle", "After a while without a touch", s.idle, func() {
		s.idle = !s.idle
		flag := filepath.Join(cacheDir(), "sxmo.noidle")
		if s.idle {
			_ = os.Remove(flag)
		} else {
			_ = os.MkdirAll(cacheDir(), 0o755)
			if f, err := os.Create(flag); err == nil {
				f.Close()
			}
		}
		_ = spawn("sxmo_state.sh set unlock", false) // re-arms swayidle with the new choice
	})
}

// --- Sound ------------------------------------------------------------------------

type soundState struct {
	vol, mic           int
	volMuted, micMuted bool
}

func (s *settings) soundRefresh() {
	bg(s.u, func() soundState {
		var r soundState
		r.vol, r.volMuted, _ = wpVolume("@DEFAULT_AUDIO_SINK@")
		r.mic, r.micMuted, _ = wpVolume("@DEFAULT_AUDIO_SOURCE@")
		return r
	}, func(r soundState) { s.vol, s.mic, s.volMuted, s.micMuted = r.vol, r.mic, r.volMuted, r.micMuted })
}

func (s *settings) setVolume(target string, v int, pend *int, show *int) {
	*show = v
	if *pend >= 0 {
		*pend = v
		return
	}
	*pend = v
	time.AfterFunc(150*time.Millisecond, func() {
		s.u.post(func() {
			v := *pend
			*pend = -1
			_ = spawn(fmt.Sprintf("wpctl set-volume %s %.2f", target, float64(v)/100), false)
			s.u.refreshStatus()
		})
	})
}

func (s *settings) drawSound(u *ui, b rect) {
	y := b.y
	u.text(b.x, y, b.w, "Speaker / headphones", stLabel)
	u.slider("sn:vol", rect{b.x, y + 1, b.w, 3}, s.vol, func(v int) {
		s.setVolume("@DEFAULT_AUDIO_SINK@", v, &s.pendVol, &s.vol)
	})
	u.checkRow("sn:volon", rect{b.x, y + 4, b.w, 1}, "Sound on", "", !s.volMuted, func() {
		s.volMuted = !s.volMuted
		_ = spawn("wpctl set-mute @DEFAULT_AUDIO_SINK@ "+map[bool]string{true: "1", false: "0"}[s.volMuted], false)
		u.refreshStatus()
	})
	y += 7
	u.text(b.x, y, b.w, "Microphone", stLabel)
	u.slider("sn:mic", rect{b.x, y + 1, b.w, 3}, s.mic, func(v int) {
		s.setVolume("@DEFAULT_AUDIO_SOURCE@", v, &s.pendMic, &s.mic)
	})
	u.checkRow("sn:micon", rect{b.x, y + 4, b.w, 1}, "Microphone on", "", !s.micMuted, func() {
		s.micMuted = !s.micMuted
		_ = spawn("wpctl set-mute @DEFAULT_AUDIO_SOURCE@ "+map[bool]string{true: "1", false: "0"}[s.micMuted], false)
		u.refreshStatus()
	})
	u.text(b.x, y+7, b.w, clip("The volume buttons on the side change the speaker level too.", b.w), stHint)
}

// --- Time zone --------------------------------------------------------------------

const zoneinfo = "/usr/share/zoneinfo"

func currentZone() string {
	l, err := os.Readlink("/etc/localtime")
	if err != nil {
		return "UTC"
	}
	if i := strings.Index(l, "/zoneinfo/"); i >= 0 {
		return l[i+len("/zoneinfo/"):]
	}
	return l
}

func (s *settings) setZone(zone string) {
	s.u.say("Setting "+zone+"…", 0)
	bg(s.u, func() bool {
		rc, _, _ := cmd(30*time.Second, "", "doas", "setup-timezone", "-z", zone)
		return rc == 0
	}, func(ok bool) {
		if !ok {
			s.u.say("Could not set "+zone, 6*time.Second)
			return
		}
		s.u.say("Time zone set to "+zone, 5*time.Second)
		s.region, s.top = "", 0
		_ = spawn("sxmo_hook_statusbar.sh time", false)
		// this program's clock: the Go runtime read the zone at start
		if loc, err := time.LoadLocation(zone); err == nil {
			time.Local = loc
		}
		s.u.refreshStatus()
	})
}

func (s *settings) drawTime(u *ui, b rect) {
	u.text(b.x, b.y, b.w, clip("Now: "+currentZone()+" · "+time.Now().Format("15:04"), b.w), stPlain)
	var rows []listRow
	if s.region == "" {
		rows = append(rows, listRow{key: "tz:UTC", name: "UTC", mark: "›", act: func() { s.setZone("UTC") }})
		ents, _ := os.ReadDir(zoneinfo)
		for _, e := range ents {
			n := e.Name()
			if !e.IsDir() || n == "posix" || n == "right" || n == "Etc" || n == "SystemV" {
				continue
			}
			rows = append(rows, listRow{key: "tz:" + n, name: n, mark: "›", act: func() { s.region, s.top = n, 0 }})
		}
	} else {
		var zones []string
		_ = filepath.WalkDir(filepath.Join(zoneinfo, s.region), func(p string, d os.DirEntry, err error) error {
			if err == nil && !d.IsDir() {
				if rel, e := filepath.Rel(zoneinfo, p); e == nil {
					zones = append(zones, rel)
				}
			}
			return nil
		})
		sort.Strings(zones)
		for _, z := range zones {
			z := z
			name := strings.ReplaceAll(strings.SplitN(z, "/", 2)[1], "_", " ")
			rows = append(rows, listRow{key: "tz:" + z, name: name, mark: "›", act: func() { s.setZone(z) }})
		}
	}
	u.listView(rect{b.x, b.y + 2, b.w, b.h - 2}, rows, &s.top, &s.per)
}

// --- Power ------------------------------------------------------------------------

func (s *settings) drawPower(u *ui, b rect) {
	y := b.y
	y += u.tiles(rect{b.x, y, b.w, 3}, "pw:state", []string{"Lock", "Screen off"}, func(i int) {
		_ = spawn("sxmo_state.sh set "+[]string{"lock", "screenoff"}[i], false)
	}) + 2
	u.text(b.x, y, b.w, "Restart or shut down", stLabel)
	y++
	u.tiles(rect{b.x, y, b.w, 3}, "pw:power", []string{"Restart", "Power off"}, func(i int) {
		if i == 0 {
			s.ask("Restart the iPad?", "Linux comes back only through the Pico boot (it cannot start itself).", "Restart",
				func() { _ = spawn("sxmo_power.sh reboot", false) })
		} else {
			s.ask("Power off the iPad?", "Starting it again needs the Pico boot.", "Power off",
				func() { _ = spawn("sxmo_power.sh poweroff", false) })
		}
	})
}
