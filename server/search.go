package main

import "time"

type searchKey struct {
	game  byte
	rules uint64
}

type searchEntry struct {
	clientID     uint32
	firstSeen    time.Time
	lastSeen     time.Time
	creator      bool
	creatorSince time.Time
	createIssued bool
}

type searchQueue struct {
	entries map[uint32]*searchEntry
}

func clampSearchCount(n int) byte {
	if n < 0 {
		return 0
	}
	if n > 255 {
		return 255
	}
	return byte(n)
}

// pruneSearchQueueLocked removes expired entries and entries whose client now hosts a room. A
// creator whose room exists but has not sent its rules yet stays: letting a second creator appear
// there would make two public rooms for one search. Callers hold r.mu.
func (r *rooms) pruneSearchQueueLocked(q *searchQueue, game byte, now time.Time) {
	for id, entry := range q.entries {
		if now.Sub(entry.lastSeen) >= searchLifetime {
			delete(q.entries, id)
			continue
		}
		host := r.liveRoomLocked(game, id, now)
		if host == nil {
			continue
		}
		if entry.creator && !host.rulesKnown && host.metadataPresent && host.flags&hostFlagPublic != 0 {
			continue
		}
		delete(q.entries, id)
	}
}

// promoteCreatorLocked chooses the oldest waiter when a creator has gone. It returns the creator.
func (r *rooms) promoteCreatorLocked(q *searchQueue) *searchEntry {
	for _, entry := range q.entries {
		if entry.creator {
			return entry
		}
	}
	var oldest *searchEntry
	for _, entry := range q.entries {
		if oldest == nil || entry.firstSeen.Before(oldest.firstSeen) ||
			(entry.firstSeen.Equal(oldest.firstSeen) && entry.clientID < oldest.clientID) {
			oldest = entry
		}
	}
	if oldest != nil {
		oldest.creator = true
		oldest.creatorSince = oldest.firstSeen
		oldest.createIssued = false
	}
	return oldest
}

func (r *rooms) searchEntryCountLocked() int {
	total := 0
	for _, q := range r.searches {
		total += len(q.entries)
	}
	return total
}

func (r *rooms) sweepSearchesLocked(now time.Time) {
	for key, q := range r.searches {
		r.pruneSearchQueueLocked(q, key.game, now)
		if len(q.entries) == 0 {
			delete(r.searches, key)
		}
	}
}

func searchRoomBetter(a, b *room) bool {
	ak, bk := a.hostPing != hostPingUnknown, b.hostPing != hostPingUnknown
	if ak != bk {
		return ak
	}
	if a.hostPing != b.hostPing {
		return a.hostPing < b.hostPing
	}
	return a.code < b.code
}

// bestSearchRoomLocked finds an eligible open public room: same game and rules, accepting with a
// free slot. It picks the lowest host-reported server ping, unknown pings after known ones.
func (r *rooms) bestSearchRoomLocked(game byte, rules uint64, now time.Time) *room {
	var best *room
	for _, found := range r.byCode {
		if now.Sub(found.lastSeen) >= roomLifetime || found.game != game ||
			!found.metadataPresent || found.flags&hostFlagPublic == 0 || !found.rulesKnown ||
			found.rulesStamp != rules || found.flags&hostFlagAccepting == 0 || found.players >= found.max {
			continue
		}
		if best == nil || searchRoomBetter(found, best) {
			best = found
		}
	}
	return best
}

// search handles one poll from a searching client.
//
// Count semantics: the count is the number of live search entries for this (game, rules) key after
// handling. It includes the requester for wait/create (it is still searching). A join removes the
// requester, so its count excludes it. A host that already owns a live room is not in the queue,
// except a pending creator whose room exists but has not sent its rules yet.
func (r *rooms) search(game byte, rules uint64, clientID uint32, now time.Time) (action, count byte, ping uint16, code string, why failure) {
	ping = hostPingUnknown
	r.mu.Lock()
	defer r.mu.Unlock()
	if !validGame(game) {
		return 0, 0, ping, "", failBadRequest
	}
	key := searchKey{game: game, rules: rules}
	q := r.searches[key]
	if q != nil {
		r.pruneSearchQueueLocked(q, game, now)
		if len(q.entries) == 0 {
			delete(r.searches, key)
			q = nil
		}
	}
	if q != nil {
		r.promoteCreatorLocked(q)
	}

	// A host looking for an opponent does not join itself or open a second room.
	if host := r.liveRoomLocked(game, clientID, now); host != nil {
		if q == nil {
			return searchActionWait, 0, ping, "", 0
		}
		return searchActionWait, clampSearchCount(len(q.entries)), ping, "", 0
	}

	if found := r.bestSearchRoomLocked(game, rules, now); found != nil {
		if q != nil {
			delete(q.entries, clientID)
			if len(q.entries) == 0 {
				delete(r.searches, key)
				q = nil
			}
		}
		remaining := 0
		if q != nil {
			remaining = len(q.entries)
		}
		return searchActionJoin, clampSearchCount(remaining), found.hostPing, found.code, 0
	}

	if q == nil {
		q = &searchQueue{entries: map[uint32]*searchEntry{}}
		r.searches[key] = q
	}
	entry, ok := q.entries[clientID]
	if !ok {
		if r.searchEntryCountLocked() >= maxSearchEntries {
			if len(q.entries) == 0 {
				delete(r.searches, key)
			}
			return 0, 0, ping, "", failTooManyTries
		}
		entry = &searchEntry{clientID: clientID, firstSeen: now, lastSeen: now}
		q.entries[clientID] = entry
	} else {
		entry.lastSeen = now
	}
	if q.creatorLocked() == nil {
		r.promoteCreatorLocked(q)
	}
	if entry.creator {
		if !entry.createIssued && (len(q.entries) >= 2 || now.Sub(entry.creatorSince) >= creatorGrace) {
			entry.createIssued = true
		}
		if entry.createIssued {
			action = searchActionCreate
		} else {
			action = searchActionWait
		}
	} else {
		action = searchActionWait
	}
	return action, clampSearchCount(len(q.entries)), ping, "", 0
}

func (q *searchQueue) creatorLocked() *searchEntry {
	for _, entry := range q.entries {
		if entry.creator {
			return entry
		}
	}
	return nil
}
