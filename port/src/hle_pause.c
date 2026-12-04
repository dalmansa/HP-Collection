/**
 * The pause menu is up: the PC Settings page (scda/app/menu.cpp) opens on Back only then.
 *
 * PoA's pause menu is an APT movie (POA_IG_OPT), so the port can't add a row to it as HP1/HP2's hle_frontend.c
 * does. Its ActionScript calls the FSCommands PauseGame (sub_00021C90) when it opens and UnpauseGame
 * (sub_00021D00) when it closes; they are reached only through the FSCommand table (84 {name, handler} pairs at
 * 0x30EF28, filled by 0x00256C50 through sub_001AE6C0) and bracket the whole paused session, its Save Game /
 * Options / Quit Game screens included. Both bodies run unchanged; the flags are set after them.
 *
 * The inventory pauses the game the same way (POA_IG's SwitchToInventory calls PauseGame, then loads
 * POA_IG_REMEMBRAL), and its screens use Back themselves: the Folio Bruti closes on it, as do the inventory's pages.
 * Back there opened the PC Settings page instead (issue #12, "Can't close the book Folio Bruti"). So the page also
 * needs the pause menu's own movie: SwitchToPause loads POA_IG_OPT after PauseGame, SwitchToInventory never does.
 * The APT player's loader sub_001AB4E0 (this: 4 load slots of 0x110 bytes from +4, each a state word with the movie's
 * name at +8; a load ends with the state back to 0) tells which movie came in last: POA_IG_OPT marks the pause menu,
 * any other movie but the transition POA_TRANSITIONAL clears the mark, and so do PauseGame and UnpauseGame.
 *
 * Built into the recompile with --exclude-manual port/src/hle_pause.c (regen.sh).
 */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>

#define RECOMP_GENERATED_CODE
#include "recomp/gen/recomp_types.h"

static volatile LONG g_paused, g_pause_menu;
extern void sub_00021C90_gen(void);
extern void sub_00021D00_gen(void);
extern void sub_001AB4E0_gen(void);

int hppoa_GamePaused(void)
{
    return InterlockedCompareExchange(&g_paused, 0, 0) != 0 && InterlockedCompareExchange(&g_pause_menu, 0, 0) != 0;
}

/* FSCommand "PauseGame" */
void sub_00021C90(void)
{
    sub_00021C90_gen();
    InterlockedExchange(&g_pause_menu, 0);
    InterlockedExchange(&g_paused, 1);
}

/* FSCommand "UnpauseGame" */
void sub_00021D00(void)
{
    sub_00021D00_gen();
    InterlockedExchange(&g_paused, 0);
    InterlockedExchange(&g_pause_menu, 0);
}

#define SLOTS      4
#define SLOT_SIZE  272   /* 0x110 */
#define NAME_MAX   256

/* the guest string at s, without a path and an extension, is want (letters in either case) */
static int movie_is(uint32_t s, const char *want)
{
    uint32_t start = s, n = 0;
    while (n < NAME_MAX && MEM8(s + n)) {
        uint8_t c = MEM8(s + n);
        n++;
        if (c == '\\' || c == '/') start = s + n;
    }
    for (uint32_t p = start;; p++, want++) {
        uint8_t c = MEM8(p);
        if (c >= 'a' && c <= 'z') c -= 32;
        if (!*want) return c == 0 || c == '.';
        if (c != (uint8_t)*want) return 0;
    }
}

/* sub_001AB4E0(this): thiscall, loads the movies its slots ask for */
void sub_001AB4E0(void)
{
    const uint32_t slots = ecx + 4;
    uint32_t was[SLOTS];
    for (int i = 0; i < SLOTS; i++) was[i] = MEM32(slots + i * SLOT_SIZE);
    sub_001AB4E0_gen();
    for (int i = 0; i < SLOTS; i++) {
        uint32_t slot = slots + i * SLOT_SIZE;
        if (!was[i] || MEM32(slot)) continue;  /* nothing asked, or not loaded yet */
        uint32_t name = slot + 8;
        char text[64];
        int n = 0;
        while (n < (int)sizeof text - 1 && MEM8(name + n)) text[n] = (char)MEM8(name + n), n++;
        text[n] = 0;
        if (movie_is(name, "POA_TRANSITIONAL")) continue;
        LONG menu = movie_is(name, "POA_IG_OPT");
        InterlockedExchange(&g_pause_menu, menu);
        fprintf(stderr, "[PAGE] movie %s%s\n", text,
                g_paused ? (menu ? ": the pause menu, Back opens PC Settings" : ": paused, Back is the game's") : "");
    }
}
