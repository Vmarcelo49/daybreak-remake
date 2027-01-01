package main

import (
	"sort"
	"time"
)

// roomListSig is the part of a room that affects the public list. Host ping is deliberately
// absent: a ping update must not make every page stale. Membership, names, players/max, accepting
// and rules change the signature, so a page assembled across generations can be rejected.
type roomListSig struct {
	game       byte
	visible    bool
	code       string
	name       [hostNameLength]byte
	players    uint8
	max        uint8
	accepting  bool
	rulesStamp uint64
	watchable  bool
}

func listSignature(room *room) roomListSig {
	return roomListSig{
		game:       room.game,
		visible:    room.metadataPresent && room.flags&hostFlagPublic != 0 && room.rulesKnown,
		code:       room.code,
		name:       room.name,
		players:    room.players,
		max:        room.max,
		accepting:  room.flags&hostFlagAccepting != 0,
		rulesStamp: room.rulesStamp,
	}
}

func (r *rooms) bumpListLocked(game byte) {
	if !validGame(game) {
		return
	}
	next := r.listGen[game] + 1
	if next == 0 {
		next = 1
	}
	r.listGen[game] = next
}

func (r *rooms) noteListChangeLocked(before, after roomListSig) {
	if !before.visible && !after.visible {
		return
	}
	if before == after {
		return
	}
	game := after.game
	if before.visible && validGame(before.game) {
		game = before.game
	}
	if validGame(game) {
		r.bumpListLocked(game)
	}
}

// cleanRoomName keeps a printable ASCII room name, trims trailing spaces and falls back to the
// code so a public room always has something to show in the list.
func cleanRoomName(raw [hostNameLength]byte, code string) [hostNameLength]byte {
	var out [hostNameLength]byte
	n := 0
	for _, b := range raw {
		if b == 0 {
			break
		}
		if b < 0x20 || b > 0x7e {
			b = ' '
		}
		out[n] = b
		n++
	}
	start := 0
	for start < n && out[start] == ' ' {
		start++
	}
	for n > 0 && out[n-1] == ' ' {
		n--
	}
	if start >= n {
		copy(out[:], "Room "+code)
		return out
	}
	copy(out[:], out[start:n])
	for i := n - start; i < len(out); i++ {
		out[i] = 0
	}
	return out
}

type listPageResult struct {
	generation uint16
	page       byte
	pages      byte
	count      byte
	flags      byte
	entries    []listEntry
}

// listPage returns one page of a game's same-rules public list. Full and non-accepting rooms are
// included; the entry exposes players/max and the host accepting flag. Page 0 ignores the incoming
// generation and establishes it; later pages must name it or the client restarts from page 0.
func (r *rooms) listPage(game byte, rules uint64, generation uint16, page byte, now time.Time) (listPageResult, failure) {
	r.mu.Lock()
	defer r.mu.Unlock()
	var out listPageResult
	if !validGame(game) {
		return out, failBadRequest
	}
	current := r.listGen[game]
	if current == 0 {
		current = 1
		r.listGen[game] = current
	}
	var eligible []*room
	for _, found := range r.byCode {
		if now.Sub(found.lastSeen) >= roomLifetime {
			continue
		}
		if found.game != game || !found.metadataPresent || found.flags&hostFlagPublic == 0 ||
			!found.rulesKnown || found.rulesStamp != rules {
			continue
		}
		eligible = append(eligible, found)
	}
	sort.Slice(eligible, func(i, j int) bool { return eligible[i].code < eligible[j].code })
	truncated := false
	if len(eligible) > maxListedRooms {
		eligible = eligible[:maxListedRooms]
		truncated = true
	}
	pages := byte((len(eligible) + listPageEntries - 1) / listPageEntries)
	if page > 0 {
		if generation != current || int(page) >= int(pages) {
			return out, failStaleList
		}
	}
	start := int(page) * listPageEntries
	if start > len(eligible) {
		start = len(eligible)
	}
	out.generation = current
	out.page = page
	out.pages = pages
	if truncated {
		out.flags |= listFlagTruncated
	}
	for i := start; i < len(eligible) && len(out.entries) < listPageEntries; i++ {
		found := eligible[i]
		entryFlags := byte(listEntryFlagRulesKnown | listEntryFlagRulesMatch)
		if found.flags&hostFlagAccepting != 0 {
			entryFlags |= listEntryFlagAccepting
		}
		if r.watchableLocked(found.code) {
			entryFlags |= listEntryFlagWatchable
		}
		out.entries = append(out.entries, listEntry{
			code:       found.code,
			name:       found.name,
			playersMax: packPlayersMax(found.players, found.max),
			flags:      entryFlags,
			ping:       found.hostPing,
		})
	}
	out.count = byte(len(out.entries))
	return out, 0
}
