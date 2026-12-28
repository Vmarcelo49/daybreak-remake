package main

import (
	"bytes"
	"encoding/binary"
	"math/rand"
	"net"
	"testing"
	"time"
)

func s11Rooms() *rooms {
	rng := rand.New(rand.NewSource(1))
	return newRooms(rng.Int)
}

func s11Time(seconds int) time.Time {
	return time.Unix(1700000000+int64(seconds), 0)
}

func s11Name(text string) [hostNameLength]byte {
	var out [hostNameLength]byte
	copy(out[:], text)
	return out
}

func s11NameText(name [hostNameLength]byte) string {
	n := len(name)
	for i, b := range name {
		if b == 0 {
			n = i
			break
		}
	}
	return string(name[:n])
}

func s11Endpoint(port uint16) endpoint {
	return makeEndpoint([4]byte{203, 0, 113, 7}, port)
}

func s11HostInfo(game byte, name string, flags byte, players, max uint8) hostInfo {
	return hostInfo{
		game:        game,
		name:        s11Name(name),
		flags:       flags,
		playersMax:  packPlayersMax(players, max),
		hasMetadata: true,
	}
}

func s11HostRoom(t *testing.T, known *rooms, id uint32, game byte, name string, flags byte, players, max uint8, now time.Time) *room {
	t.Helper()
	found, why := known.hostWithInfo(id, s11HostInfo(game, name, flags, players, max), [secretSize]byte{},
		s11Endpoint(uint16(id)), endpoint{}, now)
	if why != 0 || found == nil {
		t.Fatalf("host room %d: failure %d", id, why)
	}
	return found
}

func s11SetRules(t *testing.T, known *rooms, room *room, rules uint64, ping uint16, now time.Time) {
	t.Helper()
	if why := known.updateRules(room.game, room.clientID, room.secret, rules, ping, now); why != 0 {
		t.Fatalf("rules for room %s: failure %d", room.code, why)
	}
}

func s11HostRequest(game byte, version uint16, clientID uint32, secret [secretSize]byte, name string, flags, playersMax byte, private endpoint) []byte {
	out := make([]byte, requestSize)
	copy(out, requestMagic[:])
	out[4] = kindHost
	binary.LittleEndian.PutUint16(out[5:], version)
	binary.LittleEndian.PutUint32(out[7:], clientID)
	copy(out[11:17], private[:])
	var n [hostNameLength]byte
	copy(n[:], name)
	copy(out[17:21], n[0:4])
	copy(out[21:37], secret[:])
	copy(out[37:45], n[4:12])
	out[45] = flags
	out[46] = playersMax
	out[47] = game
	return out
}

func s11JoinRequest(game byte, version uint16, clientID uint32, private endpoint, code string) []byte {
	out := make([]byte, requestSize)
	copy(out, requestMagic[:])
	out[4] = kindJoin
	binary.LittleEndian.PutUint16(out[5:], version)
	binary.LittleEndian.PutUint32(out[7:], clientID)
	copy(out[11:17], private[:])
	copy(out[17:21], code)
	out[47] = game
	return out
}

func s11ListRequest(game byte, rules uint64, generation uint16, page byte) []byte {
	out := make([]byte, requestSize)
	copy(out, requestMagic[:])
	out[4] = kindList
	binary.LittleEndian.PutUint16(out[5:], protocolVersion)
	binary.LittleEndian.PutUint32(out[7:], 9001)
	binary.LittleEndian.PutUint16(out[11:], generation)
	out[13] = page
	binary.LittleEndian.PutUint64(out[16:], rules)
	out[47] = game
	return out
}

func s11SearchRequest(game byte, rules uint64, clientID uint32) []byte {
	out := make([]byte, requestSize)
	copy(out, requestMagic[:])
	out[4] = kindSearch
	binary.LittleEndian.PutUint16(out[5:], protocolVersion)
	binary.LittleEndian.PutUint32(out[7:], clientID)
	binary.LittleEndian.PutUint64(out[11:], rules)
	out[47] = game
	return out
}

func s11RulesRequest(game byte, clientID uint32, secret [secretSize]byte, rules uint64, ping uint16) []byte {
	out := make([]byte, requestSize)
	copy(out, requestMagic[:])
	out[4] = kindRules
	binary.LittleEndian.PutUint16(out[5:], protocolVersion)
	binary.LittleEndian.PutUint32(out[7:], clientID)
	binary.LittleEndian.PutUint64(out[11:], rules)
	binary.LittleEndian.PutUint16(out[19:], ping)
	copy(out[21:37], secret[:])
	out[47] = game
	return out
}

func s11RelayBindRequest(game byte, clientID uint32, code string, role byte, secret [secretSize]byte) []byte {
	out := make([]byte, requestSize)
	copy(out, requestMagic[:])
	out[4] = kindRelayBind
	binary.LittleEndian.PutUint16(out[5:], protocolVersion)
	binary.LittleEndian.PutUint32(out[7:], clientID)
	copy(out[17:21], code)
	copy(out[21:37], secret[:])
	out[37] = role
	out[47] = game
	return out
}

func s11Error(answer []byte) failure {
	if len(answer) < 3 || answer[0] != answerPrefix || answer[1] != kindError {
		return 0
	}
	return failure(answer[2])
}

func s11RelayAnswer(t *testing.T, answer []byte) (state byte, token [relayTokenSize]byte) {
	t.Helper()
	if len(answer) != 3+relayTokenSize || answer[0] != answerPrefix || answer[1] != kindRelayAnswer {
		t.Fatalf("not a relay answer: %v", answer)
	}
	state = answer[2]
	copy(token[:], answer[3:])
	return state, token
}

func s11ParseRelay(t *testing.T, packet []byte) relayPacket {
	t.Helper()
	parsed, ok := parseRelayPacket(packet)
	if !ok {
		t.Fatalf("relay packet did not parse: %v", packet)
	}
	return parsed
}

func s11ExpectError(t *testing.T, answer []byte, want failure, what string) {
	t.Helper()
	if got := s11Error(answer); got != want {
		t.Fatalf("%s: got %v, want error %d", what, answer, want)
	}
}

func TestStep11HostMetadataGameAndWire(t *testing.T) {
	secret := [secretSize]byte{1, 2, 3, 4}
	request := s11HostRequest(gameNightbreak, protocolVersion, 0x11223344, secret, "Mion's room",
		hostFlagPublic|hostFlagAccepting, packPlayersMax(1, 2), endpoint{192, 168, 0, 2, 0, 9})
	req, ok := parseRequest(request)
	if !ok || req.kind != kindHost || req.game != gameNightbreak || req.flags != hostFlagPublic|hostFlagAccepting ||
		req.playersMax != packPlayersMax(1, 2) || req.secret != secret ||
		s11NameText(req.name) != "Mion's room" {
		t.Fatalf("host metadata layout did not round trip: %+v ok=%v", req, ok)
	}
	// A released host request still has zeroes in the additive positions.
	legacy := s11HostRequest(gameDaybreak, protocolVersion, 7, [secretSize]byte{}, "", 0, 0, endpoint{})
	if old, ok := parseRequest(legacy); !ok || old.game != gameDaybreak || old.playersMax != 0 || s11NameText(old.name) != "" {
		t.Fatalf("legacy host request no longer parses: %+v ok=%v", old, ok)
	}

	known := s11Rooms()
	now := s11Time(0)
	room := s11HostRoom(t, known, 100, gameNightbreak, "Mion's room", hostFlagPublic|hostFlagAccepting, 1, 2, now)
	if room.name != s11Name("Mion's room") || room.game != gameNightbreak || !room.metadataPresent {
		t.Fatalf("room metadata missing: %+v", room)
	}
	beforeRules, why := known.listPage(gameNightbreak, 77, 0, 0, now)
	if why != 0 || len(beforeRules.entries) != 0 {
		t.Fatalf("a room without rules appeared in the list: %+v failure=%d", beforeRules, why)
	}
	s11SetRules(t, known, room, 77, 24, now)
	page, why := known.listPage(gameNightbreak, 77, 0, 0, now)
	if why != 0 || len(page.entries) != 1 || page.count != 1 {
		t.Fatalf("room missing from same-rules list: %+v failure=%d", page, why)
	}
	entry := page.entries[0]
	if entry.code != room.code || s11NameText(entry.name) != "Mion's room" ||
		entry.playersMax != packPlayersMax(1, 2) || entry.ping != 24 ||
		entry.flags != byte(listEntryFlagRulesKnown|listEntryFlagRulesMatch|listEntryFlagAccepting) {
		t.Fatalf("list entry fields wrong: %+v", entry)
	}
	if other, _ := known.listPage(gameNightbreak, 78, 0, 0, now); len(other.entries) != 0 {
		t.Fatalf("a different rules stamp was listed: %+v", other)
	}
	if other, _ := known.listPage(gameDaybreak, 77, 0, 0, now); len(other.entries) != 0 {
		t.Fatalf("a different game was listed: %+v", other)
	}

	generationBeforeJoin := page.generation
	if _, why := known.join(room.code, gameDaybreak, 5, now); why != failNoRoom {
		t.Fatalf("wrong game join returned %d, want no room", why)
	}
	joined, why := known.join(room.code, gameNightbreak, 5, now)
	if why != 0 || joined.players != 2 {
		t.Fatalf("join did not optimistically fill the second slot: %+v failure=%d", joined, why)
	}
	fullPage, _ := known.listPage(gameNightbreak, 77, 0, 0, now)
	if len(fullPage.entries) != 1 || fullPage.entries[0].playersMax != packPlayersMax(2, 2) {
		t.Fatalf("full public room was not listed with players/max: %+v", fullPage)
	}
	if fullPage.generation == generationBeforeJoin {
		t.Fatal("optimistic join fill did not bump list generation")
	}

	// A legacy host has no metadata and stays unlisted even if somebody sends rules for it.
	legacyRoom, why := known.host(200, [secretSize]byte{}, s11Endpoint(200), endpoint{}, now)
	if why != 0 || legacyRoom.metadataPresent {
		t.Fatalf("legacy room has unexpected metadata: %+v failure=%d", legacyRoom, why)
	}
	if why := known.updateRules(gameDaybreak, 200, legacyRoom.secret, 77, 5, now); why != 0 {
		t.Fatalf("rules for legacy room failed: %d", why)
	}
	if listed, _ := known.listPage(gameDaybreak, 77, 0, 0, now); len(listed.entries) != 0 {
		t.Fatalf("legacy room appeared in list: %+v", listed)
	}
}

func TestStep11HostMetadataValidation(t *testing.T) {
	known := s11Rooms()
	now := s11Time(0)
	for _, pm := range []byte{packPlayersMax(0, 2), packPlayersMax(3, 2), packPlayersMax(1, 3), packPlayersMax(1, 0)} {
		if _, why := known.hostWithInfo(1, hostInfo{game: gameNightbreak, flags: hostFlagPublic, playersMax: pm, hasMetadata: true},
			[secretSize]byte{}, s11Endpoint(1), endpoint{}, now); why != failBadRequest {
			t.Fatalf("invalid players/max %#x returned %d", pm, why)
		}
	}
	if _, why := known.hostWithInfo(2, hostInfo{game: 9, playersMax: packPlayersMax(1, 2), hasMetadata: true},
		[secretSize]byte{}, s11Endpoint(2), endpoint{}, now); why != failBadRequest {
		t.Fatalf("unknown game returned %d", why)
	}
	// An empty public name gets a stable fallback and trims trailing spaces.
	room := s11HostRoom(t, known, 3, gameNightbreak, "", hostFlagPublic, 1, 2, now)
	if got := s11NameText(room.name); got != "Room "+room.code {
		t.Fatalf("empty name fallback = %q", got)
	}
	spaced := s11HostRoom(t, known, 4, gameNightbreak, "  hi  ", hostFlagPublic, 1, 2, now)
	if got := s11NameText(spaced.name); got != "hi" {
		t.Fatalf("trimmed name = %q", got)
	}
}

func TestStep11ListPagingGenerationAndFilters(t *testing.T) {
	known := s11Rooms()
	now := s11Time(0)
	rooms := make([]*room, 0, 5)
	// One full and one non-accepting room must still appear; only full/non-accepting are omitted
	// from search, not from the list.
	specs := []struct {
		name    string
		flags   byte
		players uint8
		max     uint8
		ping    uint16
	}{
		{"alpha", hostFlagPublic | hostFlagAccepting, 1, 2, 20},
		{"bravo", hostFlagPublic | hostFlagAccepting, 2, 2, 10},
		{"charlie", hostFlagPublic, 1, 2, 30},
		{"delta", hostFlagPublic | hostFlagAccepting, 1, 2, 40},
		{"echo", hostFlagPublic | hostFlagAccepting, 1, 2, 50},
	}
	for i, spec := range specs {
		room := s11HostRoom(t, known, uint32(100+i), gameNightbreak, spec.name, spec.flags, spec.players, spec.max, now)
		s11SetRules(t, known, room, 42, spec.ping, now)
		rooms = append(rooms, room)
	}
	// Extra rooms that must not appear: private, other rules, other game, and no rules.
	private := s11HostRoom(t, known, 200, gameNightbreak, "private", hostFlagAccepting, 1, 2, now)
	s11SetRules(t, known, private, 42, 1, now)
	otherRules := s11HostRoom(t, known, 201, gameNightbreak, "other rules", hostFlagPublic|hostFlagAccepting, 1, 2, now)
	s11SetRules(t, known, otherRules, 43, 1, now)
	otherGame := s11HostRoom(t, known, 202, gameDaybreak, "other game", hostFlagPublic|hostFlagAccepting, 1, 2, now)
	s11SetRules(t, known, otherGame, 42, 1, now)
	s11HostRoom(t, known, 203, gameNightbreak, "no rules", hostFlagPublic|hostFlagAccepting, 1, 2, now)

	page0, why := known.listPage(gameNightbreak, 42, 0, 0, now)
	if why != 0 || page0.pages != 3 || page0.count != 2 || len(page0.entries) != 2 {
		t.Fatalf("page0 = %+v failure=%d", page0, why)
	}
	if page0.entries[0].code > page0.entries[1].code {
		t.Fatalf("page0 is not sorted by code: %+v", page0.entries)
	}
	seen := map[string]listEntry{}
	all := []listEntry{}
	for p := byte(0); p < page0.pages; p++ {
		page, why := known.listPage(gameNightbreak, 42, page0.generation, p, now)
		if why != 0 {
			t.Fatalf("page %d failed: %d", p, why)
		}
		for _, entry := range page.entries {
			seen[entry.code] = entry
			all = append(all, entry)
		}
	}
	if len(all) != len(rooms) {
		t.Fatalf("got %d listed rooms, want %d: %+v", len(all), len(rooms), all)
	}
	for _, room := range rooms {
		entry, ok := seen[room.code]
		if !ok {
			t.Fatalf("room %s missing from pages", room.code)
		}
		index := int(room.clientID - 100)
		want := specs[index]
		if s11NameText(entry.name) != want.name || entry.playersMax != packPlayersMax(want.players, want.max) ||
			entry.ping != want.ping {
			t.Fatalf("entry %s wrong: %+v", room.code, entry)
		}
		if (entry.flags&listEntryFlagAccepting != 0) != (want.flags&hostFlagAccepting != 0) {
			t.Fatalf("entry %s accepting flag wrong: %+v", room.code, entry)
		}
		if entry.flags&(listEntryFlagRulesKnown|listEntryFlagRulesMatch) != listEntryFlagRulesKnown|listEntryFlagRulesMatch {
			t.Fatalf("entry %s rules flags wrong: %+v", room.code, entry)
		}
	}
	if len(seen) != 5 {
		t.Fatalf("extra room appeared in list: %+v", seen)
	}
	if listedOrder := []string{all[0].code, all[1].code, all[2].code, all[3].code, all[4].code}; !(listedOrder[0] < listedOrder[1] && listedOrder[1] < listedOrder[2] && listedOrder[2] < listedOrder[3] && listedOrder[3] < listedOrder[4]) {
		t.Fatalf("pages are not in code order: %v", listedOrder)
	}

	// Wrong generation and page beyond the end make the client start over.
	if _, why := known.listPage(gameNightbreak, 42, page0.generation+1, 1, now); why != failStaleList {
		t.Fatalf("wrong generation returned %d", why)
	}
	if _, why := known.listPage(gameNightbreak, 42, page0.generation, page0.pages, now); why != failStaleList {
		t.Fatalf("page beyond end returned %d", why)
	}

	// A ping-only change must not invalidate every page.
	beforePing := page0.generation
	s11SetRules(t, known, rooms[0], 42, 99, now.Add(time.Second))
	afterPing, _ := known.listPage(gameNightbreak, 42, 0, 0, now.Add(time.Second))
	if afterPing.generation != beforePing {
		t.Fatalf("ping-only change bumped generation %d -> %d", beforePing, afterPing.generation)
	}
	// A real content change must invalidate pages.
	renewed, why := known.hostWithInfo(100, s11HostInfo(gameNightbreak, "renamed", hostFlagPublic|hostFlagAccepting, 1, 2),
		rooms[0].secret, s11Endpoint(100), endpoint{}, now.Add(2*time.Second))
	if why != 0 || renewed == nil {
		t.Fatalf("host renewal failed: %d", why)
	}
	afterRename, _ := known.listPage(gameNightbreak, 42, 0, 0, now.Add(2*time.Second))
	if afterRename.generation == beforePing {
		t.Fatalf("name change did not bump list generation")
	}
	if _, why := known.listPage(gameNightbreak, 42, beforePing, 1, now.Add(2*time.Second)); why != failStaleList {
		t.Fatalf("old generation page was not rejected: %d", why)
	}
}

func TestStep11ListTruncatesAt32(t *testing.T) {
	known := s11Rooms()
	now := s11Time(0)
	for i := 0; i < maxListedRooms+1; i++ {
		room := s11HostRoom(t, known, uint32(1000+i), gameNightbreak, "room", hostFlagPublic|hostFlagAccepting, 1, 2, now)
		s11SetRules(t, known, room, 77, uint16(i), now)
	}
	page0, why := known.listPage(gameNightbreak, 77, 0, 0, now)
	if why != 0 || page0.pages != maxListedRooms/listPageEntries || page0.flags&listFlagTruncated == 0 {
		t.Fatalf("truncated page0 = %+v failure=%d", page0, why)
	}
	last, why := known.listPage(gameNightbreak, 77, page0.generation, page0.pages-1, now)
	if why != 0 || last.count != listPageEntries { // 32 rooms fill 16 pages exactly
		t.Fatalf("last page = %+v failure=%d", last, why)
	}
	_ = last
}

func TestStep11RulesAuthAndGeneration(t *testing.T) {
	known := s11Rooms()
	now := s11Time(0)
	room := s11HostRoom(t, known, 300, gameNightbreak, "rules", hostFlagPublic|hostFlagAccepting, 1, 2, now)
	if why := known.updateRules(gameNightbreak, 300, [secretSize]byte{1}, 5, 10, now); why != failUnauthorized {
		t.Fatalf("wrong rules secret returned %d", why)
	}
	page, _ := known.listPage(gameNightbreak, 5, 0, 0, now)
	if len(page.entries) != 0 {
		t.Fatalf("unauthorized rules changed the list: %+v", page)
	}
	if why := known.updateRules(gameDaybreak, 300, room.secret, 5, 10, now); why != failNoRoom {
		t.Fatalf("wrong-game rules returned %d", why)
	}
	if why := known.updateRules(gameNightbreak, 300, room.secret, 5, 10, now); why != 0 {
		t.Fatalf("legitimate rules returned %d", why)
	}
	page, _ = known.listPage(gameNightbreak, 5, 0, 0, now)
	if len(page.entries) != 1 || page.entries[0].ping != 10 {
		t.Fatalf("rules did not publish ping: %+v", page)
	}
	before := page.generation
	if why := known.updateRules(gameNightbreak, 300, room.secret, 5, 33, now); why != 0 {
		t.Fatalf("ping update returned %d", why)
	}
	page, _ = known.listPage(gameNightbreak, 5, 0, 0, now)
	if page.generation != before || page.entries[0].ping != 33 {
		t.Fatalf("ping update changed generation or failed to update ping: %+v", page)
	}
	if why := known.updateRules(gameNightbreak, 300, room.secret, 6, 33, now); why != 0 {
		t.Fatalf("rules change returned %d", why)
	}
	page, _ = known.listPage(gameNightbreak, 5, 0, 0, now)
	if page.generation == before || len(page.entries) != 0 {
		t.Fatalf("rules change did not invalidate old list: %+v", page)
	}
}

func TestStep11AnswerSizes(t *testing.T) {
	entries := []listEntry{{code: "ABCD", name: s11Name("room"), ping: 12}, {code: "EFGH", ping: hostPingUnknown}}
	answers := []struct {
		name   string
		packet []byte
		want   int
	}{
		{"list", answerList(3, 0, 2, 2, listFlagTruncated, entries), 48},
		{"search", answerSearch(searchActionJoin, 2, 12, "ABCD"), 10},
		{"rules", answerRulesAck(), 2},
		{"relay", answerRelay(relayStateReady, [relayTokenSize]byte{1}), 19},
		{"error", answerError(failStaleList), 3},
	}
	for _, test := range answers {
		if len(test.packet) != test.want || len(test.packet) > requestSize {
			t.Fatalf("%s answer has %d bytes, want %d and <=48", test.name, len(test.packet), test.want)
		}
	}
}

func TestStep11Budgets(t *testing.T) {
	known := s11Rooms()
	now := s11Time(0)
	ip := [4]byte{127, 0, 0, 1}
	for i := 0; i < listRequestsPerMinute; i++ {
		if !known.allowList(ip, now) {
			t.Fatalf("list budget refused request %d", i+1)
		}
	}
	if known.allowList(ip, now) {
		t.Fatal("list budget did not run out")
	}
	if !known.allowList(ip, now.Add(time.Minute)) {
		t.Fatal("list budget did not refill")
	}
	searchNow := now.Add(2 * time.Minute)
	for i := 0; i < searchRequestsPerMinute; i++ {
		if !known.allowSearch(ip, searchNow) {
			t.Fatalf("search budget refused request %d", i+1)
		}
	}
	if known.allowSearch(ip, searchNow) {
		t.Fatal("search budget did not run out")
	}
	if !known.allowSearch(ip, searchNow.Add(time.Minute)) {
		t.Fatal("search budget did not refill")
	}
	relayNow := now.Add(4 * time.Minute)
	for i := 0; i < relayBindsPerMinute; i++ {
		if !known.allowRelayBind(ip, relayNow) {
			t.Fatalf("relay bind budget refused request %d", i+1)
		}
	}
	if known.allowRelayBind(ip, relayNow) {
		t.Fatal("relay bind budget did not run out")
	}
	if !known.allowRelayBind(ip, relayNow.Add(time.Minute)) {
		t.Fatal("relay bind budget did not refill")
	}
}

func TestStep11SearchQueueAndGrace(t *testing.T) {
	t.Run("count_create_join", func(t *testing.T) {
		known := s11Rooms()
		base := s11Time(0)
		action, count, ping, code, why := known.search(gameNightbreak, 42, 1, base)
		if why != 0 || action != searchActionWait || count != 1 || code != "" || ping != hostPingUnknown {
			t.Fatalf("first search = action %d count %d code %q ping %d failure %d", action, count, code, ping, why)
		}
		action, count, _, _, _ = known.search(gameNightbreak, 42, 1, base.Add(2*time.Second))
		if action != searchActionWait || count != 1 {
			t.Fatalf("creator before grace = action %d count %d", action, count)
		}
		action, count, _, _, _ = known.search(gameNightbreak, 42, 2, base.Add(2*time.Second))
		if action != searchActionWait || count != 2 {
			t.Fatalf("second searcher = action %d count %d", action, count)
		}
		action, count, _, _, _ = known.search(gameNightbreak, 42, 1, base.Add(2*time.Second+100*time.Millisecond))
		if action != searchActionCreate || count != 2 {
			t.Fatalf("creator after second searcher = action %d count %d", action, count)
		}
		room := s11HostRoom(t, known, 1, gameNightbreak, "search room", hostFlagPublic|hostFlagAccepting, 1, 2,
			base.Add(2*time.Second+200*time.Millisecond))
		action, count, _, _, _ = known.search(gameNightbreak, 42, 2, base.Add(2*time.Second+250*time.Millisecond))
		if action != searchActionWait || count != 2 {
			t.Fatalf("waiter before creator rules = action %d count %d", action, count)
		}
		// The creator's own poll must not make a second room while its rules are pending.
		action, _, _, _, _ = known.search(gameNightbreak, 42, 1, base.Add(2*time.Second+300*time.Millisecond))
		if action != searchActionWait {
			t.Fatalf("pending creator got action %d, want wait", action)
		}
		s11SetRules(t, known, room, 42, 17, base.Add(2*time.Second+400*time.Millisecond))
		action, count, ping, code, why = known.search(gameNightbreak, 42, 2, base.Add(2*time.Second+500*time.Millisecond))
		if why != 0 || action != searchActionJoin || count != 0 || code != room.code || ping != 17 {
			t.Fatalf("waiter after room is ready = action %d count %d code %q ping %d failure %d", action, count, code, ping, why)
		}
		// The room is now optimistically full; its host does not create another one.
		action, count, _, _, _ = known.search(gameNightbreak, 42, 1, base.Add(2*time.Second+600*time.Millisecond))
		if action != searchActionWait || count != 0 {
			t.Fatalf("host search after join = action %d count %d", action, count)
		}
	})

	t.Run("creator_grace_alone", func(t *testing.T) {
		known := s11Rooms()
		base := s11Time(0)
		if action, count, _, _, _ := known.search(gameNightbreak, 43, 1, base); action != searchActionWait || count != 1 {
			t.Fatalf("first search = action %d count %d", action, count)
		}
		if action, count, _, _, _ := known.search(gameNightbreak, 43, 1, base.Add(2*time.Second+900*time.Millisecond)); action != searchActionWait || count != 1 {
			t.Fatalf("search just before grace = action %d count %d", action, count)
		}
		if action, count, _, _, _ := known.search(gameNightbreak, 43, 1, base.Add(3*time.Second)); action != searchActionCreate || count != 1 {
			t.Fatalf("search at grace = action %d count %d", action, count)
		}
	})

	t.Run("expired_creator_promotes_waiter", func(t *testing.T) {
		known := s11Rooms()
		base := s11Time(0)
		if action, count, _, _, _ := known.search(gameNightbreak, 44, 1, base); action != searchActionWait || count != 1 {
			t.Fatalf("creator = action %d count %d", action, count)
		}
		if action, count, _, _, _ := known.search(gameNightbreak, 44, 2, base.Add(500*time.Millisecond)); action != searchActionWait || count != 2 {
			t.Fatalf("waiter = action %d count %d", action, count)
		}
		if action, count, _, _, _ := known.search(gameNightbreak, 44, 2, base.Add(4*time.Second+900*time.Millisecond)); action != searchActionWait || count != 2 {
			t.Fatalf("waiter keepalive = action %d count %d", action, count)
		}
		action, count, _, _, _ := known.search(gameNightbreak, 44, 2, base.Add(5*time.Second+100*time.Millisecond))
		if action != searchActionCreate || count != 1 {
			t.Fatalf("promoted waiter = action %d count %d", action, count)
		}
	})

	t.Run("lowest_ping_and_filters", func(t *testing.T) {
		known := s11Rooms()
		now := s11Time(0)
		slow := s11HostRoom(t, known, 100, gameNightbreak, "slow", hostFlagPublic|hostFlagAccepting, 1, 2, now)
		fast := s11HostRoom(t, known, 101, gameNightbreak, "fast", hostFlagPublic|hostFlagAccepting, 1, 2, now)
		full := s11HostRoom(t, known, 102, gameNightbreak, "full", hostFlagPublic|hostFlagAccepting, 2, 2, now)
		closed := s11HostRoom(t, known, 103, gameNightbreak, "closed", hostFlagPublic, 1, 2, now)
		otherRules := s11HostRoom(t, known, 104, gameNightbreak, "other rules", hostFlagPublic|hostFlagAccepting, 1, 2, now)
		otherGame := s11HostRoom(t, known, 105, gameDaybreak, "other game", hostFlagPublic|hostFlagAccepting, 1, 2, now)
		unknownPing := s11HostRoom(t, known, 106, gameNightbreak, "unknown ping", hostFlagPublic|hostFlagAccepting, 1, 2, now)
		s11SetRules(t, known, slow, 55, 50, now)
		s11SetRules(t, known, fast, 55, 10, now)
		s11SetRules(t, known, full, 55, 1, now)
		s11SetRules(t, known, closed, 55, 2, now)
		s11SetRules(t, known, otherRules, 56, 3, now)
		s11SetRules(t, known, otherGame, 55, 4, now)
		s11SetRules(t, known, unknownPing, 55, hostPingUnknown, now)
		action, _, ping, code, why := known.search(gameNightbreak, 55, 500, now)
		if why != 0 || action != searchActionJoin || code != fast.code || ping != 10 {
			t.Fatalf("search picked action %d code %q ping %d failure %d, want fast %s", action, code, ping, why, fast.code)
		}
		// A full room is skipped even with the best ping.
		fastFull, why := known.hostWithInfo(101, s11HostInfo(gameNightbreak, "fast", hostFlagPublic|hostFlagAccepting, 2, 2),
			fast.secret, s11Endpoint(101), endpoint{}, now.Add(time.Second))
		if why != 0 || fastFull == nil {
			t.Fatalf("make fast full: %d", why)
		}
		action, _, ping, code, why = known.search(gameNightbreak, 55, 501, now.Add(time.Second))
		if why != 0 || action != searchActionJoin || code != slow.code || ping != 50 {
			t.Fatalf("search with fast full = action %d code %q ping %d failure %d", action, code, ping, why)
		}
		// The slow room is closed; the remaining open room has unknown ping and is still usable.
		slowClosed, why := known.hostWithInfo(100, s11HostInfo(gameNightbreak, "slow", hostFlagPublic, 1, 2),
			slow.secret, s11Endpoint(100), endpoint{}, now.Add(2*time.Second))
		if why != 0 || slowClosed == nil {
			t.Fatalf("close slow: %d", why)
		}
		action, _, ping, code, why = known.search(gameNightbreak, 55, 502, now.Add(2*time.Second))
		if why != 0 || action != searchActionJoin || code != unknownPing.code || ping != hostPingUnknown {
			t.Fatalf("unknown-ping fallback = action %d code %q ping %d failure %d", action, code, ping, why)
		}
		unknownClosed, why := known.hostWithInfo(106, s11HostInfo(gameNightbreak, "unknown ping", hostFlagPublic, 1, 2),
			unknownPing.secret, s11Endpoint(106), endpoint{}, now.Add(2*time.Second))
		if why != 0 || unknownClosed == nil {
			t.Fatalf("close unknown ping: %d", why)
		}
		action, count, _, _, why := known.search(gameNightbreak, 55, 503, now.Add(2*time.Second))
		if why != 0 || action != searchActionWait || count != 1 {
			t.Fatalf("search with no open room = action %d count %d failure %d", action, count, why)
		}
		_ = full
		_ = closed
		_ = otherRules
		_ = otherGame
	})
}

func TestStep11RelayBindForwardAndLimits(t *testing.T) {
	known := s11Rooms()
	base := s11Time(0)
	hostID, guestID := uint32(10), uint32(20)
	room, why := known.hostWithInfo(hostID, s11HostInfo(gameNightbreak, "relay room", hostFlagPublic|hostFlagAccepting, 1, 2),
		[secretSize]byte{}, s11Endpoint(1000), s11Endpoint(1001), base)
	if why != 0 || room == nil {
		t.Fatalf("host: %d", why)
	}
	if _, why := known.join(room.code, gameNightbreak, guestID, base); why != 0 {
		t.Fatalf("join guest: %d", why)
	}
	hostEP, guestEP := s11Endpoint(1000), s11Endpoint(2000)
	zero := [secretSize]byte{}

	// Authorization and unsupported rooms must not create a relay session.
	if _, _, why := known.relayBind(room.code, gameNightbreak, hostID, relayBindRoleHost, [secretSize]byte{9}, hostEP, base); why != failUnauthorized {
		t.Fatalf("wrong host secret returned %d", why)
	}
	if _, _, why := known.relayBind(room.code, gameNightbreak, 999, relayBindRoleGuest, zero, guestEP, base); why != failUnauthorized {
		t.Fatalf("unjoined guest returned %d", why)
	}
	if len(known.relays) != 0 {
		t.Fatalf("failed relay binds created sessions: %d", len(known.relays))
	}
	game0, why := known.hostWithInfo(50, s11HostInfo(gameDaybreak, "daybreak", hostFlagPublic|hostFlagAccepting, 1, 2),
		[secretSize]byte{}, s11Endpoint(1500), endpoint{}, base)
	if why != 0 {
		t.Fatalf("game0 host: %d", why)
	}
	if _, _, why := known.relayBind(game0.code, gameDaybreak, 50, relayBindRoleHost, game0.secret, s11Endpoint(1500), base); why != failRelayUnavailable {
		t.Fatalf("game0 relay returned %d", why)
	}
	legacy, why := known.host(60, [secretSize]byte{}, s11Endpoint(1600), endpoint{}, base)
	if why != 0 {
		t.Fatalf("legacy host: %d", why)
	}
	if _, _, why := known.relayBind(legacy.code, gameDaybreak, 60, relayBindRoleHost, legacy.secret, s11Endpoint(1600), base); why != failRelayUnavailable {
		t.Fatalf("legacy relay returned %d", why)
	}

	state, token, why := known.relayBind(room.code, gameNightbreak, hostID, relayBindRoleHost, room.secret, hostEP, base.Add(time.Second))
	if why != 0 || state != relayStateWaiting || token == ([relayTokenSize]byte{}) {
		t.Fatalf("host relay bind = state %d token %x failure %d", state, token, why)
	}
	state, guestToken, why := known.relayBind(room.code, gameNightbreak, guestID, relayBindRoleGuest, zero, guestEP, base.Add(time.Second))
	if why != 0 || state != relayStateReady || guestToken != token {
		t.Fatalf("guest relay bind = state %d token %x failure %d (host token %x)", state, guestToken, why, token)
	}

	payload := []byte{1, 2, 3, 4, 5}
	hostPacket := relayEnvelope(relaySideHost, token, payload)
	parsed := s11ParseRelay(t, hostPacket)
	dst, ok := known.forwardRelay(parsed, hostEP, base.Add(time.Second))
	if !ok || dst != guestEP {
		t.Fatalf("host->guest forward = %v ok=%v", dst, ok)
	}
	guestPacket := relayEnvelope(relaySideGuest, token, payload)
	parsed = s11ParseRelay(t, guestPacket)
	dst, ok = known.forwardRelay(parsed, guestEP, base.Add(time.Second))
	if !ok || dst != hostEP {
		t.Fatalf("guest->host forward = %v ok=%v", dst, ok)
	}

	// Wrong token, wrong side/source, malformed envelopes and oversized datagrams all fail.
	badToken := relayEnvelope(relaySideHost, [relayTokenSize]byte{7}, payload)
	if p := s11ParseRelay(t, badToken); func() bool { _, ok := known.forwardRelay(p, hostEP, base.Add(time.Second)); return ok }() {
		t.Fatal("unknown token was forwarded")
	}
	if p := s11ParseRelay(t, relayEnvelope(relaySideGuest, token, payload)); func() bool { _, ok := known.forwardRelay(p, hostEP, base.Add(time.Second)); return ok }() {
		t.Fatal("wrong side/source was forwarded")
	}
	oversize := make([]byte, relayMaxDatagram+1)
	copy(oversize, relayEnvelope(relaySideHost, token, make([]byte, relayMaxDatagram-relayHeaderSize+1)))
	if _, ok := parseRelayPacket(oversize); ok {
		t.Fatal("oversized relay packet parsed")
	}
	if _, ok := parseRelayPacket(hostPacket[:relayHeaderSize]); ok {
		t.Fatal("empty relay payload parsed")
	}

	// Re-binding updates endpoints while keeping the token.
	newHostEP := s11Endpoint(1002)
	state, againToken, why := known.relayBind(room.code, gameNightbreak, hostID, relayBindRoleHost, room.secret, newHostEP, base.Add(2*time.Second))
	if why != 0 || state != relayStateReady || againToken != token {
		t.Fatalf("host rebind = state %d token %x failure %d", state, againToken, why)
	}
	if _, ok := known.forwardRelay(s11ParseRelay(t, hostPacket), hostEP, base.Add(2*time.Second)); ok {
		t.Fatal("old host endpoint still forwarded")
	}
	if dst, ok := known.forwardRelay(s11ParseRelay(t, hostPacket), newHostEP, base.Add(2*time.Second)); !ok || dst != guestEP {
		t.Fatalf("new host endpoint forward = %v ok=%v", dst, ok)
	}
	// A later joiner is recorded, but cannot take the relay guest slot from the earliest joiner.
	newGuestID, newGuestEP := uint32(21), s11Endpoint(2001)
	if _, why := known.join(room.code, gameNightbreak, newGuestID, base.Add(2*time.Second)); why != 0 {
		t.Fatalf("second guest join: %d", why)
	}
	if _, _, why := known.relayBind(room.code, gameNightbreak, newGuestID, relayBindRoleGuest, zero, newGuestEP, base.Add(2*time.Second)); why != failUnauthorized {
		t.Fatalf("later joiner relay bind returned %d, want unauthorized", why)
	}
	// The earliest joiner may still rebind the guest endpoint without changing the token.
	state, guestToken, why = known.relayBind(room.code, gameNightbreak, guestID, relayBindRoleGuest, zero, newGuestEP, base.Add(2*time.Second))
	if why != 0 || state != relayStateReady || guestToken != token {
		t.Fatalf("guest rebind = state %d token %x failure %d", state, guestToken, why)
	}
	if _, ok := known.forwardRelay(s11ParseRelay(t, guestPacket), guestEP, base.Add(2*time.Second)); ok {
		t.Fatal("old guest endpoint still forwarded")
	}
	if dst, ok := known.forwardRelay(s11ParseRelay(t, guestPacket), newGuestEP, base.Add(2*time.Second)); !ok || dst != newHostEP {
		t.Fatalf("new guest endpoint forward = %v ok=%v", dst, ok)
	}

	// Packet window: 300 per second per side, then refill.
	rateStart := base.Add(10 * time.Second)
	for i := 0; i < relayPacketsPerSecond; i++ {
		if _, ok := known.forwardRelay(s11ParseRelay(t, hostPacket), newHostEP, rateStart); !ok {
			t.Fatalf("host packet %d of rate budget dropped", i+1)
		}
	}
	if _, ok := known.forwardRelay(s11ParseRelay(t, hostPacket), newHostEP, rateStart); ok {
		t.Fatal("packet rate budget did not drop the 301st packet")
	}
	if _, ok := known.forwardRelay(s11ParseRelay(t, hostPacket), newHostEP, rateStart.Add(time.Second)); !ok {
		t.Fatal("packet rate window did not refill")
	}
	// Byte window: a maximum-size payload only fits a bounded number per second.
	byteStart := base.Add(20 * time.Second)
	large := relayEnvelope(relaySideHost, token, bytes.Repeat([]byte{9}, relayMaxDatagram-relayHeaderSize))
	largeParsed := s11ParseRelay(t, large)
	allowed := 0
	for {
		if _, ok := known.forwardRelay(largeParsed, newHostEP, byteStart); !ok {
			break
		}
		allowed++
		if allowed > 1000 {
			t.Fatal("byte limit never triggered")
		}
	}
	if allowed == 0 || allowed >= relayPacketsPerSecond {
		t.Fatalf("byte limit allowed %d max-size packets", allowed)
	}
	if _, ok := known.forwardRelay(largeParsed, newHostEP, byteStart.Add(time.Second)); !ok {
		t.Fatal("byte window did not refill")
	}

	// Expiry deletes the token; no reply is ever produced by forwarding.
	known.sweep(base.Add(roomLifetime + time.Minute))
	if _, ok := known.forwardRelay(s11ParseRelay(t, hostPacket), newHostEP, base.Add(roomLifetime+2*time.Minute)); ok {
		t.Fatal("expired room still forwarded relay packets")
	}
}

func TestStep11RelayGuestSlotLockedToEarliest(t *testing.T) {
	known := s11Rooms()
	base := s11Time(0)
	hostID, earliestID, thirdID := uint32(10), uint32(20), uint32(21)
	room, why := known.hostWithInfo(hostID, s11HostInfo(gameNightbreak, "locked room", hostFlagPublic|hostFlagAccepting, 1, 2),
		[secretSize]byte{}, s11Endpoint(1000), s11Endpoint(1001), base)
	if why != 0 || room == nil {
		t.Fatalf("host: %d", why)
	}
	if _, why := known.join(room.code, gameNightbreak, earliestID, base); why != 0 {
		t.Fatalf("earliest join: %d", why)
	}
	if _, why := known.join(room.code, gameNightbreak, thirdID, base.Add(time.Second)); why != 0 {
		t.Fatalf("third join: %d", why)
	}
	hostEP, earliestEP, thirdEP := s11Endpoint(1000), s11Endpoint(2000), s11Endpoint(2001)
	zero := [secretSize]byte{}

	// A later recorded joiner cannot create the relay slot before the earliest joiner arrives.
	if _, _, why := known.relayBind(room.code, gameNightbreak, thirdID, relayBindRoleGuest, zero, thirdEP, base.Add(time.Second)); why != failUnauthorized {
		t.Fatalf("third joiner before earliest bind returned %d, want unauthorized", why)
	}
	if len(known.relays) != 0 {
		t.Fatalf("failed third-joiner bind created %d relay sessions", len(known.relays))
	}

	state, token, why := known.relayBind(room.code, gameNightbreak, earliestID, relayBindRoleGuest, zero, earliestEP, base.Add(time.Second))
	if why != 0 || state != relayStateWaiting || token == ([relayTokenSize]byte{}) {
		t.Fatalf("earliest bind = state %d token %x failure %d", state, token, why)
	}
	// The later joiner cannot steal an already bound slot.
	if _, _, why := known.relayBind(room.code, gameNightbreak, thirdID, relayBindRoleGuest, zero, thirdEP, base.Add(time.Second)); why != failUnauthorized {
		t.Fatalf("third joiner steal returned %d, want unauthorized", why)
	}
	// Host still binds and sees the ready state.
	state, hostToken, why := known.relayBind(room.code, gameNightbreak, hostID, relayBindRoleHost, room.secret, hostEP, base.Add(time.Second))
	if why != 0 || state != relayStateReady || hostToken != token {
		t.Fatalf("host bind = state %d token %x failure %d", state, hostToken, why)
	}
	if _, _, why := known.relayBind(room.code, gameNightbreak, thirdID, relayBindRoleGuest, zero, thirdEP, base.Add(time.Second)); why != failUnauthorized {
		t.Fatalf("third joiner after host bind returned %d, want unauthorized", why)
	}
	// The earliest joiner can rebind the guest endpoint.
	newEarliestEP := s11Endpoint(2002)
	state, guestToken, why := known.relayBind(room.code, gameNightbreak, earliestID, relayBindRoleGuest, zero, newEarliestEP, base.Add(time.Second))
	if why != 0 || state != relayStateReady || guestToken != token {
		t.Fatalf("earliest rebind = state %d token %x failure %d", state, guestToken, why)
	}
	payload := []byte{9, 8, 7}
	guestPacket := relayEnvelope(relaySideGuest, token, payload)
	if _, ok := known.forwardRelay(s11ParseRelay(t, guestPacket), earliestEP, base.Add(time.Second)); ok {
		t.Fatal("old earliest endpoint still forwarded")
	}
	if dst, ok := known.forwardRelay(s11ParseRelay(t, guestPacket), newEarliestEP, base.Add(time.Second)); !ok || dst != hostEP {
		t.Fatalf("new earliest endpoint forward = %v ok=%v", dst, ok)
	}
	// The host's own rebind still works after the guest slot has been locked.
	newHostEP := s11Endpoint(1002)
	state, againHostToken, why := known.relayBind(room.code, gameNightbreak, hostID, relayBindRoleHost, room.secret, newHostEP, base.Add(time.Second))
	if why != 0 || state != relayStateReady || againHostToken != token {
		t.Fatalf("host rebind = state %d token %x failure %d", state, againHostToken, why)
	}
}

func TestStep11RelayGuestFirstAndNetworkForwarding(t *testing.T) {
	server := startServer(t)
	host := client(t, server)
	guest := client(t, server)
	hostPrivate := endpoint{192, 168, 0, 10, 0, 1}
	guestPrivate := endpoint{192, 168, 0, 11, 0, 1}
	hosted := exchange(t, host, s11HostRequest(gameNightbreak, protocolVersion, 10, [secretSize]byte{},
		"relay room", hostFlagPublic|hostFlagAccepting, packPlayersMax(1, 2), hostPrivate))
	if hosted[1] != kindHosted {
		t.Fatalf("host answer: %v", hosted)
	}
	code := string(hosted[2:6])
	var secret [secretSize]byte
	copy(secret[:], hosted[12:])

	if ack := exchange(t, host, s11RulesRequest(gameNightbreak, 10, secret, 88, 21)); len(ack) != 2 || ack[1] != kindRulesAck {
		t.Fatalf("rules ack: %v", ack)
	}
	if roomAnswer := exchange(t, guest, s11JoinRequest(gameNightbreak, protocolVersion, 20, guestPrivate, code)); roomAnswer[1] != kindRoom {
		t.Fatalf("guest room answer: %v", roomAnswer)
	}
	if notice := exchange(t, host, nil); notice[1] != kindJoiner {
		t.Fatalf("host join notice: %v", notice)
	}
	// The guest binds first; state is waiting until the host binds.
	guestBind := exchange(t, guest, s11RelayBindRequest(gameNightbreak, 20, code, relayBindRoleGuest, [secretSize]byte{}))
	guestState, guestToken := s11RelayAnswer(t, guestBind)
	if guestState != relayStateWaiting {
		t.Fatalf("guest-first state = %d, want waiting", guestState)
	}
	hostBind := exchange(t, host, s11RelayBindRequest(gameNightbreak, 10, code, relayBindRoleHost, secret))
	hostState, hostToken := s11RelayAnswer(t, hostBind)
	if hostState != relayStateReady || hostToken != guestToken {
		t.Fatalf("host bind = state %d token %x, guest token %x", hostState, hostToken, guestToken)
	}

	payload := []byte{'G', 1, 2, 3, 4}
	fromHost := relayEnvelope(relaySideHost, hostToken, payload)
	if _, err := host.Write(fromHost); err != nil {
		t.Fatal(err)
	}
	got := s11Read(t, guest)
	if !bytes.Equal(got, fromHost) {
		t.Fatalf("guest received %x, want %x", got, fromHost)
	}
	fromGuest := relayEnvelope(relaySideGuest, guestToken, payload)
	if _, err := guest.Write(fromGuest); err != nil {
		t.Fatal(err)
	}
	got = s11Read(t, host)
	if !bytes.Equal(got, fromGuest) {
		t.Fatalf("host received %x, want %x", got, fromGuest)
	}
	// A bad token is dropped without an answer to either side.
	bad := relayEnvelope(relaySideHost, [relayTokenSize]byte{7}, payload)
	if _, err := host.Write(bad); err != nil {
		t.Fatal(err)
	}
	guest.SetReadDeadline(time.Now().Add(100 * time.Millisecond))
	var scratch [64]byte
	if _, err := guest.Read(scratch[:]); err == nil {
		t.Fatal("server answered an invalid relay token")
	}
}

func TestStep11NetworkListAndSearch(t *testing.T) {
	server := startServer(t)
	host := client(t, server)
	viewer := client(t, server)
	searcher := client(t, server)
	hostPrivate := endpoint{192, 168, 0, 10, 0, 1}
	hosted := exchange(t, host, s11HostRequest(gameNightbreak, protocolVersion, 10, [secretSize]byte{},
		"Mion", hostFlagPublic|hostFlagAccepting, packPlayersMax(1, 2), hostPrivate))
	if hosted[1] != kindHosted {
		t.Fatalf("host answer: %v", hosted)
	}
	code := string(hosted[2:6])
	var secret [secretSize]byte
	copy(secret[:], hosted[12:])
	if ack := exchange(t, host, s11RulesRequest(gameNightbreak, 10, secret, 91, 23)); len(ack) != 2 || ack[1] != kindRulesAck {
		t.Fatalf("rules ack: %v", ack)
	}

	answer := exchange(t, viewer, s11ListRequest(gameNightbreak, 91, 0, 0))
	if len(answer) != requestSize || answer[0] != answerPrefix || answer[1] != kindListAnswer ||
		answer[4] != 0 || answer[5] != 1 || answer[6] != 1 {
		t.Fatalf("list answer: %v", answer)
	}
	if string(answer[8:12]) != code || string(answer[12:17]) != "Mion\x00" ||
		answer[24] != packPlayersMax(1, 2) || answer[25] != byte(listEntryFlagRulesKnown|listEntryFlagRulesMatch|listEntryFlagAccepting) ||
		binary.LittleEndian.Uint16(answer[26:]) != 23 {
		t.Fatalf("list entry layout: %v", answer[8:28])
	}
	if other := exchange(t, viewer, s11ListRequest(gameNightbreak, 92, 0, 0)); len(other) != requestSize || other[5] != 0 || other[6] != 0 {
		t.Fatalf("other-rules list answer: %v", other)
	}
	if other := exchange(t, viewer, s11ListRequest(gameDaybreak, 91, 0, 0)); len(other) != requestSize || other[5] != 0 {
		t.Fatalf("other-game list answer: %v", other)
	}

	search := exchange(t, searcher, s11SearchRequest(gameNightbreak, 91, 500))
	if len(search) != 10 || search[0] != answerPrefix || search[1] != kindSearchAnswer ||
		search[2] != searchActionJoin || string(search[6:10]) != code ||
		binary.LittleEndian.Uint16(search[4:]) != 23 {
		t.Fatalf("search answer: %v", search)
	}
	// A search for different rules creates its own empty queue rather than joining this room.
	otherSearch := exchange(t, searcher, s11SearchRequest(gameNightbreak, 92, 501))
	if len(otherSearch) != 10 || otherSearch[2] != searchActionWait || otherSearch[3] != 1 {
		t.Fatalf("other-rules search answer: %v", otherSearch)
	}
}

func s11Read(t *testing.T, conn *net.UDPConn) []byte {
	t.Helper()
	buffer := make([]byte, 2048)
	conn.SetReadDeadline(time.Now().Add(2 * time.Second))
	n, err := conn.Read(buffer)
	if err != nil {
		t.Fatalf("read: %v", err)
	}
	return buffer[:n]
}
