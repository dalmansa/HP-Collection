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

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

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

extern void sub_000376E0_gen(void);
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

extern void sub_00037000_gen(void);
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

extern void sub_000518D0_gen(void);
void sub_000518D0(void)
{
    sub_000518D0_gen();
    if (hppoa_Widescreen()) hor_plus(0x002FAA78u);
}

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

extern void sub_001A7450_gen(void);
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
    if (t == 0x0038BA6Cu) {
        extern void hppoa_FreeToggle(void);
        extern int hppoa_FreeCamOn(void);
        hppoa_FreeToggle();  /* the free camera (below): P, read once a frame on any screen */
        if (hppoa_FreeCamOn()) {  /* the game clock stands still: everything timed by it waits */
            g_esp += 4;
            return;
        }
    }
    uint32_t before = MEM32(t + 4);
    sub_001A7450_gen();
    if (t == 0x0038BA6Cu) {  /* [CLOCK] every 10 s: the game clock's ms against the real ones (1.00 = right speed) */
        static ULONGLONG real0;
        static uint32_t game0, frames0, steps;
        ULONGLONG now = GetTickCount64();
        extern void hppoa_FrameTick(void);
        hppoa_FrameTick();
        if (MEM32(t + 4) - before == 100) steps++;
        {   /* [HITCH] a frame the clock could not follow (over 100 ms), with the real time it took */
            static ULONGLONG last;
            extern int hppoa_InCutscene(void);
            if (last && now - last > 100)
                fprintf(stderr, "[HITCH] t=%llu frame %llu ms, game clock +%u ms%s\n", now, now - last,
                        MEM32(t + 4) - before, hppoa_InCutscene() ? " (cutscene)" : "");
            last = now;
        }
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

/* xboxrecomp: the owl's and Buckbeak's climb above 30 fps. A flyer's pitch step sub_002143A0 (thiscall on the flight
 * body, ret 8: the pitch state, the stick's pitch) first turns the pitch toward the stick by a rate times the frame
 * time (+0x30), then pulls it toward a speed-set angle by a share of the gap that has no frame time in it:
 * k = [params + 0x34], with params' flag +0x1C times (1 - stick) * [0x30D0BC] (50). For the owl k is 0.0025 a frame
 * with the stick centred (params from the flight body's +4: 0x34 = 0.00005). The console ran it 30 times a second;
 * at 240 fps it was pulled eight times as often and beat the stick, so the flyer barely climbed. Above 30 the share
 * is made the one 30 frames a second gave: 1 - (1 - k)^(dt * 30), by scaling +0x34 for the call (put back after).
 * At 30 fps and below the game's step is left as it is. Evidence: docs/bringup.md, "Flying above 30 fps". */
extern void sub_002143A0_gen(void);
void sub_002143A0(void)
{
    const uint32_t body = ecx, params = MEM32(body + 4);
    const float dt = MEMF(body + 0x30), stick = MEMF(g_esp + 8), k34 = MEMF(params + 0x34);
    const float k = k34 * (MEM8(params + 0x1C) ? (1.0f - stick) * MEMF(0x30D0BC) : 1.0f);
    const int scale = dt > 0.0f && dt < 1.0f / 30.0f && k > 0.0f && k < 1.0f;
    if (scale) MEMF(params + 0x34) = k34 * ((1.0f - powf(1.0f - k, dt * 30.0f)) / k);
    sub_002143A0_gen();
    if (scale) MEMF(params + 0x34) = k34;
}

/* xboxrecomp: free camera (P turns it on and off): the game stands still and the camera flies anywhere in the
 * level, with W A S D (along the view), E or Space up, Q or Ctrl down, the mouse to look, Shift to go faster.
 *  - The camera keeps its world matrix at cam+0x10 (4x4, rows); sub_000376B0(this = cam, out) copies it out and
 *    inverts it (sub_00036F20) into the view, which sub_00031B40 hands the renderer (sub_0002F420, renderer+0x250).
 *    The free camera writes its matrix there first, for the 3D scene's camera ([[0x0030F948]+0xCC], the one
 *    sub_000518D0 takes for the vertex programs).
 *  - Standing still: the frame timer sub_001A7450 (this = 0x0038BA6C) is skipped, so the game clock (+4) that
 *    about 70 callers read stops; the pads read at rest (hle_input.c). */
extern int app_FreeKey(int vk);
extern void app_FreeMouse(float *dx, float *dy);
extern void app_FreeCamOn(int on);
static int s_free;
static float s_px, s_py, s_pz, s_yaw, s_pitch, s_hand = 1.0f;

int hppoa_FreeCamOn(void) { return s_free; }

void hppoa_FreeToggle(void)
{
    static int p_was;
    int p = app_FreeKey('P');
    if (p && !p_was) {
        s_free = !s_free;
        app_FreeCamOn(s_free);
        fprintf(stderr, "[FREECAM] %s\n", s_free ? "on: the game stands still" : "off");
        if (s_free) {
            float dx, dy;
            app_FreeMouse(&dx, &dy);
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
    uint32_t m = cam + 0x10;
    if (!s_free) {  /* follow the game's camera, to start from where it is */
        float fx = MEMF(m + 0x20), fy = MEMF(m + 0x24), fz = MEMF(m + 0x28);
        s_px = MEMF(m + 0x30), s_py = MEMF(m + 0x34), s_pz = MEMF(m + 0x38);
        s_yaw = atan2f(fx, fz);
        s_pitch = asinf(fy < -1.0f ? -1.0f : fy > 1.0f ? 1.0f : fy);
        /* which way round right is: up x forward or forward x up */
        float rx = MEMF(m), rz = MEMF(m + 8);
        s_hand = (rx * fz - rz * fx) >= 0.0f ? 1.0f : -1.0f;
        return;
    }
    static int said;
    if (!said++) {
        fprintf(stderr, "[FREECAM] camera %08X:", cam);
        for (int i = 0; i < 16; i++) fprintf(stderr, " %.3f", MEMF(m + 4 * i));
        fprintf(stderr, "\n");
    }
    float mx, my;
    app_FreeMouse(&mx, &my);
    s_yaw += mx * 0.0025f * s_hand;
    s_pitch -= my * 0.0025f;
    if (s_pitch > 1.5f) s_pitch = 1.5f;
    if (s_pitch < -1.5f) s_pitch = -1.5f;
    float cp = cosf(s_pitch);
    float fx = sinf(s_yaw) * cp, fy = sinf(s_pitch), fz = cosf(s_yaw) * cp;
    float rx = cosf(s_yaw) * s_hand, rz = -sinf(s_yaw) * s_hand;  /* level, at right angles to forward */
    float ux = fy * rz - fz * 0.0f, uy = fz * rx - fx * rz, uz = -fy * rx;
    if (uy < 0.0f) ux = -ux, uy = -uy, uz = -uz;
    float speed = (app_FreeKey(VK_SHIFT) ? 700.0f : 200.0f) * dt;  /* PoA's units are small: a corridor is hundreds across */
    float f = (float)(app_FreeKey('W') - app_FreeKey('S'));
    float sd = (float)(app_FreeKey('D') - app_FreeKey('A'));
    float v = (float)((app_FreeKey('E') | app_FreeKey(VK_SPACE)) - (app_FreeKey('Q') | app_FreeKey(VK_CONTROL)));
    s_px += (fx * f + rx * sd) * speed;
    s_py += (fy * f + v) * speed;
    s_pz += (fz * f + rz * sd) * speed;
    MEMF(m + 0x00) = rx, MEMF(m + 0x04) = 0.0f, MEMF(m + 0x08) = rz, MEMF(m + 0x0C) = 0.0f;
    MEMF(m + 0x10) = ux, MEMF(m + 0x14) = uy, MEMF(m + 0x18) = uz, MEMF(m + 0x1C) = 0.0f;
    MEMF(m + 0x20) = fx, MEMF(m + 0x24) = fy, MEMF(m + 0x28) = fz, MEMF(m + 0x2C) = 0.0f;
    MEMF(m + 0x30) = s_px, MEMF(m + 0x34) = s_py, MEMF(m + 0x38) = s_pz, MEMF(m + 0x3C) = 1.0f;
}

extern void sub_000376B0_gen(void);
void sub_000376B0(void)
{
    uint32_t cam = ecx, r = MEM32(0x0030F948u);
    static uint32_t seen[8];
    static int nseen;
    int k = 0;
    while (k < nseen && seen[k] != cam) k++;
    if (k == nseen && nseen < 8) {
        seen[nseen++] = cam;
        fprintf(stderr, "[FREECAM] camera %08X from %08X (scene camera %08X)\n", cam, MEM32(g_esp),
                r ? MEM32(r + 0xCC) : 0);
    }
    if (r && cam == MEM32(r + 0xCC)) free_camera(cam);
    sub_000376B0_gen();
}
