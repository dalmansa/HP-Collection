/**
 * The developer debug menu (hppoa.toml debug_menu, off by default; F10 > Debug).
 *
 * The front end's APT script (poa_startup_xbox.big, poa_fe.big) asks the game whether the menu is allowed through
 * FSCommand "DebugMenu", whose handler sub_00020310 (registered by the static constructor sub_00256C50 in its
 * FSCommand table) sets the APT variable DebugMenu through the set-variable call at [0x38A2F8]. The shipped game
 * always answers "false" (0x2C8718); with "true" (0x2C8730, a separate string in .rdata) the script's key handler
 * opens POA_DEBUGMENU.swf. The menu's code is all still in the game: its DM_* handlers pick a chapter, a room and a
 * start point into 0x376B44 / 0x376B48 / 0x376B4C, which the level loader reads (docs/re-notes.md, Debug menu).
 *
 * Off, the body is the generated one. Built into the recompile with --exclude-manual naming this file.
 */

#include <stdint.h>
#include <stdio.h>

#define RECOMP_GENERATED_CODE
#include "recomp/gen/recomp_types.h"

extern int app_DebugMenu(void); /* hppoa.toml debug_menu (scda/app/app.cpp) */

/* FSCommand "DebugMenu": APT set-variable("DebugMenu", "false" or "true") */
#if 0  /* GoF: PoA 00020310 has no counterpart found in GoF yet */
void sub_00020310(void)
{
    if (!app_DebugMenu()) {
        sub_00020310_gen();
        return;
    }
    static int logged;
    if (!logged) {
        logged = 1;
        fprintf(stderr, "[DEBUG] front end asked for the debug menu: allowed\n");
    }
    { uint32_t _icall_esp = g_esp;
    PUSH32(esp, 0x2C8730);  /* "true" */
    PUSH32(esp, 0x2C9360);  /* "DebugMenu" */
    { uint32_t _icall_target = MEM32(0x38A2F8); PUSH32(esp, 0x00020320u); RECOMP_ICALL_SAFE_AT_CC(_icall_target, _icall_esp, 0x0002031Au); }
    }
    esp = esp + 8;
    esp += 4;
}
#endif

/* QWC bring-up: the depth of field's focus. sub_00117B80 turns two depth values into the pixel shader constants
 * (sub_00117A30, sub_001179B0); its caller (around 0x000A9B2E) makes them by projecting the near and far focus
 * distances through the camera's projection with D3DXVec3TransformCoord (sub_0016A97A). On some screens the
 * constants come out as "blur everything" (c0.a clamped to 1), which the console does not show: these log what goes
 * in, distinct values only, to see which input differs. */
void sub_0016A97A_enter(void)
{
    static int n;
    uint32_t ret = MEM32(g_esp);
    if (n >= 40 || (ret != 0x000A9ABEu && ret != 0x000A9B1Au))  // xref-free: return addresses of the focus projections
        return;
    uint32_t v = MEM32(g_esp + 8), m = MEM32(g_esp + 12);
    static float last[2][4];
    int k = ret == 0x000A9ABEu ? 0 : 1;  // xref-free: return address of the near focus projection
    float cur[4] = {MEMF(v + 8), MEMF(m + 0x28), MEMF(m + 0x38), MEMF(m + 0x2C)};
    if (cur[0] == last[k][0] && cur[1] == last[k][1] && cur[2] == last[k][2] && cur[3] == last[k][3])
        return;
    for (int i = 0; i < 4; i++) last[k][i] = cur[i];
    n++;
    fprintf(stderr, "[DOF] %s focus: v (%g %g %g) proj m22 %g m32 %g m23 %g m33 %g\n", k ? "far" : "near",
            MEMF(v), MEMF(v + 4), MEMF(v + 8), cur[1], cur[2], cur[3], MEMF(m + 0x3C));
}

void sub_00117B80_enter(void)
{
    static int n;
    static uint32_t last[2];
    uint32_t a = MEM32(g_esp + 4), b = MEM32(g_esp + 8);
    if (n >= 40 || (a == last[0] && b == last[1]))
        return;
    last[0] = a;
    last[1] = b;
    n++;
    fprintf(stderr, "[DOF] focus depths %g %g\n", MEMF(g_esp + 4), MEMF(g_esp + 8));
}
