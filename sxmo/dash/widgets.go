// Shared widgets for the screens: rows, tiles, a slider, a checkbox row, a
// confirm / password panel, and the plumbing for work done off the UI
// goroutine.  The look is STYLE.md's: boxed buttons, "[x]" ticks,
// "####......" bars, reverse video only for what a finger is on.
package main

import (
	"bytes"
	"context"
	"fmt"
	"os/exec"
	"strings"
	"time"
)

// cmd runs a command with a timeout and optional stdin.  Blocking: only from
// a goroutine (see u.bg).
func cmd(timeout time.Duration, stdin string, name string, args ...string) (int, string, string) {
	ctx, cancel := context.WithTimeout(context.Background(), timeout)
	defer cancel()
	c := exec.CommandContext(ctx, name, args...)
	if stdin != "" {
		c.Stdin = strings.NewReader(stdin)
	}
	var out, errb bytes.Buffer
	c.Stdout, c.Stderr = &out, &errb
	err := c.Run()
	rc := 0
	if err != nil {
		rc = -1
		if ee, ok := err.(*exec.ExitError); ok {
			rc = ee.ExitCode()
		}
		if ctx.Err() != nil {
			return -1, out.String(), "timed out"
		}
	}
	return rc, out.String(), errb.String()
}

// bg runs work in a goroutine and done with its result on the UI goroutine.
func bg[T any](u *ui, work func() T, done func(T)) {
	go func() {
		r := work()
		u.post(func() { done(r) })
	}()
}

// refreshStatus: re-read the header now, after something it shows changed
// (brightness, volume, Wi-Fi, Bluetooth), instead of up to 10 s later.
func (u *ui) refreshStatus() {
	go func() { u.s.PostEvent(&evStatus{time.Now(), readStatus(), loadApps()}) }()
}

// --- rows -------------------------------------------------------------------

type listRow struct {
	key, name, detail, mark string
	dim                     bool // not actionable (protected, say): dimmed
	act                     func()
}

// listView: rows two lines tall (a fingertip), name over a dim detail, a
// marker on the right; Previous / Next when the list is longer than the room.
func (u *ui) listView(b rect, rows []listRow, top, per *int) {
	const rowH = 2
	n := b.h / rowH
	paged := len(rows) > n
	if paged {
		n = (b.h - 3) / rowH
	}
	n = max(n, 1)
	*per = n
	*top = max(0, min(*top, len(rows)-n))
	for i := 0; i < n && *top+i < len(rows); i++ {
		row := rows[*top+i]
		y := b.y + i*rowH
		r := rect{b.x, y, b.w, rowH}
		if row.act != nil {
			u.hits = append(u.hits, hit{key: row.key, r: r, act: row.act})
		}
		st, dst, mst := stPlain, stHint, stAction
		if row.dim {
			st, mst = stHint, stHint
		}
		if u.pressed == row.key {
			st, dst, mst = stFocus, stFocus, stFocus
			u.fill(r, stFocus)
		}
		mw := runeLen(row.mark)
		u.text(b.x+1, y, b.w-mw-4, clip(row.name, b.w-mw-4), st)
		u.text(b.x+3, y+1, b.w-6, clip(row.detail, b.w-6), dst)
		if mw > 0 {
			u.text(b.x+b.w-mw-1, y, mw, row.mark, mst)
		}
	}
	if paged {
		y := b.y + b.h - 3
		bw := 16
		page := n
		u.button("lv:prev", rect{b.x, y, bw, 3}, "▲ Previous", func() { *top = max(0, *top-page) })
		u.button("lv:next", rect{b.x + b.w - bw, y, bw, 3}, "▼ Next", func() { *top = *top + page })
		rng := fmt.Sprintf("%d–%d of %d", *top+1, min(*top+n, len(rows)), len(rows))
		u.text(b.x+(b.w-runeLen(rng))/2, y+1, runeLen(rng), rng, stHint)
	}
}

// tiles: a grid of boxed buttons, as the apps grid.  Returns the rows used.
func (u *ui) tiles(b rect, prefix string, names []string, act func(int)) int {
	cols := max(2, min(4, b.w/18))
	bw := (b.w - (cols-1)*2) / cols
	for i, name := range names {
		i := i
		r := rect{b.x + (i%cols)*(bw+2), b.y + (i/cols)*4, bw, 3}
		u.button(fmt.Sprintf("%s:%d", prefix, i), r, name, func() { act(i) })
	}
	return ((len(names)+cols-1)/cols)*4 - 1
}

// --- slider -------------------------------------------------------------------

// slider: [ − ] ####......  62%  [ + ], three rows tall.  Tap anywhere on the
// bar to set it, or drag along it; − and + step by 5.
func (u *ui) slider(key string, r rect, val int, set func(int)) {
	val = max(0, min(100, val))
	u.button(key+":-", rect{r.x, r.y, 5, 3}, "−", func() { set(max(0, val-5)) })
	u.button(key+":+", rect{r.x + r.w - 5, r.y, 5, 3}, "+", func() { set(min(100, val+5)) })
	pct := fmt.Sprintf("%3d%%", val)
	bx, bw := r.x+7, r.w-7-7-6
	if bw < 4 {
		return
	}
	fill := (val*bw + 50) / 100
	for i := 0; i < bw; i++ {
		if i < fill {
			u.s.SetContent(bx+i, r.y+1, '#', nil, stAction)
		} else {
			u.s.SetContent(bx+i, r.y+1, '.', nil, stHint)
		}
	}
	u.text(bx+bw+2, r.y+1, 4, pct, stPlain)
	at := func(x int) { set(max(0, min(100, ((x-bx)*100+bw/2)/bw))) }
	u.hits = append(u.hits, hit{key: key + ":bar", r: rect{bx - 1, r.y, bw + 2, 3}, tap: at, drag: at})
}

// checkRow: "[x] Label" over a dim detail; the whole row toggles.
func (u *ui) checkRow(key string, r rect, label, detail string, on bool, act func()) {
	u.hits = append(u.hits, hit{key: key, r: r, act: act})
	mark := "[ ]"
	if on {
		mark = "[x]"
	}
	st, dst := stPlain, stHint
	if u.pressed == key {
		st, dst = stFocus, stFocus
		u.fill(r, stFocus)
	}
	u.text(r.x+1, r.y, r.w-2, clip(mark+" "+label, r.w-2), st)
	if detail != "" && r.h > 1 {
		u.text(r.x+5, r.y+1, r.w-6, clip(detail, r.w-6), dst)
	}
}

// --- panel: a question with buttons, optionally a password field ---------------

type panelBtn struct {
	caption string
	act     func()
}

type panel struct {
	title, body string
	password    bool   // shows a masked field; typed keys go into pw
	pw          string //
	show        bool   // the password shown as typed
	submit      func(pw string)
	buttons     []panelBtn
}

func (u *ui) drawPanel(p *panel, b rect) {
	y := b.y
	u.text(b.x, y, b.w, clip(p.title, b.w), stPlain)
	y++
	if p.body != "" {
		u.text(b.x, y, b.w, clip(p.body, b.w), stHint)
		y++
	}
	y++
	if p.password {
		u.text(b.x, y+1, 10, "Password", stLabel)
		shown := strings.Repeat("•", runeLen(p.pw))
		if p.show {
			shown = p.pw
		}
		fw := b.w - 10 - 12
		u.text(b.x+10, y+1, fw, clip("<"+shown+"▏"+strings.Repeat(" ", max(0, fw-runeLen(shown)-3))+">", fw), stPlain)
		cap := "Show"
		if p.show {
			cap = "Hide"
		}
		u.button("pn:show", rect{b.x + b.w - 10, y, 10, 3}, cap, func() { p.show = !p.show })
		y += 4
	}
	x := b.x
	for i, bt := range p.buttons {
		bw := max(12, runeLen(bt.caption)+4)
		u.button(fmt.Sprintf("pn:%d", i), rect{x, y, bw, 3}, bt.caption, bt.act)
		x += bw + 2
	}
}
