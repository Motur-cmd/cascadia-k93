# prints the timestamp (ms) of the first attach of a buffer bigger than 1x1
/create_buffer\(/ { if (match($0, /, [0-9]+, [0-9]+, [0-9]+, [0-9]+\)/)) { split(substr($0, RSTART+2, RLENGTH-3), a, ", "); big[$0] = 1; lastbig = (a[1] > 1 && a[2] > 1) } }
/wl_surface#[0-9]+\.attach\(wl_buffer/ { if (lastbig) { gsub(/^\[ */, ""); split($0, t, "]"); print t[1]; exit } }
