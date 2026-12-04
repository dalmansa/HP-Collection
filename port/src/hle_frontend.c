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
 * Built into the recompile with --exclude-manual naming this file.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define RECOMP_GENERATED_CODE
#include "recomp/gen/recomp_types.h"

extern int app_QuitItem(void);  /* hppoa.toml quit_item (scda/app/app.cpp) */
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
        MEM32(apt + kPatch[i].off) = kPatch[i].now;
    for (size_t i = 0; i < sizeof kVarNew; i++)
        MEM8(apt + kVarText + i) = (uint8_t)kVarNew[i];
    fprintf(stderr, "[MENU] title menu: five rows, the fifth Quit Game\n");
}

/* sub_001AB300(this, big, name, &apt, &cnst, ...): ret 0x14; finds name.apt and name.const in the loaded .big */
void sub_001AB300(void)
{
    const uint32_t name = MEM32(g_esp + 8), apt_out = MEM32(g_esp + 12);
    sub_001AB300_gen();
    if (!app_QuitItem() || !apt_out) return;
    uint32_t apt = MEM32(apt_out);
    if (apt && name_ends(name, "POA_FE")) patch_title_menu(apt);
}

/* sub_0001DF80(name, arg), cdecl: FSCommand dispatch through the game's table of 84 */
void sub_0001DF80(void)
{
    if (app_QuitItem() && name_is(MEM32(g_esp + 4), "STARTEYETOY")) {
        fprintf(stderr, "[MENU] Quit Game\n");
        xbox_HalReturnToFirmware(2);  /* the dashboard's place: the process ends */
    }
    sub_0001DF80_gen();
}
