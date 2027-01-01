// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/cheats.md, section "solo_cheats.h and solo_cheats.c"
// ============================================================================
#include "solo_cheats.h"

#include "raylib.h"

static void Box(UiRect r, Color fill, Color line)
{
    DrawRectangle((int)r.x, (int)r.y, (int)r.w, (int)r.h, fill);
    DrawRectangleLines((int)r.x, (int)r.y, (int)r.w, (int)r.h, line);
}

static void Centred(UiRect r, const char *t, int size, Color c)
{
    DrawText(t, (int)(r.x + (r.w - (float)MeasureText(t, size)) * 0.5f), (int)(r.y + (r.h - (float)size) * 0.5f), size, c);
}

static void Button(UiRect r, const char *t, bool lit)
{
    Box(r, lit ? Fade((Color){ 30, 120, 50, 255 }, 0.95f) : Fade((Color){ 40, 40, 55, 255 }, 0.95f), Fade(WHITE, lit ? 0.9f : 0.45f));
    Centred(r, t, 14, WHITE);
}

void SoloCheat_Draw(const SoloCheatView *v)
{
    const UiRect b = SoloCheat_Button();
    Box(b, Fade(v->onMask ? (Color){ 120, 40, 40, 255 } : BLACK, 0.7f), Fade(WHITE, 0.7f));      // red while any switch is on
    Centred(b, "CHEAT", 14, WHITE);
    if (!SoloCheat_IsOpen()) return;

    const UiRect p = SoloCheat_Panel();
    Box(p, Fade(BLACK, 0.88f), Fade(ORANGE, 0.9f));
    for (int pg = 0; pg < SoloCheat_Pages(); ++pg) {
        const UiRect t = SoloCheat_Tab(pg);
        const bool on = SoloCheat_Page() == pg;
        Box(t, on ? Fade(ORANGE, 0.9f) : Fade((Color){ 40, 40, 55, 255 }, 0.95f), Fade(WHITE, on ? 0.9f : 0.45f));
        Centred(t, pg == SCP_CHEATS ? "CHEATS" : (pg == SCP_FLOOR ? "FLOOR" : (pg == SCP_PLACES ? "PLACES" : "MORE")), SoloCheat_Pages() > SCP_COUNT ? 12 : 15, on ? BLACK : WHITE);
    }
    const UiRect x = SoloCheat_Exit();
    Box(x, Fade((Color){ 90, 20, 20, 255 }, 0.9f), Fade(WHITE, 0.7f));
    Centred(x, "X", 20, WHITE);

    if (SoloCheat_Page() == SCP_CHEATS) {
        for (int i = 1; i <= SCO_PAGE_OPS; ++i) {
            const UiRect r = SoloCheat_Row(i);
            const bool sw = SoloCheat_IsSwitch(i), on = sw && (v->onMask & (1u << i));
            Box(r, on ? Fade((Color){ 30, 120, 50, 255 }, 0.95f) : Fade((Color){ 40, 40, 55, 255 }, 0.95f), Fade(WHITE, on ? 0.9f : 0.45f));
            DrawText(SoloCheat_Label(i), (int)r.x + 6, (int)r.y + 8, 12, WHITE);
            if (sw) { const char *t = on ? "ON" : "OFF"; DrawText(t, (int)(r.x + r.w) - 6 - MeasureText(t, 12), (int)r.y + 8, 12, on ? GREEN : GRAY); }
        }
        return;
    }

    if (SoloCheat_Page() == SCP_MORE) {
        for (int i = SCO_MORE_FIRST; i <= SCO_MORE_LAST; ++i) Button(SoloCheat_MoreRow(i), SoloCheat_Label(i), false);
        return;
    }

    if (SoloCheat_Page() == SCP_PLACES) {
        for (int i = SCO_PLACE_FIRST; i <= SCO_PLACE_LAST; ++i) {
            const UiRect r = SoloCheat_PlaceRow(i);
            Box(r, Fade((Color){ 40, 40, 55, 255 }, 0.95f), Fade(WHITE, 0.45f));
            DrawText(SoloCheat_Label(i), (int)r.x + 6, (int)r.y + 8, 12, WHITE);
        }
        return;
    }

    // The FLOOR page.
    static const char *deltaText[2][4] = { { "-10", "-1", "+1", "+10" }, { "-8", "-1", "+1", "+8" } };
    const Color label = (Color){ 170, 170, 180, 255 };
    for (int row = 0; row < 2; ++row) {
        const UiRect first = SoloCheat_StepBtn(row, 0);
        DrawText(row == 0 ? "FLOOR" : "SIZE", (int)p.x + 12, (int)first.y + 8, 14, label);
        for (int k = 0; k < 4; ++k) Button(SoloCheat_StepBtn(row, k), deltaText[row][k], false);
        const UiRect box = SoloCheat_StepBtn(row, 4);
        Box(box, Fade(BLACK, 0.9f), Fade(ORANGE, 0.9f));
        Centred(box, TextFormat("%d", row == 0 ? SoloCheat_Floor() : SoloCheat_Size()), 18, YELLOW);
        for (int k = 0; k < SOLO_PRESETS; ++k) {
            const int val = SoloCheat_PresetValue(row, k);
            Button(SoloCheat_Preset(row, k), TextFormat("%d", val), val == (row == 0 ? SoloCheat_Floor() : SoloCheat_Size()));
        }
    }
    const UiRect info = SoloCheat_Info();
    const int s = SoloCheat_Size();
    static const char *const THEME_UP[4] = { "CORPORATE", "FLORAL", "FUNGAL", "MECHANICAL" };
    DrawText(TextFormat("%d x %d tiles, %d x %d m   THEME %s", s, s, s * 2, s * 2, THEME_UP[v->recTheme & 3]), (int)info.x, (int)info.y, 13, WHITE);
    if (v->recBoss) DrawText("BOSS FLOOR: one big arena, no rooms", (int)info.x, (int)info.y + 16, 13, ORANGE);
    else DrawText(TextFormat("SAFE: %s  ROOMS: %d  LEVELS: %d", v->recSafe ? "yes" : "no", v->recRooms, v->recLevels ? v->recLevels : 1), (int)info.x, (int)info.y + 16, 13, v->recLevels ? SKYBLUE : (v->recSafe ? GREEN : label));
    const UiRect go = SoloCheat_Go();
    Box(go, Fade((Color){ 30, 120, 50, 255 }, 0.95f), Fade(WHITE, 0.9f));
    Centred(go, TextFormat("GO TO FLOOR %d  (%d x %d)", SoloCheat_Floor(), s, s), 16, WHITE);
    Button(SoloCheat_NextStack(), SoloCheat_Label(SCO_NEXT_STACK), false);
    static const char *const THEME_NAMES[4] = { "CORPORATE", "FLORAL", "FUNGAL", "MECHANICAL" };
    Button(SoloCheat_Theme(), TextFormat("THEME: %s", THEME_NAMES[v->lastTheme & 3]), false);
    const UiRect now = SoloCheat_Now();
    DrawText(TextFormat("NOW %d, %d", v->nowFloor, v->nowSize), (int)now.x, (int)now.y, 12, label);
}
