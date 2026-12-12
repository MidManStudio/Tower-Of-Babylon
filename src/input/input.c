// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/input.md, section "input.h and input.c"
// ============================================================================
#include "input.h"

#include <string.h>

#include "../platform/platform.h"

#define MOUSE_FINGER_ID 100000         // a mouse button held down is treated as one more finger, so a PC browser plays like a phone

static TcState     g_tc;
static TcOut       g_touchOut;
static InputScheme g_scheme = INPUT_SCHEME_TOUCH;
static bool        g_prevUse = false;

void Input_Init(void)
{
    Tc_Init(&g_tc);
    memset(&g_touchOut, 0, sizeof g_touchOut);
    g_scheme = TOWER_INPUT_TOUCH ? INPUT_SCHEME_TOUCH : INPUT_SCHEME_KEYBOARD;
    g_prevUse = false;
#if TOWER_INPUT_POINTER_LOCK
    DisableCursor();                  // desktop: the mouse turns the camera and does not leave the window
#endif
}

const TcOut *Input_Touch(void) { return &g_touchOut; }
InputScheme Input_Scheme(void) { return g_scheme; }

bool Input_NewTap(Vector2 *out)
{
    static int prevIds[16];
    static int prevN = 0;
    bool got = false;
    const int n = GetTouchPointCount();
    int ids[16];
    const int m = n < 16 ? n : 16;
    for (int i = 0; i < m; ++i) {
        ids[i] = GetTouchPointId(i);
        bool seen = false;
        for (int j = 0; j < prevN; ++j) if (prevIds[j] == ids[i]) { seen = true; break; }
        if (!seen && !got) { *out = GetTouchPosition(i); got = true; }
    }
    for (int i = 0; i < m; ++i) prevIds[i] = ids[i];
    prevN = m;
    if (n == 0 && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { *out = GetMousePosition(); got = true; }
    return got;
}

void Input_Menu(InputMenu *m)
{
    m->step = 0; m->confirm = false; m->gesture = false;
#if TOWER_INPUT_KEYBOARD
    {
        const bool left = IsKeyPressed(KEY_LEFT) || IsKeyPressed(KEY_A), right = IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D);
        m->step = (right ? 1 : 0) - (left ? 1 : 0);
        m->confirm = IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_SPACE);
        if (left || right || m->confirm) { m->gesture = true; g_scheme = INPUT_SCHEME_KEYBOARD; }
    }
#endif
    if (GetTouchPointCount() > 0) { m->gesture = true; g_scheme = INPUT_SCHEME_TOUCH; }
    else if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) m->gesture = true;
}

void Input_Update(const InputContext *ctx, InputFrame *f)
{
    memset(f, 0, sizeof *f);
    bool useHeld = false;

#if TOWER_INPUT_TOUCH
    {
        TcTouch pts[TC_MAX_TOUCHES];
        int n = 0;
        const int raw = GetTouchPointCount();
        for (int i = 0; i < raw && n < TC_MAX_TOUCHES; ++i) {
            const Vector2 p = GetTouchPosition(i);
            pts[n++] = (TcTouch){ GetTouchPointId(i), p.x, p.y };
        }
        if (raw > 0) { g_scheme = INPUT_SCHEME_TOUCH; f->gesture = true; }
        if (raw == 0 && IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            const Vector2 p = GetMousePosition();
            pts[n++] = (TcTouch){ MOUSE_FINGER_ID, p.x, p.y };
            f->gesture = true;                      // (a mouse does not switch the scheme: only a real finger does)
        }
        Tc_Update(&g_tc, pts, n, ctx, &g_touchOut);
        f->move = (Vector2){ g_touchOut.moveX, g_touchOut.moveY };
        f->look = (Vector2){ g_touchOut.lookDX, g_touchOut.lookDY };
        f->sprint = g_touchOut.sprint;
        f->fire = g_touchOut.fireHeld;
        f->jump = g_touchOut.jumpHeld;
        f->light = g_touchOut.lightPressed;
        f->slide = g_touchOut.slidePressed;
        f->reload = g_touchOut.reloadPressed;
        f->drop = g_touchOut.dropPressed;
        f->swap = g_touchOut.swapPressed;
        if (g_touchOut.wheelCommit >= 0 && g_touchOut.wheelCommit < ctx->wheelCount) f->equip = ctx->wheelWeapon[g_touchOut.wheelCommit] + 1;
        if (g_touchOut.healPressed) f->useItem = ctx->healItem;
        f->healSwap = g_touchOut.healSwapPressed;
        f->dive = g_touchOut.divePressed;
        useHeld = g_touchOut.useHeld;
    }
#endif

#if TOWER_INPUT_KEYBOARD
    {
        bool key = false;
        if (IsKeyDown(KEY_W)) { f->move.y = -1.0f; key = true; }
        if (IsKeyDown(KEY_S)) { f->move.y = 1.0f; key = true; }
        if (IsKeyDown(KEY_A)) { f->move.x = -1.0f; key = true; }
        if (IsKeyDown(KEY_D)) { f->move.x = 1.0f; key = true; }
        if (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT)) { f->sprint = true; key = true; }
        if (IsKeyPressed(KEY_SPACE)) { f->jump = true; key = true; }
        if (IsKeyDown(KEY_F)) { f->fire = true; key = true; }
        if (IsKeyPressed(KEY_C) || IsKeyPressed(KEY_LEFT_CONTROL)) { f->slide = true; key = true; }
        if (IsKeyPressed(KEY_L)) { f->light = true; key = true; }
        if (IsKeyPressed(KEY_R)) { f->reload = true; key = true; }
        if (IsKeyPressed(KEY_V)) { f->dive = true; key = true; }
        if (IsKeyPressed(KEY_G)) { f->drop = true; key = true; }
        if (IsKeyPressed(KEY_H) && ctx->healUsable) { f->useItem = ctx->healItem; key = true; }
        if (IsKeyPressed(KEY_Y) && ctx->healSwapAvailable) { f->healSwap = true; key = true; }
        {   // 1 = the fists, 2 and 3 = the weapons held, in the wheel's order
            const int keys[3] = { KEY_ONE, KEY_TWO, KEY_THREE };
            for (int k = 0; k < 3; ++k) if (k < ctx->wheelCount && IsKeyPressed(keys[k])) { f->equip = ctx->wheelWeapon[k] + 1; key = true; }
        }
        if (IsKeyDown(KEY_E)) { useHeld = true; key = true; }
        if (IsKeyPressed(KEY_Q)) { f->swap = true; key = true; }
        if (IsKeyPressed(KEY_I) || IsKeyPressed(KEY_TAB)) { f->inventoryToggle = true; key = true; }
        if (IsKeyPressed(KEY_P)) { f->statsToggle = true; key = true; }
        if (IsKeyPressed(KEY_BACKSPACE)) { f->leaveKey = true; key = true; }
        if (key) { g_scheme = INPUT_SCHEME_KEYBOARD; f->gesture = true; }
    }
#endif

#if TOWER_INPUT_POINTER_LOCK
    {
        const Vector2 d = GetMouseDelta();                 // desktop: the camera follows the mouse, the left button fires
        f->look.x += d.x; f->look.y += d.y;
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) f->fire = true;
        f->gesture = true;
    }
#endif

    // The same rules as for the touch controls, applied to the keyboard and mouse too.
    if (ctx->locked) {
        const bool gesture = f->gesture;
        memset(f, 0, sizeof *f);                                   // a locked game takes nothing from the player...
        f->gesture = gesture;                                      // ...but a touch still counts for opening the sound card
    } else if (ctx->walkOnly) {
        f->look = (Vector2){ 0 };
        f->jump = f->fire = f->light = f->slide = f->reload = f->dive = f->drop = f->swap = false;
        f->equip = f->useItem = 0; f->healSwap = false;
        useHeld = false;
    }
    f->useHeld = useHeld;
    f->use = useHeld && !g_prevUse;                                // USE acts once per press, not on every frame it is held (SWAP, the heal button and the wheel are already once)
    g_prevUse = useHeld;
    f->scheme = g_scheme;
}
