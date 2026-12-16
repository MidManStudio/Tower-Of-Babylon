# Aiming down the sights and leaning in a session (protocol 16)

Single play already had both (`player_controller.c`, `game_sim.c`); a session now has them with the same numbers. **No new button and no HUD change:** the sights are the **fire pad held** with a gun in hand (a tap is only a shot), and the lean is automatic, at a corner or beside a wall, toward the opening (`player.md`).

## What is shared, and where

| Rule | Where | Called by |
|---|---|---|
| a gun is ready to be aimed: in hand, not reloading, brought up `WEAPON_AIM_READY_EQUIP` (0.6) of the way | `Arsenal_AimReady` (`weapons.c`) | the server, and the screen on its own hands |
| the spread a held gun has when `aim01` of the way in: `hip * (1 + (ads_spread - 1) * aim01)`, a NaN or out-of-range blend held to 0..1 | `Weapon_AimedSpreadDeg` (`weapons.c`) | the server's shot, the screen's own tracers |
| what the weapon in hand allows a step: lean and sights for a gun on a player who is up; the gun's `ads_fov`, `ads_secs`, `ads_move` taken only at the hip | `NetSim_SetGun` (`net_move_sim.c`) | the server before each step, the screen before each predicted step |
| the eye a shot leaves from: the standing eye moved by the lean as the camera is | `NetSim_ShotEye` (`net_move_sim.c`) | the server's `FireGun` |

`GameSim_SpreadDeg` (single play) still has its own copy of the spread formula: it was left alone on purpose (the floor / sim restructure is in flight). The merge should make it call `Weapon_AimedSpreadDeg`.

## On the wire

- `NET_BTN_AIM` (2048): the fire pad is held. A gun that is not ready takes the bit out of the command **before** it is predicted and stored (the screen: `net_client.c`, from `NetClient.aimReady`, which `main.c` sets each frame from its own hands and the bag screen) and **before** it is stepped (the server), so a replay is the same run and a player cannot aim a gun that is being reloaded.
- The owner state carries `aimBlend` (0 to 1), `leanBlend` (-1 to 1), `leanDwell` (0 to 1: how long the conditions for a lean have held) and `leanDir` (-1, 0, 1): 13 bytes. The decoder refuses anything outside those ranges (and a NaN). `NetSim_Error` counts an aim or lean blend more than 0.05 apart, or a lean toward the other side, as a gap, because they slow the walk and move the eye.
- **Not on the wire:** other players do not see your sights or your lean (the remote flags byte has no free bit). A shot from round a corner still leaves from the leaned eye, so it is true to what its shooter saw.

## On the screen

`NetClient` keeps the blends from before each tick (`prevAim`, `prevLean`) and `NetClient_BlendsAt` gives them between the last two ticks, as the eye is. `NetPlay_Camera` uses them for the field of view and the lean's shift and tilt, `main.c` for the aimed pose of the hands and the strafe tilt, `NetPlay_SetSights` for a look that turns less per pixel as it zooms. A correction moves the kept blends by the same amount, so it is not drawn as a jump.

The session had **no crosshair at all**; it now draws single play's (`ScreenFx_DrawCrosshairAimed`), which fades as the sights come in.

## Known edges

- The screen decides "ready" from its own hands (a copy of the arsenal that animates them), the server from the real one. They agree except for about one trip of the link around a reload or a swap; the gap is a blend, corrected at the next snapshot. The weapon in hand for a replayed tick is the one the screen knew then (`hist[].gun`, `hist[].up`).
- A spectator (audience) camera is upright and at the hip.
- Not under a test: the drawing (`main.c`, `play_ui.c`) and the correction moving `prevAim` / `prevLean` (presentation only).
