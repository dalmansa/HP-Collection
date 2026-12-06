/**
 * "PC Settings" in the Options menus (hppoa.toml settings_item, on by default): the title menu's Options (the Great
 * Hall menu with the Goblet) and the pause menu's Options get a row that opens the port's settings page
 * (scda/app/menu.cpp), as HP1, HP2 and HP3 have a Settings row in their menus.
 *
 * Both pages are EA APT movies streamed from data.big: GOF_TS_O (title: Vibration and Subtitles, each a label over an
 * ON / OFF value) and GOF_IG_PS_O (pause: Vibration, Subtitles and Autosave). Their script builds a screen manager
 * (SM) whose focus manager (FM) holds the rows, and its key handlers call root.leaveScreenAccept() on A and
 * root.toggleOption(dir) on left / right. Neither page has a spare row, so one is added:
 *  - a text "PC Settings" (a copy of the page's own label character, its own words as content) and a row object to
 *    take the focus (title: a copy of the row sprite whose arrows show on the focused row; pause: another instance of
 *    the imported option_mc, its option text emptied, so only its arrows show), placed below the others, which move
 *    up a little to make room;
 *  - script after the page's own, before its final Stop: the row joins FM, and leaveScreenAccept and toggleOption are
 *    wrapped, the originals kept under another name: with the new row focused A sends EAUKAudio.SendEvent with a
 *    marker (taken below to open the page) and left / right do nothing; otherwise the originals run. The title page
 *    also wraps hideMenuItems / showMenuItems so the new row hides and shows with the others (the parchment's
 *    animation).
 * The names the script needs are written over strings of the movie's constants that only its PC (platform "WIN")
 * code or its trace messages use; the Xbox's _global.platform is "XBOX" (default.xbe) and nothing reads them.
 *
 * The .apt can't grow where it is (it sits in the streamed .big, its .const right behind it), so the page is built in
 * a buffer of its own, once: the disc's .apt copied in, the new characters, places and frame script after it (the
 * frame's action copied with the new script before its Stop; branches are relative, offsets into the .apt stay valid).
 * Every movie load goes through sub_0006E970(owner, apt, const, entry), on the first stream of the page and on a
 * cached one alike; it is handed the buffer in place of the .apt. EA's loader turns the .apt's offsets into pointers
 * as it loads a movie and back into offsets as it unloads it (the code walker sub_00077470 runs both ways), so the
 * buffer is reused as the streamed copy would be. The .const is changed where it is, on each stream. Nothing is
 * changed unless the .apt and .const are byte for byte the disc's (length and FNV-1a hash), and the menus then load
 * as the Xbox's.
 *
 * Quit to the desktop (hppoa.toml quit_item, on by default), as HP1 and HP3 have it in their menus:
 *  - the title menu (GOF_TS, the options under the Goblet, cycled with left / right) has a Quit option of its own, added
 *    only when _global.platform is "WIN" (the PC release: $GUI_MAIN_MENU_QUIT, in every language of the disc). Its
 *    platform test's BranchIfTrue (GOF_TS.apt 0x1644, operand 0x1648: 0x12, past the Quit option) gets a 0, so the
 *    option is always added. Choosing it would call Game.Quit (sub_0006AF80, which the Xbox build also calls as it
 *    starts, so it can't be the way out): those 24 bytes (0x1554-0x156B) send EAUKAudio.SendEvent with "Quit To
 *    Desktop" instead, which the dispatcher below takes to leave, and branch past the rest, filled with Not opcodes
 *    (never run; the loader's walker reads every opcode). The words go over a Trace's .const string ("open bonus
 *    movies menu").
 *  - the pause menu (GOF_IG_PS: Resume, End Level, Options, Quit to the title...) builds its rows with AddMenuItem into
 *    six slots, menu_0..menu_5, which are never all used in one player. Its script gets AddMenuItem("Quit To Desktop")
 *    when a slot is left, and acceptFn is wrapped: with that row focused A sends EAUKAudio.SendEvent with the row's
 *    words, which the dispatcher below takes to leave; otherwise the original runs. The page is built in a buffer as
 *    the Options pages are (only its frame script changes); the row's words and the original's new name are written
 *    over two .const strings that only Trace reads ("Leave Screen", "Resume Game").
 *
 * Built into the recompile with --exclude-manual naming this file (regen.sh).
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define RECOMP_GENERATED_CODE
#include "recomp/gen/recomp_types.h"

extern int app_SettingsItem(void);           /* hppoa.toml settings_item (scda/app/app.cpp) */
extern int app_QuitItem(void);               /* hppoa.toml quit_item (scda/app/app.cpp) */
extern void __stdcall xbox_HalReturnToFirmware(unsigned long routine);
extern void app_OpenSettingsPage(int where); /* scda/app/menu.cpp: 2 opens it until it is closed */
extern uint32_t xbox_HeapAlloc(uint32_t size, uint32_t alignment); /* src/kernel/xbox_memory_layout.c */

static const char kMarker[] = "xbrPCSettings"; /* SendEvent's third argument from the new row */
static const char kRowText[] = "PC Settings";
static const char kQuitText[] = "Quit To Desktop"; /* the pause row's words, and its SendEvent marker */

/* ── APT bytecode (opcodes as EA's interpreter and the walker sub_00077470 read them) ───────────────────────────── */
enum {
    kNot = 0x12, kEquals2 = 0x49, kSetMember = 0x4F, kCallMethod = 0x52, kPushZero = 0x59, kPushOne = 0x5A,
    kPushThis = 0x70, kPushGlobal = 0x71, kPushTrue = 0x73, kPushFalse = 0x74, kStop = 0x07, kEnd = 0x00,
    kDefineFunction2 = 0x8E, kBranch = 0x99, kBranchIfTrue = 0x9D, kPushConst = 0xA2, kGetNamedMember = 0xAF,
    kCallNamedMethodPop = 0xB2, kPushByte = 0xB5, kPushRegister = 0xB9, kLess2 = 0x48, kPushValueOfVar = 0xAE,
    kCallNamedFuncPop = 0xB0,
};
#define kFnFlags 0x012Au /* DefineFunction2: _global preloaded, this / arguments / super suppressed (as the pages' own) */

typedef struct {
    uint32_t base, p; /* the buffer, and the write offset into it (offsets as the .apt's) */
} Asm;

static void emit(Asm *a, uint8_t b) { MEM8(a->base + a->p++) = b; }
static void emit2(Asm *a, uint8_t op, uint8_t arg) { emit(a, op), emit(a, arg); }
static void word(Asm *a, uint32_t w) { MEM32(a->base + a->p) = w, a->p += 4; }
static void align4(Asm *a) { while (a->p & 3) emit(a, 0); }

/* an opcode with a 32-bit operand (aligned to 4, as the interpreter reads it): the operand's offset, for patch_to */
static uint32_t branch(Asm *a, uint8_t op)
{
    emit(a, op), align4(a);
    uint32_t at = a->p;
    word(a, 0);
    return at;
}
static void patch_to(Asm *a, uint32_t operand) { MEM32(a->base + operand) = a->p - (operand + 4); }

/* DefineFunction2 header (name, parameter count, registers and flags, parameter array, body size, the two words the
 * loader keeps there): the body follows; end_function writes its size */
static uint32_t function(Asm *a, uint32_t name, uint32_t nparams, uint32_t regs, uint32_t params)
{
    emit(a, kDefineFunction2), align4(a);
    word(a, name), word(a, nparams), word(a, regs | kFnFlags << 16), word(a, params);
    uint32_t size_at = a->p;
    word(a, 0), word(a, 0x98765432u), word(a, 0x12345678u);
    return size_at;
}
static void end_function(Asm *a, uint32_t size_at) { MEM32(a->base + size_at) = a->p - (size_at + 12); }

/* _global.root.<a>.<b>... */
static void root_path(Asm *a, const uint8_t *names, int n)
{
    emit(a, kPushGlobal);
    for (int i = 0; i < n; i++) emit2(a, kGetNamedMember, names[i]);
}

/* ── One options page ───────────────────────────────────────────────────────────────────────────────────────────── */
typedef struct { uint32_t off; float y; } Move;   /* a place record and its new y */
typedef struct { uint32_t off; const char *old, *now; } Name;  /* a .const string written over */

typedef struct {
    const char *movie;
    uint32_t apt_len, apt_fnv, const_len, const_fnv;
    uint32_t record, chars, nchars;     /* the movie record, its character table and count */
    uint32_t frame, items, nitems;      /* frame 0's record, its item array and count */
    uint32_t action, code, stop;        /* frame 0's action item, its script, the script's final Stop (End after) */
    uint32_t label, label_place;        /* the label character copied for "PC Settings", and its place copied */
    float label_y;
    uint32_t row_place;                 /* the row object's place copied for the new row */
    float row_y;
    uint32_t depth_label, depth_row;    /* free depths for the two */
    uint32_t empty;                     /* an empty string in the .apt */
    const char *row_name, *label_name;  /* place names (label_name 0: the label's place has none) */
    uint32_t anon_name, anon_params;    /* an anonymous function's name ("") and parameter array (none) */
    uint32_t toggle_params, toggle_reg; /* toggleOption's parameter array (dir) and its register */
    const Move *moves; int nmoves;
    const Name *names; int nnames;
    /* constant pool indices (the page's pool is set once at the start of its script) */
    uint8_t SM, FM, root, getFocusedMember, addMember, channel, sfxevent, EAUKAudio, SendEvent, leaveScreenAccept,
        toggleOption, marker, row, xbrAccept, xbrToggle;
    /* title page only (0 when absent) */
    uint8_t visible, hideMenuItems, showMenuItems, xbrHide, xbrShow, label_ref;
    /* pause page only */
    uint8_t optionText, emptyconst;
    /* state */
    uint32_t buf, const_fnv_patched;
} Page;

static const Move kTitleMoves[] = {
    {0x504, 158.1f}, {0x404, 226.5f}, {0x484, 221.75f},  /* vibration_tf, vibration_mc, menu_1 (16 up) */
    {0x584, 269.1f}, {0x444, 338.5f}, {0x544, 331.75f},  /* subtitle_tf, subtitle_mc, menu_2 (32 up) */
};
static const Name kTitleNames[] = {  /* only the platform "WIN" key handlers read these (GOF_TS_O.apt 0xDB8-0x121F) */
    {0xA1C, "keyboardAccept", kMarker}, {0xA2C, "keyboardDown", "menu_3"}, {0xA6C, "keyboardLeft", "xbrAccept"},
    {0xA7C, "keyboardRight", "xbrToggle"}, {0x98C, "keyboardUp", "xbrHide"}, {0x9F0, "keyboardDecline", "xbrShow"},
    {0x9C8, "keyboardId", "pc_tf"},
};
static const Move kPauseMoves[] = {
    {0x558, 123.1f}, {0x698, 160.35f},  /* "Vibration", vibration_mc (20 up) */
    {0x5D8, 216.3f}, {0x718, 254.2f},   /* "Subtitles", subtitle_mc (33 up) */
    {0x598, 311.6f}, {0x6D8, 348.55f},  /* "Autosave", autosave_mc (46 up) */
};
static const Name kPauseNames[] = {  /* trace messages and the "WIN" button text (GOF_IG_PS_O.apt 0x16C4-0x16E7) */
    {0xC54, "AcceptKeyText", kMarker}, {0x8C0, "rumble: ", "pc_mc"}, {0x8E8, "subtitle: ", "xbrAccept"},
    {0x900, "autosave: ", "xbrToggle"},
};

static Page g_pages[] = {
    {
        .movie = "GOF_TS_O", .apt_len = 6572, .apt_fnv = 0xAC84FE4Cu, .const_len = 2768, .const_fnv = 0x4C1BF921u,
        .record = 0x120, .chars = 0xF4, .nchars = 11, .frame = 0x288, .items = 0x348, .nitems = 11,
        .action = 0x3BC, .code = 0x784, .stop = 0x1421,
        .label = 0x24C /* subtitle label */, .label_place = 0x584, .label_y = 380.1f,
        .row_place = 0x544 /* menu_2 */, .row_y = 392.6f, .depth_label = 44, .depth_row = 45, .empty = 0x32C,
        .row_name = "menu_3", .label_name = "pc_tf", .anon_name = 0x18A4, .anon_params = 0x18A8,
        .toggle_params = 0x17A0, .toggle_reg = 4,
        .moves = kTitleMoves, .nmoves = 6, .names = kTitleNames, .nnames = 7,
        .SM = 20, .FM = 21, .root = 24, .getFocusedMember = 40, .addMember = 48, .channel = 53 /* fe_languagebar */,
        .sfxevent = 54, .EAUKAudio = 55, .SendEvent = 56, .leaveScreenAccept = 77, .toggleOption = 84,
        .marker = 78, .row = 79, .xbrAccept = 87, .xbrToggle = 88,
        .visible = 1, .hideMenuItems = 33, .showMenuItems = 61, .xbrHide = 66, .xbrShow = 75, .label_ref = 72,
    },
    {
        .movie = "GOF_IG_PS_O", .apt_len = 7601, .apt_fnv = 0x291FC1F8u, .const_len = 3364, .const_fnv = 0x285D2390u,
        .record = 0x148, .chars = 0x10C, .nchars = 15, .frame = 0x364, .items = 0x4B0, .nitems = 11,
        .action = 0x550, .code = 0xA00, .stop = 0x1770,
        .label = 0x2B0 /* "Vibration" */, .label_place = 0x558, .label_y = 405.6f,
        .row_place = 0x6D8 /* autosave_mc */, .row_y = 398.6f, .depth_label = 5, .depth_row = 52, .empty = 0x1BC0,
        .row_name = "pc_mc", .label_name = 0, .anon_name = 0x1BC0, .anon_params = 0x1BC4,
        .toggle_params = 0x1B30, .toggle_reg = 3,
        .moves = kPauseMoves, .nmoves = 6, .names = kPauseNames, .nnames = 4,
        .SM = 11, .FM = 54, .root = 17, .getFocusedMember = 55, .addMember = 98, .channel = 29 /* gui_pause_screen */,
        .sfxevent = 30, .EAUKAudio = 31, .SendEvent = 32, .leaveScreenAccept = 71, .toggleOption = 82,
        .marker = 92, .row = 21, .xbrAccept = 24, .xbrToggle = 26,
        .optionText = 63, .emptyconst = 49,
    },
};

static uint32_t fnv(uint32_t at, uint32_t n)
{
    uint32_t h = 0x811C9DC5u;
    for (uint32_t i = 0; i < n; i++) h = (h ^ MEM8(at + i)) * 0x01000193u;
    return h;
}

static uint32_t put_string(Asm *a, const char *s)
{
    uint32_t at = a->p;
    do emit(a, (uint8_t)*s); while (*s++);
    align4(a);
    return at;
}

/* if (_global.root.SM.FM.getFocusedMember() == _global.root.<row>) -> the stack holds the comparison */
static void row_focused(Asm *a, const Page *g)
{
    emit(a, kPushZero);
    const uint8_t fm[] = {g->root, g->SM, g->FM};
    root_path(a, fm, 3);
    emit2(a, kPushConst, g->getFocusedMember), emit(a, kCallMethod);
    const uint8_t row[] = {g->root, g->row};
    root_path(a, row, 2);
    emit(a, kEquals2);
}

/* this.<keep> = this.<name>; this.<name> = function ... (the body is the caller's; returns the size word) */
static uint32_t wrap(Asm *a, const Page *g, uint8_t name, uint8_t keep, uint32_t nparams, uint32_t regs, uint32_t params)
{
    emit(a, kPushThis), emit2(a, kPushConst, keep), emit(a, kPushThis), emit2(a, kGetNamedMember, name), emit(a, kSetMember);
    emit(a, kPushThis), emit2(a, kPushConst, name);
    return function(a, g->anon_name, nparams, regs, nparams ? params : g->anon_params);
}

/* _global.root.<method>() */
static void call_root(Asm *a, const Page *g, uint8_t method, int one_reg)
{
    if (one_reg) emit2(a, kPushRegister, (uint8_t)g->toggle_reg), emit(a, kPushOne);
    else emit(a, kPushZero);
    const uint8_t r[] = {g->root};
    root_path(a, r, 1);
    emit2(a, kCallNamedMethodPop, method);
}

/* <_global.root or this>.<obj>._visible = v */
static void set_visible(Asm *a, const Page *g, int from_this, uint8_t obj, int v)
{
    if (from_this) {
        emit(a, kPushThis), emit2(a, kGetNamedMember, obj);
    } else {
        const uint8_t r[] = {g->root, obj};
        root_path(a, r, 2);
    }
    emit2(a, kPushConst, g->visible), emit(a, v ? kPushTrue : kPushFalse), emit(a, kSetMember);
}

/* the page's new script, run after its own (before its final Stop) */
static void new_script(Asm *a, const Page *g, uint32_t params)
{
    /* this.SM.FM.addMember(this.<row>) */
    emit(a, kPushThis), emit2(a, kGetNamedMember, g->row), emit(a, kPushOne);
    emit(a, kPushThis), emit2(a, kGetNamedMember, g->SM), emit2(a, kGetNamedMember, g->FM);
    emit2(a, kCallNamedMethodPop, g->addMember);

    if (g->optionText) {  /* pause: this.<row>.optionText = "" (the option shows only its arrows) */
        emit(a, kPushThis), emit2(a, kGetNamedMember, g->row), emit2(a, kPushConst, g->optionText);
        emit2(a, kPushConst, g->emptyconst), emit(a, kSetMember);
    }

    /* leaveScreenAccept: the new row sends the marker; any other runs the page's own */
    uint32_t fn = wrap(a, g, g->leaveScreenAccept, g->xbrAccept, 0, 2, 0);
    row_focused(a, g);
    emit(a, kNot);
    uint32_t other = branch(a, kBranchIfTrue);
    emit2(a, kPushConst, g->marker), emit2(a, kPushConst, g->channel), emit2(a, kPushConst, g->sfxevent);
    emit2(a, kPushByte, 3);
    emit(a, kPushGlobal), emit2(a, kGetNamedMember, g->EAUKAudio), emit2(a, kCallNamedMethodPop, g->SendEvent);
    uint32_t done = branch(a, kBranch);
    patch_to(a, other);
    call_root(a, g, g->xbrAccept, 0);
    patch_to(a, done);
    end_function(a, fn);
    emit(a, kSetMember);

    /* toggleOption(dir): nothing on the new row */
    fn = wrap(a, g, g->toggleOption, g->xbrToggle, 1, g->toggle_reg + 1, params);
    row_focused(a, g);
    done = branch(a, kBranchIfTrue);
    call_root(a, g, g->xbrToggle, 1);
    patch_to(a, done);
    end_function(a, fn);
    emit(a, kSetMember);

    if (g->hideMenuItems) {  /* title: the new row hides and shows with the others */
        for (int show = 0; show < 2; show++) {
            fn = wrap(a, g, show ? g->showMenuItems : g->hideMenuItems, show ? g->xbrShow : g->xbrHide, 0, 2, 0);
            call_root(a, g, show ? g->xbrShow : g->xbrHide, 0);
            set_visible(a, g, 0, g->row, show);
            set_visible(a, g, 0, g->label_ref, show);
            end_function(a, fn);
            emit(a, kSetMember);
        }
        /* hidden until the parchment has come down (hideMenuItems ran before this) */
        set_visible(a, g, 1, g->row, 0);
        set_visible(a, g, 1, g->label_ref, 0);
    }
}

static int build(Page *g, uint32_t apt)
{
    const uint32_t extra = 8192;
    if (!g->buf) {
        g->buf = xbox_HeapAlloc(g->apt_len + extra, 16);
        if (!g->buf) return 0;
    }
    uint32_t b = g->buf;
    memset((void *)XBOX_PTR(b), 0, g->apt_len + extra);
    memcpy((void *)XBOX_PTR(b), (const void *)XBOX_PTR(apt), g->apt_len);
    Asm a = {b, (g->apt_len + 3) & ~3u};

    /* the rows move up */
    for (int i = 0; i < g->nmoves; i++) MEMF(b + g->moves[i].off + 0x24) = g->moves[i].y;

    /* strings */
    uint32_t text = put_string(&a, kRowText);
    uint32_t row_name = put_string(&a, g->row_name);
    uint32_t label_name = g->label_name ? put_string(&a, g->label_name) : 0;

    /* the label character: a copy of the page's, "PC Settings" its content, no variable */
    uint32_t chr = a.p;
    for (uint32_t i = 0; i < 0x3C; i += 4) word(&a, MEM32(b + g->label + i));
    MEM32(b + chr + 0x34) = text;
    MEM32(b + chr + 0x38) = g->empty;
    uint32_t table = a.p;  /* the character table, one longer */
    for (uint32_t i = 0; i < g->nchars; i++) word(&a, MEM32(b + g->chars + 4 * i));
    word(&a, chr);
    MEM32(b + g->record + 20) = g->nchars + 1;
    MEM32(b + g->record + 24) = table;

    /* the two places: the label, and the row object */
    uint32_t pl = a.p;
    for (uint32_t i = 0; i < 0x40; i += 4) word(&a, MEM32(b + g->label_place + i));
    MEM32(b + pl + 8) = g->depth_label;
    MEM32(b + pl + 12) = g->nchars;  /* the new character */
    MEMF(b + pl + 0x24) = g->label_y;
    if (label_name) MEM32(b + pl + 4) |= 0x20, MEM32(b + pl + 0x34) = label_name;
    uint32_t pr = a.p;
    for (uint32_t i = 0; i < 0x40; i += 4) word(&a, MEM32(b + g->row_place + i));
    MEM32(b + pr + 8) = g->depth_row;
    MEMF(b + pr + 0x24) = g->row_y;
    MEM32(b + pr + 0x34) = row_name;
    uint32_t items = a.p;  /* frame 0's items, the two places after the page's own */
    for (uint32_t i = 0; i < g->nitems; i++) word(&a, MEM32(b + g->items + 4 * i));
    word(&a, pl), word(&a, pr);
    MEM32(b + g->frame) = g->nitems + 2;
    MEM32(b + g->frame + 4) = items;

    /* the toggleOption wrapper's parameter array (dir, in toggleOption's register): its own, since the loader turns
     * each function's parameter names into pointers and the page's toggleOption keeps the one it has */
    uint32_t params = a.p;
    word(&a, g->toggle_reg), word(&a, MEM32(b + g->toggle_params + 4));

    /* frame 0's script: the page's own up to its final Stop, the new script, Stop, End. The loader walks a script
     * opcode by opcode from its start, so nothing but opcodes goes in it. */
    uint32_t code = a.p;
    for (uint32_t i = g->code; i < g->stop; i++) emit(&a, MEM8(b + i));
    new_script(&a, g, params);
    emit(&a, kStop), emit(&a, kEnd);
    MEM32(b + g->action + 4) = code;
    if (a.p > g->apt_len + extra) {  /* can't happen with these pages; checked all the same */
        fprintf(stderr, "[MENU] %s: the page outgrew its buffer\n", g->movie);
        return 0;
    }
    fprintf(stderr, "[MENU] %s: Options has a PC Settings row (%u bytes added)\n", g->movie, a.p - g->apt_len);
    return 1;
}

static int names_are_disc(const Page *g, uint32_t cst)
{
    for (int i = 0; i < g->nnames; i++)
        for (const char *s = g->names[i].old, *e = s + strlen(s) + 1; s < e; s++)
            if (MEM8(cst + g->names[i].off + (uint32_t)(s - g->names[i].old)) != (uint8_t)*s) return 0;
    return 1;
}

/* the page's .apt to load instead of apt, or 0 */
static uint32_t options_page(uint32_t apt, uint32_t cst)
{
    for (size_t k = 0; k < sizeof g_pages / sizeof g_pages[0]; k++) {
        Page *g = &g_pages[k];
        if (MEM32(cst + 20) != g->record) continue;  /* the .const's movie offset (an offset until loaded) */
        uint32_t h = fnv(cst, g->const_len);
        if (h == g->const_fnv && names_are_disc(g, cst)) {
            for (int i = 0; i < g->nnames; i++) {
                const char *s = g->names[i].now;
                uint32_t at = cst + g->names[i].off, room = (uint32_t)strlen(g->names[i].old);
                for (uint32_t j = 0; j <= room; j++) MEM8(at + j) = j < strlen(s) ? (uint8_t)s[j] : 0;
            }
            g->const_fnv_patched = fnv(cst, g->const_len);
        } else if (!g->const_fnv_patched || h != g->const_fnv_patched) {
            continue;
        }
        if (!g->buf || MEM32(g->buf + g->action + 4) == g->code) {  /* not built yet */
            if (fnv(apt, g->apt_len) != g->apt_fnv) {
                fprintf(stderr, "[MENU] %s.apt is not the disc's: no PC Settings row\n", g->movie);
                return 0;
            }
            if (!build(g, apt)) return 0;
        }
        return g->buf;
    }
    return 0;
}

/* ── Quit to the desktop ──────────────────────────────────────────────────────────────────────────────────────────── */
/* the title menu, GOF_TS */
enum { kTsAptLen = 9832, kTsConstLen = 4720, kTsRecord = 0x120, kTsQuitBranch = 0x1648, kTsQuitCall = 0x1554,
       kTsMarker = 0xE44 };
#define kTsAptFnv 0xE26B5AD4u
#define kTsConstFnv 0x7FB80FDAu

/* the pause menu, GOF_IG_PS: constant pool indices, and the .const strings written over {offset, disc's, room} */
enum {
    kPsAptLen = 6669, kPsConstLen = 3769, kPsRecord = 0x100, kPsAction = 0x3D8, kPsCode = 0x7B8, kPsStop = 0x140D,
    kPsSM = 3, kPsRoot = 24, kPsNextMenuItem = 28, kPsLevelName = 29, kPsResumeGame = 34 /* -> xbrAccept */,
    kPsLeaveScreen = 43 /* -> "Quit To Desktop" */, kPsChannel = 72 /* gui_pause_screen */, kPsSfxevent = 73,
    kPsEAUKAudio = 74, kPsSendEvent = 75, kPsGetFocusedMember = 82, kPsFM = 30, kPsAcceptFn = 113,
    kPsAddMenuItem = 133, kPsSlots = 6 /* menu_0..menu_5 */,
};
#define kPsAptFnv 0x7DADA552u
#define kPsConstFnv 0x41C58F22u
static const struct { uint32_t off; const char *old, *now; uint32_t room; } kPsNames[] = {
    {0x97C, "Leave Screen", kQuitText, 16}, {0x91C, "Resume Game", "xbrAccept", 12},
};
static uint32_t g_ps_buf, g_ps_const_fnv;
static int text_is(uint32_t s, const char *want);

static int ps_names_are_disc(uint32_t cst)
{
    for (size_t i = 0; i < sizeof kPsNames / sizeof kPsNames[0]; i++)
        if (!text_is(cst + kPsNames[i].off, kPsNames[i].old)) return 0;
    return 1;
}

/* the pause page's new script, after its own: the Quit To Desktop row when a slot is left, and acceptFn wrapped */
static void ps_script(Asm *a, uint32_t anon, uint32_t noparams)
{
    /* if (nextMenuItem < 6) AddMenuItem("Quit To Desktop", true) */
    emit2(a, kPushValueOfVar, kPsNextMenuItem), emit2(a, kPushByte, kPsSlots), emit(a, kLess2), emit(a, kNot);
    uint32_t full = branch(a, kBranchIfTrue);
    emit(a, kPushTrue), emit2(a, kPushConst, kPsLeaveScreen), emit2(a, kPushByte, 2);
    emit2(a, kCallNamedFuncPop, kPsAddMenuItem);
    patch_to(a, full);

    /* this.xbrAccept = this.acceptFn; this.acceptFn = function () { ... } */
    emit(a, kPushThis), emit2(a, kPushConst, kPsResumeGame), emit(a, kPushThis), emit2(a, kGetNamedMember, kPsAcceptFn);
    emit(a, kSetMember);
    emit(a, kPushThis), emit2(a, kPushConst, kPsAcceptFn);
    uint32_t fn = function(a, anon, 0, 2, noparams);
    /* _global.root.SM.FM.getFocusedMember().level_name == "Quit To Desktop" */
    emit(a, kPushZero);
    const uint8_t fm[] = {kPsRoot, kPsSM, kPsFM};
    root_path(a, fm, 3);
    emit2(a, kPushConst, kPsGetFocusedMember), emit(a, kCallMethod);
    emit2(a, kGetNamedMember, kPsLevelName), emit2(a, kPushConst, kPsLeaveScreen), emit(a, kEquals2), emit(a, kNot);
    uint32_t other = branch(a, kBranchIfTrue);
    emit2(a, kPushConst, kPsLeaveScreen), emit2(a, kPushConst, kPsChannel), emit2(a, kPushConst, kPsSfxevent);
    emit2(a, kPushByte, 3);
    emit(a, kPushGlobal), emit2(a, kGetNamedMember, kPsEAUKAudio), emit2(a, kCallNamedMethodPop, kPsSendEvent);
    uint32_t done = branch(a, kBranch);
    patch_to(a, other);
    emit(a, kPushZero);
    const uint8_t r[] = {kPsRoot};
    root_path(a, r, 1);
    emit2(a, kCallNamedMethodPop, kPsResumeGame);
    patch_to(a, done);
    end_function(a, fn);
    emit(a, kSetMember);
}

static uint32_t pause_page(uint32_t apt, uint32_t cst)
{
    if (MEM32(cst + 20) != kPsRecord) return 0;
    uint32_t h = fnv(cst, kPsConstLen);
    if (h == kPsConstFnv && ps_names_are_disc(cst)) {
        for (size_t i = 0; i < sizeof kPsNames / sizeof kPsNames[0]; i++) {
            const char *s = kPsNames[i].now;
            for (uint32_t j = 0; j < kPsNames[i].room; j++) MEM8(cst + kPsNames[i].off + j) = j < strlen(s) ? (uint8_t)s[j] : 0;
        }
        g_ps_const_fnv = fnv(cst, kPsConstLen);
    } else if (!g_ps_const_fnv || h != g_ps_const_fnv) {
        return 0;
    }
    if (g_ps_buf && MEM32(g_ps_buf + kPsAction + 4) != kPsCode) return g_ps_buf;  /* built */
    if (fnv(apt, kPsAptLen) != kPsAptFnv) {
        fprintf(stderr, "[MENU] GOF_IG_PS.apt is not the disc's: no Quit To Desktop row\n");
        return 0;
    }
    const uint32_t extra = 1024;
    if (!g_ps_buf && !(g_ps_buf = xbox_HeapAlloc(kPsAptLen + extra, 16))) return 0;
    uint32_t b = g_ps_buf;
    memset((void *)XBOX_PTR(b), 0, kPsAptLen + extra);
    memcpy((void *)XBOX_PTR(b), (const void *)XBOX_PTR(apt), kPsAptLen);
    Asm a = {b, (kPsAptLen + 3) & ~3u};
    uint32_t anon = put_string(&a, "");  /* the wrapper's name ("") */
    uint32_t noparams = a.p;
    word(&a, 0), word(&a, 0);
    uint32_t code = a.p;
    for (uint32_t i = kPsCode; i < kPsStop; i++) emit(&a, MEM8(b + i));
    ps_script(&a, anon, noparams);
    emit(&a, kStop), emit(&a, kEnd);
    MEM32(b + kPsAction + 4) = code;
    if (a.p > kPsAptLen + extra) {
        fprintf(stderr, "[MENU] GOF_IG_PS: the page outgrew its buffer\n");
        return 0;
    }
    fprintf(stderr, "[MENU] GOF_IG_PS: pause menu has a Quit To Desktop row (%u bytes added)\n", a.p - kPsAptLen);
    return b;
}

/* the title menu's Quit option, always added, and sending "Quit To Desktop" */
static const uint8_t kTsQuitCode[24] = {
    kPushConst, 81 /* "Quit To Desktop" */, kPushConst, 1 /* gui_pause_screen */, kPushConst, 2 /* sfxevent */,
    kPushByte, 3, kPushGlobal, kGetNamedMember, 3 /* EAUKAudio */, kCallNamedMethodPop, 4 /* SendEvent */,
    kBranch, 0, 0, 0x14, 0, 0, 0 /* -> 0x157C */, kNot, kNot, kNot, kNot,
};
static void title_quit(uint32_t apt, uint32_t cst)
{
    if (MEM32(cst + 20) != kTsRecord) return;
    if (fnv(cst, kTsConstLen) == kTsConstFnv && text_is(cst + kTsMarker, "open bonus movies menu")) {
        for (uint32_t j = 0; j < 24; j++) MEM8(cst + kTsMarker + j) = j < sizeof kQuitText ? (uint8_t)kQuitText[j] : 0;
    }
    if (MEM32(apt + kTsQuitBranch) == 0x12u && fnv(apt, kTsAptLen) == kTsAptFnv) {
        MEM32(apt + kTsQuitBranch) = 0;
        memcpy((void *)XBOX_PTR(apt + kTsQuitCall), kTsQuitCode, sizeof kTsQuitCode);
        fprintf(stderr, "[MENU] GOF_TS: title menu has Quit\n");
    }
}

#if 0  /* GoF only: its APT menu hooks (title and pause menus); Quidditch's menus are not hooked yet */
extern void sub_0006E970_gen(void);
extern void sub_000973A0_gen(void);
/* sub_0006E970(owner, apt, const, entry): queues an APT movie's load, on the first stream of its .big and on a cached
 * one alike (sub_00066CB0) */
void sub_0006E970(void)
{
    uint32_t apt = MEM32(g_esp + 8), cst = MEM32(g_esp + 12);
    if (apt && cst && app_SettingsItem()) {
        uint32_t page = options_page(apt, cst);
        if (page) MEM32(g_esp + 8) = page;
    }
    if (apt && cst && app_QuitItem()) {
        title_quit(apt, cst);
        uint32_t page = pause_page(apt, cst);
        if (page) MEM32(g_esp + 8) = page;
    }
    sub_0006E970_gen();
}

static int text_is(uint32_t s, const char *want)
{
    for (;; s++, want++) {
        if (MEM8(s) != (uint8_t)*want) return 0;
        if (!*want) return 1;
    }
}

/* sub_000973A0(event), cdecl: hands an event to its listeners. EAUKAudio.SendEvent (sub_0006AD10) sends one built on
 * its stack: {its channel (0x37AE74's), &strings, the three arguments as strings}. The new row's marker opens the
 * settings page and goes no further; "Quit To Desktop" leaves. */
void sub_000973A0(void)
{
    uint32_t ev = MEM32(g_esp + 4), ch = MEM32(0x0037AE74u);
    if (ev && ch && MEM32(ev) == ch && MEM32(ev + 4) == ev + 8) {
        uint32_t s = MEM32(ev + 16);
        if (s && text_is(s, kMarker)) {
            fprintf(stderr, "[MENU] PC Settings\n");
            app_OpenSettingsPage(2);
            g_eax = 0;
            g_esp += 4;
            return;
        }
        if (s && text_is(s, kQuitText) && app_QuitItem()) {  /* the title menu's Quit, the pause menu's new row */
            fprintf(stderr, "[MENU] Quit To Desktop\n");
            xbox_HalReturnToFirmware(2);  /* the dashboard's place: the process ends */
        }
    }
    sub_000973A0_gen();
}
#endif

/* ── Quidditch World Cup: Quit and PC Settings in the game's own menus ──────────────────────────────────────────── */
/* QWC's front end (Visual Science's FECK) runs compiled scripts: each screen's .ccd unpacks to a JBOF object (code,
 * strings, exports, and imports of the natives by name), fixed up in memory by sub_000EC6A0(jbof, ...) as it loads.
 * The scripts still carry the PC release's parts, switched off on the Xbox by General_GetPlatformType (sub_00161790,
 * 2 here; the PC's is 1):
 *  - Opening_MainMenu (JBOF hash 0x19F94BAD): OnInput opens the PC's "quit the game?" yes / no dialog on input 0x200
 *    when the platform is 1; its Yes (OnQuitSelect, also gated: +0x18A6) calls General_SetExitRequestFlag (sub_000E20A0). The platform test (code +0x1E4B,
 *    "== 1") gets a 2, and the flag's native leaves to the desktop (quit_item).
 *  - TeamTent_Options (0xA8F5B683): OnConstruct keeps the PC's Video row only when the platform is 1; elsewhere it
 *    clears the row's flag 0x10, sets 4 and dims it (code +0x13B3..+0x141C), then does the same to the controller
 *    configuration and subtitles rows. The test (+0x13AA "== 1", jump +0x13B0 to +0x155D) becomes "== 2, jump to
 *    +0x141D": the Video row stays, the others go as before. OnMenuChoose's case for the row (+0x221E, by its hash
 *    0xFB1E6A5A) asks General_RequestExit for exit 1, the PC's video screen, which does nothing on the Xbox build: it
 *    asks for 0x7F instead (+0x2230), and the RequestExit native (sub_000E1830) opens the PC Settings page for 0x7F
 *    instead of leaving the screen. The row is renamed in the string bank (qwc_label_rows). The script's operands
 *    that its relocation table (+0x2C) lists are left where they are: the loader adds the code's address to them.
 * Every patch checks the bytes it replaces first (the disc's scripts), and leaves a script it does not know alone. */
enum { kQwcMainMenu = 0x19F94BADu, kQwcOptions = 0xA8F5B683u, kQwcSettingsExit = 0x7F };

static int bytes_are(uint32_t at, const uint8_t *b, int n)
{
    for (int i = 0; i < n; i++)
        if (MEM8(at + i) != b[i]) return 0;
    return 1;
}

static void put_bytes(uint32_t at, const uint8_t *b, int n)
{
    for (int i = 0; i < n; i++) MEM8(at + i) = b[i];
}

/* The row's words: FE text is looked up by the row's name hash in the language's string bank (language/<LANG>.ccd,
 * unpacked: {1, 1, 0x3F7702B5, the language's hash, 0xA4D61674, count, 0}, then count {hash, offset} entries; the
 * bank + offset holds {2 bytes, u16 length, UTF-16 text, 0}). The bank is loaded again with each screen's strings,
 * after its script is fixed up, so this runs as Options' script runs (sub_000ED490 below): the Video row's entry
 * (0xFB1E6A5A) is pointed at words of the port's own, "Ajustes de PC" in the Spanish bank, "PC Settings" in the
 * others, and the screen's text references already made (pointers to the old words) move to them too. */
static uint32_t s_bank, s_bank_scanned;

static int bank_at(uint32_t s)
{
    return MEM32(s) == 0x00010001u && MEM32(s + 4) == 0x3F7702B5u && MEM32(s + 12) == 0xA4D61674u;
}

static void qwc_label_rows(void)
{
    static uint32_t buf_es, buf_en;
    static const char es[] = "Ajustes de PC", en[] = "PC Settings";
    if (!buf_es) {
        uint32_t e = xbox_HeapAlloc(64, 16), n = xbox_HeapAlloc(64, 16);
        if (!e || !n) return;
        for (int k = 0; k < 2; k++) {
            uint32_t b = k ? n : e, len = (uint32_t)strlen(k ? en : es);
            MEM16(b) = 0, MEM16(b + 2) = (uint16_t)len;
            for (uint32_t i = 0; i <= len; i++) MEM16(b + 4 + i * 2) = (uint8_t)(k ? en : es)[i];
        }
        buf_es = e, buf_en = n;
    }
    if (!s_bank || !bank_at(s_bank)) {
        if (s_bank_scanned) return;  /* one search for each load of Options */
        s_bank = 0, s_bank_scanned = 1;
        for (uint32_t s = 0x80000000u; s < 0x84000000u && !s_bank; s += 4)
            if (bank_at(s)) s_bank = s;
        if (!s_bank) return;
    }
    uint32_t s = s_bank, n = MEM32(s + 16), b = MEM32(s + 8) == 0x66C913D6u ? buf_es : buf_en;
    for (uint32_t i = 0; i < n && n < 0x10000; i++) {
        uint32_t e = s + 0x18 + i * 8;
        if (MEM32(e) != 0xFB1E6A5Au || MEM32(e + 4) == b - s) continue;
        uint32_t old = s + MEM32(e + 4);
        MEM32(e + 4) = b - s;
        int moved = 0;
        for (uint32_t w = 0x80000000u; w < 0x84000000u; w += 4)
            if (MEM32(w) == old) MEM32(w) = b, moved++;
        fprintf(stderr, "[MENU] options: the Video row reads \"%s\" (bank %08X, %d references moved)\n",
                b == buf_es ? es : en, s, moved);
    }
}

static uint32_t s_opt_code, s_opt_size;  /* TeamTent_Options' code, while it is loaded */

static void qwc_patch_script(uint32_t j)
{
    if (MEM32(j) != 0x464F424Au || (MEM16(j + 0x56) & 1)) return;  /* "JBOF", not fixed up yet (offsets still) */
    uint32_t code = j + MEM32(j + 0xC);
    if (MEM32(j + 8) == kQwcMainMenu && app_QuitItem()) {
        static const uint8_t test[] = {0x4A, 0x00, 0x00, 0x1E, 0x08, 0x01, 0x00, 0x00, 0x00, 0x78, 0x00, 0xCF, 0x1F};
        /* OnQuitSelect (+0x1892), the dialog's choice: it returns at once unless the platform is 1 */
        static const uint8_t pick[] = {0x4A, 0x00, 0x00, 0x1E, 0x08, 0x01, 0x00, 0x00, 0x00, 0x78, 0x00, 0x0F, 0x19};
        if (bytes_are(code + 0x1E46, test, sizeof test) && bytes_are(code + 0x18A1, pick, sizeof pick)) {
            /* the PC's Escape is input 0x200: Start on the pad (pad button 8, which also ends the pause:
             * 0x000162F7) */
            MEM8(code + 0x1E4B) = 2;
            MEM8(code + 0x18A6) = 2;
            fprintf(stderr, "[MENU] main menu: the PC's quit dialog (Start, input 0x200)\n");
        } else {
            fprintf(stderr, "[MENU] Opening_MainMenu is not the disc's: no quit dialog\n");
        }
    } else if (MEM32(j + 8) == kQwcOptions && app_SettingsItem()) {
        static const uint8_t test[] = {0x4A, 0x68, 0x00, 0x1E, 0x08, 0x01, 0x00, 0x00, 0x00, 0x69, 0x00, 0x5D, 0x15,
                                       0x00, 0x48, 0x03, 0xF6, 0x00, 0x00, 0x0D};
        /* OnMenuChoose's case for the Video row (+0x221E): SendAudioEvent(5), then this, 1, 0 for General_RequestExit */
        static const uint8_t video[] = {0x49, 0x00, 0x00, 0x1F, 0x0D, 0x05, 0x01, 0x00, 0x00, 0x00, 0x0B};
        if (bytes_are(code + 0x13A5, test, sizeof test) && bytes_are(code + 0x222A, video, sizeof video)) {
            MEM8(code + 0x13AA) = 2;
            MEM16(code + 0x13B0) = 0x141D;
            MEM8(code + 0x2230) = kQwcSettingsExit;
            s_opt_code = code, s_opt_size = MEM32(j + 0x10), s_bank_scanned = 0;
            fprintf(stderr, "[MENU] options: the PC's Video row opens PC Settings\n");
        } else {
            fprintf(stderr, "[MENU] TeamTent_Options is not the disc's: no PC Settings row\n");
        }
    }
}

extern void sub_000EC6A0_gen(void);
void sub_000EC6A0(void)  /* thiscall (this, jbof, size): a script object's fix-up as it loads */
{
    uint32_t j = MEM32(g_esp + 4);
    if (j) qwc_patch_script(j);
    sub_000EC6A0_gen();
}

extern void sub_000E20A0_gen(void);
void sub_000E20A0(void)  /* General_SetExitRequestFlag(): the quit dialog's Yes */
{
    if (app_QuitItem()) {
        fprintf(stderr, "[MENU] Quit to the desktop\n");
        xbox_HalReturnToFirmware(2);  /* the dashboard's place: the process ends */
    }
    sub_000E20A0_gen();
}

extern void sub_000E1830_gen(void);
void sub_000E1830(void)  /* General_RequestExit(layer, exit, flag), cdecl */
{
    if (MEM32(g_esp + 8) == kQwcSettingsExit) {
        fprintf(stderr, "[MENU] PC Settings\n");
        app_OpenSettingsPage(2);
        g_eax = 0;
        g_esp += 4;  /* ret */
        return;
    }
    sub_000E1830_gen();
}

/* the script interpreter: while Options runs, its row's words (qwc_label_rows) */
extern void sub_000ED490_gen(void);
void sub_000ED490(void)  /* the script interpreter, thiscall (this, object, code) */
{
    if (s_opt_code && MEM32(g_esp + 8) - s_opt_code < s_opt_size) qwc_label_rows();
    sub_000ED490_gen();
}
