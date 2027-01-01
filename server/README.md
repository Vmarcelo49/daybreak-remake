# Rendezvous server

Introduces online players so they can connect without forwarding a port. A host gets a 4-letter room code, and
a joiner with that code learns the host's public and private addresses while the host learns the joiner's. Adapted
from the signal-only relay in `Vmarcelo49/ReCaster`, `server/`. It uses UDP only and takes a full room of up to 4.
The original direct introduction is unchanged. For two-player Nightbreak rooms the same UDP port can additionally
relay game packets when the peers opt in; old clients never use it and direct play remains untouched.

## Run it

Any machine with a public IPv4 address, and UDP port 37565 open:

```bash
cd server
docker compose up -d
```

Without Docker, with Go 1.22 or later:

```bash
cd server
go build -o daybreak-rendezvous .
./daybreak-rendezvous -addr :37565 -log info
```

To publish another port, put `DAYBREAK_PUBLIC_PORT=3939` in a `.env` file beside `docker-compose.yml`.

The game uses the project's own server by default. To use yours, put the address in the game: `server = 203.0.113.10:37565` under `[network]` in the settings file, or
the SERVER row of the online menu.

## What it keeps

In memory, and only until a minute after the host last asked: each room's code, an ID the client made up, the
host's public and private addresses, and a random 128-bit renewal secret issued to the host alone (issue #126).
Addresses and secrets are not logged. Renewing a live room requires that secret, so knowing the client ID — which
every room member sees — is not enough to redirect it. With no live room, any request starts a fresh room and secret,
which is what happens after a server restart or an expiry.

Since the additive step-11 protocol it also keeps, for live rooms: a public room name (up to 12 ASCII bytes), a
public/accepting flag pair, players/max, the host's rules stamp, its measured round trip to this server, a set of
successful joiner IDs, search queue entries (about 5 s), and — for two-player Nightbreak rooms — a relay token and
the two bound endpoints. Nothing is persisted.

## Step 11 protocol (additive version 2)

All requests are still exactly 48 bytes, start with `DBR1`, and have the existing header at offsets 0..10. Byte 47 is
the game ID: `0` Daybreak (old clients leave it zero) and `1` Nightbreak. The old `hosted`, `room`, `joiner` and
`error` answers are byte-for-byte unchanged. An old server ignores the new kinds/fields and old clients keep
working; a new client on an old server falls back to code host/join only.

- `H` host: bytes 17..20 and 37..44 are the 12-byte room name; 45 flags (bit 0 public, bit 1 accepting); 46 packed
  players (high nibble) / max (low nibble), `0` = legacy/unlisted; 47 game. Bytes 21..36 remain the renewal
  secret. Old host requests (players/max zero) stay unlisted. New rooms are public only when the client asks and
  once rules are known.
- `J` join: unchanged, plus game byte 47. Wrong game returns `failNoRoom`. A successful join records the joiner and
  optimistically fills one slot until the host's next renewal corrects players/max.
- `K` rules/status: bytes 11..18 rules stamp, 19..20 host's measured server RTT (ms, `0xffff` unknown), 21..36
  secret, 47 game. Authenticated by host ID + secret; counted against the host budget. Answer is `R k`.
- `L` list: bytes 11..12 generation, 13 page, 16..23 rules stamp, 47 game. Answer `R l` is always 48 bytes:
  generation(2), page(1), pages(1), count(1), flags(1, bit0 truncated), then two 20-byte entries: code(4),
  name(12), players/max(1), flags(1), ping(2). Entry flags: bit0 rules known, bit1 rules match, bit2 host
  accepting. Lists are same game + same rules known; full and non-accepting rooms are included; private and
  legacy rooms are not. Sorted by code, capped at 32 rooms/16 pages; ping is the host's server ping, `0xffff`
  unknown. Ping-only changes do not bump the generation; membership/name/players/accepting/rules changes do. Page
  0 establishes the generation; later pages must echo it or get `failStaleList`.
- `S` search: bytes 11..18 rules stamp, 47 game. Answer `R s` is 10 bytes: action (`0` join, `1` create, `2` wait),
  live searching count, chosen room's host ping(2), room code(4). Searchers are queued per game+rules for about
  5 s. A first searcher becomes creator and initially gets `wait`; it gets `create` once another live searcher is
  present or it has waited about 3 s. Other searchers wait until a public room exists, then get `join` for the
  lowest host ping open room (accepting and players < max). A creator's room without rules yet keeps its creator
  slot; if the creator expires, the oldest waiter is promoted. The count includes the requester while it is
  waiting/creating and excludes it once it is sent to join.
- `T` relay bind: code 17..20, secret 21..36 (host; zero for guest), role 37 (`0` host, `1` guest), 47 game.
  Answer `R t` is 19 bytes: state (`0` waiting, `1` ready) + 16-byte random token. Host auth is the room secret;
  the guest slot belongs to the earliest recorded joiner (or the same client that already owns it); a later
  recorded joiner, including a third player after the room is full, gets `failUnauthorized`. Only game 1 rooms
  with players/max metadata and max <= 2 are eligible.
- `DBRR` relay data: 22-byte header = magic `DBRR`, version 1, side (`0` host, `1` guest), 16-byte token, then an
  opaque inner game packet. Maximum datagram 1400 bytes. The server forwards the same bytes only to the other
  bound side when token, side and source endpoint match; errors are silent. Per-side limits: 300 packets/s and
  128 KiB/s in one-second windows; a room's token lives with the room and is removed on expiry.

New failure codes: `5` stale list, `6` bad request, `7` relay unavailable; `1..4` are unchanged.

The list/search ping is deliberately labelled **server ping**: it is the host's measured round trip to the server,
not a player-to-player ping. Search uses it as an ordering hint. Direct play is still attempted first; the relay
is a fallback for two-player Nightbreak rooms.

## Matches to watch (`feeds.go`)

A Nightbreak host may send its running match here, and whoever has the room's code fetches it from here. To this server it is bytes that only
grow (some 80 a second, 5 KB a minute); players never send to watchers. Packets begin with `DBRF`, version 1 and a kind; all numbers are little endian.

| Kind | From | Content after the 6 bytes |
|---|---|---|
| `a` append | host | code(4) room secret(16) match number(4) offset(4) flags(1, bit 0: this is the end) bytes |
| `A` | server | number(4) bytes it has(4) watchers(1) state(1: bit 0 ended, bit 1 refused) |
| `w` hello | watcher | code(4) number already seen(4) nonce(4), padded to 48 bytes |
| `W` | server | nonce(4) status(1) number(4) token(16) total(4). Status: 0 watch, 1 no match on, 2 no room, 3 not allowed, 4 full, 5 too many requests |
| `p` poll | watcher | token(16) offset(4), padded to 48 bytes |
| `D` | server | number(4) offset(4) total(4) state(1) up to 1100 bytes; at most 8 packets for one poll |
| `G` | server | token(16): not known here, say hello again |

- A lost packet needs no care: the host goes on from what `A` says, a watcher asks from what it has. Coming in the middle is the same thing.
- **What is deleted, and when.** Everything is in memory. A match stays 5 minutes after its end, so that it can still be opened by the code, and goes
  then as soon as nobody has fetched it for 15 seconds. Who keeps fetching holds it for 30 minutes at most. A watcher who has all of it stops fetching: watching slowly
  holds nothing here. All matches together take 32 MB at most; when that is full the oldest ended ones go first. One match takes 1 MB at most.
- A host that says nothing for 10 seconds has gone: its match ends there, and watchers are told.
- 32 watchers a match and 512 in all; 30 new matches and 240 hellos a minute per IP address. A wrong code counts as a wrong join.
- Only an address that shows the token it was sent gets more bytes than it sends, so a forged sender gains nothing.
- Host flag bit 2 allows watching; list entry flag bit 3 says that a match is on and can be watched.

## Limits

- 20 joins per minute and 240 host requests per minute per IP address, against guessing codes and renewal secrets.
- 600 list pages/min, 600 search polls/min and 120 relay binds/min per IP address. Rules/status (`K`) shares the
  host budget. List/search queue entries are capped (32 listed rooms; 4096 search entries).
- Hosting needs protocol version 2; version-1 hosts are refused, but version-1 joins are still accepted so released
  clients can join and play. An updated client falls back to version 1 for its lobby if the server refuses version 2.
- The renewal secret is a bearer token: someone who observes the host's traffic to the server can still renew the
  room. UDP spoofing and on-path capture are not fixed. See `docs/ONLINE-PLAN.md` for the full trust model.
- The relay token is a bearer token in a UDP header; the server does not encrypt or authenticate relayed game
  packets beyond matching token, role and bound source endpoint. A relayed match is visible to the server and
  consumes its bandwidth. Relay is only for two-player Nightbreak rooms; 4-player Daybreak and legacy rooms use
  direct play only.
- IPv4 only.
- Routers that give each destination a different port, which is symmetric NAT, cannot be punched through; the
  two-player Nightbreak relay is the fallback for a failed direct connection.
