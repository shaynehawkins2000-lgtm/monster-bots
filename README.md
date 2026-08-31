# Monster Bots

Monster Bots is a Quake II single-player game module that gives every stock
combat monster a Purge Bot decision brain while retaining its original model,
animations, weapons, damage, death behavior, special abilities, and map
triggers. Monsters actively pursue known targets and wander independently when
they have not seen or heard a player.

The Purge Bot core in `include/` and `src/` is also a standalone,
engine-neutral C11 bot decision library. It contains no OpenFFA, Quake, CRBot,
DLL, or engine ABI dependencies. The `quake2/` directory is the complete Quake
II game module that adapts this independent core to players and monsters.

## Single-player monster behavior

- Supports all 22 stock Quake II combat classnames, including flying,
  swimming, melee, support, and boss monsters
- Random idle wandering with native walking animations, stair stepping, ledge
  checks, broad obstacle turns, and scripted-map behavior preservation
- Purge target selection, pursuit, combat steering, weapon-range decisions,
  close-range melee selection, narrow-corridor recovery, and validated jumps
- Native Medic resurrection, Mutant leap, and Boss2/Jorg/Makron attack state
  machines remain intact
- Sound-target, player-death, disconnect, and map-transition guards prevent
  stale native `ai_run` targets
- No automatic monster respawning; killed monsters return only after map reload

Runtime options include `purge_monsters`, `purge_monster_skill`,
`purge_monster_hunt`, `purge_monster_wander`, `purge_monster_jump`,
`purge_monster_jump_speed`, `purge_monster_strafe`, and
`purge_monster_debug`.

The host game supplies a snapshot of actors, items, projectiles, weapons, and
optional collision traces. Purge Bot returns a normalized player command:
view angles, movement, weapon selection, attack/jump/crouch actions, and an
optional powerup request. The host remains responsible for physics, damage,
inventory, spawning, networking, and applying the command.

## Behavior included

- Per-bot deterministic personality and random state; no shared globals
- Utility-based tactical selection across engage, pursue, recover, evade,
  scavenge, and roam behaviors, with hysteresis to prevent rapid indecision
- Hostile target scoring, visibility checks, target memory, and damage alerts
- Humanized turning, settling aim error, projectile leading, and burst fire
- Range/ammo-aware weapon choice with switch hysteresis
- Splash-weapon self-safety and incoming-projectile dodging
- Contextual strafing, retreating, pickups, powerups, swimming, jumping, and crouching
- Acceleration-limited movement, neutral-crossing reversals, and persistent
  steering decisions for natural motion at low server tick rates
- Clearance-tested obstacle jumps with a human-scale cooldown to prevent jump spam
- Optional A* navigation over a host-supplied graph
- Influence-aware path costs and roaming that avoid hostile players,
  invulnerable or powered-up threats, and predicted projectile paths
- Stuck detection, temporary unreachable-goal memory, and failed-link learning
- Fixed allocations at bot creation; the update loop performs no heap allocation

## Layout

```text
monster-bots/
  include/purge_bot.h       Public API
  src/purge_bot.c           Portable implementation
  examples/minimal_game.c   Small host-adapter example
  tests/test_purge_bot.c    Deterministic behavior/API tests
  CMakeLists.txt            Cross-platform static-library build
```

## Build and test

With CMake and any C11 compiler:

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

Or compile directly on Linux/macOS:

```sh
cc -std=c11 -O2 -Iinclude src/purge_bot.c examples/minimal_game.c -lm -o purge_bot_example
```

On MSVC, create a static library from `src/purge_bot.c`, expose `include/`,
and compile consumers as C11 or later.

## Integrating another game

1. Create one `pb_bot_t` for each game-controlled player.
2. Convert the current game frame into `pb_self_t`, `pb_weapon_t`, and an array
   of `pb_entity_t`. Relationship and item classification belong to the host.
3. Implement `pb_trace_fn` using the game's collision/raycast API. It receives
   generic capsule dimensions and a contents mask. The callback is optional,
   but visibility, route reachability, ledge checks, and splash safety become
   more accurate when it is supplied.
4. Call `pb_bot_update` once per simulation tick.
5. Map `pb_command_t` to the game's own input/user-command structure.
6. If the game uses waypoints, add nodes and links once after map load. Direct
   movement still works without a navigation graph.

IDs are opaque `uint32_t` values chosen by the host. Keep them stable while an
entity exists. Use `PB_INVALID_ID` when no ID is available. Negative weapon
ammo means unlimited. All movement outputs are normalized to `[-1, 1]`.

`pb_bot_get_debug_state` exposes the currently selected `pb_tactic_t` and the
frame-local danger value used by the tactical and navigation layers. This is
useful for tuning adapters without changing bot behavior.

Each bot instance can run on a separate thread when the supplied snapshot and
trace callback are safe for that thread. Do not update the same instance from
multiple threads at once.

## What an adapter must decide

Purge Bot deliberately does not know any game's entity structs, teams, weapon
names, button bits, coordinate scale, or network protocol. A thin adapter is
therefore required per game. Usually it is one translation function before the
update and one after it; the AI itself remains unchanged.

See `examples/minimal_game.c` for the complete call pattern.

## Quake II game module

The `quake2/` directory now contains a complete source-only Quake II game
module using this library. Its adapter converts live Quake II entities,
inventory, traces, weapons, teams, and route nodes into the generic API, then
applies the result through native `usercmd_t` and `ClientThink` processing.

See `quake2/PURGE_Q2_README.md` for building, installation, and bot commands.
