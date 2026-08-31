# Purge Bot for Quake II

This directory is the complete source for a Quake II game module. It is not a
wrapper plugin. Living bots are controlled entirely by the engine-neutral
Purge Bot decision core in `../src/purge_bot.c`.

No compiled DLL, SO, EXE, object file, or compiler cache is included.

## What is integrated

- Real Quake II bot client slots, spawning, death, respawn, scoreboard, CTF,
  item touches, triggers, environmental damage, and server commands
- Purge Bot target selection, target memory, humanized aim, projectile lead,
  burst fire, weapon scoring, combat movement, retreating, item goals,
  projectile avoidance, powerup use, stuck recovery, and A* routing
- Utility-scored tactical modes and influence-aware routing around hostile
  players, invulnerable or powered-up threats, and projectile paths
- Smoothed movement input plus short commitments for tactics, item goals,
  evasion, projectile dodges, and obstacle recovery to prevent 10 Hz jitter
- Standard Quake II run, stand, jump, crouch, pain, and attack animations for
  bot player models
- Defensive weapon-state synchronization so bots retain collected weapons and
  recover their Blaster and linked weapon model if state becomes invalid
- Native `ClientThink` movement: bots use Quake II `usercmd_t`, `Pmove`, weapon
  state machines, collision, jumping, crouching, water movement, and buttons
- Existing `.crn` route files imported into the Purge Bot A* graph
- Game-mode-aware relationships: bots treat everyone as hostile in FFA and
  respect standard team numbers and CTF teams when the game mod enables them.
- The bot layer never enables CTF, FFA, or team play. Mode selection remains
  under the active game modification and server configuration; `ctf` defaults
  to `0` unless that configuration enables it.
- The red/blue CTF join menu has been removed. When CTF is enabled by the game
  mod, clients are assigned directly to the requested or least-populated team.
- ThreeWave CTF tech/rune items are disabled: they do not spawn, cannot be
  picked up, and are cleared instead of being dropped when a player dies.
- Purge Bot announcements default to console-only. Set `bot_announcements 1`
  in the server console or `server.cfg` to show bot join, team, removal, and
  informational messages to players; set it to `0` to keep the HUD quiet.

The Quake II translation layer is `purge_q2.c`. `purge_game.c` provides the
small amount of Quake II-specific bot lifecycle, map cycling, commands, and
navigation management needed around it. The old CRBot combat, chase, pickup,
movement, chat, taunt, team-order, menu, and route-search AI has been removed.

## Single-player monster adapter

`purge_monster.c` also adapts the Purge decision core to every stock Quake II
combat monster. It provides class-specific melee, hitscan, projectile, splash,
flying, swimming, and heavy-monster profiles while retaining each monster's
models, animation moves, damage callbacks, death logic, and map targets.

Medic, Mutant, Boss2, Jorg, and Makron keep their native `checkattack` state
machines after Purge acquires a player target. This preserves resurrection,
leaps, and staged boss attacks. Non-combat props and friendly/scripted actors
are excluded. Makron is registered in `g_spawn.c` so it can also be placed
directly by classname for testing or custom maps.

When `purge_monster_wander` is enabled, an unaware monster enters its native
walk animation and roams with changing randomized headings. Wall recovery uses
stable alternate turns plus Quake II's normal stair and ledge handling. Sight,
sound, damage, remembered enemies, map paths, combat points, and stand-ground
behavior all take precedence over wandering.

Revision 6.1 preserves live `player_noise` enemies while native sound pursuit
is active and clears stale `AI_SOUND_TARGET` state before `ai_run`. Player
death, disconnect, and map-change transitions therefore return the monster to
wandering or standing without exposing native combat code to a null enemy.

## Build

Original Windows Quake II normally requires a 32-bit `gamex86.dll`. With a
32-bit Visual Studio generator:

```text
cmake -S . -B build -A Win32
cmake --build build --config Release
```

On Linux:

```text
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

GNU Make is also supported:

```text
make -f GNUmakefile
```

The default Linux name is `gamei386.so` for a 32-bit build and
`gamex86_64.so` for a 64-bit build. Override the filename for a particular
engine with `-DPURGE_Q2_OUTPUT_NAME=name`.

## Install and run

1. Create a mod directory beside `baseq2`, for example `purgebot`.
2. Place the compiled game library in that directory.
3. Copy `purge_server.cfg` there if desired.
4. Start Quake II with a deathmatch map:

```text
quake2 +set game purgebot +set deathmatch 1 +set maxclients 16 +map q2dm1
```

5. Add four skill-5 bots at the server console:

```text
sv addpurgebots 5 4
```

Compatibility command names are retained for server configurations:

```text
sv addbots 5 4
sv addpurgebot MyBot 7 male grunt 0
sv killpurgebot MyBot
```

Skill is 1 through 10. A range such as `sv addpurgebots 4..8 6` creates six
bots with varied skills.

## Navigation

Existing CRBot-compatible `.crn` files are loaded by the compact reader in
`purge_game.c`. If a map has no route file, the Purge navigation manager builds
map knowledge from reachable item and human-player positions. Bots reload the
graph when new nodes appear. The client command `save_nodemap` writes the same
compatible file format.
