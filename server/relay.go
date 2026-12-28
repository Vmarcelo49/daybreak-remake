package main

import (
	"crypto/rand"
	"crypto/subtle"
	"time"
)

type relaySide struct {
	endpoint    endpoint
	bound       bool
	clientID    uint32
	windowStart time.Time
	packets     int
	bytes       int
}

func (s *relaySide) allow(size int, now time.Time) bool {
	if s.windowStart.IsZero() || now.Sub(s.windowStart) >= time.Second {
		s.windowStart = now
		s.packets = 0
		s.bytes = 0
	}
	if s.packets >= relayPacketsPerSecond || s.bytes+size > relayBytesPerSecond {
		return false
	}
	s.packets++
	s.bytes += size
	return true
}

type relaySession struct {
	token    [relayTokenSize]byte
	roomCode string
	host     relaySide
	guest    relaySide
}

func (r *rooms) newRelayLocked(room *room) (*relaySession, failure) {
	if room.hasRelay {
		if session := r.relays[room.relayToken]; session != nil {
			return session, 0
		}
	}
	var token [relayTokenSize]byte
	for attempts := 0; attempts < 8; attempts++ {
		if _, err := rand.Read(token[:]); err != nil {
			return nil, failRelayUnavailable
		}
		if r.relays[token] != nil {
			continue
		}
		session := &relaySession{token: token, roomCode: room.code}
		r.relays[token] = session
		room.hasRelay = true
		room.relayToken = token
		return session, 0
	}
	return nil, failRelayUnavailable
}

// relayBind records a two-peer Nightbreak room's host or guest endpoint for relay forwarding.
// Hosts prove ownership with the renewal secret; the guest slot belongs to the earliest recorded
// joiner (or the same client that already owns it). A later joiner cannot take the slot even if
// its join was recorded, which matters because a room can receive third joiners after it is full.
// Both can bind before direct play fails, so the route is ready when it is needed.
func (r *rooms) relayBind(code string, game byte, clientID uint32, role byte, secret [secretSize]byte, public endpoint, now time.Time) (state byte, token [relayTokenSize]byte, why failure) {
	if !validGame(game) {
		return 0, token, failBadRequest
	}
	r.mu.Lock()
	defer r.mu.Unlock()
	if role != relayBindRoleHost && role != relayBindRoleGuest {
		return 0, token, failBadRequest
	}
	room := r.byCode[code]
	if room == nil || now.Sub(room.lastSeen) >= roomLifetime || room.game != game {
		return 0, token, failNoRoom
	}
	if room.game != gameNightbreak || !room.metadataPresent || room.max > 2 {
		return 0, token, failRelayUnavailable
	}
	var existing *relaySession
	if room.hasRelay {
		existing = r.relays[room.relayToken]
	}
	if role == relayBindRoleHost {
		if clientID != room.clientID || subtle.ConstantTimeCompare(room.secret[:], secret[:]) != 1 {
			return 0, token, failUnauthorized
		}
	} else {
		if clientID == room.clientID {
			return 0, token, failUnauthorized
		}
		alreadyBound := existing != nil && existing.guest.bound && existing.guest.clientID == clientID
		if !alreadyBound {
			if !room.firstJoinerSet || clientID != room.firstJoiner {
				return 0, token, failUnauthorized
			}
			if _, joined := room.joiners[clientID]; !joined {
				return 0, token, failUnauthorized
			}
		}
	}
	session, failure := r.newRelayLocked(room)
	if failure != 0 {
		return 0, token, failure
	}
	if role == relayBindRoleHost {
		session.host.endpoint, session.host.bound, session.host.clientID = public, true, clientID
	} else {
		session.guest.endpoint, session.guest.bound, session.guest.clientID = public, true, clientID
	}
	if session.host.bound && session.guest.bound {
		state = relayStateReady
	} else {
		state = relayStateWaiting
	}
	return state, session.token, 0
}

// forwardRelay validates and rate-limits one relay datagram and returns the peer endpoint. The
// caller forwards the original bytes unchanged. Invalid requests produce no answer at all.
func (r *rooms) forwardRelay(packet relayPacket, from endpoint, now time.Time) (endpoint, bool) {
	var none endpoint
	r.mu.Lock()
	defer r.mu.Unlock()
	session := r.relays[packet.token]
	if session == nil {
		return none, false
	}
	room := r.byCode[session.roomCode]
	if room == nil || now.Sub(room.lastSeen) >= roomLifetime {
		return none, false
	}
	var side, other *relaySide
	if packet.side == relaySideHost {
		side, other = &session.host, &session.guest
	} else {
		side, other = &session.guest, &session.host
	}
	if !side.bound || !other.bound || side.endpoint != from {
		return none, false
	}
	if !side.allow(relayHeaderSize+len(packet.payload), now) {
		return none, false
	}
	return other.endpoint, true
}
