// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/quick_use.md, section "The weapon wheel"
// ============================================================================
#ifndef WEAPON_WHEEL_H
#define WEAPON_WHEEL_H

// The weapon wheel (docs/quick_use.md): hold the weapon button, slide towards a weapon and let go to take it in hand; a quick tap is the old SWAP. Pure geometry and
// the list of entries, no raylib, so the touch controls (which pick), the HUD (which draws) and the tests (which check both) share one answer, and single play
// and a session fill it the same way.
#define WHEEL_MAX 6                    // entries: fists, the weapons held (two for now), and room for grenades and the like

typedef struct {
    int n;                             // how many entries (0 when nothing is carried: no wheel)
    int weapon[WHEEL_MAX];             // entry i: a weapon id (0 is the fists)
    int current;                       // the entry that is in hand now
} WeaponWheel;

// Entries: the fists first, then the weapons held (w0 and w1: 0 means none; the same weapon twice is one). `cur` is the weapon in hand. n stays 0 when both are 0:
// with no weapon there is nothing to choose.
void WeaponWheel_Fill(WeaponWheel *w, int w0, int w1, int cur);

// Where entry i of n sits, on a ring of radius `ring` round (cx, cy): the first at the top, then clockwise, evenly spaced.
void Wheel_EntryPos(int n, int i, float cx, float cy, float ring, float *x, float *y);
// Which entry a finger that moved by (dx, dy) from where it landed points at: the one whose direction is nearest; -1 while it has moved less than `minDrag` (so a tap, or a
// finger that has not decided, picks nothing) or when there are no entries.
int  Wheel_Pick(int n, float dx, float dy, float minDrag);

#endif
