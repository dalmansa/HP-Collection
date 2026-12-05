/**
 * Cutscene fast-forward (hppoa.toml cutscene_skip, on by default): holding Start or Back for half a second while a
 * cutscene plays runs it through to its own end at SKIP_SCALE times the speed, with the sound muted and the picture
 * held (a frame every quarter of a second shows how far it got). Nothing in the cutscene is left out: its scripts,
 * speech and camera all run as they would, only faster, so whatever the cutscene sets up is set up.
 *
 * What counts as a cutscene is title state: Philosopher's Stone used its letterbox bars, PoA its cutscene player's
 * current cutscene (cutscene() below).
 *
 * The clock: sub_00195129 is XAPI's QueryPerformanceCounter (an rdtsc). It runs SKIP_SCALE times as fast while
 * fast-forwarding, so each frame steps the logic that many times further; the DirectSound mixer (hle_dsound.c) mixes
 * that many blocks a block and outputs silence, so speech and streams end in step, and the frame pacing (hle_d3d8.cpp)
 * and the renderer's presents (d3d12.cpp) stand aside. Start and Back still reach the game as always.
 *
 * Built into the recompile with --exclude-manual naming this file.
 */

#include <stdint.h>
#include <stdio.h>
#include <windows.h>

#define RECOMP_GENERATED_CODE
#include "recomp/gen/recomp_types.h"
#include "input/xinput_xbox.h"

extern int app_CutsceneSkip(void);           /* hppoa.toml cutscene_skip (scda/app/app.cpp) */

#define BTN_START       0x0010u
#define BTN_BACK        0x0020u
#define HOLD_MS         500u
#define SKIP_SCALE      16
#define RESUME_MS       2000u    /* a cutscene that starts again this soon after one ends goes on fast too */
#define SKIP_MAX_MS     180000u  /* a cutscene is a few minutes at most: past that the bars are stuck, not a cutscene */

static volatile LONG g_scale = 1;

int hppoa_FastForward(void) { return (int)g_scale; }

/* PoA's cutscene player is a singleton at 0x365EA8 (sub_000616A0 makes it on first use, guard bit 1 of [0x365F48]);
 * +0x8C is the cutscene playing, 0 when none. The FSCommand SkipCutscene (sub_0001FB90, table at 0x30EF28) skips
 * through sub_00061520, which acts only when +0x8C is set (and the cutscene is skippable, +0x99, unless forced). */
static int cutscene(void)
{
    return (MEM8(0x00365F48) & 1) && MEM32(0x00365EA8 + 0x8C) != 0;
}

int hppoa_InCutscene(void) { return cutscene(); }

/* A level that opens on a cutscene starts it before its last packages load: [CUTSCENE] starts, then one 5 s frame
 * (the load, 0.1 s on the game's clock, which steps at most 100 ms) behind the loading screen. The mixer kept playing
 * through that frame and the cutscene's first line was heard seconds ahead of its picture until the next line put
 * it right (user, 2026-12-04, the Hogwarts Express). While a cutscene is set and the game's frame is that late, the
 * voices hold where they are (hle_dsound.c) and go on with the picture. hle_video.c's frame timer tick stamps the
 * frames. */
#define HOLD_AFTER_MS   250u
static volatile LONG g_frame_ms;

void hppoa_FrameTick(void) { InterlockedExchange(&g_frame_ms, (LONG)GetTickCount()); }

#define HOLD_MAX_MS     20000u  /* a load that waited on the voices would never end: they go on after this */

int hppoa_AudioHeld(void)
{
    DWORD f = (DWORD)g_frame_ms, now = GetTickCount();
    return f && now - f > HOLD_AFTER_MS && now - f < HOLD_MAX_MS && cutscene();
}

/* hle_input.c, port 0's pad as the game reads it: the hold that starts the fast-forward, and its end */
void hppoa_SkipPad(const XBOX_GAMEPAD *g)
{
    static DWORD held_since, ff_since, ended;
    static int held;
    DWORD now = GetTickCount();
    {   /* [CUTSCENE] when one starts and ends, for checking the state against what is on screen */
        static int was;
        int is = cutscene();
        if (is != was) {
            was = is;
            fprintf(stderr, "[CUTSCENE] t=%lu %s (%08X, skippable %u)\n", (unsigned long)now, is ? "starts" : "ends",
                    (unsigned)MEM32(0x00365EA8 + 0x8C), (unsigned)MEM8(0x00365EA8 + 0x99));
        }
    }
    /* the next part of a cutscene that came in two (a moment of no cutscene between its shots) */
    if (g_scale == 1 && ended && now - ended < RESUME_MS && cutscene() && app_CutsceneSkip()) {
        ended = 0;
        ff_since = now;
        InterlockedExchange(&g_scale, SKIP_SCALE);
        fprintf(stderr, "[SKIP] cutscene fast-forward goes on into the next part\n");
        return;
    }
    if (g_scale > 1) {
        if (!cutscene() || now - ff_since > SKIP_MAX_MS) {
            InterlockedExchange(&g_scale, 1);
            ended = cutscene() ? 0 : now;
            fprintf(stderr, "[SKIP] cutscene fast-forward ended after %lu ms\n", (unsigned long)(now - ff_since));
        }
        return;
    }
    int down = (g->wButtons & (BTN_START | BTN_BACK)) != 0;
    if (!down || !cutscene() || !app_CutsceneSkip()) {
        held = 0;
        return;
    }
    if (!held) {
        held = 1;
        held_since = now;
    } else if (now - held_since >= HOLD_MS) {
        held = 0;
        ff_since = now;
        InterlockedExchange(&g_scale, SKIP_SCALE);
        fprintf(stderr, "[SKIP] cutscene fast-forward, %dx\n", SKIP_SCALE);
    }
}

/* the game's clock: the counter's own steps, SKIP_SCALE times each while fast-forwarding (it never goes back) */
static uint64_t game_clock(void)
{
    static SRWLOCK lock = SRWLOCK_INIT;
    static uint64_t last_real, clock;
    AcquireSRWLockExclusive(&lock);
    uint64_t real = xbox_ReadTimeStampCounter();
    if (!last_real) clock = real;
    else if (real > last_real) clock += (real - last_real) * (uint64_t)g_scale;
    last_real = real;
    uint64_t c = clock;
    ReleaseSRWLockExclusive(&lock);
    return c;
}

/* sub_00195129(LARGE_INTEGER *count): XAPI's QueryPerformanceCounter (rdtsc), ret 4, returns TRUE */
void sub_00195129(void)
{
    uint32_t out = MEM32(g_esp + 4);
    uint64_t c = game_clock();
    MEM32(out) = (uint32_t)c;
    MEM32(out + 4) = (uint32_t)(c >> 32);
    g_eax = 1;
    g_esp += 8;
}
