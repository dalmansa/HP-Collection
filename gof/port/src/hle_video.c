/**
 * Display timing the D3D8 HLE no longer gets from the XDK's vblank interrupt.
 *
 * Philosopher's Stone (XDK 5659) read the device's vblank count (+0x1DE8)
 * through two entry points overridden here: D3DDevice_GetDisplayFieldStatus
 * (its XMV movie player waited on the field count) and
 * D3DDevice_GetOverlayUpdateStatus (its loading loop). PoA (XDK 5849) links
 * neither: the only code touching +0x1DE8 is the vblank interrupt handler
 * 0x00269C90 (hp1 0x0019DA10) that increments it, and the HLE device never
 * connects that interrupt. So both overrides stay disabled, kept for the
 * other HP titles' layout (docs/bringup.md, "Display timing and XAPI").
 * The HLE's Swap paces on the runtime's own vblank count instead.
 *
 * PoA's movies are `.mad` files played by sub_001AC0A0 / sub_0005DCD0 and
 * drawn as a YUY2 textured quad; its loading screens are not found yet.
 * Every entry point keeps the generated body as sub_X_gen, used when
 * RECOMP_HLE_D3D=0. RECOMP_XMV_TRACE=1 logged the field status once a second.
 *
 * Built into the recompile with --exclude-manual naming this file.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

/* the register names (eax, esp, ...) the runtime macros expand to */
#define RECOMP_GENERATED_CODE
#include "recomp/gen/recomp_types.h"

#define ARG(i)  MEM32(g_esp + 4 + 4 * (i))

extern uint32_t xbox_Nv2aVblankCount(void);

static int d3d_hle(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("RECOMP_HLE_D3D");
        on = !(e && *e == '0');
    }
    return on;
}

static int trace_on(void)
{
    static int on = -1;
    if (on < 0) {
        const char *t = getenv("RECOMP_XMV_TRACE");
        on = t && *t && *t != '0';
    }
    return on;
}

/* D3DDevice_GetDisplayFieldStatus(pFieldStatus): { Field, VBlankCount }. The
 * runtime's 60 Hz count, progressive (field 3, as the XDK reports when the mode
 * is not interlaced). */
#if 0  /* PoA: not linked (no PoA caller; nothing reads device +0x1DE8), docs/bringup.md */
void sub_001934C0(void)
{
    static DWORD t0;
    uint32_t p = ARG(0);
    if (d3d_hle() && p) {
        MEM32(p + 4) = xbox_Nv2aVblankCount();
        MEM32(p) = 3;
        g_esp += 8;
    } else {
        sub_001934C0_gen();
    }
    if (trace_on() && p) {
        DWORD now = GetTickCount();
        if (now - t0 >= 1000) {
            fprintf(stderr, "[XMV] field status: field=%u vblank=%u\n", MEM32(p), MEM32(p + 4));
            t0 = now;
        }
    }
}
#endif

/* D3DDevice_GetOverlayUpdateStatus(): TRUE once a vblank has passed since the
 * last UpdateOverlay. The title never shows an overlay, so always. */
#if 0  /* PoA: not linked (no PoA caller), docs/bringup.md */
void sub_0019D910(void)
{
    if (!d3d_hle()) {
        sub_0019D910_gen();
        return;
    }
    g_eax = 1;
    g_esp += 4;
}
#endif

/* Hooks the renderer asks about the title's screens (scda/gpu/d3d12.cpp's Squeeze2D and captures). Philosopher's
 * Stone answered them from its movie player, loading thread and icon table; PoA's equivalents are not found yet
 * (docs/bringup.md), so none of these screens is recognised. */
int hppoa_MenuMovie(void) { return 0; }
int hppoa_LoadingScreen(void) { return 0; }
int hppoa_LoadingCount(void) { return 0; }
int hppoa_TextIcon(uint32_t tex) { (void)tex; return 0; }
void hppoa_TextIconDump(void) {}

/* xboxrecomp: true 16:9 (Hor+). The engine's camera keeps a horizontal field of view (cam+0x6C, degrees) and derives
 * the vertical one from the screen's aspect, 4 / 3 at display+0x34 (display = [0x30F948]+0x2E14, set by
 * sub_00034750 and never changed): a 16:9 aspect there would crop the top and bottom (Vert-). Instead, in 16:9 the
 * projections keep the vertical view and get 3/4 of their x scale, wider at the sides; the 640x480 frame is shown 16:9
 * wide and d3d12.cpp's Squeeze2D keeps the 2D at its 4:3 shape. Three builders make a perspective projection:
 *   sub_000376E0(this=cam, out, aspect): m[0] = cot(fov/2), m[5] = m[0] * aspect (its +0x80 flag set: orthographic)
 *   sub_00037000(this=out, fovx, fovy, ...): the explicit pair, from sub_000377B0
 *   sub_000518D0(): the camera's view * projection for the vertex programs, at 0x2FAA78 (copied into 0x3603A8)
 * The camera's projection (cam+0x168, sub_00031B40) also builds the culling matrices after it, so what comes into view
 * at the sides is drawn. Scaling a projection's x column (m[0], m[4], m[8], m[12]) is the same on a view * projection
 * product. */
extern int hppoa_Widescreen(void); /* scda/xdk/hle_d3d8.cpp: booted in 16:9 */

static void hor_plus(uint32_t m)
{
    for (int i = 0; i < 16; i += 4) MEMF(m + 4 * i) *= 0.75f;
}

#if 0  /* GoF: PoA 000376E0 has no counterpart found in GoF yet */
void sub_000376E0(void)
{
    uint32_t cam = ecx, out = ARG(0), caller = MEM32(g_esp);
    float aspect = MEMF(g_esp + 8);
    int persp = !MEM8(cam + 0x80);
    {   /* [CAM] once per camera and caller: which cameras a screen uses */
        static uint32_t seen[64][2];
        static int n;
        int i = 0;
        while (i < n && !(seen[i][0] == cam && seen[i][1] == caller)) i++;
        if (i == n && n < 64) {
            seen[n][0] = cam, seen[n][1] = caller, n++;
            fprintf(stderr, "[CAM] cam %08X from %08X %s fov %g aspect %g\n", cam, caller,
                    persp ? "persp" : "ortho", MEMF(cam + 0x6C), aspect);
        }
    }
    sub_000376E0_gen();
    if (persp && hppoa_Widescreen()) hor_plus(out);
}
#endif

#if 0  /* GoF: PoA 00037000 has no counterpart found in GoF yet */
void sub_00037000(void)
{
    uint32_t out = ecx, caller = MEM32(g_esp);
    {
        static int once;
        if (!once++) fprintf(stderr, "[CAM] fov pair from %08X: %g x %g\n", caller, MEMF(g_esp + 4), MEMF(g_esp + 8));
    }
    sub_00037000_gen();
    if (hppoa_Widescreen()) hor_plus(out);
}
#endif

#if 0  /* GoF: PoA 000518D0 has no counterpart found in GoF yet */
void sub_000518D0(void)
{
    sub_000518D0_gen();
    if (hppoa_Widescreen()) hor_plus(0x002FAA78u);
}
#endif

/* xboxrecomp: 60 fps. PoA's frame timer sub_001A7450 (this = 0x38BA6C, ticked once a frame) keeps the game clock at
 * +4 that about 70 callers read through sub_001A8C30 (ms): it adds the real time elapsed, but at least the minimum
 * frame time at +0x18, which renderer init (0x00034A26, sub_00096520) sets to 1000/30 or 1000/25 from the video
 * standard, and at most 100 ms. At 60 fps every frame was shorter than that floor, so the clock gained 33 ms a frame:
 * the game ran at double speed. No fixed 1/30 s step was found (no 1/30 constant in the XBE), so with the frame rate
 * set above 30 the floor drops to 1 ms and the clock follows real time again. The floor has to stay far below a frame:
 * a frame shorter than it puts the clock ahead of real time, and when the next frame comes sooner than that lead, the
 * timer's elapsed time is negative, which its unsigned compares read as a hitch and step 100 ms. With a 10 ms floor at
 * 60 fps (a slow frame, a quick one, then the vblank wait) that ran the clock 1.1-1.3x in play (Austin's run play60:
 * movement felt odd, Flippendo's sounds held back). At the game's own rate and 30 fps the game's value stays, capped at
 * 33 ms (DeepCode review: PAL's 40 ms floor ran the clock 1.2x on the 59.94 Hz grid). The
 * floor is put back each tick, so the F10 panel's choice applies at once. [CLOCK] counts the 100 ms steps. Evidence:
 * docs/bringup.md, "60 fps". */
extern uint32_t app_FpsLimit(void); /* scda/app/app.cpp: 0 the game's rate, 30, 60, 1000 unlocked */

#if 0  /* GoF: PoA 001A7450 has no counterpart found in GoF yet */
void sub_001A7450(void)
{
    static uint32_t game_floor, ours;
    uint32_t t = ecx;
    if (t == 0x0038BA6Cu) {
        uint32_t fps = app_FpsLimit();
        if (MEM32(t + 0x18) != ours) game_floor = MEM32(t + 0x18);  /* the game set it (renderer init) */
        /* at 30 the floor is at most a 30 fps frame: PAL's 40 ms (25 fps) would outrun two of the HLE's 59.94 Hz vblanks */
        ours = fps > 30 ? 1 : (game_floor > 1000 / 30 ? 1000 / 30 : game_floor);
        MEM32(t + 0x18) = ours;
    }
    uint32_t before = MEM32(t + 4);
    sub_001A7450_gen();
    if (t == 0x0038BA6Cu) {  /* [CLOCK] every 10 s: the game clock's ms against the real ones (1.00 = right speed) */
        static ULONGLONG real0;
        static uint32_t game0, frames0, steps;
        ULONGLONG now = GetTickCount64();
        if (MEM32(t + 4) - before == 100) steps++;
        if (!real0 || now - real0 >= 10000) {
            if (real0)
                fprintf(stderr, "[CLOCK] floor %u ms: %u frames, game %u ms in %llu real ms (x%.2f), %u steps of 100 ms\n", ours,
                        MEM32(t) - frames0, MEM32(t + 4) - game0, now - real0,
                        (double)(MEM32(t + 4) - game0) / (double)(now - real0), steps);
            steps = 0;
            real0 = now, game0 = MEM32(t + 4), frames0 = MEM32(t);
        }
    }
}
#endif

/* xboxrecomp: true 16:9 (Hor+) for Goblet of Fire. Its camera (the object at +0x140 of the scene's renderer) keeps a
 * vertical field of view and an aspect: sub_000CF260 stores the aspect at +0x1E8, sub_000CF210 takes the field of view
 * and derives the horizontal half angle from both (+0x1E0, the culling's), and sub_000CF7F0 builds the projection with
 * m[5] = cot(fov/2) and m[0] = m[5] / aspect. The renderer's per-frame setup (sub_000B7B80) passes 4/3 (0x2C6D5C) to
 * sub_000CF260 and then the field of view to sub_000CF210, for each of its 16 cameras. In 16:9 the aspect becomes 16/9:
 * the same vertical view, wider at the sides, and the culling follows. The 640x480 frame is shown 16:9 wide. */
extern void sub_000CF260_gen(void);
void sub_000CF260(void)
{
    if (hppoa_Widescreen()) MEMF(g_esp + 4) *= 4.0f / 3.0f;  /* thiscall (this = camera, aspect) */
    sub_000CF260_gen();
}

/* xboxrecomp: frame rates above 60 for Goblet of Fire. Its main loop (sub_0009AB30) calls the scheduler sub_00048870
 * over and over: the time is KeTickCount in ms as 16.16 fixed point (sub_000486F0), the game logic ticks every
 * 0x00343540 (20 Hz, set by sub_0009ABE0 through sub_00048A50) and the frame is drawn every 0x00343538 (1 / the float
 * at 0x0037C740, 60, set by sub_00048A50, sub_00048A30 and sub_00048A10). Drawing interpolates between the last two
 * logic ticks (sub_0003F190: (now - previous tick) / (last tick - previous tick)), so a shorter draw period gives
 * smoother frames at the same game speed. With fps_limit above 60 the draw period becomes 1 / fps_limit (1 ms when
 * unlocked) before each scheduler pass, and the game's own period comes back when the limit is 60 or less; the Swap
 * HLE still paces each frame. */
static void free_toggle(void);
extern void sub_00048870_gen(void);
void sub_00048870(void)
{
    static uint32_t game_lo, game_hi, ours_lo, ours_hi, active;
    const uint32_t period = 0x00343538u;  /* int64, ms << 16 */
    uint32_t fps = app_FpsLimit();
    if (fps > 60) {
        if (!active || MEM32(period) != ours_lo || MEM32(period + 4) != ours_hi)  /* the game set it */
            game_lo = MEM32(period), game_hi = MEM32(period + 4);
        double ms = 1000.0 / (double)fps;
        uint64_t fixed = (uint64_t)(ms * 65536.0);
        ours_lo = (uint32_t)fixed, ours_hi = (uint32_t)(fixed >> 32);
        MEM32(period) = ours_lo, MEM32(period + 4) = ours_hi;
        active = 1;
    } else if (active) {
        if (MEM32(period) == ours_lo && MEM32(period + 4) == ours_hi)
            MEM32(period) = game_lo, MEM32(period + 4) = game_hi;
        active = 0;
    }
    free_toggle();  /* the free camera (below) */
    sub_00048870_gen();
}

/* xboxrecomp: Goblet of Fire's movies (the logos at boot) stay 4:3 in 16:9. The main loop (sub_00040E20, through
 * sub_000643C0) steps the movie player sub_00067FB0 (this = [0x0037AD14]) once a frame: a movie is showing while its
 * stream at +4 is set and that stream's byte +0x49 is 1, and the player then waits for the movie's next frame
 * (sub_0006BEF0) and draws it over the screen (sub_0006BD20). Meanwhile frames are presented with side bars
 * (hppoa_Frame43). */
extern void hppoa_Frame43(int on); /* scda/xdk/hle_d3d8.cpp */
extern void sub_00067FB0_gen(void);
void sub_00067FB0(void)
{
    static int showing;
    uint32_t s = g_ecx ? MEM32(g_ecx + 4) : 0;
    int now = s && MEM8(s + 0x49) == 1;
    if (now != showing) {
        hppoa_Frame43(now);
        showing = now;
        fprintf(stderr, "[MOVIE] %s\n", now ? "playing: 4:3" : "done");
    }
    sub_00067FB0_gen();
}

/* xboxrecomp: free camera (P turns it on and off): the game stands still and the camera flies anywhere in the
 * level, with W A S D (along the view), E or Space up, Q or Ctrl down, the mouse to look, Shift to go faster.
 *  - The renderer's main camera (sub_000CF8F0) keeps its world matrix at +0x190 (position), +0x1A0 (right), +0x1B0
 *    (up) and +0x1C0 (forward), and builds its view and culling from them. sub_000B7B80 sets the main view's camera
 *    up (return 0x000B7CD0), then sub_000B7610 copies the view's settings over it and sets it up again (return
 *    0x000B76FF): the second pass is the one drawn with, and the free camera writes its place before it.
 *  - Standing still: the scheduler sub_00048870 runs the game's logic through vtable entry 0 of the object
 *    sub_0009ABE0 registers (sub_0009ABA0) and draws through entry 1. While the camera is free the logic step is
 *    skipped, and the game clock's run state (sub_00048860, read by the tick recorder sub_0003F100) answers 0, so
 *    the clock that drawing interpolates on stands still too, as through the game's own stops, and goes on from
 *    the same moment afterwards. */
extern int app_FreeKey(int vk);
extern void app_FreeMouse(float *dx, float *dy);
extern void app_FreeCamOn(int on);
static int s_free;
static float s_fx, s_fy, s_fz, s_fyaw, s_fpitch;  /* the free camera's place and heading */

/* P, read once a scheduler pass (sub_00048870), so it answers on any screen, menus too */
static void free_toggle(void)
{
    static int p_was;
    int p = app_FreeKey('P');
    if (p && !p_was) {
        s_free = !s_free;
        app_FreeCamOn(s_free);
        fprintf(stderr, "[FREECAM] %s\n", s_free ? "on: the game stands still" : "off");
        if (s_free) {
            float dx, dy;
            app_FreeMouse(&dx, &dy);  /* drop what moved before */
        }
    }
    p_was = p;
}

static void free_camera(uint32_t cam)
{
    static LARGE_INTEGER last, freq;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    float dt = last.QuadPart ? (float)(now.QuadPart - last.QuadPart) / (float)freq.QuadPart : 0.0f;
    last = now;
    if (dt > 0.1f) dt = 0.1f;
    if (!s_free) {  /* follow the game's camera, to start from where it is */
        s_fx = MEMF(cam + 0x190), s_fy = MEMF(cam + 0x194), s_fz = MEMF(cam + 0x198);
        float fx = MEMF(cam + 0x1C0), fy = MEMF(cam + 0x1C4), fz = MEMF(cam + 0x1C8);
        s_fyaw = atan2f(fx, fz);
        s_fpitch = asinf(fy < -1.0f ? -1.0f : fy > 1.0f ? 1.0f : fy);
        return;
    }
    float mx, my;
    app_FreeMouse(&mx, &my);
    s_fyaw -= mx * 0.0025f;  /* the game's heading turns the other way round */
    s_fpitch -= my * 0.0025f;
    if (s_fpitch > 1.5f) s_fpitch = 1.5f;
    if (s_fpitch < -1.5f) s_fpitch = -1.5f;
    float cp = cosf(s_fpitch);
    float fx = sinf(s_fyaw) * cp, fy = sinf(s_fpitch), fz = cosf(s_fyaw) * cp;
    float rx = cosf(s_fyaw), rz = -sinf(s_fyaw);                 /* right = world up x forward */
    float ux = fy * rz, uy = fz * rx - fx * rz, uz = -fy * rx;  /* up = forward x right */
    float speed = (app_FreeKey(VK_SHIFT) ? 18.0f : 6.0f) * dt;
    float f = (float)(app_FreeKey('W') - app_FreeKey('S'));
    float sd = (float)(app_FreeKey('D') - app_FreeKey('A'));
    float v = (float)((app_FreeKey('E') | app_FreeKey(VK_SPACE)) - (app_FreeKey('Q') | app_FreeKey(VK_CONTROL)));
    s_fx += (fx * f + rx * sd) * speed;
    s_fy += (fy * f + v) * speed;
    s_fz += (fz * f + rz * sd) * speed;
    MEMF(cam + 0x190) = s_fx, MEMF(cam + 0x194) = s_fy, MEMF(cam + 0x198) = s_fz;
    MEMF(cam + 0x1A0) = rx, MEMF(cam + 0x1A4) = 0.0f, MEMF(cam + 0x1A8) = rz;
    MEMF(cam + 0x1B0) = ux, MEMF(cam + 0x1B4) = uy, MEMF(cam + 0x1B8) = uz;
    MEMF(cam + 0x1C0) = fx, MEMF(cam + 0x1C4) = fy, MEMF(cam + 0x1C8) = fz;
}

extern void sub_000CF8F0_gen(void);
void sub_000CF8F0(void)
{
    /* the pass at 0x000B76FF sets the drawn camera up; sub_000B7B80's own earlier pass (0x000B7CD0) does not run
     * every frame, so the free camera goes by the later one alone */
    static uint32_t seen[6];
    static int nseen;
    uint32_t ret = MEM32(g_esp);
    if (ret == 0x000B76FFu) {
        int k = 0;
        while (k < nseen && seen[k] != g_ecx) k++;
        if (k == nseen && nseen < 6) {
            seen[nseen++] = g_ecx;
            fprintf(stderr, "[FREECAM] drawn camera %08X\n", g_ecx);
        }
        free_camera(g_ecx);
    }
    sub_000CF8F0_gen();
}

/* the logic step (stdcall, one argument): skipped while the camera is free (the pads are at rest then too,
 * hle_input.c). What is far from the player stays as the game left it: what to draw is kept up to date there */
int hppoa_FreeCamOn(void) { return s_free; }
extern void sub_0009ABA0_gen(void);
void sub_0009ABA0(void)
{
    if (s_free) {
        g_esp += 8;
        return;
    }
    sub_0009ABA0_gen();
}

/* the game clock's run state: 0 (stopped) while the camera is free */
extern void sub_00048860_gen(void);
void sub_00048860(void)
{
    if (s_free) {
        g_eax = 0;
        g_esp += 4;
        return;
    }
    sub_00048860_gen();
}
