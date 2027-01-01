// Package main — rooms: a code, where its host can be reached, and the secret that proves a renewal
// is the host's own. The additive step 11 fields live here too: public metadata, rules, list
// generations, the search queue and relay sessions. Nothing survives a restart.
package main

import (
	"crypto/rand"
	"crypto/subtle"
	"sync"
	"time"
)

// A host asks about once a second, so a minute of silence means it has gone or its match has started.
const roomLifetime = 60 * time.Second

const (
	joinsPerMinute          = 20
	hostsPerMinute          = 240
	maxRooms                = 100000
	listRequestsPerMinute   = 600
	searchRequestsPerMinute = 600
	relayBindsPerMinute     = 120
	maxJoinersPerRoom       = 16
	maxSearchEntries        = 4096
	searchLifetime          = 5 * time.Second
	creatorGrace            = 3 * time.Second
	relayPacketsPerSecond   = 300
	relayBytesPerSecond     = 128 * 1024
)

type room struct {
	code     string
	clientID uint32
	game     byte
	// Issued by the server at creation, echoed by the host to renew. Never sent to a joiner.
	secret   [secretSize]byte
	public   endpoint
	private  endpoint
	lastSeen time.Time

	// Additive step 11 metadata. A legacy host (playersMax == 0) has metadataPresent false and
	// stays private/unlisted. A room is public/listed only when metadataPresent, public and
	// rulesKnown are all true.
	metadataPresent bool
	name            [hostNameLength]byte
	flags           byte // hostFlagPublic, hostFlagAccepting
	players, max    uint8
	rulesStamp      uint64
	rulesKnown      bool
	hostPing        uint16 // host's own round trip to this server; hostPingUnknown if not known

	// Successful joins are remembered for relay authorization and optimistic slot filling.
	joiners        map[uint32]time.Time
	firstJoiner    uint32
	firstJoinerSet bool

	// At most one relay session per room. The token is also the lookup key in rooms.relays.
	hasRelay   bool
	relayToken [relayTokenSize]byte
}

type clientKey struct {
	game byte
	id   uint32
}

type ipBudget struct {
	windowStart time.Time
	joins       int
	hosts       int
	lists       int
	searches    int
	relayBinds  int
	feeds       int
	hellos      int
}

type rooms struct {
	mu       sync.Mutex
	byCode   map[string]*room
	byClient map[clientKey]*room
	budgets  map[[4]byte]*ipBudget
	random   func() int

	listGen  map[byte]uint16
	searches map[searchKey]*searchQueue
	relays   map[[relayTokenSize]byte]*relaySession
	feeds    feeds
}

func newRooms(random func() int) *rooms {
	return &rooms{
		byCode:   map[string]*room{},
		byClient: map[clientKey]*room{},
		budgets:  map[[4]byte]*ipBudget{},
		random:   random,
		listGen:  map[byte]uint16{gameDaybreak: 1, gameNightbreak: 1},
		searches: map[searchKey]*searchQueue{},
		relays:   map[[relayTokenSize]byte]*relaySession{},
		feeds:    newFeeds(),
	}
}

// hostInfo is the additive host metadata carried by a kind-H request. hasMetadata is false for
// legacy requests, whose players/max byte is zero; such rooms stay unlisted.
type hostInfo struct {
	game        byte
	name        [hostNameLength]byte
	flags       byte
	playersMax  byte
	hasMetadata bool
}

// host is the legacy helper kept for the released protocol and old tests: Daybreak, no metadata.
func (r *rooms) host(clientID uint32, secret [secretSize]byte, public, private endpoint, now time.Time) (*room, failure) {
	return r.hostWithInfo(clientID, hostInfo{game: gameDaybreak}, secret, public, private, now)
}

// hostWithInfo gives a host its room and updates additive metadata when present. A live room is
// renewed only with its secret. Missing metadata on a legacy renewal preserves existing metadata;
// invalid supplied metadata is refused without touching the room.
func (r *rooms) hostWithInfo(clientID uint32, info hostInfo, secret [secretSize]byte, public, private endpoint, now time.Time) (*room, failure) {
	r.mu.Lock()
	defer r.mu.Unlock()
	if !validGame(info.game) {
		return nil, failBadRequest
	}
	var players, max uint8
	flags := byte(0)
	if info.hasMetadata {
		if info.playersMax == 0 {
			return nil, failBadRequest
		}
		players, max = splitPlayersMax(info.playersMax)
		if players == 0 || max == 0 || players > max || max > gameMaxPlayers(info.game) {
			return nil, failBadRequest
		}
		flags = info.flags & (hostFlagPublic | hostFlagAccepting | hostFlagWatchable)
	}
	key := clientKey{game: info.game, id: clientID}
	if existing, ok := r.byClient[key]; ok && now.Sub(existing.lastSeen) < roomLifetime {
		if subtle.ConstantTimeCompare(existing.secret[:], secret[:]) != 1 {
			return nil, failUnauthorized
		}
		before := listSignature(existing)
		existing.public, existing.private, existing.lastSeen = public, private, now
		if info.hasMetadata {
			existing.metadataPresent = true
			existing.name = cleanRoomName(info.name, existing.code)
			existing.flags = flags
			existing.players, existing.max = players, max
		}
		r.noteListChangeLocked(before, listSignature(existing))
		return existing, 0
	}
	if len(r.byCode) >= maxRooms {
		return nil, 0
	}
	var issued [secretSize]byte
	if _, err := rand.Read(issued[:]); err != nil {
		return nil, 0
	}
	code := r.freeCodeLocked(now)
	created := &room{
		code: code, clientID: clientID, game: info.game, secret: issued,
		public: public, private: private, lastSeen: now,
		rulesKnown: false, hostPing: hostPingUnknown,
		joiners: map[uint32]time.Time{},
	}
	if info.hasMetadata {
		created.metadataPresent = true
		created.name = cleanRoomName(info.name, code)
		created.flags = flags
		created.players, created.max = players, max
	}
	r.byCode[code] = created
	r.forgetCodeLocked(code)
	r.byClient[key] = created
	// A brand-new room cannot be listed until it knows its rules; no generation change yet.
	return created, 0
}

// freeCodeLocked returns a code not used by a live room. Callers hold r.mu.
func (r *rooms) freeCodeLocked(now time.Time) string {
	for {
		buffer := make([]byte, codeLength)
		for i := range buffer {
			buffer[i] = codeAlphabet[r.random()%len(codeAlphabet)]
		}
		code := string(buffer)
		existing, taken := r.byCode[code]
		if !taken {
			return code
		}
		if now.Sub(existing.lastSeen) < roomLifetime {
			continue
		}
		// The old room expired; forget it and every token that belonged to it before reusing the code.
		r.removeRoomLocked(existing)
		return code
	}
}

func (r *rooms) removeRoomLocked(found *room) {
	delete(r.byCode, found.code)
	if r.byClient[clientKey{game: found.game, id: found.clientID}] == found {
		delete(r.byClient, clientKey{game: found.game, id: found.clientID})
	}
	if found.hasRelay {
		delete(r.relays, found.relayToken)
		found.hasRelay = false
	}
}

// find returns the live room for a code, or nil. Legacy test helper; joins use join below so the
// joiner is recorded and the game can be checked atomically.
func (r *rooms) find(code string, now time.Time) *room {
	r.mu.Lock()
	defer r.mu.Unlock()
	found, ok := r.byCode[code]
	if !ok || now.Sub(found.lastSeen) >= roomLifetime {
		return nil
	}
	copied := *found
	return &copied
}

// join finds a same-game room, records the joiner and optimistically fills one slot so a second
// searcher does not receive a room that is already full before the host's next renewal. The host's
// next metadata update is authoritative and corrects the count.
func (r *rooms) join(code string, game byte, clientID uint32, now time.Time) (*room, failure) {
	r.mu.Lock()
	defer r.mu.Unlock()
	found, ok := r.byCode[code]
	if !ok || now.Sub(found.lastSeen) >= roomLifetime || found.game != game {
		return nil, failNoRoom
	}
	before := listSignature(found)
	if found.joiners == nil {
		found.joiners = map[uint32]time.Time{}
	}
	if _, seen := found.joiners[clientID]; !seen {
		if len(found.joiners) < maxJoinersPerRoom {
			found.joiners[clientID] = now
			if !found.firstJoinerSet {
				found.firstJoiner = clientID
				found.firstJoinerSet = true
			}
		}
		if found.metadataPresent && found.max > 0 && found.players < found.max {
			found.players++
		}
	}
	r.noteListChangeLocked(before, listSignature(found))
	copied := *found
	return &copied, 0
}

// liveRoomLocked returns the live room a client hosts in this game, or nil. Callers hold r.mu.
func (r *rooms) liveRoomLocked(game byte, clientID uint32, now time.Time) *room {
	found := r.byClient[clientKey{game: game, id: clientID}]
	if found == nil || now.Sub(found.lastSeen) >= roomLifetime {
		return nil
	}
	return found
}

// budgetFor returns the sender's window, starting a fresh one when the minute is up. Callers hold mu.
func (r *rooms) budgetFor(ip [4]byte, now time.Time) *ipBudget {
	budget, ok := r.budgets[ip]
	if !ok || now.Sub(budget.windowStart) >= time.Minute {
		budget = &ipBudget{windowStart: now}
		r.budgets[ip] = budget
	}
	return budget
}

// allowJoin counts a join against its sender. A client repeats a join only until it is answered.
func (r *rooms) allowJoin(ip [4]byte, now time.Time) bool {
	r.mu.Lock()
	defer r.mu.Unlock()
	budget := r.budgetFor(ip, now)
	budget.joins++
	return budget.joins <= joinsPerMinute
}

// allowHost counts every host or rules request against its sender, failed renewals included, so a
// flood of guessed secrets is bounded (issue #126).
func (r *rooms) allowHost(ip [4]byte, now time.Time) bool {
	r.mu.Lock()
	defer r.mu.Unlock()
	budget := r.budgetFor(ip, now)
	budget.hosts++
	return budget.hosts <= hostsPerMinute
}

func (r *rooms) allowList(ip [4]byte, now time.Time) bool {
	r.mu.Lock()
	defer r.mu.Unlock()
	budget := r.budgetFor(ip, now)
	budget.lists++
	return budget.lists <= listRequestsPerMinute
}

func (r *rooms) allowSearch(ip [4]byte, now time.Time) bool {
	r.mu.Lock()
	defer r.mu.Unlock()
	budget := r.budgetFor(ip, now)
	budget.searches++
	return budget.searches <= searchRequestsPerMinute
}

func (r *rooms) allowRelayBind(ip [4]byte, now time.Time) bool {
	r.mu.Lock()
	defer r.mu.Unlock()
	budget := r.budgetFor(ip, now)
	budget.relayBinds++
	return budget.relayBinds <= relayBindsPerMinute
}

// sweep forgets what has expired. Callers hold no locks.
func (r *rooms) sweep(now time.Time) {
	r.mu.Lock()
	defer r.mu.Unlock()
	for _, found := range r.byCode {
		if now.Sub(found.lastSeen) >= roomLifetime {
			before := listSignature(found)
			r.removeRoomLocked(found)
			r.noteListChangeLocked(before, roomListSig{})
		}
	}
	for ip, budget := range r.budgets {
		if now.Sub(budget.windowStart) >= time.Minute {
			delete(r.budgets, ip)
		}
	}
	r.sweepSearchesLocked(now)
	r.sweepFeedsLocked(now)
}

func (r *rooms) count() int {
	r.mu.Lock()
	defer r.mu.Unlock()
	return len(r.byCode)
}
