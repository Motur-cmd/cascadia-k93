// The on-screen keyboard: part of the home screen, docked above the status
// line while a screen wants text (Jellyfin search, a Wi-Fi password, ...).
// It replaces Sxmo's wvkbd for the home screen (2026-12-01): wvkbd is a
// separate program that the side-switch script, Sxmo and the screens all
// opened and closed, and they fought -- a search's keyboard was closed again
// within 2 s with the switch off.  Here a screen opens it with a target and
// gets the keys; nothing else can take it away.
//
//	├──────┬──────┬──────┬── … ──┤
//	│  q   │  w   │  e   │       │
//	├──────┼──────┼──────┼── … ──┤
//	│  ⇧   │  z   │ …    │  ⌫    │
//	├──────┴───┬──┴──────┴── … ──┤
//	│   123    │     space   │Done│
//	├──────────┴─────────────┴────┤
//
// Keys are cells of one grid whose lines fuse with the frame, as STYLE.md
// asks of every rule.  Each key's touch target is its text row and the line
// above it: two rows, a fingertip.  ⇧ is one-shot; 123 / abc switch layers.
// The Terminal screen opens it with a terminal row (term.go).
package main

import "strings"

// kbTarget: what the keys do.  A screen opens the keyboard with one.
type kbTarget struct {
	insert func(s string)
	back   func()
	enter  func() // Done (⏎ for a terminal)
	// term: a terminal row on top (Esc Tab Ctrl | ~ / ← ↓ ↑ →), Done shown
	// as ⏎; special gets those keys' names (Ctrl is handled here)
	term    bool
	special func(name string)
}

func (u *ui) kbOpen(t *kbTarget) {
	u.kb, u.kbShift, u.kbSyms, u.kbCtrl = t, false, false, false
}

func (u *ui) kbClose() { u.kb = nil }

type kbKey struct {
	label string // shown; for letters also what is typed
	w     int    // width in units; a row is 10 units
}

func keys(s string) []kbKey {
	var k []kbKey
	for _, f := range strings.Fields(s) {
		k = append(k, kbKey{f, 1})
	}
	return k
}

var kbLetters = [][]kbKey{
	keys("q w e r t y u i o p"),
	keys("a s d f g h j k l '"),
	append(append([]kbKey{{"⇧", 1}}, keys("z x c v b n m")...), kbKey{"⌫", 2}),
	{{"123", 2}, {",", 1}, {"space", 4}, {".", 1}, {"Done", 2}},
}

var kbSymbols = [][]kbKey{
	keys("1 2 3 4 5 6 7 8 9 0"),
	keys("@ # $ % & * - + ( )"),
	append(keys("! ? / : ; \" _ ="), kbKey{"⌫", 2}),
	{{"abc", 2}, {",", 1}, {"space", 4}, {".", 1}, {"Done", 2}},
}

var kbTermRow = keys("Esc Tab Ctrl | ~ / ← ↓ ↑ →")

// kbLayout: the rows shown now.
func (u *ui) kbLayout() [][]kbKey {
	layout := kbLetters
	if u.kbSyms {
		layout = kbSymbols
	}
	if u.kb != nil && u.kb.term {
		layout = append([][]kbKey{kbTermRow}, layout...)
	}
	return layout
}

// kbHeight: the top line, then a text row and a line per key row.
func (u *ui) kbHeight() int { return 1 + len(u.kbLayout())*2 }

// edges: the x of each key's left line in a row, plus the row's right end.
func kbEdges(row []kbKey, w int) []int {
	inner := w - 1 // from the frame's left line (0) to its right line (w-1)
	xs := []int{0}
	acc := 0
	for _, k := range row {
		acc += k.w
		xs = append(xs, acc*inner/10)
	}
	return xs
}

// drawKeyboard paints the grid from row top down to top+kbHeight-1 across
// the whole frame width.  The last line is the rule above the status line.
func (u *ui) drawKeyboard(top, w int) {
	layout := u.kbLayout()
	edges := make([]map[int]bool, len(layout))
	for i, row := range layout {
		edges[i] = map[int]bool{}
		for _, x := range kbEdges(row, w) {
			edges[i][x] = true
		}
	}
	// a horizontal line between key row a (above, -1 = none) and b (below)
	line := func(y, a, b int) {
		for x := 0; x < w; x++ {
			up := a >= 0 && edges[a][x]
			down := b >= 0 && b < len(layout) && edges[b][x]
			r := '─'
			switch {
			case x == 0:
				r = '├'
			case x == w-1:
				r = '┤'
			case up && down:
				r = '┼'
			case up:
				r = '┴'
			case down:
				r = '┬'
			}
			u.s.SetContent(x, y, r, nil, stFrame)
		}
	}
	line(top, -1, 0)
	for i, row := range layout {
		y := top + 1 + i*2
		xs := kbEdges(row, w)
		for j, k := range row {
			x0, x1 := xs[j], xs[j+1]
			key := "kb:" + k.label
			label := k.label
			if len([]rune(label)) == 1 && u.kbShift {
				label = strings.ToUpper(label)
			}
			if k.label == "⇧" && u.kbShift {
				label = "⇧ on"
			}
			if k.label == "Ctrl" && u.kbCtrl {
				label = "Ctrl on"
			}
			if k.label == "Done" && u.kb.term {
				label = "⏎"
			}
			cell := rect{x0 + 1, y, x1 - x0 - 1, 1}
			st := stPlain
			if u.pressed == key {
				st = stFocus
			}
			u.fill(cell, st)
			if j > 0 {
				u.s.SetContent(x0, y, '│', nil, stFrame)
			}
			pad := (cell.w - runeLen(label)) / 2
			u.text(cell.x+max(0, pad), y, cell.w, clip(label, cell.w), st)
			k := k
			// the text row and the line above it: two rows to land on
			u.hits = append(u.hits, hit{key: key, r: rect{x0 + 1, y - 1, x1 - x0 - 1, 2}, act: func() { u.kbPress(k.label) }})
		}
		line(y+1, i, i+1)
	}
}

func (u *ui) kbPress(label string) {
	t := u.kb
	if t == nil {
		return
	}
	switch label {
	case "Ctrl":
		u.kbCtrl = !u.kbCtrl // one-shot, like ⇧: applies to the next key
		return
	case "Esc", "Tab", "←", "↓", "↑", "→":
		if t.special != nil {
			t.special(label)
		}
		return
	case "⇧":
		u.kbShift = !u.kbShift
	case "123":
		u.kbSyms = true
	case "abc":
		u.kbSyms = false
	case "⌫":
		if t.back != nil {
			t.back()
		}
	case "space":
		t.insert(" ")
	case "Done":
		if t.enter != nil {
			t.enter()
		} else {
			u.kbClose()
		}
	default:
		s := label
		if u.kbShift {
			s = strings.ToUpper(s)
			u.kbShift = false // one-shot
		}
		if u.kbCtrl && len(s) == 1 { // Ctrl-key: its control code (Ctrl-C = 3)
			c := s[0]
			if c >= 'a' && c <= 'z' || c >= 'A' && c <= 'Z' || c >= '@' && c <= '_' {
				s = string(rune(c & 0x1f))
			}
			u.kbCtrl = false
		}
		t.insert(s)
	}
}
