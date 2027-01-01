// RETIRED: a session uses the one cheat panel (solo_cheats.h). An update tarball cannot delete files, so this one is left empty:
// delete cheat_panel.c, cheat_panel.h, cheat_panel_draw.c and tests/cheat_panel_headless.c when convenient (docs/cheats.md, "One panel").
//   cc -std=c99 tests/cheat_panel_headless.c -o cheat_panel_headless
#include <stdio.h>
int main(void) { printf("ALL PASSED (the old session cheat panel is retired)\n"); return 0; }
