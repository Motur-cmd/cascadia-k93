// The Jellyfin screen: text lists of the server's libraries -- Continue
// Watching, Next Up, then each library -> series -> seasons -> episodes -- and
// a tap on a video casts it to this iPad's jellyfin-mpv-shim, which plays it
// in mpv.  Search (with the on-screen keyboard) looks through the whole
// server.
//
// The shim is the player and stays one: the dashboard only browses and sends
// the remote-control call a phone sends when casting (POST
// /Sessions/{id}/Playing, PlayNow, from the resume point).  Opening this
// screen makes sure the shim is up (started at nice 10: playback takes both
// cores, and sway and touch must stay ahead of it).
//
// Login: the shim's own (~/.config/jellyfin-mpv-shim/cred.json, from
// k93-jellyfin-quickconnect).  Every request carries the shim's exact identity
// -- client, device, device id, version: the server moves a token used under
// another device id to that device, and the shim would lose its session.
package main

import (
	"encoding/json"
	"errors"
	"fmt"
	"net/http"
	"net/url"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"strings"
	"time"

	"github.com/gdamore/tcell/v2"
)

const shimLog = "/tmp/jellyfin-mpv-shim.log"

var playable = map[string]bool{"Movie": true, "Episode": true, "Video": true, "MusicVideo": true, "Audio": true, "Trailer": true}

type userData struct {
	PlaybackPositionTicks int64
	Played                bool
	UnplayedItemCount     int
}

type jfItem struct {
	Id, Name, Type, SeriesId, SeriesName, CollectionType string
	IsFolder                                             bool
	IndexNumber, ParentIndexNumber, ProductionYear       int
	RunTimeTicks                                         int64
	UserData                                             userData
}

// --- the server -------------------------------------------------------------

type server struct {
	url, user, deviceID, auth string
	c                         *http.Client
}

func confDir() string {
	base := os.Getenv("XDG_CONFIG_HOME")
	if base == "" {
		base = filepath.Join(os.Getenv("HOME"), ".config")
	}
	return filepath.Join(base, "jellyfin-mpv-shim")
}

// The shim's client name and version, from its own constants, so a shim
// upgrade does not leave this sending a stale identity.
func shimIdentity() (name, version string) {
	name, version = "Jellyfin MPV Shim", "2.10.0"
	m, _ := filepath.Glob("/usr/lib/python3*/site-packages/jellyfin_mpv_shim/constants.py")
	if len(m) == 0 {
		return
	}
	b, err := os.ReadFile(m[0])
	if err != nil {
		return
	}
	if v := regexp.MustCompile(`(?m)^USER_APP_NAME = "([^"]+)"`).FindSubmatch(b); v != nil {
		name = string(v[1])
	}
	if v := regexp.MustCompile(`(?m)^CLIENT_VERSION = "([^"]+)"`).FindSubmatch(b); v != nil {
		version = string(v[1])
	}
	return
}

func loadServer() (*server, error) {
	var creds []struct{ Address, UserId, AccessToken string }
	b, err := os.ReadFile(filepath.Join(confDir(), "cred.json"))
	if err == nil {
		err = json.Unmarshal(b, &creds)
	}
	if err != nil || len(creds) == 0 {
		return nil, errors.New("not logged in -- in Terminal: k93-jellyfin-quickconnect https://your.server")
	}
	var conf struct {
		ClientUUID string `json:"client_uuid"`
		PlayerName string `json:"player_name"`
	}
	if b, err := os.ReadFile(filepath.Join(confDir(), "conf.json")); err == nil {
		_ = json.Unmarshal(b, &conf)
	}
	if conf.PlayerName == "" {
		conf.PlayerName = "iPad"
	}
	name, version := shimIdentity()
	c := creds[0]
	return &server{
		url:      strings.TrimRight(c.Address, "/"),
		user:     c.UserId,
		deviceID: conf.ClientUUID,
		auth: fmt.Sprintf(`MediaBrowser Client="%s", Device="%s", DeviceId="%s", Version="%s", Token="%s"`,
			name, conf.PlayerName, conf.ClientUUID, version, c.AccessToken),
		c: &http.Client{Timeout: 20 * time.Second},
	}, nil
}

func (s *server) do(method, path string, q url.Values, out any) error {
	u := s.url + path
	if len(q) > 0 {
		u += "?" + q.Encode()
	}
	req, err := http.NewRequest(method, u, nil)
	if err != nil {
		return err
	}
	req.Header.Set("X-Emby-Authorization", s.auth)
	req.Header.Set("Accept", "application/json")
	resp, err := s.c.Do(req)
	if err != nil {
		return err
	}
	defer resp.Body.Close()
	if resp.StatusCode >= 300 {
		return fmt.Errorf("server said %s", resp.Status)
	}
	if out == nil {
		return nil
	}
	return json.NewDecoder(resp.Body).Decode(out)
}

func (s *server) items(path string, q url.Values) ([]jfItem, error) {
	q.Set("EnableImages", "false")
	q.Set("Fields", "ProductionYear,RunTimeTicks")
	var r struct{ Items []jfItem }
	err := s.do("GET", path, q, &r)
	return r.Items, err
}

func (s *server) top() ([]jfItem, error) {
	views, err := s.items("/Users/"+s.user+"/Views", url.Values{})
	return append([]jfItem{
		{Name: "Continue Watching", Type: "_resume", IsFolder: true},
		{Name: "Next Up", Type: "_nextup", IsFolder: true},
	}, views...), err
}

func (s *server) children(it jfItem) ([]jfItem, error) {
	q := url.Values{}
	switch it.Type {
	case "_resume":
		q.Set("Limit", "50")
		q.Set("MediaTypes", "Video")
		return s.items("/Users/"+s.user+"/Items/Resume", q)
	case "_nextup":
		q.Set("UserId", s.user)
		q.Set("Limit", "50")
		return s.items("/Shows/NextUp", q)
	case "Series":
		q.Set("UserId", s.user)
		return s.items("/Shows/"+it.Id+"/Seasons", q)
	case "Season":
		q.Set("UserId", s.user)
		q.Set("SeasonId", it.Id)
		return s.items("/Shows/"+it.SeriesId+"/Episodes", q)
	}
	q.Set("ParentId", it.Id)
	q.Set("SortBy", "SortName")
	return s.items("/Users/"+s.user+"/Items", q)
}

// search: the whole server, by name -- movies, shows, episodes, videos.
func (s *server) search(q string) ([]jfItem, error) {
	return s.items("/Users/"+s.user+"/Items", url.Values{
		"SearchTerm":       {q},
		"Recursive":        {"true"},
		"IncludeItemTypes": {"Movie,Series,Episode,Video,MusicVideo"},
		"Limit":            {"100"},
	})
}

// --- the shim ---------------------------------------------------------------

func shimRunning() bool {
	return exec.Command("pgrep", "-f", "/usr/bin/[j]ellyfin-mpv-shim").Run() == nil
}

// The shim's session: the one under its device id that has posted its
// capabilities.  (Our own requests make a session under the same id too, so
// "a session exists" does not mean the shim is listening.)
func (s *server) shimSession() string {
	var sessions []struct {
		Id                    string
		SupportsRemoteControl bool
		PlayableMediaTypes    []string
	}
	if s.do("GET", "/Sessions", url.Values{"DeviceId": {s.deviceID}}, &sessions) != nil {
		return ""
	}
	for _, x := range sessions {
		if x.SupportsRemoteControl && len(x.PlayableMediaTypes) > 0 {
			return x.Id
		}
	}
	return ""
}

// ensureShim returns the shim's session id, starting the shim if need be.
// Blocking: call it from a goroutine.
func (s *server) ensureShim(say func(string)) (string, error) {
	if shimRunning() {
		if sid := s.shimSession(); sid != "" {
			return sid, nil
		}
	} else {
		say("Starting the player…")
		if err := spawn("exec jellyfin-mpv-shim </dev/null >"+shimLog+" 2>&1", true); err != nil {
			return "", err
		}
	}
	deadline := time.Now().Add(60 * time.Second)
	for time.Now().Before(deadline) {
		time.Sleep(time.Second)
		if b, _ := os.ReadFile(shimLog); strings.Contains(string(b), "posting capabilities") {
			if sid := s.shimSession(); sid != "" {
				return sid, nil
			}
		}
		if !shimRunning() {
			return "", errors.New("the player did not start (see " + shimLog + ")")
		}
	}
	return "", errors.New("the player did not connect to the server")
}

func (s *server) cast(it jfItem, say func(string)) error {
	sid, err := s.ensureShim(say)
	if err != nil {
		return err
	}
	return s.do("POST", "/Sessions/"+sid+"/Playing", url.Values{
		"ItemIds":            {it.Id},
		"PlayCommand":        {"PlayNow"},
		"StartPositionTicks": {fmt.Sprint(it.UserData.PlaybackPositionTicks)},
	}, nil)
}

// --- the screen -------------------------------------------------------------

type layer struct {
	title   string
	item    *jfItem // nil: the top level
	items   []jfItem
	err     error
	loading bool
	top     int // the first row shown
}

type jellyfin struct {
	u          *ui
	srv        *server
	srvErr     error
	layers     []layer
	gen        int // bumps on every navigation: late results are dropped
	casting    bool
	quietUntil time.Time
	filter     string
	query      string // the search layer's text
	perPage    int    // rows shown at the last paint
}

// searchKeys: the keyboard up, typing into the search.
func (j *jellyfin) searchKeys() {
	j.u.kbOpen(&kbTarget{
		insert: func(s string) { j.query += s; j.searchSoon() },
		back: func() {
			if r := []rune(j.query); len(r) > 0 {
				j.query = string(r[:len(r)-1])
				j.searchSoon()
			}
		},
		enter: j.u.kbClose, // Done: the keyboard away, the results stay
	})
}

func (l *layer) isSearch() bool { return l.item != nil && l.item.Type == "_search" }

// startSearch: a search layer on top, and the keyboard up.
func (j *jellyfin) startSearch() {
	if j.cur().isSearch() {
		return
	}
	j.filter, j.query = "", ""
	j.layers = append(j.layers, layer{title: "Search", item: &jfItem{Type: "_search"}})
	j.gen++
	j.searchKeys()
}

// Search half a second after the last key: a query per keystroke would have
// the server answering for "s", "st", "sta" ... while you are still typing.
func (j *jellyfin) searchSoon() {
	j.gen++
	gen, q := j.gen, strings.TrimSpace(j.query)
	l := j.cur()
	l.items, l.err, l.top = nil, nil, 0
	if q == "" {
		l.loading = false
		return
	}
	l.loading = true
	time.AfterFunc(500*time.Millisecond, func() {
		j.u.post(func() {
			if gen != j.gen {
				return
			}
			go func() {
				items, err := j.srv.search(q)
				j.u.post(func() {
					if gen != j.gen {
						return
					}
					l := j.cur()
					l.items, l.err, l.loading = items, err, false
				})
			}()
		})
	})
}

// leave: back to the apps grid (Back at the top, or Home).
func (j *jellyfin) leave() {
	if len(j.layers) > 0 && j.cur().isSearch() {
		j.u.kbClose()
	}
	j.gen++
	j.u.view = ""
}

func newJellyfin(u *ui) *jellyfin {
	srv, err := loadServer()
	return &jellyfin{u: u, srv: srv, srvErr: err}
}

func (j *jellyfin) cur() *layer { return &j.layers[len(j.layers)-1] }

// enter: the screen opened from the apps grid -- the top level, fresh, and the
// player started in the background so the first cast does not wait for it.
func (j *jellyfin) enter() {
	j.layers = []layer{{title: "Jellyfin"}}
	j.filter = ""
	if j.srv == nil {
		return
	}
	j.load()
	go func() {
		if _, err := j.srv.ensureShim(func(m string) { j.u.post(func() { j.u.say(m, 0) }) }); err != nil {
			j.u.post(func() { j.u.say("Player: "+err.Error(), 8*time.Second) })
			return
		}
		j.u.post(func() {
			if j.u.msg == "Starting the player…" {
				j.u.say("Player ready", 3*time.Second)
			}
		})
	}()
}

func (j *jellyfin) load() {
	j.gen++
	gen, l := j.gen, j.cur()
	l.loading, l.err, l.items, l.top = true, nil, nil, 0
	var it *jfItem
	if l.item != nil {
		c := *l.item
		it = &c
	}
	go func() {
		var items []jfItem
		var err error
		if it == nil {
			items, err = j.srv.top()
		} else if it.Type == "_search" {
			items, err = j.srv.search(j.query)
		} else {
			items, err = j.srv.children(*it)
		}
		j.u.post(func() {
			if gen != j.gen {
				return
			}
			l := j.cur()
			l.items, l.err, l.loading = items, err, false
		})
	}()
}

func (j *jellyfin) open(it jfItem) {
	if j.cur().isSearch() {
		j.u.kbClose()
	}
	if it.IsFolder && !playable[it.Type] {
		j.filter = ""
		c := it
		j.layers = append(j.layers, layer{title: it.Name, item: &c})
		j.load()
		return
	}
	// One cast at a time, and none for a few seconds after one: while a video
	// starts both cores are busy and taps arrive late, and a tap made earlier
	// cast a second item (2026-11-30).
	if j.casting || time.Now().Before(j.quietUntil) {
		return
	}
	j.casting = true
	j.u.say("Sending “"+it.Name+"” to the player…", 0)
	go func() {
		err := j.srv.cast(it, func(m string) { j.u.post(func() { j.u.say(m, 0) }) })
		j.u.post(func() {
			j.casting = false
			if err != nil {
				j.u.say("Could not play: "+err.Error(), 8*time.Second)
				return
			}
			j.quietUntil = time.Now().Add(8 * time.Second)
			j.u.say("Playing “"+it.Name+"”", 6*time.Second)
		})
	}()
}

func (j *jellyfin) back() {
	j.filter = ""
	if len(j.layers) <= 1 {
		j.leave()
		return
	}
	if j.cur().isSearch() {
		j.u.kbClose()
	}
	j.layers = j.layers[:len(j.layers)-1]
	if j.cur().isSearch() {
		j.searchKeys() // back from a result to the search: type on
	}
	j.gen++ // a load still running for the layer just left is dropped
	if l := j.cur(); l.loading || l.err != nil {
		j.load()
	}
}

func (j *jellyfin) shown() []jfItem {
	l := j.cur()
	if j.filter == "" || l.isSearch() {
		return l.items
	}
	var out []jfItem
	f := strings.ToLower(j.filter)
	for _, it := range l.items {
		if strings.Contains(strings.ToLower(it.Name), f) {
			out = append(out, it)
		}
	}
	return out
}

func (j *jellyfin) scroll(d int) {
	l := j.cur()
	n := len(j.shown())
	l.top = max(0, min(l.top+d, n-max(j.perPage, 1)))
}

func (j *jellyfin) key(ev *tcell.EventKey) {
	page := max(j.perPage, 1)
	switch ev.Key() {
	case tcell.KeyUp:
		j.scroll(-1)
	case tcell.KeyDown:
		j.scroll(1)
	case tcell.KeyPgUp:
		j.scroll(-page)
	case tcell.KeyPgDn:
		j.scroll(page)
	case tcell.KeyEscape:
		j.back()
	case tcell.KeyBackspace, tcell.KeyBackspace2:
		if j.cur().isSearch() {
			if r := []rune(j.query); len(r) > 0 {
				j.query = string(r[:len(r)-1])
				j.searchSoon()
			} else {
				j.back()
			}
			return
		}
		if r := []rune(j.filter); len(r) > 0 {
			j.filter = string(r[:len(r)-1])
		} else {
			j.back()
		}
		j.cur().top = 0
	case tcell.KeyRune: // typing: the search text, or a filter on the list shown
		if j.cur().isSearch() {
			j.query += string(ev.Rune())
			j.searchSoon()
			return
		}
		j.filter += string(ev.Rune())
		j.cur().top = 0
	}
}

func fmtLen(t int64) string {
	m := t / 600_000_000
	switch {
	case m >= 60:
		return fmt.Sprintf("%dh %02dm", m/60, m%60)
	case m > 0:
		return fmt.Sprintf("%dm", m)
	}
	return ""
}

func (j *jellyfin) rowText(it jfItem) (name, detail string) {
	name = it.Name
	mixed := j.cur().item != nil && strings.HasPrefix(j.cur().item.Type, "_")
	if it.Type == "Episode" {
		if mixed {
			name = fmt.Sprintf("%s S%dE%d · %s", it.SeriesName, it.ParentIndexNumber, it.IndexNumber, it.Name)
		} else if it.IndexNumber > 0 {
			name = fmt.Sprintf("%d. %s", it.IndexNumber, it.Name)
		}
	}
	var bits []string
	if it.ProductionYear > 0 && (it.Type == "Movie" || it.Type == "Series") {
		bits = append(bits, fmt.Sprint(it.ProductionYear))
	}
	if playable[it.Type] && it.RunTimeTicks > 0 {
		bits = append(bits, fmtLen(it.RunTimeTicks))
	}
	switch {
	case it.UserData.PlaybackPositionTicks > 0:
		bits = append(bits, "resume at "+fmtLen(it.UserData.PlaybackPositionTicks))
	case it.UserData.Played:
		bits = append(bits, "watched")
	case it.IsFolder && it.UserData.UnplayedItemCount > 0:
		bits = append(bits, fmt.Sprintf("%d unwatched", it.UserData.UnplayedItemCount))
	}
	return name, strings.Join(bits, " · ")
}

// draw: title and Back on top (a breadcrumb of the layers), the rows -- two
// lines each, a fingertip tall -- and Previous / Next when the list is longer
// than the screen.
func (j *jellyfin) draw(u *ui, b rect) {
	backW := 12
	u.button("jf:back", rect{b.x + b.w - backW, b.y, backW, 3}, "‹ Back", j.back)
	btnW := backW
	if j.srv != nil && !j.cur().isSearch() {
		u.button("jf:search", rect{b.x + b.w - 2*backW - 2, b.y, backW, 3}, "Search", j.startSearch)
		btnW = 2*backW + 2
	}
	var crumbs []string
	for _, l := range j.layers {
		crumbs = append(crumbs, l.title)
	}
	title := strings.Join(crumbs, " › ")
	if j.cur().isSearch() {
		title = "Search: " + j.query + "▏"
	} else if j.filter != "" {
		title += "   filter: " + j.filter
	}
	u.text(b.x, b.y+1, b.w-btnW-2, clip(title, b.w-btnW-2), stTitle)

	top := b.y + 4
	bottom := b.y + b.h // exclusive
	if j.srv == nil {
		u.text(b.x, top, b.w, clip(j.srvErr.Error(), b.w), stStatus)
		return
	}
	l := j.cur()
	switch {
	case l.loading:
		u.text(b.x, top, b.w, "Loading…", stHint)
		return
	case l.err != nil:
		u.text(b.x, top, b.w, clip("Could not load: "+l.err.Error(), b.w), stStatus)
		return
	}
	items := j.shown()
	if len(items) == 0 {
		switch {
		case l.isSearch() && strings.TrimSpace(j.query) == "":
			u.text(b.x, top, b.w, "Type a name: movies, shows, episodes.", stHint)
		case l.isSearch():
			u.text(b.x, top, b.w, "No matches.", stHint)
		default:
			u.text(b.x, top, b.w, "Nothing here.", stHint)
		}
		return
	}

	const rowH = 2
	per := (bottom - top) / rowH
	paged := len(items) > per
	if paged {
		per = (bottom - top - 3) / rowH // room for the Previous / Next row
	}
	per = max(per, 1)
	j.perPage = per
	l.top = max(0, min(l.top, len(items)-per))
	for i := 0; i < per && l.top+i < len(items); i++ {
		it := items[l.top+i]
		y := top + i*rowH
		r := rect{b.x, y, b.w, rowH}
		key := "jf:row:" + it.Id + it.Type
		u.hits = append(u.hits, hit{key: key, r: r, act: func() { j.open(it) }})
		name, detail := j.rowText(it)
		st, dst, mst := stPlain, stHint, stAction
		if u.pressed == key {
			st, dst, mst = stFocus, stFocus, stFocus
			u.fill(r, stFocus)
		}
		mark := "›"
		if playable[it.Type] {
			mark = "▶"
		}
		u.text(b.x+1, y, b.w-5, clip(name, b.w-5), st)
		u.text(b.x+3, y+1, b.w-7, clip(detail, b.w-7), dst)
		u.text(b.x+b.w-2, y, 1, mark, mst)
	}
	if paged {
		y := bottom - 3
		bw := 16
		page := per
		u.button("jf:prev", rect{b.x, y, bw, 3}, "▲ Previous", func() { j.scroll(-page) })
		u.button("jf:next", rect{b.x + b.w - bw, y, bw, 3}, "▼ Next", func() { j.scroll(page) })
		rng := fmt.Sprintf("%d–%d of %d", l.top+1, min(l.top+per, len(items)), len(items))
		u.text(b.x+(b.w-runeLen(rng))/2, y+1, runeLen(rng), rng, stHint)
	}
}
