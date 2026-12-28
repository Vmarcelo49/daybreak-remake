package main

import (
	"crypto/subtle"
	"time"
)

// updateRules stores the authenticated host's rules stamp and its measured round trip to this
// server. Lists use the rules stamp to select compatible rooms; the ping is an honest server ping,
// not a player-to-player measurement. A ping-only change does not invalidate list pages.
func (r *rooms) updateRules(game byte, clientID uint32, secret [secretSize]byte, rules uint64, hostPing uint16, now time.Time) failure {
	if !validGame(game) {
		return failBadRequest
	}
	r.mu.Lock()
	defer r.mu.Unlock()
	room := r.byClient[clientKey{game: game, id: clientID}]
	if room == nil || now.Sub(room.lastSeen) >= roomLifetime {
		return failNoRoom
	}
	if subtle.ConstantTimeCompare(room.secret[:], secret[:]) != 1 {
		return failUnauthorized
	}
	before := listSignature(room)
	room.rulesKnown = true
	room.rulesStamp = rules
	room.hostPing = hostPing
	r.noteListChangeLocked(before, listSignature(room))
	return 0
}
