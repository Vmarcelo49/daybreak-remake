package main

import (
	"crypto/rand"
	"crypto/subtle"
	"encoding/binary"
	"time"
)

// Feeds carry a running match to whoever watches it. To this server a feed is only bytes that grow: the room's host
// appends to them, and a watcher asks for those after the ones it has. So a lost packet, somebody who comes in the
// middle and somebody who was away for a while are all the same case, and no player sends to a watcher.
//
// A feed is kept for a while after its match so that it can still be opened, and goes as soon as nobody is fetching it
// after that. A watcher who has all of it stops asking, so whoever watches slowly holds nothing here.
const (
	feedVersion = 1
	feedHeader  = 6 // magic(4) version(1) kind(1)

	feedAppend = 'a' // host: code(4) secret(16) number(4) offset(4) flags(1) data
	feedHello  = 'w' // watcher: code(4) after(4) nonce(4), padded to requestSize
	feedPoll   = 'p' // watcher: token(16) offset(4), padded to requestSize

	feedAck     = 'A' // number(4) have(4) watchers(1) state(1)
	feedWelcome = 'W' // nonce(4) status(1) number(4) token(16) total(4)
	feedData    = 'D' // number(4) offset(4) total(4) state(1) data
	feedGone    = 'G' // token(16)

	feedAppendHeader = feedHeader + codeLength + secretSize + 9
	feedFlagEnds     = 1 << 0

	feedStateEnded   = 1 << 0
	feedStateRefused = 1 << 1

	feedStatusWatching   = 0
	feedStatusWaiting    = 1 // the room is there, and no match newer than the one named is on
	feedStatusNoRoom     = 2
	feedStatusNotAllowed = 3
	feedStatusFull       = 4
	feedStatusTooMany    = 5

	feedChunk = 1100
	feedBurst = 8 // packets in answer to one poll

	feedMostBytes      = 1 << 20  // one match; hours of it take less
	feedMostTotal      = 32 << 20 // all of them: the machine has 1 GB for everything it does
	feedMostWatchers   = 32       // of one match
	feedMostAll        = 512      // watchers of all of them
	feedPollEvery      = 80 * time.Millisecond
	feedBytesPerSecond = 32 * 1024 // from the host

	feedKept        = 5 * time.Minute  // after its match, watched or not
	feedKeptMost    = 30 * time.Minute // even if somebody is still fetching it
	feedSilence     = 10 * time.Second // a host says something twice a second: after so long it has gone
	watcherLifetime = 15 * time.Second

	feedsPerMinute  = 30
	hellosPerMinute = 240
)

var feedMagic = [4]byte{'D', 'B', 'R', 'F'}

type feed struct {
	code       string
	number     uint32
	bytes      []byte
	ended      bool
	endedAt    time.Time
	lastAppend time.Time
	watchers   map[[relayTokenSize]byte]*watcher

	windowStart time.Time
	windowBytes int
}

type watcher struct {
	token    [relayTokenSize]byte
	endpoint endpoint
	feed     *feed
	lastSeen time.Time
	lastPoll time.Time
}

type feedKey struct {
	code   string
	number uint32
}

type feeds struct {
	byKey    map[feedKey]*feed
	latest   map[string]*feed // of each code
	watchers map[[relayTokenSize]byte]*watcher
	total    int
}

func newFeeds() feeds {
	return feeds{byKey: map[feedKey]*feed{}, latest: map[string]*feed{}, watchers: map[[relayTokenSize]byte]*watcher{}}
}

func feedPacket(kind byte, size int) []byte {
	out := make([]byte, feedHeader, feedHeader+size)
	copy(out, feedMagic[:])
	out[4], out[5] = feedVersion, kind
	return out
}

// watchableLocked says whether a match of this room can be watched right now, for the public list.
func (r *rooms) watchableLocked(code string) bool {
	found := r.feeds.latest[code]
	return found != nil && !found.ended
}

func (r *rooms) endFeedLocked(f *feed, now time.Time) {
	if f.ended {
		return
	}
	f.ended, f.endedAt = true, now
	if room := r.byCode[f.code]; room != nil && r.feeds.latest[f.code] == f {
		r.noteWatchableLocked(room, true)
	}
}

// noteWatchableLocked makes the list pages of a listed room stale when watching it became possible or impossible.
func (r *rooms) noteWatchableLocked(room *room, before bool) {
	after := listSignature(room)
	after.watchable = r.watchableLocked(room.code)
	was := after
	was.watchable = before
	r.noteListChangeLocked(was, after)
}

func (r *rooms) dropFeedLocked(f *feed) {
	delete(r.feeds.byKey, feedKey{f.code, f.number})
	if r.feeds.latest[f.code] == f {
		delete(r.feeds.latest, f.code)
	}
	for token := range f.watchers {
		delete(r.feeds.watchers, token)
	}
	r.feeds.total -= len(f.bytes)
	f.bytes, f.watchers = nil, nil
}

// forgetCodeLocked is for a code that now belongs to another room: nobody finds the old match by it any more.
func (r *rooms) forgetCodeLocked(code string) { delete(r.feeds.latest, code) }

// roomForLocked frees bytes for a match that is on, out of those that are over: first the ones nobody fetches.
func (r *rooms) roomForLocked(size int) bool {
	for r.feeds.total+size > feedMostTotal {
		var oldest *feed
		for _, f := range r.feeds.byKey {
			if !f.ended {
				continue
			}
			if oldest == nil || (len(f.watchers) == 0) != (len(oldest.watchers) == 0) && len(f.watchers) == 0 ||
				(len(f.watchers) == 0) == (len(oldest.watchers) == 0) && f.endedAt.Before(oldest.endedAt) {
				oldest = f
			}
		}
		if oldest == nil {
			return false
		}
		r.dropFeedLocked(oldest)
	}
	return true
}

func (r *rooms) sweepFeedsLocked(now time.Time) {
	for token, w := range r.feeds.watchers {
		if now.Sub(w.lastSeen) >= watcherLifetime {
			delete(r.feeds.watchers, token)
			delete(w.feed.watchers, token)
		}
	}
	for _, f := range r.feeds.byKey {
		if !f.ended {
			if now.Sub(f.lastAppend) >= feedSilence {
				r.endFeedLocked(f, now)
			}
			continue
		}
		age := now.Sub(f.endedAt)
		if age >= feedKeptMost || age >= feedKept && len(f.watchers) == 0 {
			r.dropFeedLocked(f)
		}
	}
}

// appendFeed takes what the host of a room sends of its match. The secret of the room proves that it is the host.
func (r *rooms) appendFeed(ip [4]byte, packet []byte, now time.Time) []byte {
	if len(packet) < feedAppendHeader || len(packet) > feedAppendHeader+feedChunk {
		return nil
	}
	at := packet[feedHeader:]
	code, secret := string(at[:codeLength]), at[codeLength:codeLength+secretSize]
	at = at[codeLength+secretSize:]
	number, offset, flags := binary.LittleEndian.Uint32(at), int(binary.LittleEndian.Uint32(at[4:])), at[8]
	data := at[9:]
	r.mu.Lock()
	defer r.mu.Unlock()
	room := r.byCode[code]
	if room == nil || now.Sub(room.lastSeen) >= roomLifetime || room.game != gameNightbreak || number == 0 ||
		subtle.ConstantTimeCompare(room.secret[:], secret) != 1 {
		return nil
	}
	answer := func(f *feed, state byte) []byte {
		have, watchers := 0, 0
		if f != nil {
			have, watchers = len(f.bytes), len(f.watchers)
			if f.ended {
				state |= feedStateEnded
			}
		}
		out := feedPacket(feedAck, 10)
		out = binary.LittleEndian.AppendUint32(out, number)
		out = binary.LittleEndian.AppendUint32(out, uint32(have))
		return append(out, byte(min(watchers, 255)), state)
	}
	key := feedKey{code, number}
	f := r.feeds.byKey[key]
	if f == nil {
		if offset != 0 {
			return answer(nil, 0) // it was begun before this server was: from the beginning, please
		}
		budget := r.budgetFor(ip, now)
		budget.feeds++
		if budget.feeds > feedsPerMinute {
			return answer(nil, feedStateRefused)
		}
		before := r.watchableLocked(code)
		if last := r.feeds.latest[code]; last != nil {
			r.endFeedLocked(last, now) // one match at a time
		}
		f = &feed{code: code, number: number, watchers: map[[relayTokenSize]byte]*watcher{}, lastAppend: now}
		r.feeds.byKey[key], r.feeds.latest[code] = f, f
		r.noteWatchableLocked(room, before)
	}
	f.lastAppend = now
	// Only what goes on exactly where the bytes stop; anything else is answered with where that is.
	if f.ended || offset > len(f.bytes) || offset+len(data) < len(f.bytes) {
		return answer(f, 0)
	}
	fresh := data[len(f.bytes)-offset:]
	if now.Sub(f.windowStart) >= time.Second {
		f.windowStart, f.windowBytes = now, 0
	}
	if f.windowBytes+len(fresh) > feedBytesPerSecond {
		return answer(f, 0)
	}
	if len(f.bytes)+len(fresh) > feedMostBytes || !r.roomForLocked(len(fresh)) {
		r.endFeedLocked(f, now)
		return answer(f, feedStateRefused)
	}
	f.windowBytes += len(fresh)
	f.bytes = append(f.bytes, fresh...)
	r.feeds.total += len(fresh)
	if flags&feedFlagEnds != 0 {
		r.endFeedLocked(f, now)
	}
	return answer(f, 0)
}

// welcomeWatcher finds the match of a code and gives a token to fetch it with. The answer is smaller than what was asked with,
// and everything larger goes only to who has shown, with the token, that it is at that address.
func (r *rooms) welcomeWatcher(ip [4]byte, packet []byte, from endpoint, now time.Time) []byte {
	if len(packet) != requestSize {
		return nil
	}
	at := packet[feedHeader:]
	code, after, nonce := string(at[:codeLength]), binary.LittleEndian.Uint32(at[codeLength:]), at[codeLength+4:codeLength+8]
	r.mu.Lock()
	defer r.mu.Unlock()
	answer := func(status byte, w *watcher) []byte {
		out := append(feedPacket(feedWelcome, 29), nonce...)
		out = append(out, status)
		var number, total uint32
		var token [relayTokenSize]byte
		if w != nil {
			number, total, token = w.feed.number, uint32(len(w.feed.bytes)), w.token
		}
		out = binary.LittleEndian.AppendUint32(out, number)
		out = append(out, token[:]...)
		return binary.LittleEndian.AppendUint32(out, total)
	}
	budget := r.budgetFor(ip, now)
	budget.hellos++
	if budget.hellos > hellosPerMinute || budget.joins > joinsPerMinute {
		return answer(feedStatusTooMany, nil)
	}
	room := r.byCode[code]
	if room != nil && (now.Sub(room.lastSeen) >= roomLifetime || room.game != gameNightbreak) {
		room = nil
	}
	f := r.feeds.latest[code]
	if f == nil || f.number == after {
		if room == nil {
			budget.joins++ // a code that is not there counts as it does for who joins, against guessing them
			return answer(feedStatusNoRoom, nil)
		}
		if room.flags&hostFlagWatchable == 0 {
			return answer(feedStatusNotAllowed, nil)
		}
		return answer(feedStatusWaiting, nil)
	}
	for _, w := range f.watchers {
		if w.endpoint == from {
			w.lastSeen = now
			return answer(feedStatusWatching, w)
		}
	}
	if len(f.watchers) >= feedMostWatchers || len(r.feeds.watchers) >= feedMostAll {
		return answer(feedStatusFull, nil)
	}
	w := &watcher{endpoint: from, feed: f, lastSeen: now}
	if _, err := rand.Read(w.token[:]); err != nil {
		return answer(feedStatusFull, nil)
	}
	f.watchers[w.token], r.feeds.watchers[w.token] = w, w
	return answer(feedStatusWatching, w)
}

// pollFeed answers a watcher with the bytes after those it has, as far as one burst goes.
func (r *rooms) pollFeed(packet []byte, from endpoint, now time.Time) [][]byte {
	if len(packet) != requestSize {
		return nil
	}
	token := [relayTokenSize]byte(packet[feedHeader : feedHeader+relayTokenSize])
	offset := int(binary.LittleEndian.Uint32(packet[feedHeader+relayTokenSize:]))
	r.mu.Lock()
	defer r.mu.Unlock()
	w := r.feeds.watchers[token]
	if w == nil || w.endpoint != from {
		return [][]byte{append(feedPacket(feedGone, relayTokenSize), token[:]...)}
	}
	if now.Sub(w.lastPoll) < feedPollEvery {
		return nil
	}
	w.lastPoll, w.lastSeen = now, now
	f := w.feed
	if !f.ended && now.Sub(f.lastAppend) >= feedSilence {
		r.endFeedLocked(f, now) // whoever watches wants to know now, not at the next sweep
	}
	state := byte(0)
	if f.ended {
		state = feedStateEnded
	}
	var out [][]byte
	for i := 0; i < feedBurst && (i == 0 || offset < len(f.bytes)); i++ {
		end := min(offset+feedChunk, len(f.bytes))
		one := feedPacket(feedData, 13+feedChunk)
		one = binary.LittleEndian.AppendUint32(one, f.number)
		one = binary.LittleEndian.AppendUint32(one, uint32(offset))
		one = binary.LittleEndian.AppendUint32(one, uint32(len(f.bytes)))
		one = append(one, state)
		if offset < end {
			one = append(one, f.bytes[offset:end]...)
			offset = end
		}
		out = append(out, one)
	}
	return out
}

// feedRequest answers a packet of a feed; nil when it deserves no answer.
func (r *rooms) feedRequest(ip [4]byte, packet []byte, from endpoint, now time.Time) [][]byte {
	if len(packet) < feedHeader || packet[4] != feedVersion {
		return nil
	}
	var one []byte
	switch packet[5] {
	case feedAppend:
		one = r.appendFeed(ip, packet, now)
	case feedHello:
		one = r.welcomeWatcher(ip, packet, from, now)
	case feedPoll:
		return r.pollFeed(packet, from, now)
	}
	if one == nil {
		return nil
	}
	return [][]byte{one}
}

func (r *rooms) feedCount() (feeds, watchers, bytes int) {
	r.mu.Lock()
	defer r.mu.Unlock()
	return len(r.feeds.byKey), len(r.feeds.watchers), r.feeds.total
}
