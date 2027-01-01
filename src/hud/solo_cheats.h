// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/cheats.md, section "solo_cheats.h and solo_cheats.c"
// ============================================================================
#ifndef SOLO_CHEATS_H
#define SOLO_CHEATS_H

#include <stdbool.h>

#include "../input/ui_rect.h"

// THE cheat panel, single play's and a session's (docs/cheats.md, "One panel"): in a session the button sits under the header, what a button
// does is asked of the server (NetClient_SendCheat), and there is a fourth page, MORE, with what only a session has (being downed, revived).
// A CHEAT button and, when it is tapped, a panel where the stats popup is, with these pages. CHEATS: the
// switches (god mode, infinite ammo, infinite stamina, double speed), a full heal, killing every creature, any weapon, and a jump to the console or the stairs door. FLOOR: pick a floor
// number and a size of floor (45 to 128 tiles on a side, the cap) and go there, with what the recipe says about that floor so a tester can look for a boss floor or a safe zone.
// This file is the layout and the taps and has no raylib in it, so the tests need nothing but a C compiler; the drawing is in solo_cheats_draw.c, what a cheat does is in
// game_sim.c (GameSim_Cheat*, GameSim_JumpToFloor) in single play and in net_server.c (NetServer_CheatArg) in a session.
typedef enum {
    SCO_NONE = 0,
    SCO_GOD, SCO_AMMO, SCO_STAMINA, SCO_FAST,            // 1 to 4: switches
    SCO_HEAL, SCO_KILL,                                  // 5, 6
    SCO_PIPE, SCO_PISTOL, SCO_SHOTGUN, SCO_RIFLE,        // 7 to 10: the weapons
    SCO_TO_CONSOLE, SCO_TO_DOOR,                         // 11, 12: put the player there
    SCO_TO_STAIR,                                        // 13: to the foot of the stacked zone's first stair
    SCO_GO,                                              // 14: the FLOOR page's button: make the floor chosen there (SoloCheat_Floor, SoloCheat_Size)
    SCO_NEXT_STACK,                                      // 15: the FLOOR page's other button: pick the next floor that has a stacked zone
    SCO_TO_BAY, SCO_TO_PORTAL, SCO_TO_ELEVATOR,          // 16 to 18: the PLACES page (round R5): the foot of the next staircase, the top of it, the elevator
    SCO_TO_GENERATOR, SCO_POWER_ON, SCO_TO_SPAWN,        // 19 to 21: the generator, the power on at once, the next spawn room (north, east, south, west)
    SCO_NEXT_THEME,                                      // 22: the FLOOR page (round R6): pick the next floor of the next theme (floral, fungal, mechanical, corporate)
    SCO_EXTRA, SCO_RESTOCK, SCO_TO_CREATURE, SCO_DOWN, SCO_REVIVE,      // 23 to 27: the MORE page, a session's only
    SCO_COUNT
} SoloCheatOp;
#define SCO_PAGE_OPS 13                                  // ops 1 to 13 are the buttons of the CHEATS page

typedef enum { SCP_CHEATS = 0, SCP_FLOOR = 1, SCP_PLACES = 2, SCP_MORE = 3 } SoloCheatPage;
#define SCP_COUNT 3                                       // the pages both programs have; a session has SCP_MORE too
#define SCO_MORE_FIRST SCO_EXTRA
#define SCO_MORE_LAST  SCO_REVIVE
#define SCO_PLACE_FIRST SCO_TO_BAY                        // ops 16 to 21 are the buttons of the PLACES page
#define SCO_PLACE_LAST  SCO_TO_SPAWN

#define SOLO_FLOOR_MAX 999                               // the highest floor number the panel will pick

// What the drawing needs from the game: which switches are on (bit 1 << op), the floor and size in play, and what the recipe says of the floor picked.
typedef struct {
    unsigned onMask;
    int      nowFloor, nowSize;
    bool     recBoss, recSafe;
    int      recRooms;
    int      recLevels;                                  // the levels the recipe asks for (0: no stacked zone)
    int      recTheme;                                   // the theme the recipe gives the floor picked (THEME_*)
    int      lastTheme;                                  // the theme the THEME button picked last
} SoloCheatView;

void   SoloCheat_Reset(int floor, int size);             // closed, on the CHEATS page, with this floor and size picked (clamped)
void   SoloCheat_SetSession(bool session);               // in a session: the button under the header, and the MORE page
int    SoloCheat_Pages(void);                            // 3, or 4 in a session
UiRect SoloCheat_MoreRow(int op);                        // a button of the MORE page (SCO_MORE_FIRST to SCO_MORE_LAST); empty otherwise
bool   SoloCheat_IsOpen(void);
void   SoloCheat_Close(void);
int    SoloCheat_Page(void);
int    SoloCheat_Floor(void);                            // the floor picked on the FLOOR page, 1 to SOLO_FLOOR_MAX
int    SoloCheat_Size(void);                             // the size picked, FLOOR_TILES_MIN to FLOOR_TILES_MAX
void   SoloCheat_Select(int floor, int size);            // picks them (clamped)
const char *SoloCheat_Label(int op);
bool   SoloCheat_IsSwitch(int op);

UiRect SoloCheat_Button(void);                           // the CHEAT button: beside STATS
UiRect SoloCheat_Panel(void);                            // the panel (where the stats popup is)
UiRect SoloCheat_Exit(void);                             // its X
UiRect SoloCheat_Tab(int page);                          // the tab of a page
UiRect SoloCheat_PlaceRow(int op);                      // the button of a cheat of the PLACES page (SCO_PLACE_FIRST to SCO_PLACE_LAST); an empty rect for any other number
UiRect SoloCheat_Row(int op);                            // the button of a cheat of the CHEATS page (1 to SCO_PAGE_OPS); an empty rect for any other number
// The FLOOR page. Row 0 is the floor number, row 1 the size. `k` 0 to 3 are the four step buttons of the row, 4 is the box that shows the value (not a button).
UiRect SoloCheat_StepBtn(int row, int k);
int    SoloCheat_StepDelta(int row, int k);              // what a step button adds (k 0 to 3)
#define SOLO_PRESETS 5
UiRect SoloCheat_Preset(int row, int k);                 // the preset buttons of a row (k 0 to SOLO_PRESETS - 1)
int    SoloCheat_PresetValue(int row, int k);
UiRect SoloCheat_Go(void);                               // the GO button
UiRect SoloCheat_NextStack(void);                        // the NEXT STACKED button
UiRect SoloCheat_Theme(void);                            // the THEME button (round R6)
UiRect SoloCheat_Info(void);                             // where the recipe's line is written
UiRect SoloCheat_Now(void);                              // where "now: floor and size" is written

// A tap at (x, y). Returns true when the panel took it (the CHEAT button, the X, a tab, a button, or anywhere on the open panel: a tap in the panel is never a tap on the game
// behind it). *op is the cheat tapped (SCO_NONE for anything else, including the steppers and presets, which only change what is picked); the caller does it.
bool   SoloCheat_Tap(float x, float y, SoloCheatOp *op);
// The rectangles touch fingers must stay off: the button always, the panel while it is open. Returns how many were written.
int    SoloCheat_Blocked(UiRect *out, int cap);
void   SoloCheat_Draw(const SoloCheatView *v);           // solo_cheats_draw.c

#endif
