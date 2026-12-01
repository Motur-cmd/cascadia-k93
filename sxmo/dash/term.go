// The Terminal screen: a shell inside the home screen, the way tmux runs one
// inside a terminal.  The shell runs on a pseudo-terminal (creack/pty); its
// output is fed to a terminal emulator (hinshun/vt10x), whose grid of cells
// this screen draws under the header like any other screen.  Typing comes
// from the home screen's keyboard, with a terminal row (Esc, Tab, Ctrl, the
// arrows, | ~ /), or from a physical keyboard.
//
// It replaced the Terminal tile's separate foot window and Sxmo's wvkbd
// (2026-12-01), the last of Sxmo's UI: one program, one look, one keyboard.
//
// One shell.  Leaving the screen (Back, Home) leaves it running; coming back
// finds it as it was.  When it exits, the screen offers a new one.  The size
// follows the screen: rotating resizes the pty, and full-screen programs
// (htop, vi) redraw.  No scrollback yet, no mouse reporting.
package main

import (
	"os"
	"os/exec"
	"strings"
	"sync/atomic"
	"time"
	"unicode/utf8"

	"github.com/creack/pty"
	"github.com/gdamore/tcell/v2"
	"github.com/hinshun/vt10x"
)

// vt10x's glyph attribute bits (unexported there; state.go)
const (
	vtReverse   = 1 << 0
	vtUnderline = 1 << 1
	vtBold      = 1 << 2
	vtItalic    = 1 << 4
)

type termScreen struct {
	u          *ui
	vt         vt10x.Terminal
	pty        *os.File
	running    bool
	exitMsg    string
	cols, rows int
	keys       bool        // the keyboard is up
	pending    atomic.Bool // a repaint is already on its way
}

func newTermScreen(u *ui) *termScreen { return &termScreen{u: u, keys: true} }

func (t *termScreen) enter() {
	if !t.running {
		t.start()
	}
	if t.keys {
		t.u.kbOpen(t.target())
	}
}

func (t *termScreen) leave() {
	t.u.kbClose()
	t.u.view = ""
}

func shellPath() string {
	if s := os.Getenv("SHELL"); s != "" {
		return s
	}
	return "/bin/sh"
}

func (t *termScreen) start() {
	cols, rows := t.cols, t.rows
	if cols < 10 || rows < 3 {
		cols, rows = 80, 24 // the first paint sets the real size
	}
	// interactive, not a login shell: the home screen already carries the
	// session's whole environment, and a login shell ran Sxmo's profile,
	// which greets with "Detected the Sway environment ..." every time
	cmd := exec.Command(shellPath(), "-i")
	cmd.Dir = os.Getenv("HOME")
	env := []string{}
	for _, e := range os.Environ() {
		// the home screen runs as TERM=xterm-256color inside foot; the shell
		// gets what vt10x emulates, and none of foot's own variables
		if !strings.HasPrefix(e, "TERM=") && !strings.HasPrefix(e, "COLORTERM=") {
			env = append(env, e)
		}
	}
	cmd.Env = append(env, "TERM=xterm-256color", `PS1=\h:\w\$ `)
	f, err := pty.StartWithSize(cmd, &pty.Winsize{Cols: uint16(cols), Rows: uint16(rows)})
	if err != nil {
		t.exitMsg = "could not start a shell: " + err.Error()
		return
	}
	t.pty, t.running, t.exitMsg = f, true, ""
	t.vt = vt10x.New(vt10x.WithWriter(f), vt10x.WithSize(cols, rows))
	t.cols, t.rows = cols, rows
	vt := t.vt
	go func() {
		buf := make([]byte, 32*1024)
		var tail []byte // a UTF-8 sequence split across two reads
		for {
			n, err := f.Read(buf)
			if n > 0 {
				data := append(tail, buf[:n]...)
				cut := len(data)
				for i := len(data) - 1; i >= 0 && i >= len(data)-utf8.UTFMax; i-- {
					if utf8.RuneStart(data[i]) {
						if !utf8.FullRune(data[i:]) {
							cut = i
						}
						break
					}
				}
				vt.Write(data[:cut])
				tail = append([]byte{}, data[cut:]...)
				t.kick()
			}
			if err != nil {
				break
			}
		}
		werr := cmd.Wait()
		f.Close()
		t.u.post(func() {
			if t.vt != vt {
				return
			}
			t.running = false
			t.exitMsg = "The shell exited"
			if werr != nil {
				t.exitMsg += " (" + werr.Error() + ")"
			}
		})
	}()
}

// kick: repaint soon, at most every 30 ms however fast output arrives.
func (t *termScreen) kick() {
	if t.pending.Swap(true) {
		return
	}
	time.AfterFunc(30*time.Millisecond, func() {
		t.u.post(func() { t.pending.Store(false) }) // any event repaints
	})
}

func (t *termScreen) send(s string) {
	if t.running && t.pty != nil {
		_, _ = t.pty.Write([]byte(s))
	}
}

func (t *termScreen) arrow(c byte) string {
	if t.vt != nil && t.vt.Mode()&vt10x.ModeAppCursor != 0 {
		return "\x1bO" + string(c)
	}
	return "\x1b[" + string(c)
}

// target: the keyboard types into the shell.
func (t *termScreen) target() *kbTarget {
	return &kbTarget{
		term:   true,
		insert: t.send,
		back:   func() { t.send("\x7f") },
		enter:  func() { t.send("\r") },
		special: func(name string) {
			switch name {
			case "Esc":
				t.send("\x1b")
			case "Tab":
				t.send("\t")
			case "↑":
				t.send(t.arrow('A'))
			case "↓":
				t.send(t.arrow('B'))
			case "→":
				t.send(t.arrow('C'))
			case "←":
				t.send(t.arrow('D'))
			}
		},
	}
}

func (t *termScreen) toggleKeys() {
	t.keys = !t.keys
	if t.keys {
		t.u.kbOpen(t.target())
	} else {
		t.u.kbClose()
	}
}

// key: a physical keyboard.
func (t *termScreen) key(ev *tcell.EventKey) {
	k := ev.Key()
	switch {
	case k == tcell.KeyRune:
		r := ev.Rune()
		if ev.Modifiers()&tcell.ModAlt != 0 {
			t.send("\x1b")
		}
		t.send(string(r))
	case k == tcell.KeyEnter:
		t.send("\r")
	case k == tcell.KeyBackspace || k == tcell.KeyBackspace2:
		t.send("\x7f")
	case k == tcell.KeyTab:
		t.send("\t")
	case k == tcell.KeyEscape:
		t.send("\x1b")
	case k == tcell.KeyUp:
		t.send(t.arrow('A'))
	case k == tcell.KeyDown:
		t.send(t.arrow('B'))
	case k == tcell.KeyRight:
		t.send(t.arrow('C'))
	case k == tcell.KeyLeft:
		t.send(t.arrow('D'))
	case k == tcell.KeyHome:
		t.send("\x1b[H")
	case k == tcell.KeyEnd:
		t.send("\x1b[F")
	case k == tcell.KeyPgUp:
		t.send("\x1b[5~")
	case k == tcell.KeyPgDn:
		t.send("\x1b[6~")
	case k == tcell.KeyDelete:
		t.send("\x1b[3~")
	case k >= tcell.KeyCtrlA && k <= tcell.KeyCtrlZ: // Ctrl-letter: its control code
		t.send(string(rune(k)))
	}
}

func vtColor(c vt10x.Color) tcell.Color {
	switch {
	case c >= vt10x.DefaultFG: // DefaultFG, DefaultBG, DefaultCursor
		return tcell.ColorDefault
	case c < 256:
		return tcell.PaletteColor(int(c))
	}
	return tcell.NewHexColor(int32(c)) // 24-bit
}

func (t *termScreen) draw(u *ui, b rect) {
	backW := 12
	u.button("tm:back", rect{b.x + b.w - backW, b.y, backW, 3}, "‹ Back", t.leave)
	kc := "Keys"
	if t.keys {
		kc = "Hide keys"
	}
	u.button("tm:keys", rect{b.x + b.w - 2*backW - 2 - 4, b.y, backW + 4, 3}, kc, t.toggleKeys)
	title := "Terminal"
	if t.vt != nil {
		if tt := t.vt.Title(); tt != "" {
			title += " · " + tt
		}
	}
	u.text(b.x, b.y+1, b.w-2*backW-8, clip(title, b.w-2*backW-8), stTitle)

	area := rect{b.x, b.y + 4, b.w, b.h - 4}
	if area.h < 3 || area.w < 10 {
		return
	}
	if !t.running {
		msg := t.exitMsg
		if msg == "" {
			msg = "Starting…"
		}
		u.text(area.x, area.y, area.w, clip(msg, area.w), stHint)
		u.button("tm:restart", rect{area.x, area.y + 2, 16, 3}, "New shell", func() {
			t.start()
			if t.keys {
				t.u.kbOpen(t.target())
			}
		})
		return
	}
	// the size follows the screen (rotation, the keyboard up or down)
	if area.w != t.cols || area.h != t.rows {
		t.cols, t.rows = area.w, area.h
		t.vt.Resize(t.cols, t.rows)
		_ = pty.Setsize(t.pty, &pty.Winsize{Cols: uint16(t.cols), Rows: uint16(t.rows)})
	}
	// a tap on the terminal brings the keyboard back if it was hidden
	if !t.keys {
		u.hits = append(u.hits, hit{key: "tm:area", r: area, act: t.toggleKeys})
	}
	t.vt.Lock()
	cur, curOn := t.vt.Cursor(), t.vt.CursorVisible()
	for y := 0; y < t.rows; y++ {
		for x := 0; x < t.cols; x++ {
			g := t.vt.Cell(x, y)
			r := g.Char
			if r == 0 {
				r = ' '
			}
			st := tcell.StyleDefault.Foreground(vtColor(g.FG)).Background(vtColor(g.BG))
			if g.Mode&vtBold != 0 {
				st = st.Bold(true)
			}
			if g.Mode&vtUnderline != 0 {
				st = st.Underline(true)
			}
			if g.Mode&vtItalic != 0 {
				st = st.Italic(true)
			}
			rev := g.Mode&vtReverse != 0
			if curOn && x == cur.X && y == cur.Y {
				rev = !rev
			}
			if rev {
				st = st.Reverse(true)
			}
			u.s.SetContent(area.x+x, area.y+y, r, nil, st)
		}
	}
	t.vt.Unlock()
}
