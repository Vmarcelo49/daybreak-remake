// Package main — the rendezvous server's wire format. src/net/lobby.cpp is the other side.
//
// Everything is UDP on one port, because the point is to see the address of the socket the game plays
// from. A lost packet costs nothing: clients keep asking until they get an answer.
package main

import "encoding/binary"

const (
	// Version 2 authenticates room renewal with a server-issued secret: the client ID alone is
	// public to every room member, so it cannot prove ownership (issue #126, owner-approved
	// Option B 2026-11-19). Version 1 is the released 1.0.x protocol, kept for joins only.
	protocolVersion = 2
	legacyVersion   = 1
	codeLength      = 4
	// No I, O, 0 or 1, which read alike when shared aloud.
	codeAlphabet = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789"

	// A request is at least as large as any answer, so the server cannot amplify a forged sender.
	requestSize = 48
	addressSize = 6
	// 128 bits, so guessing a renewal secret is infeasible even without the rate limit.
	secretSize = 16
	// The secret rides in the request's padding, so the request stays 48 bytes.
	secretOffset = 21

	// Game identification is additive in the last byte, which was padding in every older request.
	// Older clients leave it zero and are Daybreak. The server never changes the old layouts.
	gameOffset     = 47
	gameDaybreak   = 0
	gameNightbreak = 1

	// Host metadata is carried in the host request without growing it. Bytes 17..20 were unused
	// for hosts (they are the join code for joins), and 37..44 were padding before the game byte.
	hostNameLength       = 12
	hostNameFirstOffset  = 17
	hostNameRestOffset   = 37
	hostFlagsOffset      = 45
	hostPlayersMaxOffset = 46

	hostFlagPublic    = 1 << 0
	hostFlagAccepting = 1 << 1
	hostFlagWatchable = 1 << 2 // its matches may be watched (feeds.go)

	// List requests carry the requester's rules stamp and identify a page and a list generation.
	// Every answer stays within the 48-byte request, so a forged source gains nothing.
	listRequestRulesOffset      = 16
	listRequestGenerationOffset = 11
	listRequestPageOffset       = 13
	listPageEntries             = 2
	listEntrySize               = 20
	listAnswerHeader            = 8
	maxListedRooms              = 32
	listFlagTruncated           = 1 << 0
	listEntryFlagRulesKnown     = 1 << 0
	listEntryFlagRulesMatch     = 1 << 1
	listEntryFlagAccepting      = 1 << 2
	listEntryFlagWatchable      = 1 << 3 // a match is on and can be watched

	// Search requests carry only the key and identity. Its answers are a few bytes and never
	// cause a packet to another peer.
	searchRequestRulesOffset = 11
	searchActionJoin         = 0
	searchActionCreate       = 1
	searchActionWait         = 2

	// Rules/status requests double as host liveness for the host's measured server round trip.
	rulesRequestRulesOffset = 11
	rulesRequestPingOffset  = 19

	// Relay bind requests carry the room code, role and, for the host, the renewal secret.
	relayBindCodeOffset = 17
	relayBindRoleOffset = 37
	relayBindRoleHost   = 0
	relayBindRoleGuest  = 1
	relayStateWaiting   = 0
	relayStateReady     = 1
	relayTokenSize      = 16

	// A relayed game packet uses a distinct envelope on the same UDP port as the rendezvous
	// traffic. The inner packet is opaque and is forwarded unchanged to the other bound side.
	relayVersion     = 1
	relayHeaderSize  = 22 // magic(4) version(1) side(1) token(16)
	relayMaxDatagram = 1400
	relaySideHost    = 0
	relaySideGuest   = 1

	hostPingUnknown uint16 = 0xffff
)

var requestMagic = [4]byte{'D', 'B', 'R', '1'}
var relayMagic = [4]byte{'D', 'B', 'R', 'R'}

const (
	kindHost = 'H'
	kindJoin = 'J'
	// Additive kinds. Older servers reject unknown kinds and never answer them; newer servers
	// still accept the old host and join requests unchanged.
	kindList      = 'L'
	kindSearch    = 'S'
	kindRules     = 'K'
	kindRelayBind = 'T'

	answerPrefix     = 'R'
	kindHosted       = 'h'
	kindRoom         = 'j'
	kindJoiner       = 'n'
	kindError        = 'x'
	kindListAnswer   = 'l'
	kindSearchAnswer = 's'
	kindRulesAck     = 'k'
	kindRelayAnswer  = 't'
)

type failure byte

const (
	failNoRoom       failure = 1
	failVersion      failure = 2
	failTooManyTries failure = 3
	// A host request whose secret does not match the live room's. The room is left untouched.
	failUnauthorized     failure = 4
	failStaleList        failure = 5
	failBadRequest       failure = 6
	failRelayUnavailable failure = 7
)

// endpoint is an IPv4 address and port, as the wire carries them.
type endpoint [addressSize]byte

func makeEndpoint(ip [4]byte, port uint16) endpoint {
	var e endpoint
	copy(e[:4], ip[:])
	binary.BigEndian.PutUint16(e[4:], port)
	return e
}

type request struct {
	kind     byte
	version  uint16
	clientID uint32
	private  endpoint
	code     string
	secret   [secretSize]byte
	game     byte

	// Host metadata, only when the host request's players/max byte is nonzero.
	name       [hostNameLength]byte
	flags      byte
	playersMax byte

	// List/search/rules fields.
	generation uint16
	page       byte
	rules      uint64
	hostPing   uint16

	// Relay bind role.
	role byte
}

// parseRequest refuses anything that is not exactly a request, since these bytes come from strangers.
// Layout: magic(4) kind(1) version(2 LE) clientID(4 LE) private(6) code(4, join only)
// secret(16 bytes, host only, at offsets 21..36) padding(to 48), then additive fields:
// game at offset 47; host name at 17..20 and 37..44; host flags 45; players/max 46.
func parseRequest(packet []byte) (request, bool) {
	var r request
	if len(packet) != requestSize || [4]byte(packet[:4]) != requestMagic {
		return r, false
	}
	r.kind = packet[4]
	switch r.kind {
	case kindHost, kindJoin, kindList, kindSearch, kindRules, kindRelayBind:
	default:
		return r, false
	}
	r.version = binary.LittleEndian.Uint16(packet[5:])
	r.clientID = binary.LittleEndian.Uint32(packet[7:])
	r.game = packet[gameOffset]

	switch r.kind {
	case kindHost:
		copy(r.private[:], packet[11:17])
		copy(r.name[0:4], packet[hostNameFirstOffset:hostNameFirstOffset+4])
		copy(r.name[4:], packet[hostNameRestOffset:hostNameRestOffset+8])
		r.flags = packet[hostFlagsOffset]
		r.playersMax = packet[hostPlayersMaxOffset]
		copy(r.secret[:], packet[secretOffset:secretOffset+secretSize])
	case kindJoin:
		copy(r.private[:], packet[11:17])
		r.code = string(packet[17 : 17+codeLength])
	case kindList:
		r.generation = binary.LittleEndian.Uint16(packet[listRequestGenerationOffset:])
		r.page = packet[listRequestPageOffset]
		r.rules = binary.LittleEndian.Uint64(packet[listRequestRulesOffset:])
	case kindSearch:
		r.rules = binary.LittleEndian.Uint64(packet[searchRequestRulesOffset:])
	case kindRules:
		r.rules = binary.LittleEndian.Uint64(packet[rulesRequestRulesOffset:])
		r.hostPing = binary.LittleEndian.Uint16(packet[rulesRequestPingOffset:])
		copy(r.secret[:], packet[secretOffset:secretOffset+secretSize])
	case kindRelayBind:
		r.code = string(packet[relayBindCodeOffset : relayBindCodeOffset+codeLength])
		copy(r.secret[:], packet[secretOffset:secretOffset+secretSize])
		r.role = packet[relayBindRoleOffset]
	}
	return r, true
}

func validGame(game byte) bool {
	return game == gameDaybreak || game == gameNightbreak
}

// gameMaxPlayers keeps a room's advertised maximum honest for the game that owns it.
func gameMaxPlayers(game byte) uint8 {
	if game == gameNightbreak {
		return 2
	}
	return 4
}

// splitPlayersMax decodes the packed nibble field: high nibble players, low nibble max.
func splitPlayersMax(packed byte) (players, max uint8) {
	return packed >> 4, packed & 0x0f
}

func packPlayersMax(players, max uint8) byte {
	return (players&0x0f)<<4 | (max & 0x0f)
}

// answerHosted tells a host its code, its public endpoint, and the secret it must echo to renew
// the room. The secret goes to the host alone: room and joiner answers never carry it.
func answerHosted(code string, public endpoint, secret [secretSize]byte) []byte {
	out := []byte{answerPrefix, kindHosted}
	out = append(out, code...)
	out = append(out, public[:]...)
	return append(out, secret[:]...)
}

func answerRoom(hostPublic, hostPrivate, yourPublic endpoint) []byte {
	out := []byte{answerPrefix, kindRoom}
	out = append(out, hostPublic[:]...)
	out = append(out, hostPrivate[:]...)
	return append(out, yourPublic[:]...)
}

func answerJoiner(public, private endpoint) []byte {
	out := []byte{answerPrefix, kindJoiner}
	out = append(out, public[:]...)
	return append(out, private[:]...)
}

func answerError(why failure) []byte {
	return []byte{answerPrefix, kindError, byte(why)}
}

// listEntry is one public room in a list page. It always occupies 20 bytes on the wire.
type listEntry struct {
	code       string
	name       [hostNameLength]byte
	playersMax byte
	flags      byte
	ping       uint16
}

// answerList keeps every answer exactly 48 bytes. Two entries fit; remaining bytes are zero.
// A client reads count first and ignores the pad.
func answerList(generation uint16, page, pages, count, flags byte, entries []listEntry) []byte {
	out := make([]byte, requestSize)
	copy(out, []byte{answerPrefix, kindListAnswer})
	binary.LittleEndian.PutUint16(out[2:], generation)
	out[4] = page
	out[5] = pages
	if count > listPageEntries {
		count = listPageEntries
	}
	out[6] = count
	out[7] = flags
	for i := 0; i < int(count) && i < len(entries); i++ {
		entry := entries[i]
		base := listAnswerHeader + i*listEntrySize
		copy(out[base:base+4], []byte(entry.code))
		copy(out[base+4:base+16], entry.name[:])
		out[base+16] = entry.playersMax
		out[base+17] = entry.flags
		binary.LittleEndian.PutUint16(out[base+18:], entry.ping)
	}
	return out
}

// answerSearch is ten bytes: action, searching count, chosen room's host ping and room code.
func answerSearch(action, count byte, ping uint16, code string) []byte {
	out := []byte{answerPrefix, kindSearchAnswer, action, count, 0, 0, 0, 0, 0, 0}
	binary.LittleEndian.PutUint16(out[4:], ping)
	copy(out[6:10], []byte(code))
	return out
}

func answerRulesAck() []byte {
	return []byte{answerPrefix, kindRulesAck}
}

func answerRelay(state byte, token [relayTokenSize]byte) []byte {
	out := []byte{answerPrefix, kindRelayAnswer, state}
	return append(out, token[:]...)
}

// relayPacket is the decoded envelope of a relayed game packet.
type relayPacket struct {
	side    byte
	token   [relayTokenSize]byte
	payload []byte
}

func parseRelayPacket(packet []byte) (relayPacket, bool) {
	var p relayPacket
	if len(packet) <= relayHeaderSize || len(packet) > relayMaxDatagram || [4]byte(packet[:4]) != relayMagic {
		return p, false
	}
	if packet[4] != relayVersion || packet[5] > relaySideGuest {
		return p, false
	}
	p.side = packet[5]
	copy(p.token[:], packet[6:6+relayTokenSize])
	p.payload = packet[relayHeaderSize:]
	return p, true
}

// relayEnvelope is the inverse of parseRelayPacket, used by tests and clients.
func relayEnvelope(side byte, token [relayTokenSize]byte, payload []byte) []byte {
	out := make([]byte, relayHeaderSize+len(payload))
	copy(out, relayMagic[:])
	out[4] = relayVersion
	out[5] = side
	copy(out[6:], token[:])
	copy(out[relayHeaderSize:], payload)
	return out
}
