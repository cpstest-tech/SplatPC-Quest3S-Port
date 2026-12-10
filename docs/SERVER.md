# Run your own server

The community server lives in its own repository: [SplatPc-Server](https://github.com/lgicbd/SplatPc-Server). It replaces Nintendo's servers for online play (sign-in, matchmaking, friends and the NAT test) and contains or reads no Nintendo content. Use it to host your own server or to test locally.

## Steps

1. **Get the server:** on a Linux or Windows machine with a public IP, clone [SplatPc-Server](https://github.com/lgicbd/SplatPc-Server.git) and build it with Go (the version in its `go.mod`):
   ```bash
   go build -trimpath -o splatoon-nex ./cmd/splatoon-nex
   # or cross-build for a Linux ARM server: GOOS=linux GOARCH=arm64 CGO_ENABLED=0 go build ...
   ```
   The NAT test needs **two different public IPs**. With one, set `"natcheck": false`, though the game may leave the session.
2. **Configure:** copy `deploy/server.example.json` to `server.json` and check it with `./splatoon-nex --config server.json --check-config`:
   ```json
   {
     "mode": "public",
     "advertise": "203.0.113.10",
     "natcheck": true,
     "natcheck_addresses": ["203.0.113.10", "203.0.113.11"],
     "natcheck_same_socket": true,
     "accounts_db": "/var/lib/splatoon/accounts.sqlite3",
     "registration": "open",
     "registration_proxy": true,
     "registration_port": 60002,
     "min_client_version": "0.1.0"
   }
   ```
   The NAT check binds each address in `natcheck_addresses` itself, so both must be local addresses of the machine (see the cloud note below).
3. **Open the ports:** UDP 60000, 60001, 10025, 10125 (10025 and 10125 on **both** IPs), and TCP 80 and 443 for HTTPS sign-up below. Never expose TCP 60002.
4. **HTTPS sign-up and friends (Caddy):** point a domain to the server (a free DuckDNS name works) and use this `Caddyfile`; Caddy gets the certificate automatically. The `handle` blocks matter: a bare `respond 404` runs before `reverse_proxy` and answers every request with 404.
   ```
   your-domain.example {
       @ok path /register /health /social/*
       handle @ok {
           reverse_proxy 127.0.0.1:60002
       }
       handle {
           respond 404
       }
   }
   ```
   `/social/*` serves the friends feature (unique pseudos, who is online): small JSON requests, nothing else to configure.
5. **Start the server:** `./splatoon-nex --config server.json --log nexserver.log`, or install `deploy/splatoon-nex-go.service` from the server repository as a systemd service. The log should show `mode=public`, `NAT check on ...` and `accounts: ...`, with no `NAT check ... unavailable` warning.
6. **Point the players to it:** in `scripts/server.public.txt` (or a local `scripts/server.txt`, which takes precedence) or in **SplatQuest Builder**:
   ```
   server=203.0.113.10:60000
   nncs1=203.0.113.10
   nncs2=203.0.113.11
   register=https://your-domain.example/register
   ```
   On Android (Quest), write the same values to the app's `settings.ini` as `online_server=`, `online_nncs1=`, `online_nncs2=` and `online_register=`.
7. **Check:** `https://your-domain.example/health` must answer `{"ok": true, ...}`.

## Cloud hosts with 1:1 NAT (Oracle Cloud, AWS, GCP)

On these hosts the public IPs are not configured on the machine: the provider translates them to private ones. The NAT check then cannot bind its addresses and only logs `NAT check ... unavailable`. Add the public IPs to the loopback interface and redirect the NAT-check traffic to them:

```bash
ip addr add 203.0.113.10/32 dev lo
ip addr add 203.0.113.11/32 dev lo
iptables -t nat -I PREROUTING -d <private IP 1> -p udp -m multiport --dports 10025,10125 -j DNAT --to-destination 203.0.113.10
iptables -t nat -I PREROUTING -d <private IP 2> -p udp -m multiport --dports 10025,10125 -j DNAT --to-destination 203.0.113.11
```

If the second IP is on its own network interface, give it a routing table so replies leave through that interface (for example `ip rule add from 203.0.113.11 table 100` with a default route in table 100 via that interface), and set `rp_filter` to 2.

On **Oracle Cloud Always Free**, a free (ephemeral) public IP cannot be assigned to a secondary private IP. Attach a second VNIC with its own public IP instead (a 1-OCPU A1 instance accepts two). Open the ports both in the subnet's security list and in the instance's `iptables` rules, which reject everything else by default. To stay within the free tier on a Pay As You Go account, add a compartment quota that caps compute and block storage at the Always Free limits, and a budget alert.

## Running it

See [SplatPc-Server](https://github.com/lgicbd/SplatPc-Server) for the account, moderation (`ops.py` / admin panel) and backup commands.

- **Old game versions:** `min_client_version` is published in `/health`; the game refuses to play online below it. Raise it after an update that breaks compatibility, then restart the server.
- **Game integrity:** each GitHub release ships `integrity-manifest.txt` (generated from the release tag by `scripts/integrity.py --make`, which prints the release's `release_hash`). The game sends its version (from the release tag) and the code hash when it signs in (`/social/session`). In `server.json`: `"integrity_mode": "log"` only logs unknown hashes; `"enforce"` refuses the sign-in (HTTP 426) **and** the NEX login of a PC that has not proved a listed release in the last 12 hours; `"integrity_releases": {"0.1.5": "<release_hash>"}` lists the accepted releases (a version may list several hashes). Start with `log`, check the log (`integrity: pid ... refused proof`), then switch to `enforce` once players have updated. This makes casual changes and old versions visible and refused; it cannot stop someone who copies the right hash, so moderation stays the real answer.
- **Moderation:** use `ops.py` or the server admin panel from [SplatPc-Server](https://github.com/lgicbd/SplatPc-Server) to ban/unban by PID or IP (temporary or permanent), kick active players and inspect moderation logs.
- **Logs:** rotating, 8 MB x 3. Read them first when the game stops at a step.
- **Common problems:** `Address already in use` (port taken); the player quits after matchmaking (NAT test unreachable: check ports 10025/10125 and the two IPs); `RendezVous::InvalidUsername` (account not signed up yet, or banned).

## Privacy (what you store)

An account number, a derived key (never the password), the player's pseudo, creation and last-seen dates (who is online lives in memory only, for 30 seconds); IP addresses in the logs and, briefly, for sign-up limits and bans. Say so to your players (see the README).
