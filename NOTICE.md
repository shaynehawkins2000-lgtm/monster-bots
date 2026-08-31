# Provenance

The engine-neutral core in `include/` and `src/` is a new implementation
informed by classic arena-bot design patterns and previously reviewed CRBot
1.14 behavior. That core does not contain copied CRBot or OpenFFA code, game
headers, plugin exports, or engine-specific structures.

The optional `quake2/` game module began from the public-domain CRBot 1.14
distribution and retains its Quake II/CTF game-module base. The old CRBot bot
AI, menu, team-order system, and large bot runtime structure have been removed.
`quake2/CRBOT_PROVENANCE.txt` records Mike Malakhov's May 2000 public-domain
release statement, and the accompanying Quake II source `LICENSE.TXT` is
retained. The replacement integration is implemented in `purge_game.c`,
`purge_q2.c`, and their headers.
