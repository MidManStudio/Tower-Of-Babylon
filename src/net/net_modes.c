// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/modes.md, section "net_modes.h and net_modes.c"
// ============================================================================
#include "net_modes.h"

#include <math.h>

#include <string.h>

static NetMode g_modes[NET_MODE_MAX];
static int     g_n = 0;

void NetModes_Set(const NetMode *rows, int n)
{
    if (!rows || n < 1) return;
    if (n > NET_MODE_MAX) n = NET_MODE_MAX;
    memcpy(g_modes, rows, sizeof(NetMode) * (size_t)n);
    g_n = n;
}

void NetModes_Defaults(void)
{
    static const NetMode d[3] = {
        { .id = "team", .name = "TEAM",         .teams = 1, .downed = true,  .respawnSecs = 0.0f, .protectSecs = 0.0f, .hosted = true  },
        { .id = "ffa",  .name = "FREE FOR ALL", .teams = 0, .downed = false, .respawnSecs = 5.0f, .protectSecs = 3.0f, .hosted = true  },
        { .id = "solo", .name = "SOLO",         .teams = 1, .downed = false, .respawnSecs = 2.6f, .protectSecs = 0.0f, .hosted = false },
    };
    NetModes_Set(d, 3);
}

int NetModes_Count(void) { if (g_n == 0) NetModes_Defaults(); return g_n; }

const NetMode *NetModes_Get(int index)
{
    if (g_n == 0) NetModes_Defaults();
    return (index >= 0 && index < g_n) ? &g_modes[index] : &g_modes[0];
}

int NetModes_Find(const char *id)
{
    if (!id) return -1;
    const int n = NetModes_Count();
    for (int i = 0; i < n; ++i) if (strcmp(g_modes[i].id, id) == 0) return i;
    return -1;
}

int NetModes_NextHosted(int from)
{
    const int n = NetModes_Count();
    if (from < 0 || from >= n) from = 0;
    for (int k = 1; k <= n; ++k) {
        const int i = (from + k) % n;
        if (g_modes[i].hosted) return i;
    }
    return from;
}

int NetMode_Assign(const NetMode *m, const uint8_t teamOf[], const bool present[], int slot)
{
    if (!m || m->teams <= 0) return slot;                                  // alone: a team of one, named by the slot
    int teams = m->teams > NET_TEAMS_MAX ? NET_TEAMS_MAX : m->teams;
    int count[NET_TEAMS_MAX] = { 0 };
    for (int i = 0; i < NET_TEAMS_MAX; ++i)
        if (i != slot && present[i] && teamOf[i] < teams) ++count[teamOf[i]];
    int best = 0;
    for (int t = 1; t < teams; ++t) if (count[t] < count[best]) best = t;
    return best;
}

uint8_t NetModes_ShieldByte(float left, float total)
{
    if (!(left > 0.0f) || !(total > 0.0f)) return 0;
    float f = left / total;
    if (!(f <= 1.0f)) f = 1.0f;                       // (a NaN or an infinity from a tiny total is the whole of it)
    int b = (int)ceilf(f * 255.0f);
    if (b < 1) b = 1;
    if (b > 255) b = 255;
    return (uint8_t)b;
}
