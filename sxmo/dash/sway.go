// The window watcher: keeps the "home" workspace for the dashboard alone, and
// the empty desktop out of sight.
//
//   - A window that appears on "home" (an app just started from here, the
//     video a cast opens, Settings shown from the scratchpad) is moved to
//     workspace 1 and followed there.  The dashboard stays in front while an
//     app starts, with "Opening …" on its status line -- switching to
//     workspace 1 first showed the empty desktop for the seconds an app takes
//     to start (2026-11-30).
//   - A window closing that leaves its workspace empty (an app quitting by
//     itself, a video ending) brings "home" back.  Home the button does the
//     same in k93_home.sh.
//
// It forks swaymsg once to subscribe, then once per window event to read the
// tree; never on the UI goroutine.
package main

import (
	"bufio"
	"encoding/json"
	"os/exec"
	"strconv"
	"strings"
	"time"
)

type swayNode struct {
	ID            int64      `json:"id"`
	Type          string     `json:"type"`
	Name          string     `json:"name"`
	AppID         *string    `json:"app_id"`
	Pid           int        `json:"pid"`
	Focused       bool       `json:"focused"`
	Nodes         []swayNode `json:"nodes"`
	FloatingNodes []swayNode `json:"floating_nodes"`
}

func (n *swayNode) windows(out []swayNode) []swayNode {
	if n.Pid > 0 && (n.Type == "con" || n.Type == "floating_con") {
		out = append(out, *n)
	}
	for i := range n.Nodes {
		out = n.Nodes[i].windows(out)
	}
	for i := range n.FloatingNodes {
		out = n.FloatingNodes[i].windows(out)
	}
	return out
}

func (n *swayNode) workspaces(out []swayNode) []swayNode {
	if n.Type == "workspace" {
		return append(out, *n)
	}
	for i := range n.Nodes {
		out = n.Nodes[i].workspaces(out)
	}
	return out
}

func swayTree() (*swayNode, error) {
	b, err := exec.Command("swaymsg", "-t", "get_tree").Output()
	if err != nil {
		return nil, err
	}
	var t swayNode
	return &t, json.Unmarshal(b, &t)
}

func focusedWorkspace() string {
	b, err := exec.Command("swaymsg", "-t", "get_workspaces").Output()
	if err != nil {
		return ""
	}
	var ws []struct {
		Name    string
		Focused bool
	}
	_ = json.Unmarshal(b, &ws)
	for _, w := range ws {
		if w.Focused {
			return w.Name
		}
	}
	return ""
}

func isDash(n swayNode) bool { return n.AppID != nil && *n.AppID == "k93-dash" }

// reconcile runs after every window event.
func reconcile(u *ui, change string) {
	t, err := swayTree()
	if err != nil {
		return
	}
	var strays []swayNode
	empty := map[string]bool{}
	for _, ws := range t.workspaces(nil) {
		wins := ws.windows(nil)
		empty[ws.Name] = len(wins) == 0
		if ws.Name != "home" {
			continue
		}
		for _, w := range wins {
			if !isDash(w) {
				strays = append(strays, w)
			}
		}
	}
	if len(strays) > 0 {
		var cmds []string
		for _, w := range strays {
			cmds = append(cmds, "[con_id="+strconv.FormatInt(w.ID, 10)+"] move container to workspace 1")
		}
		cmds = append(cmds, "workspace 1")
		_ = exec.Command("swaymsg", strings.Join(cmds, "; ")).Run()
		u.post(func() {
			if strings.HasPrefix(u.msg, "Opening ") {
				u.say("", 0)
			}
		})
		return
	}
	if change == "close" {
		if ws := focusedWorkspace(); ws != "home" && ws != "" && empty[ws] {
			_ = exec.Command("swaymsg", "workspace", "home").Run()
		}
	}
}

func watchWindows(u *ui) {
	for {
		cmd := exec.Command("swaymsg", "-t", "subscribe", "-m", `["window"]`)
		out, err := cmd.StdoutPipe()
		if err == nil && cmd.Start() == nil {
			sc := bufio.NewScanner(out)
			sc.Buffer(make([]byte, 1<<20), 1<<22) // an event carries the whole container
			for sc.Scan() {
				var ev struct{ Change string }
				if json.Unmarshal(sc.Bytes(), &ev) != nil {
					continue
				}
				switch ev.Change {
				case "new", "move", "close", "floating":
					reconcile(u, ev.Change)
				}
			}
			_ = cmd.Wait()
		}
		time.Sleep(2 * time.Second) // sway restarting, or not up yet
	}
}
