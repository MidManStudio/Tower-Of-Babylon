// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/cheats.md, section "solo_cheats.h and solo_cheats.c"
// ============================================================================
#include "solo_cheats.h"

#include "hud_layout.h"
#include "../dungeon/dungeon_types.h"

static bool g_open = false;
static int  g_page = SCP_CHEATS;
static int  g_floor = 1;
static int  g_size = FLOOR_TILES_MIN;
static bool g_session = false;

void SoloCheat_SetSession(bool session) { g_session = session; if (!session && g_page == SCP_MORE) g_page = SCP_CHEATS; }
int  SoloCheat_Pages(void) { return g_session ? SCP_COUNT + 1 : SCP_COUNT; }

static int ClampFloor(int f) { return f < 1 ? 1 : (f > SOLO_FLOOR_MAX ? SOLO_FLOOR_MAX : f); }
static int ClampSize(int s)  { return s < FLOOR_TILES_MIN ? FLOOR_TILES_MIN : (s > FLOOR_TILES_MAX ? FLOOR_TILES_MAX : s); }

void SoloCheat_Select(int floor, int size) { g_floor = ClampFloor(floor); g_size = ClampSize(size); }
void SoloCheat_Reset(int floor, int size)  { g_open = false; g_page = SCP_CHEATS; SoloCheat_Select(floor, size); }
bool SoloCheat_IsOpen(void)  { return g_open; }
void SoloCheat_Close(void)   { g_open = false; }
int  SoloCheat_Page(void)    { return g_page; }
int  SoloCheat_Floor(void)   { return g_floor; }
int  SoloCheat_Size(void)    { return g_size; }

bool SoloCheat_IsSwitch(int op) { return op >= SCO_GOD && op <= SCO_FAST; }

const char *SoloCheat_Label(int op)
{
    switch (op) {
        case SCO_GOD:        return "GOD MODE";
        case SCO_AMMO:       return "INFINITE AMMO";
        case SCO_STAMINA:    return "INFINITE STAMINA";
        case SCO_FAST:       return "DOUBLE SPEED";
        case SCO_HEAL:       return "FULL HEAL";
        case SCO_KILL:       return "KILL ALL";
        case SCO_PIPE:       return "GIVE PIPE";
        case SCO_PISTOL:     return "GIVE PISTOL";
        case SCO_SHOTGUN:    return "GIVE SHOTGUN";
        case SCO_RIFLE:      return "GIVE RIFLE";
        case SCO_TO_CONSOLE: return "GO TO CONSOLE";
        case SCO_TO_DOOR:    return "GO TO UP DOOR";
        case SCO_TO_STAIR:   return "GO TO DECK STAIR";
        case SCO_NEXT_STACK: return "NEXT STACKED";
        case SCO_NEXT_THEME: return "THEME";
        case SCO_TO_BAY:       return "GO TO STAIR FOOT";
        case SCO_TO_PORTAL:    return "GO TO PORTAL";
        case SCO_TO_ELEVATOR:  return "GO TO ELEVATOR";
        case SCO_TO_GENERATOR: return "GO TO GENERATOR";
        case SCO_POWER_ON:     return "POWER ON";
        case SCO_TO_SPAWN:     return "GO TO SPAWN ROOM";
        case SCO_GO:         return "GO";
        case SCO_EXTRA:      return "+25 EXTRA HEALTH";
        case SCO_RESTOCK:    return "RESTOCK WEAPONS";
        case SCO_TO_CREATURE:return "GO TO A GHOUL";
        case SCO_DOWN:       return "GET DOWNED";
        case SCO_REVIVE:     return "REVIVE ME";
        default:             return "";
    }
}

UiRect SoloCheat_Button(void)
{
    if (g_session) return (UiRect){ 10.0f, 44.0f, 82.0f, 28.0f };          // under the session's two header lines, above its STATS
    return (UiRect){ 92.0f, 8.0f, 78.0f, 32.0f };                          // right of STATS (8 to 86), on the same row
}
UiRect SoloCheat_Panel(void)  { return HudLayout_StatsPanel(); }
UiRect SoloCheat_Exit(void)   { return HudLayout_StatsClose(); }

UiRect SoloCheat_Tab(int page)
{
    const UiRect p = SoloCheat_Panel();
    if (page < 0 || page >= SoloCheat_Pages()) return (UiRect){ 0.0f, 0.0f, 0.0f, 0.0f };
    if (g_session) return (UiRect){ p.x + 10.0f + (float)page * 66.0f, p.y + 8.0f, 63.0f, 30.0f };      // four of them, clear of the X
    return (UiRect){ p.x + 10.0f + (float)page * 104.0f, p.y + 8.0f, 98.0f, 30.0f };
}

// MORE: one column of the session's own buttons.
UiRect SoloCheat_MoreRow(int op)
{
    if (op < SCO_MORE_FIRST || op > SCO_MORE_LAST) return (UiRect){ 0.0f, 0.0f, 0.0f, 0.0f };
    const UiRect p = SoloCheat_Panel();
    return (UiRect){ p.x + 10.0f, p.y + 48.0f + (float)(op - SCO_MORE_FIRST) * 31.0f, p.w - 20.0f, 28.0f };
}

// CHEATS: two columns under the tabs: ops 1 to 6 on the left, 7 to 12 on the right; op 13 has a row of its own across both.
UiRect SoloCheat_Row(int op)
{
    if (op < 1 || op > SCO_PAGE_OPS) return (UiRect){ 0.0f, 0.0f, 0.0f, 0.0f };
    const UiRect p = SoloCheat_Panel();
    const int col = op <= 6 || op > 12 ? 0 : 1, row = op > 12 ? 6 : (op <= 6 ? op - 1 : op - 7);
    const float w = (p.w - 30.0f) * 0.5f;
    return (UiRect){ p.x + 10.0f + (float)col * (w + 10.0f), p.y + 48.0f + (float)row * 31.0f, op > 12 ? p.w - 20.0f : w, 28.0f };
}

// PLACES (round R5): two columns of three under the tabs, in the order of the ops.
UiRect SoloCheat_PlaceRow(int op)
{
    if (op < SCO_PLACE_FIRST || op > SCO_PLACE_LAST) return (UiRect){ 0.0f, 0.0f, 0.0f, 0.0f };
    const UiRect p = SoloCheat_Panel();
    const int k = op - SCO_PLACE_FIRST, col = k / 3, row = k % 3;
    const float w = (p.w - 30.0f) * 0.5f;
    return (UiRect){ p.x + 10.0f + (float)col * (w + 10.0f), p.y + 48.0f + (float)row * 31.0f, w, 28.0f };
}

// FLOOR: the floor number's step buttons and presets, then the size's, then the line about the recipe, GO, and what is in play.
static float RowY(int row)    { return SoloCheat_Panel().y + (row == 0 ? 46.0f : 108.0f); }
static float PresetY(int row) { return RowY(row) + 32.0f; }

UiRect SoloCheat_StepBtn(int row, int k)
{
    const UiRect p = SoloCheat_Panel();
    if ((row != 0 && row != 1) || k < 0 || k > 4) return (UiRect){ 0.0f, 0.0f, 0.0f, 0.0f };
    // [-big] [-1] [value box] [+1] [+big], from the panel's left: the label is at 12, the last button ends at 316 of 330.
    static const float xs[5] = { 70.0f, 114.0f, 232.0f, 276.0f, 158.0f };       // k 0 to 3: the buttons in the order of their deltas; k 4: the box between the middle two
    static const float ws[5] = { 40.0f, 40.0f, 40.0f, 40.0f, 70.0f };
    return (UiRect){ p.x + xs[k], RowY(row), ws[k], 28.0f };
}

int SoloCheat_StepDelta(int row, int k)
{
    static const int fl[4] = { -10, -1, 1, 10 }, sz[4] = { -8, -1, 1, 8 };
    if (k < 0 || k > 3) return 0;
    return row == 0 ? fl[k] : sz[k];
}

int SoloCheat_PresetValue(int row, int k)
{
    static const int fl[SOLO_PRESETS] = { 1, 3, 5, 10, 20 }, sz[SOLO_PRESETS] = { 45, 64, 81, 100, 128 };
    if (k < 0 || k >= SOLO_PRESETS) return 0;
    return row == 0 ? fl[k] : sz[k];
}

UiRect SoloCheat_Preset(int row, int k)
{
    const UiRect p = SoloCheat_Panel();
    if ((row != 0 && row != 1) || k < 0 || k >= SOLO_PRESETS) return (UiRect){ 0.0f, 0.0f, 0.0f, 0.0f };
    const float w = (p.w - 20.0f - 4.0f * 4.0f) / (float)SOLO_PRESETS;
    return (UiRect){ p.x + 10.0f + (float)k * (w + 4.0f), PresetY(row), w, 24.0f };
}

UiRect SoloCheat_Go(void)   { const UiRect p = SoloCheat_Panel(); return (UiRect){ p.x + 10.0f, p.y + 208.0f, p.w - 20.0f, 36.0f }; }
UiRect SoloCheat_Info(void) { const UiRect p = SoloCheat_Panel(); return (UiRect){ p.x + 10.0f, p.y + 170.0f, p.w - 20.0f, 34.0f }; }
UiRect SoloCheat_Now(void)  { const UiRect p = SoloCheat_Panel(); return (UiRect){ p.x + 10.0f, p.y + 250.0f, 84.0f, 16.0f }; }
UiRect SoloCheat_Theme(void)     { const UiRect p = SoloCheat_Panel(); return (UiRect){ p.x + 98.0f, p.y + 245.0f, 112.0f, 24.0f }; }
UiRect SoloCheat_NextStack(void) { const UiRect p = SoloCheat_Panel(); return (UiRect){ p.x + 214.0f, p.y + 245.0f, p.w - 224.0f, 24.0f }; }

bool SoloCheat_Tap(float x, float y, SoloCheatOp *op)
{
    if (op) *op = SCO_NONE;
    if (UiRect_Contains(SoloCheat_Button(), x, y)) { g_open = !g_open; return true; }
    if (!g_open) return false;
    if (UiRect_Contains(SoloCheat_Exit(), x, y)) { g_open = false; return true; }
    for (int pg = 0; pg < SoloCheat_Pages(); ++pg) if (UiRect_Contains(SoloCheat_Tab(pg), x, y)) { g_page = pg; return true; }
    if (g_page == SCP_CHEATS) {
        for (int i = 1; i <= SCO_PAGE_OPS; ++i)
            if (UiRect_Contains(SoloCheat_Row(i), x, y)) { if (op) *op = (SoloCheatOp)i; return true; }
    } else if (g_page == SCP_MORE) {
        for (int i = SCO_MORE_FIRST; i <= SCO_MORE_LAST; ++i)
            if (UiRect_Contains(SoloCheat_MoreRow(i), x, y)) { if (op) *op = (SoloCheatOp)i; return true; }
    } else if (g_page == SCP_PLACES) {
        for (int i = SCO_PLACE_FIRST; i <= SCO_PLACE_LAST; ++i)
            if (UiRect_Contains(SoloCheat_PlaceRow(i), x, y)) { if (op) *op = (SoloCheatOp)i; return true; }
    } else {
        for (int row = 0; row < 2; ++row) {
            for (int k = 0; k < 4; ++k)
                if (UiRect_Contains(SoloCheat_StepBtn(row, k), x, y)) {
                    if (row == 0) g_floor = ClampFloor(g_floor + SoloCheat_StepDelta(0, k)); else g_size = ClampSize(g_size + SoloCheat_StepDelta(1, k));
                    return true;
                }
            for (int k = 0; k < SOLO_PRESETS; ++k)
                if (UiRect_Contains(SoloCheat_Preset(row, k), x, y)) {
                    if (row == 0) g_floor = ClampFloor(SoloCheat_PresetValue(0, k)); else g_size = ClampSize(SoloCheat_PresetValue(1, k));
                    return true;
                }
        }
        if (UiRect_Contains(SoloCheat_Go(), x, y)) { if (op) *op = SCO_GO; return true; }
        if (UiRect_Contains(SoloCheat_NextStack(), x, y)) { if (op) *op = SCO_NEXT_STACK; return true; }
        if (UiRect_Contains(SoloCheat_Theme(), x, y)) { if (op) *op = SCO_NEXT_THEME; return true; }
    }
    return UiRect_Contains(SoloCheat_Panel(), x, y);                                // the rest of the panel: taken, nothing done
}

int SoloCheat_Blocked(UiRect *out, int cap)
{
    int n = 0;
    if (n < cap) out[n++] = SoloCheat_Button();
    if (g_open && n < cap) out[n++] = SoloCheat_Panel();
    return n;
}
