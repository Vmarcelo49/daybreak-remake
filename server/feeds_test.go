package main

import (
	"bytes"
	"encoding/binary"
	"testing"
	"time"
)

type feedRig struct {
	t    *testing.T
	r    *rooms
	now  time.Time
	room *room
}

func newFeedRig(t *testing.T, flags byte) *feedRig {
	rig := &feedRig{t: t, r: newRooms(new(sequence).next), now: time.Unix(1000, 0)}
	rig.room = rig.openRoom(77, flags)
	return rig
}

type sequence struct{ n int }

func (s *sequence) next() int { s.n++; return s.n * 7 }

func (g *feedRig) openRoom(client uint32, flags byte) *room {
	found, why := g.r.hostWithInfo(client, hostInfo{game: gameNightbreak, flags: flags, playersMax: packPlayersMax(1, 2), hasMetadata: true},
		[secretSize]byte{}, endpoint{1}, endpoint{}, g.now)
	if why != 0 || found == nil {
		g.t.Fatalf("no room: %d", why)
	}
	g.r.updateRules(gameNightbreak, client, found.secret, 5, 10, g.now)
	return found
}

func (g *feedRig) renew() { g.room.lastSeen = g.now }

func (g *feedRig) send(secret [secretSize]byte, number uint32, offset int, ends bool, data []byte) (have int, watchers, state byte, answered bool) {
	p := feedPacket(feedAppend, 64+len(data))
	p = append(append(p, g.room.code...), secret[:]...)
	p = binary.LittleEndian.AppendUint32(p, number)
	p = binary.LittleEndian.AppendUint32(p, uint32(offset))
	flag := byte(0)
	if ends {
		flag = feedFlagEnds
	}
	p = append(append(p, flag), data...)
	out := g.r.feedRequest([4]byte{9}, p, endpoint{1}, g.now)
	if len(out) == 0 {
		return 0, 0, 0, false
	}
	if len(out[0]) > len(p) {
		g.t.Fatal("an answer larger than its question")
	}
	return int(binary.LittleEndian.Uint32(out[0][10:])), out[0][14], out[0][15], true
}

func (g *feedRig) hello(code string, after uint32, from endpoint) (status byte, number uint32, token [16]byte) {
	p := append(feedPacket(feedHello, 42), code...)
	p = binary.LittleEndian.AppendUint32(p, after)
	p = append(p, 1, 2, 3, 4)
	p = append(p, make([]byte, requestSize-len(p))...)
	out := g.r.feedRequest([4]byte{from[0]}, p, from, g.now)
	if len(out) != 1 || len(out[0]) > len(p) || !bytes.Equal(out[0][6:10], []byte{1, 2, 3, 4}) {
		g.t.Fatal("bad welcome")
	}
	return out[0][10], binary.LittleEndian.Uint32(out[0][11:]), [16]byte(out[0][15:31])
}

func (g *feedRig) poll(token [16]byte, offset int, from endpoint) [][]byte {
	p := append(feedPacket(feedPoll, 42), token[:]...)
	p = binary.LittleEndian.AppendUint32(p, uint32(offset))
	p = append(p, make([]byte, requestSize-len(p))...)
	g.now = g.now.Add(feedPollEvery)
	return g.r.feedRequest([4]byte{from[0]}, p, from, g.now)
}

func (g *feedRig) fetch(token [16]byte, from endpoint) (all []byte, ended bool) {
	for i := 0; i < 10000; i++ {
		for _, one := range g.poll(token, len(all), from) {
			if one[5] != feedData {
				g.t.Fatalf("answered with %c", one[5])
			}
			if int(binary.LittleEndian.Uint32(one[10:])) != len(all) {
				g.t.Fatal("out of place")
			}
			all = append(all, one[19:]...)
			ended = one[18]&feedStateEnded != 0
			if len(all) == int(binary.LittleEndian.Uint32(one[14:])) {
				return all, ended
			}
		}
	}
	g.t.Fatal("never all of it")
	return nil, false
}

func TestFeedReachesWatchers(t *testing.T) {
	g := newFeedRig(t, hostFlagPublic|hostFlagWatchable)
	code, secret := g.room.code, g.room.secret
	viewer, late := endpoint{2, 1}, endpoint{3, 1}
	if status, _, _ := g.hello(code, 0, viewer); status != feedStatusWaiting {
		t.Fatalf("before a match: %d", status)
	}
	whole := make([]byte, 25000)
	for i := range whole {
		whole[i] = byte(i * i >> 3)
	}
	if have, _, _, ok := g.send(secret, 41, 500, false, whole[500:900]); !ok || have != 0 {
		t.Fatal("a feed that begins in the middle is asked from its beginning")
	}
	page, _ := g.r.listPage(gameNightbreak, 5, 0, 0, g.now)
	if page.entries[0].flags&listEntryFlagWatchable != 0 {
		t.Fatal("watchable with no match on")
	}
	generation := page.generation
	sent := 0
	for sent < 12000 {
		have, _, _, _ := g.send(secret, 41, sent, false, whole[sent:sent+600])
		if have != sent+600 {
			t.Fatalf("have %d", have)
		}
		sent = have
	}
	page, _ = g.r.listPage(gameNightbreak, 5, 0, 0, g.now)
	if page.entries[0].flags&listEntryFlagWatchable == 0 || page.generation == generation {
		t.Fatal("a match that is on shows in the list")
	}
	// Twice, late and overlapping change nothing but what is new.
	g.send(secret, 41, 0, false, whole[:600])
	if have, _, _, _ := g.send(secret, 41, sent-300, false, whole[sent-300:sent+300]); have != sent+300 {
		t.Fatal("overlap")
	}
	sent += 300
	status, number, token := g.hello(code, 0, late)
	if status != feedStatusWatching || number != 41 {
		t.Fatalf("status %d number %d", status, number)
	}
	if got, ended := g.fetch(token, late); !bytes.Equal(got, whole[:sent]) || ended {
		t.Fatal("somebody who comes in the middle has it from the beginning")
	}
	if _, watchers, _, _ := g.send(secret, 41, sent, false, nil); watchers != 1 {
		t.Fatal("the host knows how many watch")
	}
	for sent < len(whole) {
		g.now = g.now.Add(time.Second)
		n := min(1000, len(whole)-sent)
		sent, _, _, _ = g.send(secret, 41, sent, sent+n == len(whole), whole[sent:sent+n])
	}
	g.renew()
	if got, ended := g.fetch(token, late); !bytes.Equal(got, whole) || !ended {
		t.Fatal("and all of it in the end")
	}
	if status, _, _ := g.hello(code, 41, late); status != feedStatusWaiting {
		t.Fatal("after it they wait for the next one")
	}
	g.send(secret, 42, 0, false, whole[:10])
	if status, number, _ := g.hello(code, 41, late); status != feedStatusWatching || number != 42 {
		t.Fatal("and get it")
	}
}

func TestFeedBelongsToTheHost(t *testing.T) {
	g := newFeedRig(t, hostFlagPublic)
	if _, _, _, ok := g.send([secretSize]byte{1}, 41, 0, false, []byte("x")); ok {
		t.Fatal("taken with a wrong secret")
	}
	if status, _, _ := g.hello(g.room.code, 0, endpoint{2}); status != feedStatusNotAllowed {
		t.Fatal("a room that does not allow it")
	}
	g.send(g.room.secret, 41, 0, false, []byte("abc"))
	_, _, token := g.hello(g.room.code, 0, endpoint{2})
	if out := g.poll(token, 0, endpoint{5}); len(out) != 1 || out[0][5] != feedGone || len(out[0]) > requestSize {
		t.Fatal("a token is good from its own address only")
	}
	if out := g.poll(token, 999999, endpoint{2}); len(out) != 1 || len(out[0]) != 19 {
		t.Fatal("past the end there is nothing")
	}
	statuses := map[byte]int{}
	for i := 0; i < 40; i++ {
		status, _, _ := g.hello("ZZZZ", 0, endpoint{8})
		statuses[status]++
	}
	if statuses[feedStatusTooMany] < 15 {
		t.Fatalf("codes can be guessed: %v", statuses)
	}
}

func TestFeedIsForgotten(t *testing.T) {
	g := newFeedRig(t, hostFlagWatchable)
	code := g.room.code
	count := func() int { n, _, _ := g.r.feedCount(); return n }
	g.send(g.room.secret, 41, 0, true, []byte("whole"))
	g.now = g.now.Add(feedKept - time.Second)
	g.r.sweep(g.now)
	if count() != 1 {
		t.Fatal("it stays for a while")
	}
	status, _, token := g.hello(code, 0, endpoint{2})
	if status != feedStatusWatching {
		t.Fatal("it can be opened although its room is gone")
	}
	for i := 0; i < 4; i++ { // somebody is at it
		g.now = g.now.Add(10 * time.Second)
		g.poll(token, 0, endpoint{2})
		g.r.sweep(g.now)
	}
	if count() != 1 {
		t.Fatal("and longer while somebody fetches it")
	}
	g.now = g.now.Add(watcherLifetime)
	g.r.sweep(g.now)
	if n, watchers, total := g.r.feedCount(); n != 0 || watchers != 0 || total != 0 {
		t.Fatalf("and then nothing is left: %d %d %d", n, watchers, total)
	}

	// A host who vanishes ends its match; whoever fetches for ever does not keep it for ever.
	g.room = g.openRoom(78, hostFlagWatchable)
	g.send(g.room.secret, 50, 0, false, []byte("half"))
	_, _, token = g.hello(g.room.code, 0, endpoint{2})
	for i := 0; i < 400 && count() > 0; i++ {
		g.now = g.now.Add(10 * time.Second)
		g.poll(token, 0, endpoint{2})
		g.r.sweep(g.now)
		if i > 190 {
			t.Fatal("kept for ever")
		}
	}
}

func TestVanishedHostEndsItsMatch(t *testing.T) {
	g := newFeedRig(t, hostFlagWatchable)
	g.send(g.room.secret, 50, 0, false, []byte("half"))
	_, _, token := g.hello(g.room.code, 0, endpoint{2})
	if out := g.poll(token, 0, endpoint{2}); out[0][18]&feedStateEnded != 0 {
		t.Fatal("too early")
	}
	g.now = g.now.Add(feedSilence)
	if out := g.poll(token, 4, endpoint{2}); out[0][18]&feedStateEnded == 0 {
		t.Fatal("whoever watches is told that the host is gone")
	}
}

func TestFeedMemoryIsBounded(t *testing.T) {
	g := newFeedRig(t, hostFlagWatchable)
	chunk := make([]byte, feedChunk)
	for m := uint32(1); m <= 45; m++ {
		for sent := 0; ; {
			g.now = g.now.Add(40 * time.Millisecond)
			g.renew()
			have, _, state, _ := g.send(g.room.secret, m, sent, false, chunk)
			if state&feedStateRefused != 0 {
				if have > feedMostBytes {
					t.Fatal("one match is too large")
				}
				break
			}
			sent = have
		}
		if _, _, total := g.r.feedCount(); total > feedMostTotal {
			t.Fatalf("%d bytes", total)
		}
	}
	// Those that are over made room, and the numbers still add up.
	sum := 0
	for _, f := range g.r.feeds.byKey {
		sum += len(f.bytes)
	}
	if _, _, total := g.r.feedCount(); sum != total || len(g.r.feeds.byKey) >= 45 {
		t.Fatalf("%d and %d", sum, total)
	}
}

func TestFeedNoise(t *testing.T) {
	g := newFeedRig(t, hostFlagWatchable)
	for size := 0; size < 200; size++ {
		for _, kind := range []byte{feedAppend, feedHello, feedPoll, 'z'} {
			p := make([]byte, size)
			copy(p, feedPacket(kind, 0))
			for _, out := range g.r.feedRequest([4]byte{1}, p, endpoint{1}, g.now) {
				if len(out) > size {
					t.Fatal("a stranger gets more than it sent")
				}
			}
		}
	}
}
