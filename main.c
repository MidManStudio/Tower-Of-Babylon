// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/dungeon.md, section "main.c"
// ============================================================================
#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdbool.h>
#include <time.h>

#include "platform/platform.h"

#if TOWER_MAIN_LOOP_CALLBACK
#include <emscripten/emscripten.h>
#endif

#include "dungeon/dungeon_types.h"
#include "dungeon/floor_window.h"
#include "dungeon/dungeon_renderer.h"
#include "dungeon/staircase.h"
#include "obstacles/obstacles.h"
#include "player/player_controller.h"
#include "projectiles/projectiles.h"
#include "config/game_config.h"
#include "flashlight/flashlight.h"
#include "weapons/gunfire.h"
#include "enemies/enemy_manager.h"
#include "ui/screen_fx.h"
#include "weapons/weapons.h"
#include "weapons/pickups.h"
#include "weapons/viewmodel.h"
#include "lighting/lighting.h"
#include "inventory/inventory.h"
#include "inventory/quick_use.h"
#include "net/net_gear.h"
#include "ui/weapon_wheel.h"
#include "inventory/inventory_ui.h"
#include "ui/view_clip.h"
#include "ui/highp_shader.h"
#include "audio/audio.h"
#include "audio/audio_events.h"
#include "input/input.h"
#include "hud/hud.h"
#include "hud/solo_cheats.h"
#include "dungeon/dungeon_generator.h"
#include "floor/floor_game.h"
#include "core/fixed_step.h"
#include "input/input_latch.h"
#include "characters/characters.h"
#include "characters/character_select.h"
#include "characters/character_select_ui.h"
#include "lobby/lobby.h"
#include "lobby/lobby_ui.h"
#include "lobby/lobby_net.h"
#include "lobby/session_ui.h"
#include "lobby/play_hands.h"
#include "lobby/play_fx.h"
#include "lobby/touch_view.h"
#include "lobby/play_ui.h"
#include "net/net_cheat.h"
#include "floor/floor_places.h"
#include "security/tower_gindema.h"
#include "net/net_session.h"
#include "net/net_play.h"
#include "net/net_note.h"
#include "enemies/monsters_config.h"
#include "swarm/swarm.h"
#include "swarm/swarm_config.h"
#include "sim/game_sim.h"

// The rules of the game: one player on the tower and everything the rules need (src/sim/game_sim.h). It draws nothing, plays nothing and
// reads no clock. This file gives it commands 30 times a second, plays what it reports, and draws what it holds (docs/sim.md).
static GameSim g_sim;
static QuickUse g_quickUse = { ITEM_MEDKIT };      // which healing item the heal button uses: the screen's own state (inventory/quick_use.h)

// The depth range of the 3D view lives in ui/view_clip.h: the phone's browser may give a 16 bit depth
// buffer, so the world uses a near plane of 0.25 and the hands get a range of their own.

// What the browser gave the page, shown in the diagnostic overlay; -1 means unknown.
static int g_depthBits = -1, g_msaaSamples = -1;
// The "3d" stage split into parts, in milliseconds: the worst of recent frames for each, so a spike is not missed.
enum { SUB_LIGHT, SUB_WORLD, SUB_ENTS, SUB_HANDS, SUB_COUNT };
static float subMs[SUB_COUNT];
static void SubNote(int which, double t0, double t1)
{
    const float ms = (float)((t1 - t0) * 1000.0);
    subMs[which] = ms > subMs[which] ? ms : subMs[which] * 0.985f + ms * 0.015f;
}

// Game state. File scope, because on the web the frame function is called by the browser.
static const int screenWidth = 800;
static const int screenHeight = 450;

// Screen effects. They are the picture's, not the rules': the simulation reports "a hit landed", "the player came back", "a medkit
// was used" as events, and these are set from them (ApplySimEvents) and fade by the clock, not by the step.
static float healFlash = 0.0f;
static float fade = 0.0f;          // fade in after arriving
static float hitMarker = 0.0f, killMarker = 0.0f;
#define HIT_MARKER_SECS  0.25f
#define KILL_MARKER_SECS 0.50f

// The largest look movement accepted in one frame, in canvas pixels.
#define MAX_LOOK_PX 90.0f

// What the rules reported since the last call, as sounds, messages and effects. The simulation never plays or draws anything itself.
static void PlaySimSound(int sound, int arg)
{
    switch ((SimSound)sound) {
        case SIMSND_HURT:          AudioEvents_Hurt(); break;
        case SIMSND_DOOR:          AudioEvents_Door(); break;
        case SIMSND_SHOT:          AudioEvents_Shot(arg); break;
        case SIMSND_DRYFIRE:       AudioEvents_DryFire(); break;
        case SIMSND_MELEE:         AudioEvents_Melee(arg != 0); break;
        case SIMSND_HITMARKER:     AudioEvents_HitMarker(arg != 0); break;
        case SIMSND_PICKUP:        AudioEvents_Pickup(); break;
        case SIMSND_USEITEM:       AudioEvents_UseItem(); break;
        case SIMSND_BATTERY:       AudioEvents_Battery(); break;
        case SIMSND_FLASHLIGHT:    AudioEvents_Flashlight(arg != 0); break;
        case SIMSND_CONSOLE_START: AudioEvents_ConsoleStart(); break;
        case SIMSND_UNLOCKED:      AudioEvents_Unlocked(); break;
        case SIMSND_COUNT_TICK:    AudioEvents_CountTick(arg); break;
        case SIMSND_COLLAPSE:      AudioEvents_Collapse(); break;
        case SIMSND_RELOAD:        AudioEvents_Reload(arg); break;
        case SIMSND_BREAK:         AudioEvents_Break(); break;
    }
}

// A note the server sent to this player (or one the phone worked out itself): the words, and the sound or flash that goes with it (net/net_note.h).
static void SessionNote(int note, int arg)
{
    char text[NET_FLOOR_TEXT];
    if (NetNote_Text(note, arg, text, sizeof text)) PlayUI_Toast(text);
    if (note == NOTE_BROKE) AudioEvents_Break();
    if (note == NOTE_USED && arg == ITEM_MEDKIT) healFlash = 1.0f;      // single play's green flash
}

static void ApplySimEvents(void)
{
    SimEvent ev;
    while (GameSim_PopEvent(&g_sim, &ev)) {
        switch (ev.kind) {
            case SIMEV_TOAST:       Hud_Toast(ev.text); break;
            case SIMEV_HIT:         hitMarker = 1.0f; break;
            case SIMEV_KILL:        killMarker = 1.0f; break;
            case SIMEV_FLOOR:       Lighting_BuildForFloor(g_sim.map, ev.arg); break;
            case SIMEV_FADE_IN:     fade = 1.0f; break;
            case SIMEV_RESET_AUDIO: AudioEvents_Reset(); break;
            case SIMEV_HEAL_FLASH:  healFlash = 1.0f; break;
            case SIMEV_SOUND:
                PlaySimSound(ev.sound, ev.arg);
                break;
        }
    }
}

// What the recipe says of the floor picked on the cheat panel (an integer roll of the floor's number and the tower).
static void FillRecipe(SoloCheatView *cv, uint32_t towerSeed)
{
    FgRecipe rec;
    GenerateRecipeFor(SoloCheat_Floor(), towerSeed, &rec);
    cv->recBoss = rec.kind == FLOOR_KIND_BOSS; cv->recSafe = rec.safe; cv->recRooms = rec.missionS + rec.missionM + rec.missionL + rec.special;
    cv->recLevels = rec.stackLevels;
    cv->recTheme = rec.theme;
}

// The single-play cheat panel's buttons (docs/cheats.md, "Single play"): what each one does is the sim's (GameSim_Cheat*, GameSim_JumpToFloor).
static int g_themeStep = 0, g_lastTheme = THEME_CORPORATE;      // the THEME button of the cheat panel: floral, fungal, mechanical, corporate, round again

static void DoSoloCheat(SoloCheatOp op)
{
    switch (op) {
        case SCO_GOD:        GameSim_CheatToggle(&g_sim, SIMCHEAT_GOD); break;
        case SCO_AMMO:       GameSim_CheatToggle(&g_sim, SIMCHEAT_AMMO); break;
        case SCO_STAMINA:    GameSim_CheatToggle(&g_sim, SIMCHEAT_STAMINA); break;
        case SCO_FAST:       GameSim_CheatToggle(&g_sim, SIMCHEAT_FAST); break;
        case SCO_HEAL:       GameSim_CheatHeal(&g_sim); break;
        case SCO_KILL:       GameSim_CheatKillAll(&g_sim); break;
        case SCO_PIPE:       GameSim_CheatGiveWeapon(&g_sim, WEAPON_PIPE); break;
        case SCO_PISTOL:     GameSim_CheatGiveWeapon(&g_sim, WEAPON_PISTOL); break;
        case SCO_SHOTGUN:    GameSim_CheatGiveWeapon(&g_sim, WEAPON_SHOTGUN); break;
        case SCO_RIFLE:      GameSim_CheatGiveWeapon(&g_sim, WEAPON_RIFLE); break;
        case SCO_TO_CONSOLE: GameSim_CheatToConsole(&g_sim); break;
        case SCO_TO_DOOR:    GameSim_CheatToDoor(&g_sim); break;
        case SCO_TO_STAIR:   GameSim_CheatToStair(&g_sim); break;
        case SCO_TO_BAY:       { static int n = 0; if (!GameSim_CheatToBay(&g_sim, n)) { n = 0; GameSim_CheatToBay(&g_sim, 0); } n = (n + 1) % CORNERS; } break;
        case SCO_TO_PORTAL:    { static int n = 0; if (!GameSim_CheatToPortal(&g_sim, n)) { n = 0; GameSim_CheatToPortal(&g_sim, 0); } n = (n + 1) % CORNERS; } break;
        case SCO_TO_ELEVATOR:  GameSim_CheatToElevator(&g_sim); break;
        case SCO_TO_GENERATOR: GameSim_CheatToGenerator(&g_sim); break;
        case SCO_POWER_ON:     GameSim_CheatPowerOn(&g_sim); break;
        case SCO_TO_SPAWN:     { static int room = 0; GameSim_CheatToSpawn(&g_sim, room); room = (room + 1) & 3; } break;
        case SCO_NEXT_STACK: SoloCheat_Select(GameSim_NextStackedFloor(&g_sim, SoloCheat_Floor()), SoloCheat_Size()); break;
        case SCO_NEXT_THEME: { static const int ORDER[4] = { THEME_FLORAL, THEME_FUNGAL, THEME_MECHANICAL, THEME_CORPORATE }; g_lastTheme = ORDER[g_themeStep]; g_themeStep = (g_themeStep + 1) & 3;
                               SoloCheat_Select(GameSim_NextThemedFloor(&g_sim, SoloCheat_Floor(), g_lastTheme), SoloCheat_Size()); } break;
        case SCO_GO:         GameSim_JumpToFloor(&g_sim, SoloCheat_Floor(), SoloCheat_Size()); SoloCheat_Close(); break;     // the lights are rebuilt by the SIMEV_FLOOR it queues
        default: break;
    }
}

static void DoInventoryTap(Vector2 tap)
{
    const InvUiResult r = InvUI_Tap(&g_sim.inv, tap);
    switch (r.action) {
        case INVUI_CLOSE:  g_sim.invOpen = false; break;
        case INVUI_SELECT: g_sim.inv.selected = (g_sim.inv.selected == r.slot) ? -1 : r.slot; break;
        case INVUI_USE:    GameSim_UseSlot(&g_sim, r.slot); break;
        case INVUI_EQUIP:  GameSim_EquipSlot(&g_sim, r.slot); break;
        case INVUI_DROP:   GameSim_DropSlot(&g_sim, r.slot); break;
        default: break;
    }
    ApplySimEvents();
}

// Longest step the simulation takes in one frame. A hitch or a tab switch must not
// turn into a jump across the map.
#define MAX_FRAME_DT 0.05f

// ---- The rules run 30 times a second ---------------------------------------------------------------------------
// The screen is drawn at whatever pace the display runs (60, 144 frames a second). The rules (movement, weapons, monsters, shots, the
// stair clock) step at a fixed 30 a second, so the game plays the same at any frame rate and a server can run the same steps.
//   every frame:  input, UI taps, turning the camera (aim never waits for a step), the sound and the flashlight, drawing
//   every step:   GameSim_Step(): everything that decides what happens (src/sim/game_sim.c)
// A press that comes and goes between two steps is kept until the next step takes it (input/input_latch.h), and the picture blends
// between the last two steps (the camera, the monsters, the shots). See docs/sim.md.
static FixedStep g_simStep;
static SimCmd g_simCmd;

// ---- The screens before the game: the lobby, and the character screen it opens -------------------------------------------------------
// The game starts on the lobby (src/lobby, docs/lobby.md). Nothing of the game runs behind these screens (no steps, no monsters, no clock): they
// are only buttons, cards and text. The lobby's CHOOSE CHARACTER opens the character screen (src/characters, docs/characters.md); choosing there,
// or BACK, returns to the lobby; PLAY SOLO starts the game as if it had just been loaded.
typedef enum { SCREEN_LOBBY = 0, SCREEN_CHARACTER, SCREEN_NET, SCREEN_GAME } AppScreen;
static AppScreen g_screen = SCREEN_LOBBY;
static Lobby g_lobby;
static LobbyBackend g_lobbyNet;
static CharSelect g_charSel;
static NetSession g_session;                 // a hosted or joined game (net/net_session.h); idle until the lobby starts one
static NetPlay g_netPlay;                    // walking in it: the fingers' commands and the view (net/net_play.h)
static bool g_walkBegun;                     // the walk's first frame has built the session's lighting
static PlayHands g_hands;                    // the player's own fists on a session's screen (lobby/play_hands.h)
static bool g_netBagOpen;                    // the inventory screen is up in a session (the bag is the server's; the screen only asks)
static int g_netBagSel = -1;                 // the slot highlighted on it, -1 for none
static Flashlight g_netTorch;                // a session's own flashlight on this screen: on and charge are the server's; the beam's swing and flicker are this screen's (cosmetic)
static bool g_netTorchWasOn;                 // for the switch's click
static float g_netTorchCharge;               // for the battery's click (the charge jumped up)
static RemoteAudio g_remoteAudio;            // what the other players of a session sound like (audio/remote_audio.h)
static float g_audVitLast = -1.0f;           // the sounds of a session beyond your own hands: health + extra last frame (-1: not known yet) ...
static bool  g_audWasUp;                     // ... whether you were up, ...
static int   g_audBag = -1, g_audGuns;       // ... what the bag and the hands held (a pickup is a rise), ...
static int   g_audExtra;                     // ... the extra health (a medkit is a jump up), ...
static bool  g_audStim;                      // ... and whether a stim shot was working (one starting)
static bool g_netLightingDirty;              // the lights were built for a session's floor: a new run rebuilds solo's
static float g_leaveArmed;                   // seconds left of a first press of the keyboard's leave

// What the player is called in a game they host or join: the chosen character's id ("" when there is no roster), and "STEVE'S TOWER" for the lobby.
static void ChosenCharacterId(char *out, size_t cap)
{
    const CharacterDef *c = Characters_Selected() >= 0 ? Characters_Get(Characters_Selected()) : NULL;
    snprintf(out, cap, "%s", c ? c->id : "");
}

static void HostedGameName(char *out, size_t cap)
{
    const CharacterDef *c = Characters_Selected() >= 0 ? Characters_Get(Characters_Selected()) : NULL;
    if (c) snprintf(out, cap, "%.15s'S TOWER", c->call); else snprintf(out, cap, "TOWER");
}

// The sound card opens after a touch or a key, and the first one happens on these screens.
static void MenuAudio(float dt, bool gesture)
{
    float lfx, lfz;
    GameSim_FlatForward(&g_sim, &lfx, &lfz);
    Audio_Update(dt, g_sim.player.camera.position, lfx, lfz, gesture);
}

static void BeginRun(void)
{
    g_screen = SCREEN_GAME;
    if (g_netLightingDirty) { Lighting_BuildForFloor(g_sim.map, g_sim.window.currentFloor); g_netLightingDirty = false; }   // a session's floor was the last one lit
    FixedStep_Init(&g_simStep, SIM_STEP_SECS, SIM_MAX_STEPS_PER_FRAME);   // the game starts from a clean clock
    SimCmd_Init(&g_simCmd);
    fade = 1.0f;                                                          // and fades in, as after a door
}

// A hosted or joined game starts with the player walking: the commands come from the fingers (net/net_play.h), the view starts facing the way the
// player does when they appear (yaw 0, as the floor's spawn faces), and the leave key has not been pressed.
static void BeginNetPlay(void)
{
    NetPlay_Init(&g_netPlay, 0.0f);
    NetSession_SetCommands(&g_session, NetPlay_CmdFn, &g_netPlay);
    g_leaveArmed = 0.0f;
    g_walkBegun = false;
}

static void LobbyFrame(void)
{
    float dt = GetFrameTime();
    if (dt > MAX_FRAME_DT) dt = MAX_FRAME_DT;
    GameConfig_Poll();                                    // the web build swaps the real characters.mdix in when the wasm is up
    Lobby_SetContext(&g_lobby, Characters_Count(), Characters_Selected() >= 0, NetSession_CanHost());

    InputMenu menu;
    Input_Menu(&menu);
    Vector2 tap = { 0 };
    if (Input_NewTap(&tap)) Lobby_Tap(&g_lobby, tap.x, tap.y);
    if (menu.step != 0) Lobby_Move(&g_lobby, menu.step);
    if (menu.confirm) Lobby_Press(&g_lobby);
    Lobby_Update(&g_lobby, &g_lobbyNet, GetTime() * 1000.0);
    MenuAudio(dt, menu.gesture);

    // A join in progress: the host answers (the game is joined), or does not (back to the list, with the reason).
    const double netNow = NetUdp_NowMs();
    if (g_lobby.screen == LOBBY_CONNECTING) {
        NetSession_Update(&g_session, netNow);
        if (g_session.state == NETS_PLAYING) { Lobby_BackHome(&g_lobby); g_screen = SCREEN_NET; }
        else if (g_session.state == NETS_FAILED) { Lobby_ConnectFailed(&g_lobby, g_session.error); NetSession_Leave(&g_session); }
    }

    char who[64], gameName[64];
    ChosenCharacterId(who, sizeof who);
    switch (Lobby_TakeWant(&g_lobby)) {
        case LOBBY_WANT_CHARACTER:
            CharSelect_Open(&g_charSel, Characters_Count(), Characters_Selected());
            g_screen = SCREEN_CHARACTER;
            break;
        case LOBBY_WANT_PLAY:
            BeginRun();
            break;
        case LOBBY_WANT_HOST: {
            HostedGameName(gameName, sizeof gameName);
            uint32_t seed = (uint32_t)netNow * 2654435761u;
            if (seed == 0) seed = 1;
            if (NetSession_HostMode(&g_session, NET_TRANSPORT_UDP, gameName, who, seed, g_lobby.mode, netNow)) { BeginNetPlay(); g_screen = SCREEN_NET; }
            else { Lobby_SetNotice(&g_lobby, g_session.error); NetSession_Leave(&g_session); }
            break;
        }
        case LOBBY_WANT_JOIN: {
            LobbyEntry target;
            if (!Lobby_JoinTarget(&g_lobby, &target)) break;
            if (NetSession_Join(&g_session, target.transportId, target.address, target.port, target.name, who, netNow)) { BeginNetPlay(); Lobby_BeginConnect(&g_lobby, target.name); }
            else { Lobby_SetNotice(&g_lobby, g_session.error); NetSession_Leave(&g_session); }
            break;
        }
        case LOBBY_WANT_CANCEL:
            NetSession_Leave(&g_session);
            break;
        default: break;
    }

    BeginDrawing();
        LobbyUI_Draw(&g_lobby, Input_Scheme() == INPUT_SCHEME_KEYBOARD);
    EndDrawing();
}

// A hosted or joined game. Until the game answers (the host's own connection to itself takes a frame or two) the screen says CONNECTING; then the
// player walks in the session's floor, sees the others, and leaves with the LEAVE button (or Tab twice on a keyboard). The game ending by itself
// (the host left, the connection was lost) returns to the lobby with the reason in red.
// The one cheat panel (hud/solo_cheats.h) in a session: what single play does itself, a session asks the server for. Floor changes and the
// power are everyone's; a "go to" moves only the player who tapped it.
static void DoSessionCheat(SoloCheatOp op)
{
    static int bay = 0, portal = 0, room = 0;          // the places that count up, tap by tap
    NetClient *c = &g_session.client;
    int ask = CHEAT_NONE, arg = 0;
    switch (op) {
        case SCO_GOD:          ask = CHEAT_GOD; break;
        case SCO_AMMO:         ask = CHEAT_INF_AMMO; break;
        case SCO_STAMINA:      ask = CHEAT_INF_STAMINA; break;
        case SCO_FAST:         ask = CHEAT_FAST; break;
        case SCO_HEAL:         ask = CHEAT_HEAL; break;
        case SCO_KILL:         ask = CHEAT_KILL_ALL; break;
        case SCO_PIPE:         ask = CHEAT_GIVE_PIPE; break;
        case SCO_PISTOL:       ask = CHEAT_GIVE_PISTOL; break;
        case SCO_SHOTGUN:      ask = CHEAT_GIVE_SHOTGUN; break;
        case SCO_RIFLE:        ask = CHEAT_GIVE_RIFLE; break;
        case SCO_TO_CONSOLE:   ask = CHEAT_TO_CONSOLE; break;
        case SCO_TO_DOOR:      ask = CHEAT_TO_PORTAL; break;
        case SCO_TO_STAIR:     ask = CHEAT_TO_STAIR; break;
        case SCO_TO_BAY:       ask = CHEAT_TO_BAY; arg = bay++; break;
        case SCO_TO_PORTAL:    ask = CHEAT_TO_PORTAL; arg = portal++; break;
        case SCO_TO_ELEVATOR:  ask = CHEAT_TO_ELEVATOR; break;
        case SCO_TO_GENERATOR: ask = CHEAT_TO_GENERATOR; break;
        case SCO_POWER_ON:     ask = CHEAT_POWER_ON; break;
        case SCO_TO_SPAWN:     ask = CHEAT_TO_SPAWN; arg = room++; break;
        case SCO_EXTRA:        ask = CHEAT_EXTRA; break;
        case SCO_RESTOCK:      ask = CHEAT_RESTOCK; break;
        case SCO_TO_CREATURE:  ask = CHEAT_TP_CREATURE; break;
        case SCO_DOWN:         ask = CHEAT_DOWN; break;
        case SCO_REVIVE:       ask = CHEAT_REVIVE; break;
        case SCO_NEXT_STACK:   SoloCheat_Select(Floor_NextStacked(c->floorSeed, SoloCheat_Floor()), SoloCheat_Size()); break;
        case SCO_NEXT_THEME: { static const int ORDER[4] = { THEME_FLORAL, THEME_FUNGAL, THEME_MECHANICAL, THEME_CORPORATE }; g_lastTheme = ORDER[g_themeStep]; g_themeStep = (g_themeStep + 1) & 3;
                               SoloCheat_Select(Floor_NextThemed(c->floorSeed, SoloCheat_Floor(), g_lastTheme), SoloCheat_Size()); } break;
        case SCO_GO:           ask = CHEAT_GO_FLOOR; arg = CheatFloor_Arg(SoloCheat_Floor(), SoloCheat_Size()); SoloCheat_Close(); break;
        default: break;
    }
    if (ask != CHEAT_NONE) NetClient_SendCheatArg(c, (uint8_t)ask, arg);
}

static void DrawSessionCheats(void)
{
    const NetClient *c = &g_session.client;
    if (!c->cheats) return;
    SoloCheatView cv = { 0 };
    if (c->cheatFlags & NET_CHEAT_GOD) cv.onMask |= 1u << SCO_GOD;
    if (c->cheatFlags & NET_CHEAT_INF_AMMO) cv.onMask |= 1u << SCO_AMMO;
    if (c->cheatFlags & NET_CHEAT_INF_STAMINA) cv.onMask |= 1u << SCO_STAMINA;
    if (c->cheatFlags & NET_CHEAT_FAST) cv.onMask |= 1u << SCO_FAST;
    cv.nowFloor = c->floorNumber; cv.nowSize = c->floorTiles ? c->floorTiles : MAP_WIDTH; cv.lastTheme = g_lastTheme;
    if (SoloCheat_IsOpen() && SoloCheat_Page() == SCP_FLOOR) FillRecipe(&cv, c->floorSeed);
    SoloCheat_Draw(&cv);
}

static void EndNet(bool notice)
{
    SoloCheat_SetSession(false);                          // the panel is single play's again
    SoloCheat_Reset(g_sim.window.currentFloor, g_sim.window.tiles);
    if (notice) Lobby_SetNotice(&g_lobby, g_session.error);
    NetSession_Leave(&g_session);
    Lobby_BackHome(&g_lobby);
    g_walkBegun = false;
    g_screen = SCREEN_LOBBY;
}

static void NetWaitFrame(void)
{
    float dt = GetFrameTime();
    if (dt > MAX_FRAME_DT) dt = MAX_FRAME_DT;
    InputMenu menu;
    Input_Menu(&menu);
    bool leave = menu.confirm;
    Vector2 tap = { 0 };
    if (Input_NewTap(&tap) && UiRect_Contains(SessionUI_Leave(), tap.x, tap.y)) leave = true;
    MenuAudio(dt, menu.gesture);
    NetSession_Update(&g_session, NetUdp_NowMs());

    if (leave) EndNet(false);
    else if (g_session.state == NETS_FAILED || g_session.state == NETS_ENDED) EndNet(true);

    BeginDrawing();
        SessionUI_Draw(&g_session, Input_Scheme() == INPUT_SCHEME_KEYBOARD);
    EndDrawing();
}

// A tap on the inventory screen of a session: what it asks for goes to the server with the next command (the server holds the bag).
static void DoSessionBagTap(Vector2 tap)
{
    Inventory bag;
    SessionBag_Fill(&g_session.client, &bag);
    bag.selected = g_netBagSel;
    const InvUiResult r = InvUI_Tap(&bag, tap);
    switch (r.action) {
        case INVUI_CLOSE:  g_netBagOpen = false; break;
        case INVUI_SELECT: g_netBagSel = (g_netBagSel == r.slot) ? -1 : r.slot; break;
        case INVUI_USE:    NetPlay_UseItem(&g_netPlay, (int)bag.slots[r.slot].item); break;
        case INVUI_DROP:   NetPlay_DropSlot(&g_netPlay, r.slot); g_netBagSel = -1; break;          // (the slot will be empty: nothing stays highlighted)
        default: break;                                              // (weapons are not in a session's bag, so nothing is equipped from it)
    }
}

static void NetWalkFrame(void)
{
    float dt = GetFrameTime();
    if (dt > MAX_FRAME_DT) dt = MAX_FRAME_DT;
    if (!g_walkBegun) {                                   // the first frame of the walk: the lights of the session's floor
        PlayUI_Begin(&g_session);
        PlayHands_Init(&g_hands);                         // the hands start as hands, as the server starts every player
        PlayFx_Reset();                                   // no tracers and no hit marker from an earlier game
        SoloCheat_SetSession(true);                       // the one cheat panel, in its session form, shut
        SoloCheat_Reset(g_session.client.floorNumber, g_session.client.floorTiles ? g_session.client.floorTiles : MAP_WIDTH);
        g_netBagOpen = false; g_netBagSel = -1; Hud_SetStatsOpen(false);           // and the bag closed, and the stats popup
        Flashlight_Init(&g_netTorch); g_netTorchWasOn = false; g_netTorchCharge = 0.0f;       // and the light off
        RemoteAudio_Reset(&g_remoteAudio); AudioEvents_Reset();                                // and the sounds of a new game
        g_audVitLast = -1.0f; g_audWasUp = false; g_audBag = -1; g_audGuns = 0; g_audExtra = 0; g_audStim = false;
        g_netLightingDirty = true;
        g_walkBegun = true;
    }
    const PlayerController *me = &g_session.client.player;

    // What the player wants this frame: the same controls as solo, with the buttons the walk has. LEAVE only takes taps.
    InputContext ictx = { 0 };
    ictx.dt = dt;
    ictx.aimMode = TC_DEFAULT_AIM_MODE;
    ictx.slideAvailable = NetPlay_SlideShown(me);
    ictx.diveAvailable = NetPlay_DiveShown(me) && !g_netBagOpen;
    ictx.walkOnly = g_netBagOpen;                          // with the bag open only walking is live, as in single play
    {   // USE, SWAP and RELOAD exist when there is something to use them on: the one answer the HUD draws from (lobby/touch_view.h)
        HudView tv = { 0 };
        SessionTouchView_Fill(&g_session.client, GetTime() * 1000.0, &g_quickUse, g_netBagOpen, &tv);
        if (!g_netBagOpen) PlayUI_FloorPrompt(&g_session, &tv);
        ictx.healUsable = tv.healShown && tv.healCount > 0 && !g_netBagOpen;
        ictx.healItem = tv.healItem;
        ictx.healSwapAvailable = tv.healSwapShown;
        ictx.lightAvailable = tv.hasTorch;                 // the LIGHT button, when there is a flashlight in the bag
        ictx.useAvailable = tv.useShown;
        ictx.wheelAvailable = tv.wheelShown;
        ictx.wheelCount = tv.wheelCount;
        for (int i = 0; i < WHEEL_MAX; ++i) ictx.wheelWeapon[i] = tv.wheelWeapon[i];
        ictx.reloadAvailable = tv.reloadShown;
        ictx.dropAvailable = tv.dropShown;
    }
    { const UiRect lv = SessionUI_Leave(); ictx.blocked[ictx.blockedCount++] = lv; }
    ictx.blocked[ictx.blockedCount++] = SessionUI_Inv();
    if (g_session.client.vit.status != NETV_AUDIENCE) ictx.blocked[ictx.blockedCount++] = SessionUI_Stats(g_session.client.cheats);                 // the STATS button, and the popup while it is open
    if (Hud_StatsOpen()) ictx.blocked[ictx.blockedCount++] = HudLayout_StatsPanel();
    if (g_session.client.cheats) ictx.blockedCount += SoloCheat_Blocked(&ictx.blocked[ictx.blockedCount], TC_MAX_BLOCKED - ictx.blockedCount);      // the cheat button, and the panel while it is open
    InputFrame in;
    Input_Update(&ictx, &in);
    NetPlay_SetSights(&g_netPlay, me->adsFov, me->aimBlend);   // the view turns less per pixel while zoomed in
    NetPlay_Input(&g_netPlay, &in, MAX_LOOK_PX);          // the view turns now; the commands go out at the tick
    const bool standing = me->alive && g_session.client.vit.status == NETV_ALIVE;       // not downed, not in the audience (docs/vitals.md)
    if (!standing) g_netBagOpen = false;
    if (in.healSwap) {                                    // the swap icon beside the heal button
        Inventory bag;
        SessionBag_Fill(&g_session.client, &bag);
        QuickUse_Swap(&g_quickUse, Inventory_Count(&bag, ITEM_MEDKIT), Inventory_Count(&bag, ITEM_STIM));
    }
    PlayHands_Sync(&g_hands, g_session.client.gear.w0, g_session.client.gear.w1, g_session.client.gear.cur, g_session.client.gear.mag, g_session.client.gear.cond, g_session.client.gear.ammo);   // what the server says is held
    const WeaponDef *shotDef = NULL;                                                              // a shot of the player's own this frame: its tracers are flown once the camera is known
    float shotSpread = 0.0f;
    {   // the player's own hands and guns: shown at once; the server judges the blow and the shot (net_server.c, RunHands)
        ArsenalEvents hev;
        const float spreadBefore = Arsenal_SpreadDeg(&g_hands.arsenal);                           // the spread a shot uses is the gun's from before it heated
        if (PlayHands_Update(&g_hands, dt, in.fire, in.reload, standing, &hev)) AudioEvents_Melee(false);
        if (hev.shot && hev.def) { AudioEvents_Shot((int)hev.def->id); shotDef = hev.def; shotSpread = Weapon_AimedSpreadDeg(hev.def, spreadBefore, PlayerAimAmount(me)); }   // the sights narrow it (the server's shot is narrowed the same way)
        if (hev.dryFire) AudioEvents_DryFire();
        if (hev.reloadStart) AudioEvents_Reload(0);
        if (hev.reloadRound) AudioEvents_Reload(1);
        if (hev.reloadDone && hev.def) AudioEvents_Reload(hev.def->reloadPerRound ? 3 : 2);
        // what single play says when a press does nothing: the phone knows all of it, so nothing is asked of the server
        const WeaponDef *held = Weapon_Def(g_hands.arsenal.current);
        if (standing && in.reload && !hev.reloadStart && held->kind == WEAPON_KIND_GUN && held->magSize > 0 && !g_hands.arsenal.reloading) {
            if (g_hands.arsenal.mag[g_hands.arsenal.current] >= held->magSize) SessionNote(NOTE_MAG_FULL, 0);
            else if (g_hands.arsenal.ammo <= 0) SessionNote(NOTE_NO_AMMO, 0);
        }
        if (standing && in.slide && PlayerSprintingForward(me) && me->stamina < STAMINA_SLIDE_COST) SessionNote(NOTE_TIRED_SLIDE, 0);
        if (standing && in.dive && PlayerDiveAvailable(me) && (me->exhausted || me->stamina < STAMINA_DIVE_COST)) SessionNote(NOTE_TIRED_DIVE, 0);
    }
    g_session.client.aimReady = standing && !g_netBagOpen && Arsenal_AimReady(&g_hands.arsenal);   // the sights need a gun in hand that is ready, and no screen over the game (single play's gate)
    {
        static bool prevFire = false;                                                          // the audience: a tap of fire watches the next player
        if (g_session.client.vit.status == NETV_AUDIENCE && in.fire && !prevFire) NetPlay_SpectateNext(&g_netPlay, &g_session.client);
        prevFire = in.fire;
    }

    bool leave = false;
    Vector2 tap = { 0 };
    if (Input_NewTap(&tap)) {
        SoloCheatOp cheatOp = SCO_NONE;
        if (g_netBagOpen) DoSessionBagTap(tap);           // the inventory screen is over everything: a tap outside it closes it
        else if (g_session.client.cheats && SoloCheat_Tap(tap.x, tap.y, &cheatOp)) { DoSessionCheat(cheatOp); Hud_SetStatsOpen(false); }    // the cheat panel (docs/cheats.md)
        else if (g_session.client.vit.status != NETV_AUDIENCE && UiRect_Contains(SessionUI_Stats(g_session.client.cheats), tap.x, tap.y)) { Hud_ToggleStats(); SoloCheat_Close(); }     // the STATS popup, as single play has it
        else if (Hud_StatsOpen() && UiRect_Contains(HudLayout_StatsClose(), tap.x, tap.y)) Hud_SetStatsOpen(false);
        else if (Hud_StatsOpen() && UiRect_Contains(HudLayout_StatsPanel(), tap.x, tap.y)) { /* the popup swallows a tap on itself */ }
        else if (standing && UiRect_Contains(SessionUI_Inv(), tap.x, tap.y)) { g_netBagOpen = true; SoloCheat_Close(); }
        else if (UiRect_Contains(SessionUI_Leave(), tap.x, tap.y)) leave = true;
    }
    if (in.inventoryToggle && standing) g_netBagOpen = !g_netBagOpen;                       // TAB or I, as in single play
    if (in.statsToggle && g_session.client.vit.status != NETV_AUDIENCE && !g_netBagOpen) { Hud_ToggleStats(); SoloCheat_Close(); }     // P, as in single play
    if (g_netBagOpen || g_session.client.vit.status == NETV_AUDIENCE) Hud_SetStatsOpen(false);
    if (in.leaveKey) { if (g_leaveArmed > 0.0f) leave = true; else g_leaveArmed = 3.0f; }     // BACKSPACE twice
    if (g_leaveArmed > 0.0f) g_leaveArmed -= dt;

    const double nowMs = NetUdp_NowMs();
    NetSession_Update(&g_session, nowMs);                 // runs the ticks that are due, asking NetPlay for each command
    if (leave) { EndNet(false); return; }
    if (g_session.state == NETS_FAILED || g_session.state == NETS_ENDED) { EndNet(true); return; }
    {   // what the server said since the last frame: messages, sounds and this player's notes, as single play has them
        NetFloorEvent ev[16];
        const int n = NetClient_TakeFloorEvents(&g_session.client, ev, 16);
        for (int i = 0; i < n; ++i) {
            if (ev[i].kind == 0) PlayUI_Toast(ev[i].text);
            else if (ev[i].kind == 1) PlaySimSound(ev[i].sound, ev[i].arg);
            else SessionNote(ev[i].sound, ev[i].arg);
        }
    }

    Camera3D cam;
    if (g_session.client.vit.status != NETV_AUDIENCE || !NetPlay_SpectateCamera(&g_netPlay, &g_session.client, nowMs, &cam))
        NetPlay_Camera(&g_netPlay, &g_session.client, &cam);       // the audience see through a teammate's eyes; everyone else through their own
    {
        const float fl = sqrtf((cam.target.x - cam.position.x) * (cam.target.x - cam.position.x) + (cam.target.z - cam.position.z) * (cam.target.z - cam.position.z));
        const float fx = fl > 0.0001f ? (cam.target.x - cam.position.x) / fl : 0.0f, fz = fl > 0.0001f ? (cam.target.z - cam.position.z) / fl : 1.0f;
        Audio_Update(dt, cam.position, fx, fz, in.gesture);
        AudioEvents_Movement(dt, PlayerSpeed(me), me->isGrounded, me->velocityY, me->sprinting, me->sliding, me->exhausted, me->alive);
    }
    Lighting_UpdateAround((float)GetTime(), cam.position.x, cam.position.z);
    {   // the flashlight: the server's on and charge, the beam's own swing and flicker; the click of the switch and of a battery going in
        const NetClientTorch *tc = &g_session.client.torch;
        const bool lit = standing && tc->on;
        if (lit != g_netTorchWasOn) AudioEvents_Flashlight(lit);
        if (tc->charge > g_netTorchCharge + 5.0f) AudioEvents_Battery();
        g_netTorchWasOn = lit; g_netTorchCharge = tc->charge;
        g_netTorch.on = lit; g_netTorch.charge = tc->charge;
        const Vector3 lookNow = { cam.target.x - cam.position.x, cam.target.y - cam.position.y, cam.target.z - cam.position.z };
        Flashlight_Update(&g_netTorch, dt, lookNow);
    }
    {   // the rest of the sounds (docs/audio.md): being hurt, the heartbeat and the death, picking up and using things, the air of the place, and the other players
        const int hp = g_session.client.vit.hp, extra = g_session.client.vit.extra;
        const bool upNow = g_session.client.vit.status == NETV_ALIVE;
        const float total = (float)(hp + extra);
        if (upNow && !g_audWasUp) AudioEvents_Reset();                                         // a new life: forget the edges and the timers
        if (g_audWasUp && g_audVitLast >= 0.0f && total < g_audVitLast - 1.0f) AudioEvents_Hurt();     // lost some (regenerating is silent)
        AudioEvents_Health((float)hp / 255.0f, upNow);
        AudioEvents_Ambience(upNow);
        {   // the ghouls' growl and skittering, single play's own, from what the screen already knows of them
            Vector3 awakeAt = { 0 };
            float awakeDist = 0.0f;
            const bool awake = g_session.client.vit.status != NETV_AUDIENCE && NetClient_NearestAwake(&g_session.client, nowMs, me->position, 40.0f, &awakeAt, &awakeDist);
            AudioEvents_Enemies(dt, awake, awakeAt, awakeDist);
        }
        int bagTotal = 0;
        for (int k = 0; k < NET_BAG_SLOTS; ++k) bagTotal += g_session.client.bag.count[k];
        const int guns = (g_session.client.gear.w0 != 0) + (g_session.client.gear.w1 != 0);
        if (g_audBag >= 0 && (bagTotal > g_audBag || guns > g_audGuns)) AudioEvents_Pickup();
        const bool stimNow = g_session.client.player.stimLeft > 0.0f;
        if (g_audVitLast >= 0.0f && (extra > g_audExtra + 100 || (stimNow && !g_audStim))) AudioEvents_UseItem();    // a medkit (a jump of extra health) or a stim shot starting
        g_audVitLast = total; g_audWasUp = upNow; g_audBag = bagTotal; g_audGuns = guns; g_audExtra = extra; g_audStim = stimNow;
        for (int rid = 0; rid < NET_MAX_PLAYERS; ++rid) {                                       // the other players: their steps, slides, jumps and swings, where they are
            if (rid == g_session.client.id) continue;
            Vector3 rp = { 0.0f, 0.0f, 0.0f }; float ry = 0.0f;
            const bool there = NetClient_RemoteView(&g_session.client, (uint8_t)rid, nowMs, &rp, &ry);
            RemoteSound rs[RA_MAX_OUT];
            const int rn = RemoteAudio_Frame(&g_remoteAudio, rid, there, rp, NetClient_RemoteFlags(&g_session.client, (uint8_t)rid), NetClient_RemoteAct(&g_session.client, (uint8_t)rid), dt, rs);
            for (int k = 0; k < rn; ++k) AudioEvents_Remote(&rs[k]);
            RemoteSound hs;
            if (RemoteAudio_Hurt(&g_remoteAudio, rid, there, NetClient_RemoteHurt(&g_session.client, (uint8_t)rid), rp, &hs)) AudioEvents_Remote(&hs);       // and the grunt of one who was hurt
        }
        RemoteSound due[RA_MAX_OUT];
        const int nd = RemoteAudio_Due(&g_remoteAudio, dt, due);                                // the pumps of other players' shotguns whose moment has come
        for (int k = 0; k < nd; ++k) AudioEvents_Remote(&due[k]);
    }
    {   // tracers and the hit marker (docs/net_shots.md): the player's own shot at once, other players' from the server, the creatures' bodies for them to end on
        if (shotDef) PlayFx_SpawnOwn(shotDef, &cam, &g_session.client.map, shotSpread);
        NetFxShot fx[8];
        const int nfx = NetClient_TakeFx(&g_session.client, fx, 8);
        for (int i = 0; i < nfx; ++i) {
            PlayFx_SpawnRemote(&fx[i]);
            RemoteSound rs;
            if (fx[i].shooter != g_session.client.id && RemoteAudio_Shot(&fx[i], &rs)) { AudioEvents_Remote(&rs); RemoteAudio_QueuePump(&g_remoteAudio, &fx[i]); }       // and the sound of another player's shot, where it was fired (a shotgun's pump follows)
        }
        uint8_t hc, kc; bool killed;
        NetClient_HitCounts(&g_session.client, &hc, &kc);
        if (PlayFx_NoteHits(hc, kc, &killed)) {                                                    // the server says an attack of theirs hurt a creature
            AudioEvents_HitMarker(killed);
            if (Weapon_Def(g_hands.arsenal.current)->kind != WEAPON_KIND_GUN) AudioEvents_MeleeLanded();
        }
        NetMonsterView views[NET_MAX_MONSTERS];
        PlayFx_SetBodies(views, NetClient_MonsterViews(&g_session.client, nowMs, views, NET_MAX_MONSTERS), g_session.client.map.seed, cam.position);
        PlayFx_Step(dt, &g_session.client.map);
    }
    float aimView = 0.0f, leanView = 0.0f;
    NetClient_BlendsAt(&g_session.client, NetClient_Alpha(&g_session.client), &aimView, &leanView);   // the sights between the last two ticks (the lean is in the camera already)
    (void)leanView;
    BeginDrawing();
        ClearBackground(BLACK);
        Highp_Begin();
        BeginMode3D(cam);
            ViewClip_Apply(&cam, WORLD_NEAR, WORLD_FAR);
            PlayUI_Draw3D(&g_session, &cam, nowMs, standing ? &g_netTorch : NULL);
            Highp_FlashlightOff();
            DrawProjectilesSystem(cam.position);                                                  // the tracers: light that adds to what is behind it, after everything opaque
            if (standing) {                                   // the hands, over everything else in the 3D view, as in single play (not downed, not in the audience)
                const AimFrame aim = Aim_FromCamera(&cam);
                static float strafeSway = 0.0f;                                                    // aimed and moving sideways, the gun tilts a little toward the move (as in single play)
                strafeSway = Viewmodel_StrafeSwayStep(strafeSway, PlayerStrafe01(me), dt);
                Viewmodel_DrawAimedSway(&g_hands.arsenal, &aim, PlayHands_Walk01(PlayerSpeed(me), PLAYER_WALK_SPEED, me->isGrounded), (float)GetTime(), Lighting_AtPoint(me->position),
                                        PlayerAimEase(aimView), strafeSway);
            }
        EndMode3D();
        PlayUI_DrawTags(&g_session, &cam, nowMs);
        PlayUI_DrawOverlay(&g_session, Input_Scheme() == INPUT_SCHEME_KEYBOARD, g_leaveArmed > 0.0f, &g_quickUse, g_netBagOpen, Hud_StatsOpen());
        DrawSessionCheats();                              // over everything: the cheat panel, when the server allows cheats
        {   // the bag: its button while it is closed, the same screen single play has while it is open
            Inventory bag;
            SessionBag_Fill(&g_session.client, &bag);
            if (g_netBagOpen) {
                bag.selected = g_netBagSel;
                const NetClientGear *g = &g_session.client.gear;
                InvLoadout lo = { (WeaponId)g->cur, 0u, (g->w0 != 0) + (g->w1 != 0), ARSENAL_MAX_EQUIPPED, (1u << ITEM_FLASHLIGHT) | (1u << ITEM_BATTERY) };   // neither does anything in a session yet
                InvUI_Draw(&bag, &lo);
            } else if (standing) { const UiRect ib = SessionUI_Inv(); InvUI_DrawOpenButtonAt(&bag, (Rectangle){ ib.x, ib.y, ib.w, ib.h }, false); }
        }
        if (healFlash > 0.0f) { DrawRectangle(0, 0, screenWidth, screenHeight, Fade((Color){ 60, 220, 100, 255 }, 0.22f * healFlash)); healFlash -= dt * 2.0f; }
        {   // the hit marker: white for a hit, red for a kill
            float hitM, killM;
            PlayFx_Marker(dt, &hitM, &killM);
            if (standing) ScreenFx_DrawCrosshairAimed(screenWidth, screenHeight, PlayerAimEase(aimView));     // the dot, fainter the further into the sights (single play has it; a session had none)
            ScreenFx_DrawHitMarker(screenWidth, screenHeight, hitM, killM);
        }
        Highp_End();
    EndDrawing();
}

static void NetFrame(void)
{
    if (g_session.state == NETS_PLAYING) NetWalkFrame();
    else NetWaitFrame();
}

static void SelectFrame(void)
{
    float dt = GetFrameTime();
    if (dt > MAX_FRAME_DT) dt = MAX_FRAME_DT;
    GameConfig_Poll();                                    // the web build swaps the real characters.mdix in when the wasm is up
    CharSelect_Resync(&g_charSel, Characters_Count());

    InputMenu menu;
    Input_Menu(&menu);
    Vector2 tap = { 0 };
    if (Input_NewTap(&tap)) CharSelect_Tap(&g_charSel, tap.x, tap.y);
    if (menu.step != 0) CharSelect_Move(&g_charSel, menu.step);
    if (menu.confirm) CharSelect_Press(&g_charSel);
    MenuAudio(dt, menu.gesture);

    if (g_charSel.done) {
        const CharacterDef *c = Characters_Get(g_charSel.focus);
        if (c) Characters_Select(c->id);
        g_screen = SCREEN_LOBBY;
    } else if (g_charSel.back) {
        g_screen = SCREEN_LOBBY;
    }

    BeginDrawing();
        CharSelectUI_Draw(&g_charSel, Input_Scheme() == INPUT_SCHEME_KEYBOARD);
    EndDrawing();
}

static void Frame(void)
{
    // A session has no props yet (the server has none), so while one is on, the player's movement must not meet solo's: see obstacles.h.
    Obstacles_Suspend(g_session.state == NETS_CONNECTING || g_session.state == NETS_PLAYING);
    if (g_screen == SCREEN_LOBBY) { LobbyFrame(); return; }
    if (g_screen == SCREEN_CHARACTER) { SelectFrame(); return; }
    if (g_screen == SCREEN_NET) { NetFrame(); return; }
    const double tFrame0 = GetTime();
    const float rawDt = GetFrameTime();
    float dt = rawDt;
    if (dt > MAX_FRAME_DT) dt = MAX_FRAME_DT;
    GameConfig_Poll();                // swaps in the .mdix files as soon as the DixScript wasm has started (web builds)

    int nearDoor, nearPickup, nearElev; bool nearConsole, nearGen;
    GameSim_FindNear(&g_sim, &nearDoor, &nearPickup, &nearConsole);
    GameSim_FindNearSites(&g_sim, &nearGen, &nearElev);

    // Taps this frame: the STATS button and popup, the INV button, the inventory screen.
    const bool wasOpen = g_sim.invOpen;
    Vector2 tap = { 0 };
    const bool tapped = Input_NewTap(&tap);
    SoloCheatOp soloOp = SCO_NONE;
    const bool soloUsed = TOWER_CHEATS && tapped && !wasOpen && SoloCheat_Tap(tap.x, tap.y, &soloOp);       // the CHEAT button and its panel (docs/cheats.md, "Single play")
    if (soloUsed) { DoSoloCheat(soloOp); if (SoloCheat_IsOpen()) Hud_SetStatsOpen(false); }
    else if (tapped && Hud_HandleTap(tap, wasOpen)) { /* the HUD used it */ }
    else if (tapped && !wasOpen && CheckCollisionPointRec(tap, InvUI_OpenButton())) g_sim.invOpen = true;
    else if (tapped && wasOpen) DoInventoryTap(tap);
    if (g_sim.invOpen) { Hud_SetStatsOpen(false); SoloCheat_Close(); }
    Hud_Update(dt);
    ApplySimEvents();                 // what a tap on the inventory did

    bool useAvailable = (nearDoor >= 0 || nearPickup >= 0 || nearConsole || nearGen || nearElev > 0) && !g_sim.invOpen;

    // What the player wants this frame, from whatever the platform has: fingers, mouse, keyboard (src/input). The context says
    // which controls are live: nothing while a door opens or the player is dead, only walking with the inventory open,
    // and a button only when it has something to act on.
    InputContext ictx = { 0 };
    ictx.dt = dt;                                     // the joystick style of fire pad aims at a rate, so it needs the frame's time
    ictx.aimMode = TC_DEFAULT_AIM_MODE;               // how the fire pad aims (a setting, once there is a settings screen)
    ictx.locked = g_sim.seq != SEQ_NONE || !g_sim.player.alive;
    ictx.walkOnly = g_sim.invOpen;
    ictx.useAvailable = useAvailable;
    WeaponWheel wheel;                                                            // the weapon button: a tap swaps, a hold opens the wheel (the fists and the weapons held: ui/weapon_wheel.h, the entries a session fills the same way)
    { NetOwnerState og; NetGear_Wire(&g_sim.arsenal, &og); WeaponWheel_Fill(&wheel, og.w0, og.w1, og.cur); }
    ictx.wheelAvailable = wheel.n > 1;
    ictx.wheelCount = wheel.n;
    for (int i = 0; i < WHEEL_MAX; ++i) ictx.wheelWeapon[i] = wheel.weapon[i];
    ictx.lightAvailable = Inventory_Has(&g_sim.inv, ITEM_FLASHLIGHT);
    ictx.slideAvailable = GameSim_SlideButtonShown(&g_sim);
    ictx.reloadAvailable = Arsenal_CanReload(&g_sim.arsenal) && g_sim.player.alive;
    ictx.diveAvailable = GameSim_DiveButtonShown(&g_sim) && !g_sim.invOpen;       // in the air after a sprinting jump
    QuickUseView quick;                                                           // the heal button: always there, uses the medkit or the stim shot that is selected (inventory/quick_use.h, the same answer a session's HUD will get)
    const int medkits = Inventory_Count(&g_sim.inv, ITEM_MEDKIT), stims = Inventory_Count(&g_sim.inv, ITEM_STIM);
    QuickUse_Fill(&g_quickUse, &quick, g_sim.player.alive && g_sim.seq == SEQ_NONE && !g_sim.invOpen, medkits, stims,
                  g_sim.vit.extra >= VitalsConfig_Get()->maxExtra, g_sim.player.stimLeft > 0.0f);     // (a medkit is extra health: nothing to use one on when that is full)
    ictx.healUsable = quick.usable;
    ictx.healItem = (int)quick.item;
    ictx.healSwapAvailable = quick.canSwap;
    ictx.blockedCount = Hud_BlockedRects(ictx.blocked, TC_MAX_BLOCKED - 1);
    if (TOWER_CHEATS) ictx.blockedCount += SoloCheat_Blocked(&ictx.blocked[ictx.blockedCount], TC_MAX_BLOCKED - 1 - ictx.blockedCount);      // the CHEAT button, and the panel while it is open
    {
        const Rectangle ib = InvUI_OpenButton();
        ictx.blocked[ictx.blockedCount++] = (UiRect){ ib.x, ib.y, ib.width, ib.height };
    }
    InputFrame in;
    Input_Update(&ictx, &in);
    if (in.healSwap) QuickUse_Swap(&g_quickUse, medkits, stims);                 // the swap icon: the next frame's button uses the other kind
    if (in.inventoryToggle) g_sim.invOpen = !g_sim.invOpen;
    if (in.statsToggle && !g_sim.invOpen) Hud_ToggleStats();
    if (Hud_StatsOpen()) SoloCheat_Close();                                       // the two panels share a place: one at a time
    SimCmd_Add(&g_simCmd, &in);                       // the rules take it at the next step

    // Aim: turned every frame, so it never waits for a step. Size of this frame's look movement as the input gave it, for the
    // frame graph, then capped.
    Vector2 lookDelta = in.look;
    const float lookRaw = sqrtf(lookDelta.x * lookDelta.x + lookDelta.y * lookDelta.y);
    if (lookRaw > MAX_LOOK_PX) lookDelta = Vector2Scale(lookDelta, MAX_LOOK_PX / lookRaw);
    FrameGraph_Push(rawDt * 1000.0f, lookRaw);
    if (g_sim.seq == SEQ_NONE && g_sim.player.alive) PlayerApplyLook(&g_sim.player, lookDelta);
    PlayerSyncCamera(&g_sim.player);                        // the camera's direction follows; its position is as the last step left it

    const double tInput = GetTime();
    // The rules: as many fixed steps as the time since the last frame is worth (a stall is capped, and the rest dropped).
    const int steps = FixedStep_Advance(&g_simStep, rawDt);
    for (int i = 0; i < steps; ++i) GameSim_Step(&g_sim, SimCmd_Take(&g_simCmd));
    ApplySimEvents();
    const double tSim = GetTime();
    const float alpha = FixedStep_Alpha(&g_simStep);  // how far the next step has got: the picture is blended that far

    // What the steps changed, as the screen and the speakers see it.
    GameSim_FindNear(&g_sim, &nearDoor, &nearPickup, &nearConsole);
    GameSim_FindNearSites(&g_sim, &nearGen, &nearElev);
    useAvailable = (nearDoor >= 0 || nearPickup >= 0 || nearConsole || nearGen || nearElev > 0) && !g_sim.invOpen;

    // The flashlight: drains while on, flickers when low, and its beam follows where the camera looks (every frame, so the beam
    // is never behind the view; its charge drains by time, so the frame rate does not change it).
    GameSim_TorchFrame(&g_sim, dt);
    ApplySimEvents();

    // Sound: where the listener is, then what the body is doing (footsteps, jump, landing, slide, heartbeat).
    {
        float lfx, lfz;
        GameSim_FlatForward(&g_sim, &lfx, &lfz);
        Audio_Update(dt, g_sim.player.camera.position, lfx, lfz, in.gesture);             // a browser opens the sound card only after a touch or a key
        AudioEvents_Movement(dt, sqrtf(g_sim.player.moveVel.x * g_sim.player.moveVel.x + g_sim.player.moveVel.z * g_sim.player.moveVel.z), g_sim.player.isGrounded, g_sim.player.velocityY,
                             g_sim.player.sprinting, g_sim.player.sliding, g_sim.player.exhausted, g_sim.player.alive);
        AudioEvents_Health(g_sim.vit.hp / VitalsConfig_Get()->maxHealth, g_sim.player.alive);
        AudioEvents_Ambience(g_sim.player.alive);
        Vector3 awakeAt = { 0 };
        float awakeDist = 0.0f;
        const bool awake = g_sim.player.alive && Enemies_NearestAwake(g_sim.player.position, 40.0f, &awakeAt, &awakeDist);
        AudioEvents_Enemies(dt, awake, awakeAt, awakeDist);
    }

    // Screen effects that fade by the clock, not by the step.
    if (fade > 0.0f) fade -= dt * 1.6f;
    hitMarker -= dt / HIT_MARKER_SECS;   if (hitMarker < 0.0f) hitMarker = 0.0f;
    killMarker -= dt / KILL_MARKER_SECS; if (killMarker < 0.0f) killMarker = 0.0f;
    if (healFlash > 0.0f) healFlash -= dt * 2.0f;
    {   // where the collapse of the floor has got to, for the renderer
        float cx, cz, cr;
        FloorGame_CollapseWave(&g_sim.floorGame, &cx, &cz, &cr);
        float centresX[4], centresZ[4];
        const int centres = FloorGame_CollapseCentres(&g_sim.floorGame, centresX, centresZ);      // one per portal: the floor is held up by the nearest (round R5)
        DrawFloorMapCollapseMulti(centresX, centresZ, centres, cr);
    }

    // Drawn between the last two steps: the camera, the monsters and the shots are blended that far from where the last step began.
    Enemies_SetRenderAlpha(alpha);
    Projectiles_SetRenderLag((1.0f - alpha) * SIM_STEP_SECS);
    Camera3D viewCam = g_sim.player.camera;
    // Aiming down sights and leaning are blended between steps like the eye: the field of view, the tilt and the hands' pose all
    // move smoothly through the 0.2 s they take, not in 30 Hz jumps.
    const float aimView = g_sim.prevAim + (g_sim.player.aimBlend - g_sim.prevAim) * alpha;
    const float leanView = g_sim.prevLean + (g_sim.player.leanBlend - g_sim.prevLean) * alpha;
    {
        const Vector3 dir = Vector3Subtract(g_sim.player.camera.target, g_sim.player.camera.position);
        viewCam.position = Vector3Lerp(g_sim.prevEye, g_sim.player.camera.position, alpha);
        viewCam.target = Vector3Add(viewCam.position, dir);
        viewCam.fovy = PlayerViewFov(&g_sim.player, aimView);
        viewCam.up = PlayerViewUp(Vector3Normalize(dir), leanView);
    }
    {   // The picture jolts with each shot. Only the picture: shots leave from the player's own camera, in the simulation.
        float kickPitch, kickYaw;
        Viewmodel_CameraKick((float)GetTime(), &kickPitch, &kickYaw);
        Vector3 dir = Vector3Subtract(viewCam.target, viewCam.position);
        const Vector3 right = Vector3Normalize(Vector3CrossProduct(dir, viewCam.up));
        dir = Vector3RotateByAxisAngle(dir, right, kickPitch);
        dir = Vector3RotateByAxisAngle(dir, viewCam.up, -kickYaw);
        viewCam.target = Vector3Add(viewCam.position, dir);
    }
    const AimFrame viewAim = Aim_FromCamera(&viewCam);

    const double tAi = GetTime();
    const double tLight0 = GetTime();
    Lighting_UpdateAround((float)GetTime(), viewCam.position.x, viewCam.position.z);
    SubNote(SUB_LIGHT, tLight0, GetTime());
    BeginDrawing();
        ClearBackground(BLACK);
        Highp_Begin();                    // from here on, vertex math is 32 bit even on a phone (see ui/highp_shader.h)

        BeginMode3D(viewCam);
            ViewClip_Apply(&viewCam, WORLD_NEAR, WORLD_FAR);
            // Only what is inside a cone around where the camera looks is drawn, up or down as well as sideways.
            Vector3 look = { viewCam.target.x - viewCam.position.x, viewCam.target.y - viewCam.position.y,
                             viewCam.target.z - viewCam.position.z };
            // The flashlight: held a little to the right of and below the eye. The renderer keeps the dark surfaces the beam reaches,
            // and the beam shader lights them (or, with no shader, a soft glow stands in).
            const Vector3 torchPos = { viewCam.position.x + viewAim.forward.x * 0.10f + viewAim.right.x * 0.12f - viewAim.up.x * 0.08f,
                                       viewCam.position.y + viewAim.forward.y * 0.10f + viewAim.right.y * 0.12f - viewAim.up.y * 0.08f,
                                       viewCam.position.z + viewAim.forward.z * 0.10f + viewAim.right.z * 0.12f - viewAim.up.z * 0.08f };
            if (g_sim.torch.level > 0.0f) {
                const FlashlightConfig *fc = Flashlight_Config();
                Highp_SetFlashlight(torchPos, g_sim.torch.dir, cosf(fc->beamInnerDeg * DEG2RAD), cosf(fc->beamOuterDeg * DEG2RAD), fc->range, fc->strength * g_sim.torch.level, fc->tint);
            }
            DrawFloorMapFlashlight(&g_sim.torch, torchPos, !Highp_FlashlightAvailable());
            const double tWorld0 = GetTime();
            DrawFloorMapView(g_sim.map, viewCam.position, look, 0.0f);
            SubNote(SUB_WORLD, tWorld0, GetTime());
            const double tEnts0 = GetTime();
            DrawObstaclesSystem();
            Pickups_Draw(viewCam.position, (float)GetTime(), Lighting_AtPoint);
            DrawEnemiesSystem(g_sim.player.position); // Render the enemies, with attack and hit animations
            Swarm_Draw(&g_sim.swarm, viewCam.position, alpha);     // the worm swarm and, as a thin red frame, its health box

            DrawStairs(g_sim.map, g_sim.portalOpen, g_sim.player.position);
            FloorGame_Draw(&g_sim.floorGame, g_sim.player.position, (float)GetTime());
            Highp_FlashlightOff();                              // the tracers, the hands and the screen are not lit by the beam
            DrawProjectilesSystem(viewCam.position);      // light that adds to what is behind it: after everything opaque
            SubNote(SUB_ENTS, tEnts0, GetTime());
            // The hands and what they hold, over everything else in the 3D view.
            const double tHands0 = GetTime();
            if (g_sim.player.alive) {
                const float walk01 = PlayerSpeed(&g_sim.player) / PLAYER_WALK_SPEED > 1.5f ? 1.5f : PlayerSpeed(&g_sim.player) / PLAYER_WALK_SPEED;
                // Aimed and moving left or right, the gun tilts a little toward the move (eased over a tenth of a second).
                static float strafeSway = 0.0f;
                strafeSway = Viewmodel_StrafeSwayStep(strafeSway, PlayerStrafe01(&g_sim.player), dt);
                Viewmodel_DrawAimedSway(&g_sim.arsenal, &viewAim, g_sim.player.isGrounded ? walk01 : 0.0f, (float)GetTime(), Lighting_AtPoint(g_sim.player.position),
                                        PlayerAimEase(aimView), strafeSway);
            }
            SubNote(SUB_HANDS, tHands0, GetTime());
        EndMode3D();
        const double tScene = GetTime();

        ScreenFx_DrawHealthEffects(screenWidth, screenHeight, g_sim.vit.hp / VitalsConfig_Get()->maxHealth,
                                   g_sim.player.hitFlash, (float)GetTime());
        if (healFlash > 0.0f) DrawRectangle(0, 0, screenWidth, screenHeight, Fade((Color){ 60, 220, 100, 255 }, 0.22f * healFlash));
        ScreenFx_DrawCrosshairAimed(screenWidth, screenHeight, PlayerAimEase(aimView));
        ScreenFx_DrawHitMarker(screenWidth, screenHeight, hitMarker, killMarker);

        if (fade > 0.0f) DrawRectangle(0, 0, screenWidth, screenHeight, Fade(BLACK, fade > 1.0f ? 1.0f : fade));
        if (g_sim.fadeOut > 0.0f) DrawRectangle(0, 0, screenWidth, screenHeight, Fade(BLACK, g_sim.fadeOut > 1.0f ? 1.0f : g_sim.fadeOut));

        if (!g_sim.player.alive) {
            const float a = g_sim.deathT / DEATH_FADE_SECS;
            DrawRectangle(0, 0, screenWidth, screenHeight, Fade(BLACK, a > 1.0f ? 1.0f : a));
            if (a > 0.5f) {
                const int tw = MeasureText("YOU DIED", 48);
                DrawText("YOU DIED", (screenWidth - tw) / 2, screenHeight / 2 - 30, 48, Fade((Color){ 190, 20, 20, 255 }, a > 1.0f ? 1.0f : (a - 0.5f) * 2.0f));
            }
        }

        // Everything drawn over the view that is not a screen effect: the touch controls, the STATS button and popup, the prompt, the toast.
        {
            HudView hv = { 0 };
            hv.alive = g_sim.player.alive; hv.sprinting = g_sim.player.sprinting; hv.sliding = g_sim.player.sliding; hv.exhausted = g_sim.player.exhausted;
            hv.hp = g_sim.vit.hp; hv.maxHp = VitalsConfig_Get()->maxHealth;
            hv.stamina01 = g_sim.player.stamina / PLAYER_STAMINA_MAX;
            hv.stim01 = g_sim.player.stimTotal > 0.0f ? g_sim.player.stimLeft / g_sim.player.stimTotal : 0.0f;
            hv.exhaustRecover01 = STAMINA_EXHAUST_RECOVER / PLAYER_STAMINA_MAX;
            hv.tooTiredToSlide = g_sim.player.stamina < STAMINA_SLIDE_COST;
            const WeaponDef *held = Weapon_Def(g_sim.arsenal.current);
            hv.weaponName = held->name; hv.weaponIsGun = held->kind == WEAPON_KIND_GUN; hv.weaponIsMelee = held->kind == WEAPON_KIND_MELEE;
            hv.ammo = g_sim.arsenal.ammo; hv.weaponDry = g_sim.arsenal.dry > 0.0f; hv.weaponsOwned = Arsenal_OwnedCount(&g_sim.arsenal);
            hv.magSize = held->kind == WEAPON_KIND_GUN ? held->magSize : 0;
            hv.mag = hv.magSize > 0 ? g_sim.arsenal.mag[g_sim.arsenal.current] : 0;
            hv.reloading = g_sim.arsenal.reloading; hv.reloadFrac = Arsenal_ReloadFraction(&g_sim.arsenal);
            hv.magEmpty = hv.magSize > 0 && hv.mag <= 0;
            hv.diveShown = ictx.diveAvailable;
            hv.wheelShown = wheel.n > 1; hv.wheelCount = wheel.n; hv.wheelCurrent = wheel.current;
            for (int i = 0; i < WHEEL_MAX; ++i) hv.wheelWeapon[i] = wheel.weapon[i];
            hv.healShown = true; hv.healItem = (int)quick.item; hv.healCount = quick.count; hv.healSwapShown = quick.canSwap; hv.healUseful = quick.useful; hv.healBusy = quick.busy;
            hv.tooTiredToDive = g_sim.player.exhausted || g_sim.player.stamina < STAMINA_DIVE_COST;
            hv.reloadShown = g_sim.player.alive && !g_sim.invOpen && (Arsenal_CanReload(&g_sim.arsenal) || g_sim.arsenal.reloading);
            hv.weaponWears = held->kind == WEAPON_KIND_MELEE && held->durability > 0;
            hv.weaponCondition = Arsenal_Condition(&g_sim.arsenal, g_sim.arsenal.current);
            hv.durabilityLeft = hv.weaponWears ? held->durability - g_sim.arsenal.wear[g_sim.arsenal.current] : 0;
            hv.hasTorch = Inventory_Has(&g_sim.inv, ITEM_FLASHLIGHT); hv.torchOn = g_sim.torch.on; hv.torchLow = Flashlight_IsLow(&g_sim.torch);
            hv.torchFlat = g_sim.torch.charge <= 0.0f; hv.torchFraction = Flashlight_Fraction(&g_sim.torch);
            hv.torchSecs = g_sim.torch.charge; hv.torchLevel = g_sim.torch.level;
            hv.floorNumber = g_sim.window.currentFloor; hv.enemies = CountActiveEnemies() + (Swarm_Alive(&g_sim.swarm) ? 1 : 0);
            char floorInfo[112];
            snprintf(floorInfo, sizeof floorInfo, "try %d route %d walls %d pillars %d open %d%% gen %uus%s", g_sim.map->attempts, g_sim.map->pathLength,
                     g_sim.map->partitions, g_sim.map->pillars, (int)(g_sim.map->walkableFraction * 100.0f), (unsigned)g_sim.map->genMicros, g_sim.map->usedFallback ? "  FALLBACK" : "");
            hv.floorInfo = floorInfo;
            hv.useShown = useAvailable;
            if (useAvailable) {
                hv.useLocked = (nearDoor >= 0 && !FloorGame_PortalOpen(&g_sim.floorGame)) || (nearDoor < 0 && nearPickup < 0 && nearElev == 3);
                hv.useLabel = hv.useLocked ? "LOCKED" : "PORTAL";
                if (nearDoor < 0 && nearPickup >= 0) {
                    static char pick[40];
                    snprintf(pick, sizeof pick, "PICKUP\n%s", Pickup_Label(Pickups_Get(nearPickup)->kind));
                    hv.useLabel = pick;
                } else if (nearDoor < 0 && nearElev == 1) {
                    hv.useLabel = "OPEN\nELEVATOR";
                } else if (nearDoor < 0 && nearElev == 2) {
                    hv.useLabel = "CLOSE\nDOOR";                   // the button inside the car
                } else if (nearDoor < 0 && nearGen) {
                    hv.useLabel = "HOLD\nGENERATOR";
                } else if (nearDoor < 0) {
                    hv.useLabel = "HOLD\nUNLOCK";                  // the stair clock's console
                }
            }
            hv.slideShown = GameSim_SlideButtonShown(&g_sim); hv.invOpen = g_sim.invOpen;
            hv.characterName = Characters_SelectedCall();
            hv.stairPhase = FloorGame_Phase(&g_sim.floorGame); hv.consoleProgress = FloorGame_ConsoleProgress(&g_sim.floorGame); hv.consoleHeld = FloorGame_ConsoleHeld(&g_sim.floorGame);
            hv.stairCountdown = FloorGame_CountdownLeft(&g_sim.floorGame); hv.collapseLeft01 = FloorGame_CollapseLeft01(&g_sim.floorGame);
            hv.debug = (HudDebug){ g_depthBits, g_msaaSamples, { subMs[SUB_LIGHT], subMs[SUB_WORLD], subMs[SUB_ENTS], subMs[SUB_HANDS] } };
            Hud_Draw(&hv);
            if (g_sim.player.alive && g_sim.vit.extra > 0.0f) HudExtra_Draw(g_sim.vit.extra / VitalsConfig_Get()->maxExtra);       // the extra health, a bar above the stamina bar while there is some (docs/vitals.md)
            if (TOWER_CHEATS && !g_sim.invOpen) {
                SoloCheatView cv = { 0 };
                if (g_sim.cheat & SIMCHEAT_GOD) cv.onMask |= 1u << SCO_GOD;
                if (g_sim.cheat & SIMCHEAT_AMMO) cv.onMask |= 1u << SCO_AMMO;
                if (g_sim.cheat & SIMCHEAT_STAMINA) cv.onMask |= 1u << SCO_STAMINA;
                if (g_sim.cheat & SIMCHEAT_FAST) cv.onMask |= 1u << SCO_FAST;
                cv.nowFloor = g_sim.window.currentFloor; cv.nowSize = g_sim.window.tiles; cv.lastTheme = g_lastTheme;
                if (SoloCheat_IsOpen() && SoloCheat_Page() == SCP_FLOOR) FillRecipe(&cv, g_sim.window.towerSeed);
                SoloCheat_Draw(&cv);
            }
        }

        if (g_sim.invOpen) {
            InvLoadout lo = { g_sim.arsenal.current, 0u, Arsenal_EquippedCount(&g_sim.arsenal), ARSENAL_MAX_EQUIPPED, 0u };
            for (int w = WEAPON_HANDS + 1; w < WEAPON_COUNT; ++w) if (g_sim.arsenal.owned[w]) lo.equippedMask |= 1u << w;
            InvUI_Draw(&g_sim.inv, &lo);
        }
        else         InvUI_DrawOpenButton(&g_sim.inv, false);

    const double tUi = GetTime();
    Highp_End();
    EndDrawing();
    const double tEnd = GetTime();

    // Where our own time went this frame, in ms. Late frames with small numbers here were
    // held up outside the game.
    const float stages[FRAME_STAGES] = {
        (float)((tInput - tFrame0) * 1000.0), (float)((tSim - tInput) * 1000.0), (float)((tAi - tSim) * 1000.0),
        (float)((tScene - tAi) * 1000.0), (float)((tUi - tScene) * 1000.0), (float)((tEnd - tUi) * 1000.0)
    };
    FrameGraph_PushStages(stages);

}

int main(void)
{
    // Smooths polygon edges and the thin corner lines, which crawl visibly while turning.
    // A phone's browser may ignore the request; nothing breaks if it does.
    SetConfigFlags(FLAG_MSAA_4X_HINT);
    InitWindow(screenWidth, screenHeight, "Tower of Babylon - Horror Game Show");
    TowerGindema_Init();              // build/link/runtime self-test only -- see src/security/tower_gindema.h
    Input_Init();
    Hud_Init();
    Audio_Init();                     // hands sounds.mdix to the config layer, so it must come before GameConfig_Init
    FloorGame_Register();             // and floor.mdix, the stair clock's numbers
    Characters_Register();            // and characters.mdix, the roster
    Swarm_Register();                 // and swarm.mdix, the worm swarm
    Vitals_Register();                // and vitals.mdix, how much a player in a session can take and how they come back
    Items_Register();                 // and items.mdix, every item's name, text and numbers
    Modes_Register();                 // and modes.mdix, the game modes a host can choose between
    Monsters_Register();              // and monsters.mdix, the creatures' numbers (single play's and a session's)
    GameConfig_Init();                // weapon and projectile numbers: the baked copy now, the .mdix files once the wasm is up
    CharSelect_Init(&g_charSel, Characters_Count());
    Lobby_Init(&g_lobby);                          // the game starts on the lobby
    g_lobbyNet = LobbyNet_Backend();
    ScreenFx_Init();
    Highp_Init();
    ViewClip_QueryBuffers(&g_depthBits, &g_msaaSamples);
    TraceLog(LOG_INFO, "DISPLAY: depth buffer %d bits, MSAA samples %d", g_depthBits, g_msaaSamples);

    // Seed with system time so every launch creates a unique tower layout.
    uint32_t towerSeed = (uint32_t)time(NULL);
    GameSim_Init(&g_sim, towerSeed);

    InitObstaclesSystem();
    InitProjectilesSystem();
    InitEnemiesSystem();

    // The first floor: its monsters, its swarm, its pickups, the stair clock, and the player at the foot of the stairs.
    GameSim_Begin(&g_sim);
    SoloCheat_Reset(g_sim.window.currentFloor, g_sim.window.tiles);     // the FLOOR page starts at the floor and size in play
    ApplySimEvents();
    FixedStep_Init(&g_simStep, SIM_STEP_SECS, SIM_MAX_STEPS_PER_FRAME);
    SimCmd_Init(&g_simCmd);

#if TOWER_MAIN_LOOP_CALLBACK
    // The browser drives the loop from requestAnimationFrame (fps 0), so frames are paced
    // by the display. No SetTargetFPS, no sleeping, and no Asyncify needed for the loop.
    emscripten_set_main_loop(Frame, 0, 1);
#else
    SetTargetFPS(60);
    while (!WindowShouldClose()) Frame();
#endif

    NetSession_Leave(&g_session);
    LobbyNet_Shutdown();
    Audio_Shutdown();
    ScreenFx_Unload();
    UnloadProjectilesSystem();
    UnloadEnemiesSystem();
    TowerGindema_Shutdown();
    CloseWindow();
    return 0;
}
