/**
 * "Quit Game" on the title menu (hppoa.toml quit_item, on by default): a fifth row under New Game, Load Game, Bonus
 * Activities and Options that leaves to the desktop, in the menu's own look.
 *
 * The title menu is the APT movie POA_FE (data/gui/poa_fe.big), and that one movie holds two title menus. Frame 0's
 * script sends an Xbox or a GameCube to frame 1, a four-row menu (key handler at frame 25), and a PS2 to frame 119, the
 * same menu with a fifth row, EyeToy's "After School Games" (key handler at frame 143), laid out for five. On a PC the
 * Xbox gets the five-row menu, its fifth row named with the game's own string GUI_GENFRTXT_QUITGAME_001 ("Quit Game",
 * in every language of variables/Apt_Text.txt), and choosing it sends FSCommand StartEyetoy, which the Xbox build
 * registers as a no-op (sub_001AD2D0, a bare ret) and the dispatcher below takes as the way out.
 *
 * The movie is changed in memory as it loads: sub_001AB300 finds "<name>.apt" and "<name>.const" in the loaded .big
 * and hands back where they are, before anything reads them (offsets in the .apt are still relative to its start).
 * Each change is checked against the bytes the disc has first, and with any one different none is made. The changes,
 * by offset into POA_FE.apt (scripts as an APT disassembly shows them):
 *  - every jump back to the title menu (frame 0's, and each page's Back: the options, Bonus Activities, the
 *    attract-mode return) goes to frame 119 instead of 1. The PS2's own branches already did.
 *  - Options from the five-row menu: frame 248's GotoFrame 260 (the PS2 options page) becomes 345 (the Xbox one, where
 *    frame 118 sends the four-row menu).
 *  - New Game from the five-row menu: frame 174's script (load the loading screen) branches to frame 52's, the
 *    four-row menu's, which also sets _level0.ShowRemoveControl and calls _level4.WasUnplugedController() first (the
 *    Xbox's controller-removed screen); four Stop opcodes fill out the PushData it replaces, never reached.
 *  - the fifth row's choice: its FSCommand StopAmbience becomes StartEyetoy (that string, from frame 901's script)
 *    and its GotoFrame 901 (the EyeToy video) 259 (the row as it is, stopped).
 *  - the fifth row's text field (character 40) reads _level0.GUI_GENFRTXT_QUITGAME_001, written over the text of an
 *    unused copy of "_level0.GUI_GUIPAGETXT_GBALINK_001" (character 109's, the GameCube's GBA link page).
 *  - the EyeToy logo and "EyeToy USB Camera required" (character 44, placed at frame 253 beside the lit row) are
 *    scaled to nothing.
 *
 * "PC Settings" in the Options menus (hppoa.toml settings_item, on by default): the title menu's and the pause menu's
 * Options page gets a row that opens the port's settings page (scda/app/menu.cpp), as HP1 and HP2 have a Settings row
 * in their menus. Both movies (POA_FE, and POA_IG_OPT for the pause menu) hold two options pages: the Xbox's three rows
 * (Flying Control, Vibration, Subtitles) and the PS2's and GameCube's four, whose second, "Centre Screen", opens a page
 * that moves the picture on the TV. On a PC the Xbox gets the four-row page with that row named "PC Settings", and
 * choosing it sends FSCommand PlaySound (the row's own click) with a marker for an argument, which the dispatcher below
 * takes to open the port's page (the click is still played). The changes, by offset into each .apt, are listed in
 * kSettingsFe and kSettingsOpt below; the row's text field shows "PC Settings" as its own text (its variable emptied),
 * written over the text of the Centre Screen page's title, which is no longer reached, and so is the marker.
 *
 * Built into the recompile with --exclude-manual naming this file.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define RECOMP_GENERATED_CODE
#include "recomp/gen/recomp_types.h"

extern int app_QuitItem(void);  /* hppoa.toml quit_item (scda/app/app.cpp) */
extern int app_SettingsItem(void);           /* hppoa.toml settings_item (scda/app/app.cpp) */
extern void app_OpenSettingsPage(int where); /* scda/app/menu.cpp: 1 over the pause menu, 2 over the title menu */
extern int hppoa_GamePaused(void);           /* hle_pause.c: the pause menu is up */
extern void sub_001AB300_gen(void);
extern void sub_0001DF80_gen(void);
extern void __stdcall xbox_HalReturnToFirmware(unsigned long routine);

/* {offset into POA_FE.apt, the disc's 32-bit word there, the word it becomes} (decimal: these are not addresses) */
static const struct { uint32_t off, old, now; } kPatch[] = {
    {312256, 1u, 119u},          /* 4C3C0: frame 0, Xbox and GameCube: GotoFrame 1 -> 119 */
    {318900, 1u, 119u},          /* 4DDB4: Back from the PS2 options page (Xbox branch) */
    {318960, 1u, 119u},          /* 4DDF0: ... (GameCube branch) */
    {324956, 1u, 119u},          /* 4F55C: Back from the Xbox options page */
    {325016, 1u, 119u},          /* 4F598: ... (GameCube branch) */
    {330312, 1u, 119u},          /* 50A48: Back from the GameCube options page */
    {338788, 1u, 119u},          /* 52B64: Back from the GBA link page */
    {339112, 1u, 119u},          /* 52CA8: Back from Bonus Activities (Xbox branch) */
    {339172, 1u, 119u},          /* 52CE4: ... (GameCube branch) */
    {340428, 1u, 119u},          /* 531CC: Back from the GameCube's Bonus Activities (Xbox branch) */
    {340488, 1u, 119u},          /* 53208: ... (GameCube branch) */
    {348100, 1u, 119u},          /* 54FC4: the attract-mode video's end */
    {348432, 1u, 119u},          /* 55110: ... */
    {348772, 1u, 119u},          /* 55264: ... */
    {349376, 1u, 119u},          /* 554C0: frame 903's return */
    {317120, 260u, 345u},        /* 4D6C0: frame 248: GotoFrame 260 (PS2 options) -> 345 (Xbox options) */
    {316688, 358304u, 375080u},  /* 4D510: fifth row: GetURL "FSCommand:StopAmbience" -> "FSCommand:StartEyetoy" */
    {316700, 901u, 259u},        /* 4D51C: fifth row: GotoFrame 901 -> 259 */
    {1700, 18172u, 22416u},      /* 6A4: character 40's variable -> the string at 5790 */
    {92316, 1065353216u, 0u},    /* 1689C: frame 253, character 44's placement: scale x 1.0 -> 0 */
    {92328, 1065353216u, 0u},    /* 168A8: ... scale y 1.0 -> 0 */
    {316840, 150u, 153u},        /* 4D5A8: frame 174: PushData (0x96) -> Branch (0x99) */
    {316844, 1u, 4294964616u},   /* 4D5AC: ... its offset, -2680: to 4CB38, frame 52's script */
    {316848, 358500u, 117901063u}, /* 4D5B0: ... the PushData's item pointer -> four Stop opcodes (07) */
};
#define kOptionsGoto 317120u /* 4D6C0: the entry above that sends the five-row menu's Options to the Xbox page */
#define kVarText 22416u /* 5790 */
static const char kVarOld[] = "_level0.GUI_GUIPAGETXT_GBALINK_001";
static const char kVarNew[] = "_level0.GUI_GENFRTXT_QUITGAME_001";

/* the guest string at s is want, letters in either case */
static int name_is(uint32_t s, const char *want)
{
    for (;; s++, want++) {
        uint8_t c = MEM8(s);
        if (c >= 'a' && c <= 'z') c -= 32;
        if (c != (uint8_t)*want) return 0;
        if (!c) return 1;
    }
}

/* ... or ends in it after a path */
static int name_ends(uint32_t s, const char *want)
{
    uint32_t n = 0, w = (uint32_t)strlen(want);
    while (n < 260 && MEM8(s + n)) n++;
    if (n < w) return 0;
    if (n > w && MEM8(s + n - w - 1) != '\\' && MEM8(s + n - w - 1) != '/') return 0;
    return name_is(s + n - w, want);
}

static void patch_title_menu(uint32_t apt)
{
    for (size_t i = 0; i < sizeof kPatch / sizeof kPatch[0]; i++)
        if (MEM32(apt + kPatch[i].off) != kPatch[i].old) {
            fprintf(stderr, "[MENU] POA_FE.apt is not the disc's (offset %u): no Quit Game row\n",
                    (unsigned)kPatch[i].off);
            return;
        }
    for (size_t i = 0; i < sizeof kVarOld; i++)
        if (MEM8(apt + kVarText + i) != (uint8_t)kVarOld[i]) {
            fprintf(stderr, "[MENU] POA_FE.apt is not the disc's (its strings): no Quit Game row\n");
            return;
        }
    for (size_t i = 0; i < sizeof kPatch / sizeof kPatch[0]; i++)
        if (!(kPatch[i].off == kOptionsGoto && app_SettingsItem()))  /* the PC Settings row's page is the PS2 one */
            MEM32(apt + kPatch[i].off) = kPatch[i].now;
    for (size_t i = 0; i < sizeof kVarNew; i++)
        MEM8(apt + kVarText + i) = (uint8_t)kVarNew[i];
    fprintf(stderr, "[MENU] title menu: five rows, the fifth Quit Game\n");
}

/* ── PC Settings ─────────────────────────────────────────────────────────────────────────────────────────────────── */
typedef struct { uint32_t off, old, now; } Word;
typedef struct { uint32_t off; const char *old, *now; } Text;

static const char kCentreVar[] = "_level0.GUI_GENFRTXT_CENTRESCREEN_001";
static const char kRowText[] = "PC Settings";
static const char kMarker[] = "xboxrecomp:PCSettings";  /* the click's argument when the row is chosen */

/* POA_FE.apt: the four-row PS2 options page (frame 260, key handler at frame 303) */
static const Word kSettingsFe[] = {
    {314680, 345u, 260u},        /* 4CD38: frame 118, the four-row menu's Options: GotoFrame 345 (Xbox page) -> 260 */
    {322656, 150u, 153u},        /* 4EC60: Centre Screen chosen: PushData (0x96) -> Branch (0x99) ... */
    {322660, 1u, 30u},           /* 4EC64: ... +30: to 4EC86, the click, past removeListener (the page keeps its keys) */
    {322664, 361484u, 117901063u}, /* 4EC68: ... the PushData's item pointer -> four Stop opcodes (07), never reached:
                                  * the loader walks the code opcode by opcode, and a pointer there is no opcode */
    {322700, 361520u, 23600u},   /* 4EC8C: the click's argument "gui_mem::eAudioEvent_ACTION_4" (58430) -> the marker */
    {322704, 129u, 153u},        /* 4EC90: GotoFrame 762 (the Centre Screen page) -> Branch ... */
    {322708, 762u, 8u},          /* 4EC94: ... +8: to 4ECA0, the handler's end */
    {2272, 18684u, 23556u},      /* 8E0: character 54 (the row's text): its text -> "PC Settings" at 5C04 */
    {2276, 18688u, 18684u},      /* 8E4: ... its variable -> "" (48FC) */
    {3140, 19488u, 23556u},      /* C44: character 77 (the row's lit text, in sprite 78): its text -> "PC Settings" */
    {3144, 19492u, 19488u},      /* C48: ... its variable -> "" (4C20) */
};
static const Text kSettingsFeText[] = {
    {23556, kCentreVar, kRowText},  /* 5C04: character 126's variable (the Centre Screen page's title) */
    {23600, kCentreVar, kMarker},   /* 5C30: character 127's */
};
#define kFeClick 361520u  /* 58430: "gui_mem::eAudioEvent_ACTION_4" */

/* POA_IG_OPT.apt: the pause menu's four-row options page (frame 190, key handler at frame 235) */
static const Word kSettingsOpt[] = {
    {198036, 277u, 190u},        /* 30594: Options on an Xbox: GotoFrame 277 (the three-row page) -> 190 */
    {206024, 33031u, 33177u},    /* 324C8: Centre Screen chosen: Stop (07) -> Branch (99) ... */
    {206028, 362u, 38u},         /* 324CC: ... +38: to 324F6, the click, past GotoFrame 362 and removeListener */
    {206076, 220312u, 13936u},   /* 324FC: the click's argument (35C98) -> the marker at 3670 */
    {2624, 13280u, 13980u},      /* A40: character 61 (the row's text): its text -> "PC Settings" at 369C */
    {2628, 13284u, 13280u},      /* A44: ... its variable -> "" (33E0) */
};
static const Text kSettingsOptText[] = {
    {13980, kCentreVar, kRowText},  /* 369C: character 85's variable (the Centre Screen page's title) */
    {13936, kCentreVar, kMarker},   /* 3670: character 84's */
};
#define kOptClick 220312u  /* 35C98 */

static uint32_t g_fe_apt, g_opt_apt;  /* the movies as last loaded, for the click's own argument */

static int text_is(uint32_t s, const char *want)
{
    for (;; s++, want++) {
        if (MEM8(s) != (uint8_t)*want) return 0;
        if (!*want) return 1;
    }
}

static int patch_movie(uint32_t apt, const char *movie, const Word *w, size_t nw, const Text *t, size_t nt)
{
    for (size_t i = 0; i < nw; i++)
        if (MEM32(apt + w[i].off) != w[i].old) {
            fprintf(stderr, "[MENU] %s.apt is not the disc's (offset %u): no PC Settings row\n", movie, (unsigned)w[i].off);
            return 0;
        }
    for (size_t i = 0; i < nt; i++)
        if (!text_is(apt + t[i].off, t[i].old)) {
            fprintf(stderr, "[MENU] %s.apt is not the disc's (its strings): no PC Settings row\n", movie);
            return 0;
        }
    for (size_t i = 0; i < nw; i++) MEM32(apt + w[i].off) = w[i].now;
    for (size_t i = 0; i < nt; i++)
        for (size_t k = 0; k <= strlen(t[i].now); k++) MEM8(apt + t[i].off + k) = (uint8_t)t[i].now[k];
    fprintf(stderr, "[MENU] %s: Options has a PC Settings row\n", movie);
    return 1;
}

#define N(a) (sizeof (a) / sizeof (a)[0])

/* sub_001AB300(this, big, name, &apt, &cnst, ...): ret 0x14; finds name.apt and name.const in the loaded .big */
void sub_001AB300(void)
{
    const uint32_t name = MEM32(g_esp + 8), apt_out = MEM32(g_esp + 12);
    sub_001AB300_gen();
    uint32_t apt = apt_out ? MEM32(apt_out) : 0;
    if (!apt) return;
    if (name_ends(name, "POA_FE")) {
        if (app_QuitItem()) patch_title_menu(apt);
        g_fe_apt = app_SettingsItem() && patch_movie(apt, "POA_FE", kSettingsFe, N(kSettingsFe), kSettingsFeText,
                                                     N(kSettingsFeText)) ? apt : 0;
    } else if (name_ends(name, "POA_IG_OPT")) {
        g_opt_apt = app_SettingsItem() && patch_movie(apt, "POA_IG_OPT", kSettingsOpt, N(kSettingsOpt), kSettingsOptText,
                                                      N(kSettingsOptText)) ? apt : 0;
    }
}

/* sub_0001DF80(name, arg), cdecl: FSCommand dispatch through the game's table of 84 */
void sub_0001DF80(void)
{
    if (app_QuitItem() && name_is(MEM32(g_esp + 4), "STARTEYETOY")) {
        fprintf(stderr, "[MENU] Quit Game\n");
        xbox_HalReturnToFirmware(2);  /* the dashboard's place: the process ends */
    }
    uint32_t arg = MEM32(g_esp + 8);
    if (arg && text_is(arg, kMarker)) {
        /* over the pause menu while it is up (hle_pause.c), else over the title menu */
        int pause = hppoa_GamePaused() && g_opt_apt;
        fprintf(stderr, "[MENU] PC Settings from the %s menu\n", pause ? "pause" : "title");
        app_OpenSettingsPage(pause ? 1 : 2);
        MEM32(g_esp + 8) = pause ? g_opt_apt + kOptClick : g_fe_apt + kFeClick;  /* the row's own click */
    }
    sub_0001DF80_gen();
}
