// Package main — the rendezvous server for Higurashi Daybreak's online play.
//
// It only introduces: a host gets a room code, and a joiner with that code learns the host's public and
// private addresses while the host learns the joiner's. Both then send to each other, which opens their
// routers, and the rest of the room's links form from what the host's lobby tells everyone. No game
// packet ever passes through here.
//
// Adapted from the signaling-only relay in Vmarcelo49/ReCaster, server/. That one uses TCP for signaling
// and pairs two peers. This one is UDP only and takes up to a full room, because a game client already
// resends everything and has only the one socket whose address matters.
//
// Usage:
//
//	daybreak-rendezvous [-addr :37565] [-log info]
//
// Flags can also be set by environment: DAYBREAK_RENDEZVOUS_ADDR and DAYBREAK_LOG_LEVEL.
package main

import (
	"context"
	"encoding/binary"
	"flag"
	"log"
	"math/rand"
	"net"
	"net/netip"
	"os"
	"os/signal"
	"syscall"
	"time"
)

func main() {
	var (
		addr     = flag.String("addr", getenvDefault("DAYBREAK_RENDEZVOUS_ADDR", ":37565"), "UDP listen address")
		logLevel = flag.String("log", getenvDefault("DAYBREAK_LOG_LEVEL", "info"), "log level (debug, info or error)")
	)
	flag.Parse()
	level, err := parseLogLevel(*logLevel)
	if err != nil {
		log.Fatalf("%v", err)
	}
	logger := newServerLogger(level)

	conn, err := net.ListenPacket("udp4", *addr)
	if err != nil {
		logger.Errorf("cannot listen on %s: %v", *addr, err)
		os.Exit(1)
	}
	defer conn.Close()
	logger.Infof("daybreak-rendezvous listening on %s", conn.LocalAddr())

	ctx, cancel := signal.NotifyContext(context.Background(), syscall.SIGINT, syscall.SIGTERM)
	defer cancel()
	go func() {
		<-ctx.Done()
		conn.Close()
	}()
	serve(ctx, conn.(*net.UDPConn), newRooms(rand.Int), logger)
	logger.Infof("daybreak-rendezvous stopped")
}

func serve(ctx context.Context, conn *net.UDPConn, known *rooms, logger *serverLogger) {
	go func() {
		ticker := time.NewTicker(10 * time.Second)
		defer ticker.Stop()
		for {
			select {
			case <-ctx.Done():
				return
			case now := <-ticker.C:
				known.sweep(now)
				matches, watchers, bytes := known.feedCount()
				logger.Debugf("%d rooms, %d matches to watch, %d watchers, %d bytes", known.count(), matches, watchers, bytes)
			}
		}
	}()

	buffer := make([]byte, 2048)
	for {
		size, from, err := conn.ReadFromUDPAddrPort(buffer)
		if err != nil {
			if ctx.Err() != nil {
				return
			}
			logger.Errorf("read: %v", err)
			continue
		}
		handle(conn, known, buffer[:size], from, time.Now(), logger)
	}
}

func handle(conn *net.UDPConn, known *rooms, packet []byte, from netip.AddrPort, now time.Time, logger *serverLogger) {
	if !from.Addr().Unmap().Is4() {
		return
	}
	ip := from.Addr().Unmap().As4()
	public := makeEndpoint(ip, from.Port())
	send := func(to netip.AddrPort, answer []byte) { conn.WriteToUDPAddrPort(answer, to) }

	// Relay data uses its own envelope and is never an answer-producing request. Unknown tokens,
	// wrong sides, unbound peers, bad sources and over-limit traffic all disappear silently.
	if len(packet) >= len(relayMagic) && [4]byte(packet[:4]) == relayMagic {
		relay, ok := parseRelayPacket(packet)
		if !ok {
			return
		}
		to, ok := known.forwardRelay(relay, public, now)
		if !ok {
			return
		}
		conn.WriteToUDPAddrPort(packet, endpointAddr(to))
		return
	}

	if len(packet) >= len(feedMagic) && [4]byte(packet[:4]) == feedMagic {
		for _, answer := range known.feedRequest(ip, packet, public, now) {
			send(from, answer)
		}
		return
	}

	req, ok := parseRequest(packet)
	if !ok {
		return
	}

	switch req.kind {
	case kindHost:
		// Hosting requires the authenticated protocol: a version-1 request carries no renewal
		// secret, and the client ID alone is public (issue #126, owner-approved Option B
		// 2026-11-19). A released client maps this refusal to its visible "different version"
		// message and updates; joins below still accept version 1 so it can keep joining.
		if req.version != protocolVersion {
			send(from, answerError(failVersion))
			return
		}
		if !validGame(req.game) {
			send(from, answerError(failBadRequest))
			return
		}
		if !known.allowHost(ip, now) {
			send(from, answerError(failTooManyTries))
			return
		}
		info := hostInfo{
			game:        req.game,
			name:        req.name,
			flags:       req.flags,
			playersMax:  req.playersMax,
			hasMetadata: req.playersMax != 0,
		}
		hosted, why := known.hostWithInfo(req.clientID, info, req.secret, public, req.private, now)
		if why != 0 {
			send(from, answerError(why))
			return
		}
		if hosted != nil {
			send(from, answerHosted(hosted.code, public, hosted.secret))
		}
	case kindJoin:
		// A join only reads a room and is budgeted, so the released protocol stays welcome here.
		if req.version != protocolVersion && req.version != legacyVersion {
			send(from, answerError(failVersion))
			return
		}
		if !validGame(req.game) {
			send(from, answerError(failBadRequest))
			return
		}
		if !known.allowJoin(ip, now) {
			send(from, answerError(failTooManyTries))
			return
		}
		found, why := known.join(req.code, req.game, req.clientID, now)
		if why != 0 {
			send(from, answerError(why))
			return
		}
		logger.Debugf("join %s", req.code)
		send(from, answerRoom(found.public, found.private, public))
		send(endpointAddr(found.public), answerJoiner(public, req.private))
	case kindList:
		if req.version != protocolVersion {
			send(from, answerError(failVersion))
			return
		}
		if !validGame(req.game) {
			send(from, answerError(failBadRequest))
			return
		}
		if !known.allowList(ip, now) {
			send(from, answerError(failTooManyTries))
			return
		}
		page, why := known.listPage(req.game, req.rules, req.generation, req.page, now)
		if why != 0 {
			send(from, answerError(why))
			return
		}
		send(from, answerList(page.generation, page.page, page.pages, page.count, page.flags, page.entries))
	case kindSearch:
		if req.version != protocolVersion {
			send(from, answerError(failVersion))
			return
		}
		if !validGame(req.game) {
			send(from, answerError(failBadRequest))
			return
		}
		if !known.allowSearch(ip, now) {
			send(from, answerError(failTooManyTries))
			return
		}
		action, count, ping, code, why := known.search(req.game, req.rules, req.clientID, now)
		if why != 0 {
			send(from, answerError(why))
			return
		}
		send(from, answerSearch(action, count, ping, code))
	case kindRules:
		if req.version != protocolVersion {
			send(from, answerError(failVersion))
			return
		}
		if !validGame(req.game) {
			send(from, answerError(failBadRequest))
			return
		}
		// Rules/status shares the host budget: it authenticates with the host's secret too.
		if !known.allowHost(ip, now) {
			send(from, answerError(failTooManyTries))
			return
		}
		if why := known.updateRules(req.game, req.clientID, req.secret, req.rules, req.hostPing, now); why != 0 {
			send(from, answerError(why))
			return
		}
		send(from, answerRulesAck())
	case kindRelayBind:
		if req.version != protocolVersion {
			send(from, answerError(failVersion))
			return
		}
		if !validGame(req.game) {
			send(from, answerError(failBadRequest))
			return
		}
		if !known.allowRelayBind(ip, now) {
			send(from, answerError(failTooManyTries))
			return
		}
		state, token, why := known.relayBind(req.code, req.game, req.clientID, req.role, req.secret, public, now)
		if why != 0 {
			send(from, answerError(why))
			return
		}
		send(from, answerRelay(state, token))
	}
}

func endpointAddr(e endpoint) netip.AddrPort {
	return netip.AddrPortFrom(netip.AddrFrom4([4]byte(e[:4])), binary.BigEndian.Uint16(e[4:]))
}

func getenvDefault(key, def string) string {
	if v := os.Getenv(key); v != "" {
		return v
	}
	return def
}
