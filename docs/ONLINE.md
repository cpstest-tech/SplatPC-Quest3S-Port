# Online play

Community servers replace Nintendo's: sign-in, matchmaking, friends and the NAT test. Matches themselves are peer-to-peer. The server code lives in [SplatPc-Server](https://github.com/lgicbd/SplatPc-Server) ([run your own](SERVER.md)); it contains and reads no Nintendo content.

## Playing

- Install with **SplatQuest Builder** and leave **Online** on (the default). Online play needs update 288, which the Quest version always has.
- In the headset, open the menu (hold the left menu button), choose **Online Account**, type a nickname with the on-screen keyboard and choose **Connect & Save Tokens**. The nickname from the Builder is filled in already. The game signs you up (an account number plus a key derived from your password; the password is never stored), checks your version against the server, claims your nickname and connects.
- Nicknames are unique and have 2–10 characters: letters, digits, spaces, `_`, `-` or `.`.
- To play offline, use the in-game **Play offline** option or turn **Online** off in the Builder. Your saves are never touched.
- Your identity is stored on the headset in `online_identity.ini`, in the app's game folder. **Never share it**: it is your account. The Builder's save backups can contain it.
- The only server is the Splatoon VR one (`92.4.210.35:60000`), set by the Builder in `settings.ini`. Other servers are not supported: the build is not authenticated on them.

## Friends

The game relays presence (who is online, for 30 seconds) and SpotPass rotations through the server, so the friends list and private matches work. The **Friends** page of the headset menu shows them and has the same on-screen keyboard.

## Updates and version check

The game reads `/health` from the server: `integrity_mode`, the minimum client version and the latest released version. Below the minimum (or below the latest when the server enforces integrity), it stops with a message telling you to update from the Releases page. The client version comes from the release tag used to build the release.

## Anti-cheat: what it is, and what it is not

Cheating cannot be fully prevented in a peer-to-peer game that runs on your own device. The project does three things, in order of strength:

1. **Version and code proof** (`scripts/integrity.py`). Each release generates `integrity-manifest.txt` listing its code files with hashes. The signed Quest runtime includes the digest of that release manifest and sends it at sign-in. The server compares the reported version and digest with its configured releases. Modes in `server.json`:
   - `off` – nothing checked;
   - `log` – unknown or missing proofs are accepted and written to the log;
   - `enforce` – unknown, old or missing proofs are refused.
   This makes casual edits and old versions visible. A determined cheater who copies the right hash is not stopped: it is a speed bump, not a lock.
2. **Moderation.** Bans by account or IP (permanent or timed), an immediate kick, and a moderation log via [SplatPc-Server](https://github.com/lgicbd/SplatPc-Server).
3. **Server-side hygiene.** Rate limits, validated pseudos, no admin route exposed, a hardened sign-up path.

Report a cheater with their pseudo and the time of the match; the operator can ban them within minutes.

## Privacy

The server keeps an account number, a derived key, your pseudo and creation / last-seen dates. IP addresses appear in the server logs (rotating) and briefly for rate limiting. Nothing else about you or your game is collected.
