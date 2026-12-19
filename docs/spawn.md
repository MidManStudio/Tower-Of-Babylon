# Where a player appears, and the protection after coming back

## Spawn spreading (`NetSim_SpawnSpot`, `net_move_sim.c`)

Every player used to appear on the floor's start. Two players on one spot is a bad start (and in free for all, a free kill). Now:

- **Nobody within `NET_SPAWN_CROWD` (3 m) of the start:** the start, as before. A player alone, or the first to join, is where the floor says.
- **Someone closer:** the spot, among 24 candidates on three rings round the start (1.5, 3 and 4.5 m, eight each, every ring turned half a step from the one inside it), that is **on clear floor** (the body's 0.6 m each way are all floor), **can be walked to** in a straight line from the start (no wall between), and is **farthest from the nearest of the others**. The start itself is a candidate: it is only left for a spot that is better by more than 1 cm.
- **Who counts as "the others":** the players in play, i.e. welcomed and not in the audience. The player who spawns does not count, and neither do players who are out.
- The same function serves a join (`OnHello`: the Welcome carries the spot, so the screen begins there and needs no correction) and a respawn (`Respawn`: the screen takes the jump as a correction, as it always did).

The picker is pure (a floor, a start, the others' positions) and is tested against an independent, long-hand picker over 400 random wall layouts (`tests/net_spawn_headless.c`).

## Protection after a respawn (`protect_secs` in `modes.mdix`, `NetServerClient.shieldT`)

A player who has **come back** (respawned) cannot be hurt for `protect_secs` seconds (free for all: 3; TEAM has no respawn: 0), by a player (`HurtPlayer`) or a creature (the blow loop), **until the moment they attack**: a pressed fire button ends it at once. **Joining a game gives none.** The god cheat still works as before.

**The cue (protocol 18).** The owner state and every other player's record carry one byte, `shield`: 0 none, else 1 to 255, the share of the mode's `protect_secs` that is left (`NetModes_ShieldByte`; never 0 while any is left). On the protected player's own screen: a cool frame round the screen that pulses, the word PROTECTED and a bar that runs down. On everybody else's: the protected player's figure has a cool glowing shell that pulses. An attacker's shot at a protected player still does nothing and shows no hit. Drawing: `play_ui.c` (`DrawProtection`, `DrawFigure`); the numbers are under test, the drawing is not (raylib).

## The hurt counter (protocol 17)

Another player's record now carries `hurt`, a byte the server moves (wrapping at 256) each time that player's health **with the extra health** falls: one count per tick however many blows made it, the blow that downs or ends them counts, regeneration, healing, extra health given, a respawn at full health and **bleeding while downed (the health is already 0) do not**. A protected player takes no damage so makes no count. Screens play the grunt when the counter moves (`RemoteAudio_Hurt`, `audio.md`).
