// Direct3D 8 (XDK 5659) entry points the title calls, implemented on a host
// D3D12 renderer instead of the emulated NV2A pushbuffer.
//
// Ported from SCDA-XBERecomp's src/xdk/d3d8.cpp (MIT, Copyright (c) 2026
// TGP482, Joshhhuaaa; see ../LICENSE.SCDA), which targets XDK 5849, by way of
// the HP: Chamber of Secrets port (XDK 5028). The addresses, CDevice offsets and argument counts below are this XBE's: the
// entry points from XbSymbolDatabase, the rest read from the functions' own
// code (the comment by each constant says where).
//
// Resource creation, locking and the XG helpers stay recompiled: they only
// manage memory. Everything that would push hardware commands is replaced, and
// what still pushes (anything not caught here) writes into a scratch buffer
// that MakeSpace rewinds, so the pushbuffer executor sees nothing.
//
// Each entry point keeps the generated XDK body as sub_X_gen, so
// RECOMP_HLE_D3D=0 runs the original Direct3D on the emulated NV2A.
// Built into the recompile with --exclude-manual pointing at this file.
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <tuple>
#include <unordered_map>

#include "app/app.h"
#include "core/log.h"
#include "gpu/backend.h"
#include "gpu/immediate.h"
#include "gpu/texture.h"
#include "gpu/vertex.h"
#include "xdk/present_interval.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"

extern "C" {
#include "video/video_player.h"

// the recompiled code's registers (recomp_types.h), one set per guest thread
extern __thread uint32_t g_eax, g_ecx, g_edx, g_esp;
extern __thread uint32_t g_ebx, g_esi, g_edi;
typedef void (*recomp_func_t)(void);
recomp_func_t recomp_lookup(uint32_t xbox_va);
void xbox_SetVblankHook(void (*fn)(void));  // kernel_bridge.c
uint32_t xbox_Nv2aVblankCount(void);
int hppoa_FastForward(void);  // hle_skip.c: a cutscene fast-forwarding (1 when not)
}

using namespace kernel;

namespace d3d {

namespace {

// ── This XBE's D3D globals ──────────────────────────────────────────────────

constexpr uint32_t kDevice = 0x00197CF0;       // the static CDevice: Direct3D_CreateDevice stores it to g_pDevice
constexpr uint32_t kDeviceBytes = 0x924 * 4;   // Direct3D_CreateDevice clears this many dwords when Init fails
constexpr uint32_t kDevicePtr = 0x00197CE8;    // D3D__pDevice
constexpr uint32_t kDirtyFlags = 0x00197848;   // D3D__DirtyFlags
constexpr uint32_t kTextureState = 0x00197850; // D3D__TextureState [4][32]
constexpr uint32_t kRenderState = 0x00197A50;  // D3D__RenderState [166]
constexpr uint32_t kStreams = 0x00196938;      // g_Stream [16] stride, offset, buffer
constexpr uint32_t kSimpleEncode = 0x001ACFD8; // D3DSIMPLERENDERSTATEENCODE, SetRenderStateNotInline

// recompiled D3D helpers kept as guest code
constexpr uint32_t kDestroyResource = 0x0018BA10;  // D3D_DestroyResource
constexpr uint32_t kInitDefaultState = 0x0018E450; // called by CDevice::Init after SetRenderTarget
constexpr uint32_t kSetRenderTarget = 0x001891F0;  // D3DDevice_SetRenderTarget (HLE below), for Swap's BYPASSCOPY
constexpr uint32_t kSetTexture = 0x00189710;       // D3DDevice_SetTexture (HLE below)

// CDevice fields mirrored so the recompiled getters and resource code see what the XDK would (5659 layout)
// QWC (D3D8 5659 QFE 0x4001): the CDevice is 0x10 bytes smaller than GoF's (0x924 dwords): fields shift by 4
// from below 0x790 and by 0x10 from below 0xC60 on, voted over the matched D3D functions of both titles (the same
// instruction in both copies; see docs/bringup.md).
constexpr uint32_t kDevPush = 0x00, kDevThreshold = 0x04;
constexpr uint32_t kDevFence = 0x2C;             // stored into a resource as it is released (SetTexture)
constexpr uint32_t kDevPsTextureModes = 0x78C;   // SetRenderState_PSTextureModes
constexpr uint32_t kDevVertexShader = 0x790;     // m_VertexShader, by XbSymbolDatabase
constexpr uint32_t kDevZScale = 0x944;           // the viewport helper 0x00295DD0
constexpr uint32_t kDevSuperX = 0x958, kDevSuperY = 0x95C;
constexpr uint32_t kDevTransforms = 0xC50;       // SetTransform: 10 matrices
constexpr uint32_t kDevViewport = 0xED0;         // SetViewport's copy, GetViewport reads it
constexpr uint32_t kDevScreenOffset = 0xEE8;     // SetScreenSpaceOffset
constexpr uint32_t kDevTextures = 0xF78;         // SetTexture
constexpr uint32_t kDevPalettes = 0xF88;         // SetPalette
constexpr uint32_t kDevRenderTarget = 0x19F4;    // GetRenderTarget2
constexpr uint32_t kDevDepth = 0x19F8;           // GetDepthStencilSurface2
constexpr uint32_t kDevFrameBuffers = 0x1A04;    // CDevice::Init: back buffer, front buffer, ..., +0xC auto depth
constexpr uint32_t kDevVBlankCallback = 0x1DA8;  // m_VBlankCallback, by XbSymbolDatabase
constexpr uint32_t kDevSwapCount = 0x2468;       // Swap's return
constexpr uint32_t kDevFlags = 0x8;              // state flags; 0x4000 copy swaps (CDevice::Init 0x0026B380)

gpu::State g_state;
std::unique_ptr<gpu::Backend> g_backend;
std::recursive_mutex g_lock;

std::unordered_map<uint32_t, std::shared_ptr<gpu::VertexShader>> g_vs;
std::unordered_map<uint32_t, std::shared_ptr<gpu::PixelShader>> g_ps;
std::array<uint32_t, 3> g_buffers{};  // front, back surfaces
uint32_t g_buffer_count = 2;
uint32_t g_depth = 0;
uint32_t g_scratch_push = 0;
uint32_t g_interval = 1;  // vertical blanks a frame is shown for, from the presentation parameters
// XDK 5849 CDevice::Init (0x0026B380) sets device +8 bit 0x4000 when the presentation parameters ask for
// multisampling (MultiSampleType bits 0x3000) or D3DSWAPEFFECT_COPY (3). Swap then keeps one front buffer and
// copies into it (sub_00297AB0): see the Swap HLE.
bool g_copy_swap = false;

// ── Guest calls ─────────────────────────────────────────────────────────────

// runs a recompiled function from here on the current guest thread: the
// arguments pushed right to left, then a return address, as `call` leaves it
uint32_t CallGuest(uint32_t fn, std::initializer_list<uint32_t> args) {
    uint32_t esp = g_esp, ebx = g_ebx, esi = g_esi, edi = g_edi;
    const uint32_t* a = args.begin();
    for (size_t i = args.size(); i-- > 0;) {
        g_esp -= 4;
        W32(g_esp, a[i]);
    }
    g_esp -= 4;
    W32(g_esp, 0);
    recomp_func_t f = recomp_lookup(fn);
    if (f) f();
    else LOG_FIRST(8, "d3d: no recompiled function at %08X", fn);
    g_esp = esp;  // stdcall or cdecl alike
    g_ebx = ebx;
    g_esi = esi;
    g_edi = edi;
    return g_eax;
}

// the XDK's internal reference count lives in bits 19-22 of Common; the last one
// going (with no external references either) destroys the resource
void AddRef(uint32_t res) {
    if (res) W32(res, R32(res) + 0x80000);
}
void Release(uint32_t res) {
    if (!res) return;
    uint32_t c = R32(res) - 0x80000;
    W32(res, c);
    if (!(c & 0x78FFFF)) CallGuest(kDestroyResource, {res});
}

uint32_t Dev(uint32_t off) { return R32(kDevice + off); }
void SetDev(uint32_t off, uint32_t v) { W32(kDevice + off, v); }
float ArgF(uint32_t v) {
    float f;
    std::memcpy(&f, &v, 4);
    return f;
}
float GF(uint32_t va) {
    float f;
    std::memcpy(&f, HostPtr(va), 4);
    return f;
}

gpu::Surface SurfaceOf(uint32_t header) {
    gpu::Surface s;
    s.header = header;
    if (header) {
        s.data = R32(header + 4);
        s.format = R32(header + 12);
        s.size = R32(header + 16);
    }
    return s;
}

uint32_t NewSurface(uint32_t w, uint32_t h, uint32_t fmt, uint32_t bpp) {
    uint32_t pitch = (w * bpp + 63) & ~63u;
    uint32_t data = mem::AllocContiguous(pitch * h, 0, 0xFFFFFFFF, 0x1000);
    uint32_t hdr = mem::AllocSystem(24);
    W32(hdr + 0, 0x000D0001);  // surface, one reference, one internal reference held by the device
    W32(hdr + 4, mem::PhysicalFromVirtual(data));
    W32(hdr + 8, 0);
    W32(hdr + 12, 0x00010021 | (fmt << 8));  // dma A, 2D, one level
    W32(hdr + 16, (w - 1) | (h - 1) << 12 | (pitch / 64 - 1) << 24);
    W32(hdr + 20, 0);
    return hdr;
}

void SyncDeferred() {
    // deferred states live in the title's memory, the inline SetRenderState and SetTextureStageState write them
    for (uint32_t i = gpu::kRsDeferredFirst; i < gpu::kRsComplexFirst; i++) g_state.rs[i] = R32(kRenderState + i * 4);
    for (int s = 0; s < 4; s++)
        for (uint32_t i = 0; i < gpu::kTssBumpEnvMat00; i++) g_state.tss[s][i] = R32(kTextureState + (s * 32 + i) * 4);
}

float ZScale(const gpu::Surface& zs) {
    uint32_t f = zs.header ? (zs.format >> 8) & 0xFF : 0x2E;
    return f == 0x2C || f == 0x30 ? 65535.0f : 16777215.0f;
}

// c-38 and c-37 hold the viewport scale and offset, as D3D_GetViewportOffsetAndScale computes them
void UpdateViewportConstants() {
    auto& v = g_state.viewport;
    g_state.zscale = ZScale(g_state.zs);
    float hw = v.w * 0.5f, hh = v.h * 0.5f;
    g_state.vsc[58] = {hw, -hh, (v.max_z - v.min_z) * g_state.zscale, 0};
    g_state.vsc[59] = {v.x + g_state.ss_offset_x + hw, v.y + g_state.ss_offset_y + hh, v.min_z * g_state.zscale, 0};
}

void SetComplex(uint32_t rs, uint32_t v) {
    g_state.rs[rs] = v;
    W32(kRenderState + rs * 4, v);
}

// frame pacing on the runtime's vblank counter (kernel_bridge.c, 59.94 Hz): Swap returns once g_interval vblanks have
// passed since the last one, as the console flips at a vblank. A title that already waited for one
// (BlockUntilVerticalBlank) then swaps at once; a separate grid here made such a frame take two vblanks (30 fps menu).
void WaitVblank(uint32_t since, uint32_t count) {
    for (int guard = 0; xbox_Nv2aVblankCount() - since < count && guard < 200; guard++) Sleep(1);
}
// xboxrecomp: a cap above the console's rate (fps_limit 120..240) paces on the host clock instead of the 59.94 Hz
// vblank grid: a high-resolution waitable timer sleeps to within half a millisecond of the frame's deadline and the
// rest is a short spin. The deadlines advance by one period each frame, so the average holds the cap; after a stall
// (loading) they restart from now rather than rushing to catch up. The runtime's vblank count and the title's vblank
// callback keep their 59.94 Hz: the game steps its logic on its own clock (25 Hz, KeQuerySystemTime), not on frames.
void PaceAbove(uint32_t fps) {
    static HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                                 TIMER_ALL_ACCESS);
    static LARGE_INTEGER freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
    static int64_t next = 0;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    const int64_t period = freq.QuadPart / fps;
    if (next == 0 || now.QuadPart - next > period * 4) next = now.QuadPart;
    next += period;
    int64_t left = next - now.QuadPart;
    const int64_t spin = freq.QuadPart / 2000;  // the last 0.5 ms
    if (left > spin && timer) {
        LARGE_INTEGER due;
        due.QuadPart = -((left - spin) * 10000000 / freq.QuadPart);  // relative, 100 ns units
        if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(timer, INFINITE);
    }
    do {
        YieldProcessor();
        QueryPerformanceCounter(&now);
    } while (now.QuadPart < next);
}
void Pace() {
    if (app::Get().fps_limit == app::kFpsUnlocked) return;  // xboxrecomp: unlocked (experimental), vsync paces
    if (hppoa_FastForward() > 1) return;  // xboxrecomp: a cutscene fast-forwarding (hle_skip.c) runs flat out
    if (app::Get().fps_limit > 60) return PaceAbove(app::Get().fps_limit);
    static uint32_t last;
    // xboxrecomp: the 30 fps limit (fps_limit) shows each frame for two vblanks at least, as a title asking for
    // D3DPRESENT_INTERVAL_TWO does; 60 shows each for one whatever interval the title asked for (PoA asks for
    // TWO_OR_IMMEDIATE; its game clock follows the rate, hle_video.c sub_001A7450)
    uint32_t n = app::Get().fps_limit == 60 ? 1 : std::max<uint32_t>(g_interval, app::Get().fps_limit == 30 ? 2 : 1);
    uint32_t now = xbox_Nv2aVblankCount();
    if (now - last < n) WaitVblank(last, n);
    last = xbox_Nv2aVblankCount();
}

int g_on = -1, g_trace = 0;

}  // namespace

bool On() {
    if (g_on < 0) {
        const char* e = std::getenv("RECOMP_HLE_D3D");
        const char* t = std::getenv("RECOMP_D3D_TRACE");
        g_on = !(e && *e == '0');
        g_trace = t && *t && *t != '0';
        std::fprintf(stderr, "[D3D] %s\n", g_on ? "host D3D12 renderer (HLE, SCDA's)" : "XDK Direct3D on the emulated NV2A");
    }
    return g_on != 0;
}

}  // namespace d3d

// the generated XDK bodies this file wraps (tools/recomp/manual_scan.py reads this list)
extern "C" {
extern void sub_0018CBF0_gen(void);
extern void sub_0018AD60_gen(void);
extern void sub_00188AB0_gen(void);
extern void sub_00188B40_gen(void);
extern void sub_0018CAC0_gen(void);
extern void sub_00188D20_gen(void);
extern void sub_00189080_gen(void);
extern void sub_0018AC50_gen(void);
extern void sub_0018ACB0_gen(void);
extern void sub_0018AB10_gen(void);
extern void sub_0018BD50_gen(void);
extern void sub_0018D700_gen(void);
extern void sub_00187F70_gen(void);
extern void sub_00188E00_gen(void);
extern void sub_001898C0_gen(void);
extern void sub_001877D0_gen(void);
extern void sub_00187800_gen(void);
extern void sub_00187AD0_gen(void);
extern void sub_00187B10_gen(void);
extern void sub_00187B50_gen(void);
extern void sub_00187BA0_gen(void);
extern void sub_00187C10_gen(void);
extern void sub_00187C50_gen(void);
extern void sub_00187C90_gen(void);
extern void sub_00187CF0_gen(void);
extern void sub_00187D60_gen(void);
extern void sub_00187DE0_gen(void);
extern void sub_00187E60_gen(void);
extern void sub_00187EC0_gen(void);
extern void sub_00187F10_gen(void);
extern void sub_00188040_gen(void);
extern void sub_00188150_gen(void);
extern void sub_001881C0_gen(void);
extern void sub_00188200_gen(void);
extern void sub_00188240_gen(void);
extern void sub_00188A20_gen(void);
extern void sub_00188BB0_gen(void);
extern void sub_00188BE0_gen(void);
extern void sub_00188C50_gen(void);
extern void sub_00188CC0_gen(void);
extern void sub_00188CE0_gen(void);
extern void sub_00188D00_gen(void);
extern void sub_00188D50_gen(void);
extern void sub_00188D80_gen(void);
extern void sub_0018AE80_gen(void);
extern void sub_0018AF10_gen(void);
extern void sub_0018AF70_gen(void);
extern void sub_0018B030_gen(void);
extern void sub_0018B280_gen(void);
extern void sub_00188FF0_gen(void);
extern void sub_001891F0_gen(void);
extern void sub_00188EA0_gen(void);
extern void sub_00188FC0_gen(void);
extern void sub_001890A0_gen(void);
extern void sub_001890D0_gen(void);
extern void sub_00189120_gen(void);
extern void sub_00189470_gen(void);
extern void sub_001894C0_gen(void);
extern void sub_001894E0_gen(void);
extern void sub_00189710_gen(void);
extern void sub_00189950_gen(void);
extern void sub_00189980_gen(void);
extern void sub_00189A60_gen(void);
extern void sub_00189D60_gen(void);
extern void sub_0018B3F0_gen(void);
extern void sub_0018B440_gen(void);
extern void sub_0018B640_gen(void);
extern void sub_0018BBF0_gen(void);
extern void sub_0018C540_gen(void);
extern void sub_0018C660_gen(void);
extern void sub_0018C710_gen(void);
extern void sub_0018C880_gen(void);
extern void sub_0018C9C0_gen(void);
extern void sub_0018C9D0_gen(void);
extern void sub_0018CA20_gen(void);
extern void sub_0018CA40_gen(void);
extern void sub_0018A090_gen(void);
extern void sub_0018A200_gen(void);
extern void sub_0018A2A0_gen(void);
extern void sub_0018A500_gen(void);
extern void sub_0018A540_gen(void);
extern void sub_0018A580_gen(void);
extern void sub_0018F770_gen(void);
}

using namespace d3d;

// ── Entry point glue ────────────────────────────────────────────────────────

#define A(i) R32(g_esp + 4 + 4 * (i))
#define TRACE(...)                                                      \
    do {                                                                \
        if (g_trace) {                                                  \
            std::fprintf(stderr, "[D3D] " __VA_ARGS__);                 \
            std::fputc('\n', stderr);                                   \
        }                                                               \
    } while (0)

// a host body for the guest function at addr: __stdcall with nargs stack
// arguments (also __fastcall, whose first two are ecx and edx and the rest on
// the stack), or the XDK's own body when the HLE is off
#define HLE(addr, nargs)                                         \
    extern "C" void sub_##addr##_gen(void);                      \
    static uint32_t hle_##addr();                                \
    extern "C" void sub_##addr(void) {                           \
        if (!On()) {                                             \
            sub_##addr##_gen();                                  \
            return;                                              \
        }                                                        \
        uint32_t r = hle_##addr();                               \
        g_eax = r;                                               \
        g_esp += 4 + 4 * (nargs);                                \
    }                                                            \
    static uint32_t hle_##addr()

// device

// Direct3D_CreateDevice(adapter, type, window, flags, params, device**)
HLE(0018CBF0, 6) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t pp = A(4);
    uint32_t w = R32(pp), h = R32(pp + 4), fmt = R32(pp + 8), count = std::max<uint32_t>(R32(pp + 12), 1);
    uint32_t auto_depth = R32(pp + 0x20), depth_fmt = R32(pp + 0x24), interval = R32(pp + 0x30);
    if (!w) w = 640;
    if (!h) h = 480;
    LOGI("d3d: CreateDevice %ux%u format %X buffers %u depth %u format %X interval %X flags %X", w, h, fmt, count,
         auto_depth, depth_fmt, interval, R32(pp + 0x28));
    uint32_t multisample = R32(pp + 0x10), swap_effect = R32(pp + 0x14);
    g_copy_swap = (multisample >> 8 & 0x30) || swap_effect == 3;
    LOGI("d3d: CreateDevice multisample %X swap effect %u: %s", multisample, swap_effect,
         g_copy_swap ? "copy swaps (one front buffer)" : "flipping swaps");
    // PoA asks for 0x80000002, TWO_OR_IMMEDIATE: 30 fps on the console, and its logic steps per frame
    g_interval = xdk::PresentIntervalVblanks(interval);
    std::memset(HostPtr(kDevice), 0, kDeviceBytes);
    W32(kDevicePtr, kDevice);
    // anything still pushing hardware commands writes into a scratch buffer that MakeSpace rewinds
    g_scratch_push = mem::AllocContiguous(0x10000, 0, 0xFFFFFFFF, 0x1000);
    SetDev(kDevPush, g_scratch_push);
    SetDev(kDevThreshold, g_scratch_push + 0xF000);

    uint32_t color_fmt = gpu::LinearColorFormat(fmt);
    g_buffer_count = std::min<uint32_t>(count + 1, 3);
    for (uint32_t i = 0; i < g_buffer_count; i++) g_buffers[i] = NewSurface(w, h, color_fmt, 4);
    g_depth = 0;
    if (auto_depth) {
        uint32_t zf = gpu::LinearDepthFormat(depth_fmt);
        g_depth = NewSurface(w, h, zf, zf == 0x30 || zf == 0x31 ? 2 : 4);  // 0x30 LIN_D16, 0x31 LIN_F16
    }
    if (!g_backend) {
        g_backend = gpu::CreateBackend();
        if (!g_backend->Init(w, h)) LOGE("d3d: renderer init failed");
        g_backend = gpu::CreateThreadedBackend(std::move(g_backend));
        // the window thread stops painting its own picture: the swap chain owns the window now
        xbox_FramebufferWindowSetPresenter([](void*, const XboxPresentInfo*) { return 1; });
        // xboxrecomp: the start menu (app/menu.cpp): the title waits here, before its first movie, while the page is
        // drawn over a black frame; its aspect ratio is the run's (below, and hle_video.c's widescreen check)
        if (app::Get().start_menu) {
            app::OpenStartMenu();
            LOGI("d3d: start menu up, the title waits for Start");
            while (app::StartMenuOpen()) {
                {
                    std::lock_guard<std::recursive_mutex> lock(g_lock);
                    g_backend->Present(SurfaceOf(g_buffers[1]), false);
                }
                Sleep(16);
            }
        }
    }
    g_state = gpu::State{};
    g_state.viewport = {0, 0, w, h, 0.0f, 1.0f};
    SetDev(kDevRenderTarget, g_buffers[1]);
    SetDev(kDevDepth, g_depth);
    SetDev(kDevFrameBuffers + 0, g_buffers[1]);
    SetDev(kDevFrameBuffers + 4, g_buffers[0]);
    SetDev(kDevFrameBuffers + 0xC, g_depth);
    if (g_copy_swap) SetDev(kDevFlags, Dev(kDevFlags) | 0x4000);
    float one = 1.0f, zs = g_depth && (R32(g_depth + 12) >> 8 & 0xFF) == 0x30 ? 65535.0f : 16777215.0f;
    std::memcpy(HostPtr(kDevice + kDevSuperX), &one, 4);
    std::memcpy(HostPtr(kDevice + kDevSuperY), &one, 4);
    std::memcpy(HostPtr(kDevice + kDevZScale), &zs, 4);
    g_state.rt = SurfaceOf(g_buffers[1]);
    g_state.zs = SurfaceOf(g_depth);
    UpdateViewportConstants();
    // the XDK's own default state setup, through the entry points below
    CallGuest(kInitDefaultState, {});
    if (A(5)) W32(A(5), kDevice);
    return 0;
}

// D3DDevice_Reset(params). The XDK's (0x00298400) runs CDevice::UnInit (0x002A0500), which releases the frame
// buffers through D3D_DestroyResource and XFree, then CDevice::Init with the new parameters, the display mode, and
// SetRenderTarget(back buffer, auto depth). The frame buffers here are the HLE's own (NewSurface, not the title's
// heap), so XFree on them corrupted the title's heap: its next decommit zeroed a loader thread's stack (GoF, which
// resets the device once after its first frames). Same size and formats keep the buffers; anything else makes new
// ones. The present interval and swap effect follow the new parameters, then the XDK's tail as CreateDevice does.
#if 0  /* QWC: D3DDevice_Reset is not linked (GoF 00298400; no body or signature match) */
HLE(00298400, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t pp = A(0);
    uint32_t w = R32(pp), h = R32(pp + 4), fmt = R32(pp + 8), count = std::max<uint32_t>(R32(pp + 12), 1);
    uint32_t auto_depth = R32(pp + 0x20), depth_fmt = R32(pp + 0x24), interval = R32(pp + 0x30);
    uint32_t multisample = R32(pp + 0x10), swap_effect = R32(pp + 0x14);
    if (!w) w = 640;
    if (!h) h = 480;
    LOGI("d3d: Reset %ux%u format %X buffers %u depth %u format %X interval %X multisample %X swap effect %u", w, h,
         fmt, count, auto_depth, depth_fmt, interval, multisample, swap_effect);
    g_copy_swap = (multisample >> 8 & 0x30) || swap_effect == 3;
    g_interval = xdk::PresentIntervalVblanks(interval);
    uint32_t color_fmt = gpu::LinearColorFormat(fmt);
    uint32_t want = std::min<uint32_t>(count + 1, 3);
    const gpu::Surface back = SurfaceOf(g_buffers[1]);
    uint32_t back_size = (w - 1) | (h - 1) << 12 | (((w * 4 + 63) & ~63u) / 64 - 1) << 24;
    if (want != g_buffer_count || back.size != back_size || ((back.format >> 8) & 0xFF) != color_fmt) {
        g_buffer_count = want;
        for (uint32_t i = 0; i < g_buffer_count; i++) g_buffers[i] = NewSurface(w, h, color_fmt, 4);
    }
    uint32_t zf = auto_depth ? gpu::LinearDepthFormat(depth_fmt) : 0;
    if (!auto_depth) g_depth = 0;
    else if (!g_depth || ((R32(g_depth + 12) >> 8) & 0xFF) != zf  // width and height bits, not the pitch
             || (R32(g_depth + 16) & 0xFFFFFF) != (back_size & 0xFFFFFF))
        g_depth = NewSurface(w, h, zf, zf == 0x30 || zf == 0x31 ? 2 : 4);
    g_state.viewport = {0, 0, w, h, 0.0f, 1.0f};
    SetDev(kDevRenderTarget, g_buffers[1]);
    SetDev(kDevDepth, g_depth);
    SetDev(kDevFrameBuffers + 0, g_buffers[1]);
    SetDev(kDevFrameBuffers + 4, g_buffers[0]);
    SetDev(kDevFrameBuffers + 0xC, g_depth);
    SetDev(kDevFlags, g_copy_swap ? Dev(kDevFlags) | 0x4000 : Dev(kDevFlags) & ~0x4000u);
    float zs = g_depth && (R32(g_depth + 12) >> 8 & 0xFF) == 0x30 ? 65535.0f : 16777215.0f;
    std::memcpy(HostPtr(kDevice + kDevZScale), &zs, 4);
    g_state.rt = SurfaceOf(g_buffers[1]);
    g_state.zs = SurfaceOf(g_depth);
    UpdateViewportConstants();
    CallGuest(kInitDefaultState, {});
    CallGuest(kSetRenderTarget, {g_buffers[1], g_depth});
    return 0;
}
#endif

// synchronisation, the renderer never runs behind

// D3D_BlockOnResource(resource)
HLE(0018CA40, 1) {
    uint32_t res = A(0);
    if (res && g_backend) {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        uint32_t type = R32(res) & 0x70000;  // 0x40000 texture, 0x50000 surface
        if (type == 0x40000 || type == 0x50000) {
            uint32_t data = mem::VirtualFromPhysical(R32(res + 4));
            g_backend->Sync(data, 0);
        } else {
            g_backend->WaitResource(res);
        }
    }
    gpu::MarkDirty(res);
    return 0;
}

// Lock2DSurface(resource, face, level, locked, rect, flags): D3DLOCK_NOOVERWRITE skips the block above, yet a
// title may read what the GPU drew
extern "C" void sub_0018F770_gen(void);
extern "C" void sub_0018F770(void) {
    if (On()) {
        uint32_t res = A(0);
        if ((A(5) & 0x20) && res && g_backend) {
            std::lock_guard<std::recursive_mutex> lock(g_lock);
            g_backend->SyncLate(mem::VirtualFromPhysical(R32(res + 4)));
        }
    }
    sub_0018F770_gen();
}

// D3D_BlockOnNonSurfaceResource(resource), 5659: what D3DVertexBuffer_Lock2 (and the other non-surface locks) wait
// in unless D3DLOCK_NOOVERWRITE. The XDK waits through D3D_BlockOnTime, which the HLE answers at once, so the title
// rewrote its ring vertex buffer of CPU-skinned characters while the render thread still read it: bodies drawn with
// another character's vertices (missing, flickering, eyes floating alone). Wait for the render thread instead.
HLE(0018CAC0, 1) {
    uint32_t res = A(0);
    if (res && g_backend) {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        g_backend->WaitResource(res);
    }
    return 0;
}

// D3DResource_BlockUntilNotBusy(resource)
// xdk_port: whole-library run match (not a unique body): suspect this binding first (docs/bringup.md)
HLE(0018BBF0, 1) {
    if (A(0) && g_backend) {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        g_backend->WaitResource(A(0));
    }
    gpu::MarkDirty(A(0));
    return 0;
}
HLE(00189950, 0) { return 0; }  // D3DDevice_IsBusy
HLE(0018C710, 2) { return 0; }  // D3D_BlockOnTime(time, ...)
// D3D_SetFence(flags)
HLE(0018C660, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return g_backend ? g_backend->Fence() : 0;
}
// D3D_KickOffAndWaitForIdle
HLE(0018CA20, 0) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_backend) g_backend->Flush();
    return 0;
}
HLE(0018C540, 0) { return 0; }  // CDevice_KickOff (__thiscall, no stack arguments)

// D3DDevice_MakeSpace
HLE(0018C9C0, 0) {
    LOG_FIRST(16, "d3d: MakeSpace from %08X, some caller still pushes hardware commands", R32(g_esp));
    SetDev(kDevPush, g_scratch_push);
    return g_scratch_push;
}
// D3D_MakeRequestedSpace(minimum, requested)
HLE(0018C880, 2) {
    LOG_FIRST(16, "d3d: MakeRequestedSpace from %08X", R32(g_esp));
    SetDev(kDevPush, g_scratch_push);
    return g_scratch_push;
}
// D3DDevice_BeginStateBig(count): room for a long run of pushes
HLE(0018C9D0, 1) {
    LOG_FIRST(16, "d3d: BeginStateBig from %08X", R32(g_esp));
    SetDev(kDevPush, g_scratch_push);
    return g_scratch_push;
}

// D3DDevice_BlockUntilVerticalBlank
HLE(001890A0, 0) {
    // xboxrecomp: unlocked and caps above 60 (Pace) do not wait for the 59.94 Hz grid, nor a cutscene fast-forwarding
    if (app::Get().fps_limit > 60 || hppoa_FastForward() > 1) return 0;
    WaitVblank(xbox_Nv2aVblankCount(), 1);  // the next vblank
    return 0;
}

// fences (SCDA): the renderer's own
// D3DDevice_InsertFence()
// xdk_port: anchored match (not a unique body): suspect this binding first (docs/bringup.md)
#if 0  /* GoF: PoA 00267550 has no counterpart found in GoF yet */
HLE(00267550, 0) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return g_backend ? g_backend->Fence() : 0;
}
#endif
// D3DDevice_IsFencePending(fence)
#if 0  /* PoA: hp1 00195B90 not found in PoA by body match or XbSymbolDatabase 5849; no title push through it (check_hle_coverage) */
HLE(00195B90, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    return g_backend && g_backend->FencePending(A(0)) ? 1 : 0;
}
#endif
// D3DDevice_BlockOnFence(fence)
#if 0  /* GoF: PoA 00267460 has no counterpart found in GoF yet */
HLE(00267460, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_backend) g_backend->WaitFence(A(0));
    return 0;
}
#endif

// D3DDevice_SetGammaRamp(flags, ramp): 3 x 256 bytes, red, green, blue (SCDA)
#if 0  /* QWC: D3DDevice_SetGammaRamp is not linked (GoF 00297FA0; no body or signature match) */
HLE(00297FA0, 2) {
    uint8_t ramp[768];
    std::memcpy(ramp, HostPtr(A(1)), 768);
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_backend) g_backend->SetGamma(ramp);
    return 0;
}
#endif

// D3DDevice_SetVerticalBlankCallback(callback). The XDK calls it from its vblank interrupt's DPC with a
// D3DVBLANKDATA { VBlank, Swap, Flags }; the HLE device has no interrupt, so the runtime's vblank tick does, on its
// timer thread (kernel_bridge.c xbox_SetVblankHook). This title's callback runs its ten registered vblank handlers.
namespace {
uint32_t g_vblank_data = 0;
void VblankHook() {
    uint32_t cb = Dev(kDevVBlankCallback);
    if (!cb || !g_vblank_data) return;
    static bool first = true;
    if (first) {
        first = false;
        LOGI("d3d: vblank callback %08X runs from the runtime's vblank", cb);
    }
    W32(g_vblank_data + 0, xbox_Nv2aVblankCount());
    W32(g_vblank_data + 4, Dev(kDevSwapCount));
    W32(g_vblank_data + 8, 0);
    CallGuest(cb, {g_vblank_data});
}
}  // namespace
// PoA: SetVerticalBlankCallback is not linked (nothing in PoA's D3D reads or writes device +0x1DB8); the CDevice
// layout here matches 5659's (BlockUntilVerticalBlank 0x001890A0 waits on the same +0x1DBC event), so the constant
// stands for titles that do call it. GoF links it (0x00189080: mov eax,[esp+4]; mov ecx,[pDevice]; mov [ecx+0x1DB8],
// eax; ret 4) and registers 0x000A2E80, which counts vblanks at 0x0037DB0C; its boot waits for that count to move.
HLE(00189080, 1) {
    if (!g_vblank_data) {
        g_vblank_data = mem::AllocSystem(16, 16);
        std::memset(HostPtr(g_vblank_data), 0, 16);
        xbox_SetVblankHook(VblankHook);
    }
    SetDev(kDevVBlankCallback, A(0));
    TRACE("SetVerticalBlankCallback %08X", A(0));
    return 0;
}
HLE(001890D0, 1) { return 0; }  // D3DDevice_SetFlickerFilter
HLE(00189120, 1) { return 0; }  // D3DDevice_SetSoftDisplayFilter
HLE(00189980, 2) { return 0; }  // D3D_SetTileNoWait: the console's memory controller's business

// D3DDevice_GetDisplayMode(mode): Width, Height, RefreshRate, Flags, Format of the device's buffers
#if 0  /* GoF: PoA 00267650 has no counterpart found in GoF yet */
HLE(00267650, 1) {
    uint32_t m = A(0);
    uint32_t w = 640, h = 480;
    if (g_buffers[1]) gpu::SurfaceSize(SurfaceOf(g_buffers[1]), w, h);
    W32(m + 0, w);
    W32(m + 4, h);
    W32(m + 8, 60);
    W32(m + 12, 0);
    W32(m + 16, 0x1E);  // D3DFMT_LIN_X8R8G8B8
    return 0;
}
#endif

// targets and presentation

// D3DDevice_SetRenderTarget(target, depth)
HLE(001891F0, 2) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t rt = A(0) ? A(0) : Dev(kDevRenderTarget), zs = A(1);
    AddRef(rt);
    AddRef(zs);
    uint32_t old_rt = Dev(kDevRenderTarget), old_zs = Dev(kDevDepth);
    SetDev(kDevRenderTarget, rt);
    SetDev(kDevDepth, zs);
    Release(old_rt);
    Release(old_zs);
    g_state.rt = SurfaceOf(rt);
    g_state.zs = SurfaceOf(zs);
    // SetRenderTarget resets the viewport to the whole target
    uint32_t w, h;
    gpu::SurfaceSize(g_state.rt, w, h);
    g_state.viewport = {0, 0, w, h, 0.0f, 1.0f};
    float zscale = ZScale(g_state.zs);
    std::memcpy(HostPtr(kDevice + kDevZScale), &zscale, 4);
    UpdateViewportConstants();
    return 0;
}

// D3DDevice_GetBackBuffer2(index): -1 the front buffer
HLE(00189470, 1) {
    int32_t i = int32_t(A(0));
    uint32_t s = i < 0 ? g_buffers[0] : g_buffers[std::min<uint32_t>(uint32_t(i) + 1, g_buffer_count - 1)];
    W32(s, R32(s) + 1);
    return s;
}
// D3DDevice_GetRenderTarget2
#if 0  /* PoA: hp1 00192BC0 not found in PoA by body match or XbSymbolDatabase 5849; no title push through it (check_hle_coverage) */
HLE(00192BC0, 0) {
    uint32_t s = Dev(kDevRenderTarget);
    if (s) W32(s, R32(s) + 1);
    return s;
}
#endif
// D3DDevice_GetDepthStencilSurface2
HLE(001894C0, 0) {
    uint32_t s = Dev(kDevDepth);
    if (s) W32(s, R32(s) + 1);
    return s;
}

// D3DDevice_Swap(flags)
static std::atomic<uint64_t> g_last_swap_ms{0};
static std::atomic<int> g_hud_trace{0};  // xboxrecomp debug: HudTrace, F12
static uint32_t g_hud_n = 0;

// xboxrecomp: the debug trainer's report asks for an F12 capture of the next frame (hle_trainer.c)
extern "C" void hppoa_RequestCapture(void) { gpu::g_capture = true; }

// xboxrecomp: the run is 16:9 (hle_video.c widens the 4:3 cameras)
extern "C" int hppoa_Widescreen(void) { return app::BootAspect() == app::AspectMode::Wide; }
// xboxrecomp: a title's movies (intro logos), shown 4:3 with side bars in 16:9 whatever the title draws: the title's
// movie player (hle_video.c) holds this above 0 while one plays, and Swap passes it on as the frame's pillarbox flag
static std::atomic<int> g_frame43{0};
extern "C" void hppoa_Frame43(int on) { g_frame43 += on ? 1 : -1; }

// A movie frame went up (hle_video.c's UpdateOverlay). The NV2A scans the overlay out by itself, so a title playing
// an XMV need not Swap; when it has not swapped lately, present the last frame for the overlay to be drawn over.
extern "C" void hle_d3d8_overlay_present(void) {
    if (!On() || GetTickCount64() - g_last_swap_ms.load() < 50) return;
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_backend && g_buffers[1]) g_backend->Present(SurfaceOf(g_buffers[1]), false);
}

// Swap(flags): 0 means COPY | FINISH (5). Flipping swaps (the XDK's path without device flag 0x4000) do nothing
// until FINISH (4), which shows the back buffer. Copy swaps (sub_00297AB0) keep one front buffer: COPY (1) or
// BYPASSCOPY (2) counts the swap; COPY copies the back buffer into the front buffer itself (shown here by presenting
// the back buffer), while BYPASSCOPY saves the render target, depth and textures (sub_00297830) and makes the front
// buffer the render target (no depth) and the back buffer texture 0 (stages 1-3 empty) for the title to copy it (PoA: a full-screen quad,
// sub_00034110 from its present routine sub_000345B0, between Swap(2) and Swap(4)). FINISH (sub_002978C0) puts the
// saved target, depth and textures back and shows the front buffer.
namespace {
struct SavedTargets {
    bool active = false;
    uint32_t rt = 0, zs = 0, tex[4] = {};
} g_bypass;

void SaveTargets() {
    g_bypass.active = true;
    g_bypass.rt = Dev(kDevRenderTarget);
    g_bypass.zs = Dev(kDevDepth);
    AddRef(g_bypass.rt);
    AddRef(g_bypass.zs);
    for (uint32_t i = 0; i < 4; i++) {
        g_bypass.tex[i] = Dev(kDevTextures + i * 4);
        AddRef(g_bypass.tex[i]);
    }
}

void RestoreTargets() {
    CallGuest(kSetRenderTarget, {g_bypass.rt, g_bypass.zs});
    for (uint32_t i = 0; i < 4; i++) CallGuest(kSetTexture, {i, g_bypass.tex[i]});
    Release(g_bypass.rt);
    Release(g_bypass.zs);
    for (uint32_t t : g_bypass.tex) Release(t);
    g_bypass = {};
}
}  // namespace

// GoF: Swap at 0x0018D700, PoA 0x0026A610's first 40 bytes with addresses masked (its tail differs)
HLE(0018D700, 1) {
    uint32_t flags = A(0) ? A(0) : 5;
    bool show_front = false;
    if (g_copy_swap) {
        if ((flags & 2) && !g_bypass.active) {
            SaveTargets();
            CallGuest(kSetRenderTarget, {g_buffers[0], 0});  // the front buffer, no depth
            CallGuest(kSetTexture, {0, g_buffers[1]});       // the back buffer
            for (uint32_t i = 1; i < 4; i++) CallGuest(kSetTexture, {i, 0});
        }
        if (flags & 3) SetDev(kDevSwapCount, Dev(kDevSwapCount) + 1);
        if (!(flags & 4)) return Dev(kDevSwapCount);
        // COPY: the XDK draws the copy itself, so the back buffer is the picture; BYPASSCOPY: the title drew it
        show_front = !(flags & 1) && g_bypass.active;
        if (g_bypass.active) RestoreTargets();
    } else if (!(flags & 4)) {
        return Dev(kDevSwapCount);
    }
    g_last_swap_ms.store(GetTickCount64());
    {   // xboxrecomp debug: F12 down starts a [HUD] trace of the next frame, this Swap ends one
        static bool was_down;
        // Insert as well: some desktops and terminals keep F12 for themselves
        bool down = ((GetAsyncKeyState(VK_F12) | GetAsyncKeyState(VK_INSERT)) & 0x8000) != 0;
        if (g_hud_trace.exchange(0)) fprintf(stderr, "[HUD] end\n");
        // RECOMP_CAPTURE_AFTER=<seconds>[:<every>:<count>]: a capture that long after the first Swap, then <count>
        // more <every> seconds apart (unattended screenshots)
        static double cap_after, cap_every;
        static int cap_left = [] {
            const char* e = std::getenv("RECOMP_CAPTURE_AFTER");
            int n = 0;
            if (e && std::sscanf(e, "%lf:%lf:%d", &cap_after, &cap_every, &n) < 3) n = 0;
            return e && cap_after > 0 ? n + 1 : 0;
        }();
        static uint64_t first_swap_ms;
        if (!first_swap_ms) first_swap_ms = GetTickCount64();
        if (cap_left > 0 && GetTickCount64() - first_swap_ms >= uint64_t(cap_after * 1000)) {
            cap_left--;
            cap_after += cap_every;
            gpu::g_capture = true;
            fprintf(stderr, "[D3D] timed capture\n");
        }
        if (down && !was_down) {
            gpu::g_capture = true;  // this GetAsyncKeyState takes F12's pressed bit the renderer's own check reads
            g_hud_n = 0;
            g_hud_trace.store(1);
            fprintf(stderr, "[HUD] begin\n");
        }
        was_down = down;
    }
    {   // frame pacing, every 5 s: frames, the slowest one and how many took over 25 ms (a dropped 60 Hz frame)
        static LARGE_INTEGER freq, last, t0;
        static uint32_t frames, slow;
        static double worst;
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        if (!freq.QuadPart) {
            QueryPerformanceFrequency(&freq);
            t0 = last = now;
        }
        double dt = double(now.QuadPart - last.QuadPart) * 1000.0 / double(freq.QuadPart);
        last = now;
        frames++;
        if (dt > worst) worst = dt;
        if (dt > 25.0) slow++;
        double span = double(now.QuadPart - t0.QuadPart) / double(freq.QuadPart);
        if (span >= 5.0) {
            fprintf(stderr, "[FRAME] %.1f fps, slowest %.1f ms, %u frames over 25 ms\n", frames / span, worst, slow);
            frames = slow = 0;
            worst = 0;
            t0 = now;
        }
    }
    if (g_copy_swap) {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        if (g_backend) g_backend->Present(SurfaceOf(g_buffers[show_front ? 0 : 1]), g_frame43 > 0);
    } else {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        if (g_backend) g_backend->Present(SurfaceOf(g_buffers[1]), g_frame43 > 0);
        // like the XDK, the surfaces stay put and their memory rotates: titles keep back buffer pointers
        uint32_t last = g_buffers[g_buffer_count - 1], data = R32(last + 4), lk = R32(last + 8);
        for (uint32_t i = g_buffer_count - 1; i > 0; i--) {
            W32(g_buffers[i] + 4, R32(g_buffers[i - 1] + 4));
            W32(g_buffers[i] + 8, R32(g_buffers[i - 1] + 8));
        }
        W32(g_buffers[0] + 4, data);
        W32(g_buffers[0] + 8, lk);
        g_state.rt = SurfaceOf(Dev(kDevRenderTarget));
    }
    xbox_FramebufferWindowFlipped();
    xbox_FramebufferWindowFrameStats(0);
    Pace();
    if (g_copy_swap) return Dev(kDevSwapCount);  // counted by COPY / BYPASSCOPY above
    uint32_t n = Dev(kDevSwapCount) + 1;
    SetDev(kDevSwapCount, n);
    return n;
}

// D3DDevice_Clear(count, rects, flags, color, z, stencil)
// xdk_port: XbSymbolDatabase signature match (5849; hp1's body differs, docs/bringup.md); ret 0x18
// GoF: Clear at 0x0018BD50, PoA 0x00269050's first 24 bytes with addresses masked (its tail differs)
HLE(0018BD50, 6) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    const uint8_t* rects = A(0) && A(1) ? static_cast<const uint8_t*>(HostPtr(A(1))) : nullptr;
    if (g_backend) g_backend->Clear(g_state, A(0), rects, A(2), A(3), ArgF(A(4)), A(5));
    return 0;
}

// D3DDevice_CopyRects(source, rects, count, destination, points) (SCDA)
#if 0  /* QWC: D3DDevice_CopyRects is not linked (GoF 00298780; no body or signature match) */
HLE(00298780, 5) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_backend) g_backend->Copy(SurfaceOf(A(0)), SurfaceOf(A(3)), A(2), A(1), A(4));
    return 0;
}
#endif

// D3DDevice_SetViewport(viewport)
HLE(001894E0, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t v = A(0);
    g_state.viewport = {R32(v), R32(v + 4), R32(v + 8), R32(v + 12), GF(v + 16), GF(v + 20)};
    g_state.scissor_count = 0;
    // the XDK's copy, which GetViewport and GetViewportOffsetAndScale read
    std::memcpy(HostPtr(kDevice + kDevViewport), HostPtr(v), 24);
    UpdateViewportConstants();
    return 0;
}

// D3DDevice_SetScissors(count, exclusive, rects)
HLE(00189A60, 3) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_state.scissor_count = std::min<uint32_t>(A(0), 8);
    for (uint32_t i = 0; i < g_state.scissor_count * 4; i++) g_state.scissors[i] = R32(A(2) + i * 4);
    return 0;
}

// D3DDevice_SetScreenSpaceOffset(x, y)
HLE(00189D60, 2) {
    g_state.ss_offset_x = ArgF(A(0));
    g_state.ss_offset_y = ArgF(A(1));
    W32(kDevice + kDevScreenOffset, A(0));
    W32(kDevice + kDevScreenOffset + 4, A(1));
    UpdateViewportConstants();
    return 0;
}

// render states

// D3DDevice_SetRenderState_Simple(method, value), __fastcall
HLE(001877D0, 0) {
    uint32_t method = g_ecx & 0x1FFC, value = g_edx;
    g_state.simple[method >> 2] = value;
    return 0;
}

// D3DDevice_SetRenderStateNotInline(state, value)
HLE(00187800, 2) {
    uint32_t rs = A(0), v = A(1);
    if (rs < gpu::kRsDeferredFirst) {
        uint32_t method = R32(kSimpleEncode + rs * 4) & 0x1FFC;
        g_state.simple[method >> 2] = v;
        W32(kRenderState + rs * 4, v);
    } else if (rs < gpu::kRsComplexFirst) {
        W32(kRenderState + rs * 4, v);
    } else if (rs < gpu::kRsMax) {
        SetComplex(rs, v);
    }
    return 0;
}

// D3DDevice_SetRenderState_ZBias(value). Not a plain complex state: the XDK turns it into the polygon offset simple
// states, which are what the renderer keys depth bias on (decals such as windows z-fight without it). As 5028 does:
// f = -(float)(DWORD)value; PolygonOffsetZSlopeScale (0x4D) = f / 4, PolygonOffsetZOffset (0x4E) = f, and the
// point/wireframe/solid offset enables (0x4F-0x51) = value != 0.
HLE(00187DE0, 1) {
    uint32_t v = A(0);
    float f = -float(v);  // the XDK reads the DWORD unsigned
    float slope = f * 0.25f;
    uint32_t bits_slope, bits_f, on = v != 0;
    std::memcpy(&bits_slope, &slope, 4);
    std::memcpy(&bits_f, &f, 4);
    const uint32_t states[5][2] = {{0x4D, bits_slope}, {0x4E, bits_f}, {0x4F, on}, {0x50, on}, {0x51, on}};
    for (const auto& sv : states) {
        uint32_t method = R32(kSimpleEncode + sv[0] * 4) & 0x1FFC;
        g_state.simple[method >> 2] = sv[1];
        W32(kRenderState + sv[0] * 4, sv[1]);
    }
    SetComplex(gpu::kRsZBias, v);
    return 0;
}

#define COMPLEX_STATE(addr, rs) \
    HLE(addr, 1) {              \
        SetComplex(rs, A(0));   \
        return 0;               \
    }
// D3DDevice_SetRenderState_<name>(value), at this XBE's addresses
// GoF: same body at 0x00295BE0, but the title never calls it (not a function start here): COMPLEX_STATE(00295BE0, gpu::kRsPsTextureModes)
// GoF: same body at 0x00296430, but the title never calls it (not a function start here): COMPLEX_STATE(00296430, gpu::kRsVertexBlend)
COMPLEX_STATE(00187B50, gpu::kRsFogColor)
COMPLEX_STATE(00187EC0, gpu::kRsFillMode)
COMPLEX_STATE(00187F10, gpu::kRsBackFillMode)
COMPLEX_STATE(00187F70, gpu::kRsTwoSidedLighting)
COMPLEX_STATE(00187C50, gpu::kRsNormalizeNormals)
COMPLEX_STATE(00188A20, gpu::kRsZEnable)
// by their bodies (docs/bringup.md): store D3D__RenderState[144] / [145] (0x275F90 / 0x275F94) and push NV097 0x32C
// (stencil test enable) / 0x370 (stencil op fail)
COMPLEX_STATE(00188AB0, gpu::kRsStencilEnable)
COMPLEX_STATE(00188B40, gpu::kRsStencilFail)
COMPLEX_STATE(00187C10, gpu::kRsFrontFace)
COMPLEX_STATE(00187BA0, gpu::kRsCullMode)
COMPLEX_STATE(00187C90, gpu::kRsTextureFactor)
COMPLEX_STATE(00187E60, gpu::kRsLogicOp)
COMPLEX_STATE(00187AD0, gpu::kRsEdgeAntiAlias)
COMPLEX_STATE(00188D80, gpu::kRsMultiSampleAntiAlias)
COMPLEX_STATE(00188E00, gpu::kRsMultiSampleMask)
COMPLEX_STATE(00188D50, gpu::kRsMultiSampleRenderTargetMode)
COMPLEX_STATE(00188D20, gpu::kRsMultiSampleMode)
COMPLEX_STATE(00187B10, gpu::kRsShadowFunc)
COMPLEX_STATE(00187CF0, gpu::kRsLineWidth)
// GoF: same body at 0x002972A0, but the title never calls it (not a function start here): COMPLEX_STATE(002972A0, gpu::kRsSampleAlpha)
COMPLEX_STATE(00187D60, gpu::kRsDxt1NoiseEnable)
COMPLEX_STATE(00188BB0, gpu::kRsYuvEnable)
// xdk_port: anchored match (not a unique body): suspect this binding first (docs/bringup.md)
COMPLEX_STATE(00188BE0, gpu::kRsOcclusionCullEnable)
// xdk_port: anchored match (not a unique body): suspect this binding first (docs/bringup.md)
COMPLEX_STATE(00188C50, gpu::kRsStencilCullEnable)
// xdk_port: anchored match (not a unique body): suspect this binding first (docs/bringup.md)
COMPLEX_STATE(00188CC0, gpu::kRsRopZCmpAlwaysRead)
// xdk_port: anchored match (not a unique body): suspect this binding first (docs/bringup.md)
COMPLEX_STATE(00188CE0, gpu::kRsRopZRead)
// xdk_port: anchored match (not a unique body): suspect this binding first (docs/bringup.md)
COMPLEX_STATE(00188D00, gpu::kRsDoNotCullUncompressed)

// D3DDevice_SetTextureState_TexCoordIndex(stage, value)
HLE(00188040, 2) {
    g_state.tss[A(0) & 3][gpu::kTssTexCoordIndex] = A(1);
    W32(kTextureState + ((A(0) & 3) * 32 + gpu::kTssTexCoordIndex) * 4, A(1));
    return 0;
}
// D3DDevice_SetTextureState_BumpEnv(stage, type, value)
HLE(00188150, 3) {
    if (A(1) >= gpu::kTssBumpEnvMat00 && A(1) <= gpu::kTssBumpEnvLOffset) g_state.tss[A(0) & 3][A(1)] = A(2);
    return 0;
}
// D3DDevice_SetTextureState_BorderColor(stage, value)
HLE(001881C0, 2) {
    g_state.tss[A(0) & 3][gpu::kTssBorderColor] = A(1);
    return 0;
}
// D3DDevice_SetTextureState_ColorKeyColor(stage, value)
HLE(00188200, 2) {
    g_state.tss[A(0) & 3][gpu::kTssColorKeyColor] = A(1);
    return 0;
}
// D3DDevice_SetTextureStageStateNotInline(stage, type, value)
HLE(00188240, 3) {
    uint32_t stage = A(0) & 3, type = A(1), v = A(2);
    if (type < gpu::kTssCount) {
        g_state.tss[stage][type] = v;
        W32(kTextureState + (stage * 32 + type) * 4, v);
    }
    return 0;
}

// D3DDevice_SetTransform(type, matrix): the XDK's types are view 0, projection 1, texture 2-5, world 6-9; the
// renderer keeps Direct3D 8's numbers (view 2, projection 3, texture 16, world 256). The device copy is what
// GetTransform reads.
HLE(00188EA0, 2) {
    uint32_t t = A(0);
    if (t >= 10) return 0;
    std::memcpy(HostPtr(kDevice + kDevTransforms + t * 64), HostPtr(A(1)), 64);
    uint32_t pc = t < 2 ? t + 2 : t < 6 ? t + 14 : t + 250;
    std::memcpy(g_state.transforms[pc].data(), HostPtr(A(1)), 64);
    return 0;
}

// D3DDevice_SetMaterial(material)
HLE(00188FC0, 1) {
    std::memcpy(g_state.material.data(), HostPtr(A(0)), 17 * 4);
    return 0;
}

// the XDK keeps its own light lists, the renderer gets a copy (SCDA)
// D3DDevice_SetLight(index, light)
#if 0  /* QWC: D3DDevice_SetLight is not linked (GoF 00298D20; no body or signature match) */
extern "C" void sub_00298D20_gen(void);
extern "C" void sub_00298D20(void) {
    uint32_t i = A(0), l = A(1);
    if (On() && i < 8 && l) {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        std::memcpy(g_state.lights[i].data(), HostPtr(l), 26 * 4);
    }
    sub_00298D20_gen();
}
#endif
// D3DDevice_LightEnable(index, enable)
#if 0  /* QWC: D3DDevice_LightEnable is not linked (GoF 00298FE0; no body or signature match) */
extern "C" void sub_00298FE0_gen(void);
extern "C" void sub_00298FE0(void) {
    uint32_t i = A(0), on = A(1);
    if (On() && i < 8) {
        std::lock_guard<std::recursive_mutex> lock(g_lock);
        g_state.light_enable = on ? g_state.light_enable | 1u << i : g_state.light_enable & ~(1u << i);
    }
    sub_00298FE0_gen();
}
#endif

// resources in use

// D3DDevice_SetTexture(stage, texture)
HLE(00189710, 2) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t stage = A(0) & 3, tex = A(1);
    static int traced = 0;
    if (g_trace && tex && traced < 60) {
        traced++;
        TRACE("SetTexture(%u, %08X) from %08X common %08X data %08X format %08X size %08X", stage, tex, R32(g_esp),
              R32(tex), R32(tex + 4), R32(tex + 12), R32(tex + 16));
    }
    uint32_t old = Dev(kDevTextures + stage * 4);
    AddRef(tex);
    SetDev(kDevTextures + stage * 4, tex);
    if (old) W32(old + 8, Dev(kDevFence));
    Release(old);
    g_state.textures[stage] = tex;
    W32(kDirtyFlags, R32(kDirtyFlags) | 0x4800);
    return 0;
}

// D3DDevice_SwitchTexture(method, data, format), __fastcall (method in ecx, data in edx, format on the stack).
// QWC 00188FF0 (XbSymbolDatabase D3DDevice_SwitchTexture): the XDK's fast path for changing a stage's texture
// without SetTexture, pushing TEXTURE_OFFSET/TEXTURE_FORMAT of that stage straight into the push buffer. Its body
// pushed into a buffer nobody reads (hppoa_run.log: "MakeSpace from 0018901C"), so the stage kept its old texture
// and the menu's font glyphs drew pieces of the logo. The stage now gets a resource header with that data and
// format, one per distinct pair so headers already queued for drawing stay valid; the device's own slot (and its
// reference) stays what SetTexture put there, as the XDK leaves it.
HLE(00188FF0, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t offset = g_ecx & 0x1FFC, data = g_edx, format = A(0);
    if (offset < 0x1B00 || offset >= 0x1C00) {
        LOG_FIRST(4, "d3d: SwitchTexture with method %08X", g_ecx);
        return 0;
    }
    uint32_t stage = (offset - 0x1B00) >> 6;
    uint32_t cur = g_state.textures[stage];
    uint32_t size = cur && R32(cur + 12) == format ? R32(cur + 16) : 0;
    static std::map<std::tuple<uint32_t, uint32_t, uint32_t>, uint32_t> headers;
    uint32_t& hdr = headers[{data, format, size}];
    if (!hdr) {
        hdr = mem::AllocSystem(20, 16);
        W32(hdr + 0, 0x00040001u);  // D3DCOMMON_TYPE_TEXTURE, one reference
        W32(hdr + 4, data);
        W32(hdr + 8, 0);
        W32(hdr + 12, format);
        W32(hdr + 16, size);
    }
    g_state.textures[stage] = hdr;
    return 0;
}

// D3DDevice_SetPalette(stage, palette): the device's slot at +0xF98, references as the XDK keeps them
HLE(001898C0, 2) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t stage = A(0) & 3, pal = A(1);
    uint32_t old = Dev(kDevPalettes + stage * 4);
    AddRef(pal);
    SetDev(kDevPalettes + stage * 4, pal);
    if (old) W32(old + 8, Dev(kDevFence));
    Release(old);
    g_state.palettes[stage] = pal;
    return 0;
}

// D3DDevice_SetStreamSource(stream, buffer, stride)
HLE(0018AE80, 3) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t n = A(0) & 15, vb = A(1), stride = A(2);
    uint32_t old = R32(kStreams + n * 12 + 8);
    AddRef(vb);
    W32(kStreams + n * 12, stride);
    W32(kStreams + n * 12 + 8, vb);
    Release(old);
    g_state.streams[n] = {vb, stride};
    return 0;
}

// shaders

// D3DDevice_CreateVertexShader(declaration, function, handle*, usage) (from hp2); ret 0x10. PoA's renderer init
// (sub_00030850) assembles its skinning program with XGRPH and creates it here.
// GoF: CreateVertexShader at 0x0018AB10, the same body as PoA 0x00266A90 with addresses masked
HLE(0018AB10, 4) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t decl = A(0), func = A(1), out = A(2);
    auto vs = std::make_shared<gpu::VertexShader>();
    if (decl) {
        for (uint32_t i = 0; i < 1024; i++) {
            uint32_t t = R32(decl + i * 4);
            vs->decl.push_back(t);
            if (t == 0xFFFFFFFF) break;
        }
    }
    if (func) {
        uint32_t hdr = R32(func);
        vs->program_type = hdr & 0xFFFF;
        uint32_t n = hdr >> 16;
        for (uint32_t i = 0; i < n * 4; i++) vs->program.push_back(R32(func + 4 + i * 4));
    }
    gpu::ParseDeclaration(*vs);
    uint32_t rec = mem::AllocSystem(16, 16);
    vs->handle = rec | 1;
    g_vs[vs->handle] = vs;
    W32(out, vs->handle);
    LOG_FIRST(64, "d3d: vertex shader %08X, %zu decl tokens, %zu instructions, type %X", vs->handle, vs->decl.size(),
              vs->program.size() / 4, vs->program_type);
    return 0;
}

// D3DDevice_SetVertexShader(handle)
HLE(0018B280, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t h = A(0);
    g_state.vs_handle = h;
    g_state.vs = nullptr;
    SetDev(kDevVertexShader, h);
    if (h & 1) {
        auto it = g_vs.find(h);
        if (it != g_vs.end()) {
            g_state.vs = it->second;
            // constants declared with the shader load when it is selected
            for (auto& [reg, v] : it->second->constants)
                if (reg < 192) g_state.vsc[reg] = v;
        } else {
            LOG_FIRST(8, "d3d: SetVertexShader with unknown handle %08X", h);
        }
    }
    return 0;
}

namespace {
// constants by hardware register (D3D register + 96), also into the XDK's mirror that GetVertexShaderConstant reads
void VsConstants(uint32_t reg, uint32_t src, uint32_t count) {
    // xboxrecomp debug: RECOMP_VSC_TRACE=<hw register, e.g. 109> logs each change of that constant and its caller
    static int trace = [] { const char* e = std::getenv("RECOMP_VSC_TRACE"); return e && *e ? std::atoi(e) : -1; }();
    if (trace >= 0 && uint32_t(trace) >= reg && uint32_t(trace) < reg + count) {
        static float last[4];
        const float* v = reinterpret_cast<const float*>(HostPtr(src + (trace - reg) * 16));
        if (std::memcmp(v, last, 8)) {  // x and y: the fog constant's z and w are stack garbage
            std::memcpy(last, v, 16);
            std::fprintf(stderr, "[VSC] c%d = %g %g %g %g from %08X (stack %08X %08X %08X %08X)\n", trace, v[0], v[1], v[2],
                         v[3], R32(g_esp), R32(g_esp + 4), R32(g_esp + 8), R32(g_esp + 12), R32(g_esp + 16));
        }
    }
    for (uint32_t i = 0; i < count && reg + i < 192; i++) {
        std::memcpy(g_state.vsc[reg + i].data(), HostPtr(src + i * 16), 16);
    }
}
}  // namespace

// D3DDevice_SetVertexShaderConstantNotInlineFast(register, data, dwords), __fastcall (ecx, edx); ret 4. In 5849 it
// only pushes NV097 0x1EA4 (constant load: ecx, the hardware register) and the data; no memory mirror as in 5028.
HLE(0018AD60, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    VsConstants(g_ecx, g_edx, A(0) / 4);
    return 0;
}

// Programs loaded into the NV2A's vertex program memory (136 instructions) by LoadVertexShader and run from an
// address by SelectVertexShader. GoF loads one program per material at address 0 and selects it with
// SelectVertexShaderDirect (0x0029B480): the XDK copies the title's D3DVERTEXATTRIBUTEFORMAT (16 x {stream, offset,
// format, tessellation}) into its static shader object 0x002A9248 (+0x14) and selects that object's handle.
namespace {
constexpr uint32_t kVsSlots = 136;
std::array<uint32_t, kVsSlots * 4> g_vs_mem{};
std::unordered_map<uint64_t, std::shared_ptr<gpu::VertexShader>> g_vs_selected;  // by inputs and program

uint32_t VsTypeSize(uint32_t t) {  // as gpu/texture.cpp's TypeSize
    uint32_t kind = t & 15, count = (t >> 4) & 15;
    switch (kind) {
        case 0: return 4;
        case 1: case 5: return 2 * count;
        case 2: return 4 * count;
        case 4: return count;
        case 6: return 4;
        default: return 4 * count;
    }
}
}  // namespace

// GoF's inline constant setters, __fastcall (ecx the hardware register, edx the data), no stack arguments: each
// pushes NV097 0x1EA4 and the data, the 1- and 4-register ones also copy it into the XDK's mirror at 0x00196C30
// (16 bytes per hardware register, what GetVertexShaderConstant reads). PoA never calls them.
namespace {
void VsConstantsFast(uint32_t count, bool mirror) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    VsConstants(g_ecx, g_edx, count);
    if (mirror && g_ecx + count <= 192) std::memmove(HostPtr(0x00196C30u + g_ecx * 16), HostPtr(g_edx), count * 16);
}
}  // namespace
HLE(0018AC50, 0) {  // one register, mirrored
    VsConstantsFast(1, true);
    return g_eax;
}
#if 0  /* QWC: SetVertexShaderConstant (one register) is not linked (GoF 0029B900; no body or signature match) */
HLE(0029B900, 0) {  // one register
    VsConstantsFast(1, false);
    return g_eax;
}
#endif
HLE(0018ACB0, 0) {  // four registers, mirrored
    VsConstantsFast(4, true);
    return g_eax;
}

// D3DDevice_LoadVertexShader(handle, address)
HLE(0018AF10, 2) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t h = A(0), at = A(1);
    auto it = g_vs.find(h);
    if (it == g_vs.end() || at >= kVsSlots) {
        LOG_FIRST(8, "d3d: LoadVertexShader %08X at %u: unknown handle", h, at);
        return 0;
    }
    const auto& prog = it->second->program;
    size_t n = std::min<size_t>(prog.size(), (kVsSlots - at) * 4);
    std::copy(prog.begin(), prog.begin() + n, g_vs_mem.begin() + at * 4);
    return 0;
}
// D3DDevice_SelectVertexShader(handle, address): the inputs of handle (one of ours, or a shader object in the
// title's memory with its attribute format at +0x14), the program in vertex program memory from address on
HLE(0018AF70, 2) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t h = A(0), at = A(1);
    if (!(h & 1) || at >= kVsSlots) {
        LOG_FIRST(8, "d3d: SelectVertexShader %08X at %u is not supported", h, at);
        return 0;
    }
    gpu::VertexShader in;
    auto known = g_vs.find(h);
    if (known != g_vs.end()) {
        in.inputs = known->second->inputs;
        in.stream_stride = known->second->stream_stride;
        in.constants = known->second->constants;
    } else {
        uint32_t f = (h & ~1u) + 0x14;
        for (uint32_t r = 0; r < 16; r++) {
            uint32_t stream = R32(f + r * 16), offset = R32(f + r * 16 + 4), type = R32(f + r * 16 + 8);
            if (type == 0x02 || stream >= 16) continue;  // D3DVSDT_NONE
            in.inputs[r] = {int(stream), offset, type};
            in.stream_stride[stream] = std::max(in.stream_stride[stream], offset + VsTypeSize(type));
        }
    }
    size_t end = at * 4;
    while (end < g_vs_mem.size()) {
        end += 4;
        if (g_vs_mem[end - 1] & 1) break;  // the final instruction
    }
    in.program.assign(g_vs_mem.begin() + at * 4, g_vs_mem.begin() + end);
    in.program_type = 0x2078;
    uint64_t key = 1469598103934665603ull;
    auto mix = [&](const void* p, size_t n) {
        const uint8_t* b = static_cast<const uint8_t*>(p);
        for (size_t i = 0; i < n; i++) key = (key ^ b[i]) * 1099511628211ull;
    };
    for (auto& i : in.inputs) mix(&i, sizeof i);
    mix(in.program.data(), in.program.size() * 4);
    mix(&h, 4);
    auto& vs = g_vs_selected[key];
    if (!vs) {
        vs = std::make_shared<gpu::VertexShader>(std::move(in));
        vs->handle = h;
    }
    g_state.vs_handle = h;
    g_state.vs = vs;
    for (auto& [reg, v] : vs->constants)
        if (reg < 192) g_state.vsc[reg] = v;
    SetDev(kDevVertexShader, h);
    return 0;
}
HLE(0018B030, 1) { return 0; }  // D3DDevice_SetShaderConstantMode

// D3DDevice_CreatePixelShader(definition, handle*)
/* QWC 0018B3F0 (XbSymbolDatabase D3DDevice_CreatePixelShader): copies the 0xF0-byte definition into a 0xFC block; without it
 * SetPixelShader saw only unknown handles and the menu pitch drew with no combiner setup */
HLE(0018B3F0, 2) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    auto ps = std::make_shared<gpu::PixelShader>();
    std::memcpy(ps->def, HostPtr(A(0)), sizeof(ps->def));
    // the XDK's own layout (refcount, flags, definition pointer, definition), for title code that reads the object
    uint32_t rec = mem::AllocSystem(0xFC, 16);
    W32(rec + 0, 1);
    W32(rec + 4, 1);
    W32(rec + 8, rec + 0xC);
    std::memcpy(HostPtr(rec + 0xC), ps->def, sizeof(ps->def));
    ps->handle = rec;
    g_ps[rec] = ps;
    W32(A(1), rec);
    return 0;
}

// D3DDevice_SetPixelShader(handle)
HLE(0018B440, 1) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_state.ps = nullptr;
    if (!A(0)) return 0;
    auto it = g_ps.find(A(0));
    if (it == g_ps.end()) {
        LOG_FIRST(8, "d3d: SetPixelShader with unknown handle %08X", A(0));
        return 0;
    }
    // the XDK reads the definition through the object's pointer (+8) on every call, so a title that edits it after
    // CreatePixelShader (or points it elsewhere) gets the edit; take it again when it differs from the copy
    if (uint32_t def = R32(A(0) + 8)) {
        if (std::memcmp(HostPtr(def), it->second->def, sizeof(it->second->def)) != 0) {
            LOG_FIRST(8, "d3d: pixel shader %08X definition changed since it was created (at %08X)", A(0), def);
            auto ps = std::make_shared<gpu::PixelShader>(*it->second);
            std::memcpy(ps->def, HostPtr(def), sizeof(ps->def));
            it->second = ps;
        }
    }
    g_state.ps = it->second;
    // the definition loads the combiner state like the XDK pushes it
    const uint32_t* d = it->second->def;
    auto put = [&](uint32_t method, uint32_t v) { g_state.simple[method >> 2] = v; };
    for (int i = 0; i < 8; i++) {
        put(gpu::kMPsAlphaInputs + i * 4, d[0 + i]);
        put(gpu::kMPsConstant0 + i * 4, d[10 + i]);
        put(gpu::kMPsConstant1 + i * 4, d[18 + i]);
        put(gpu::kMPsAlphaOutputs + i * 4, d[26 + i]);
        put(gpu::kMPsRgbInputs + i * 4, d[34 + i]);
        put(gpu::kMPsRgbOutputs + i * 4, d[45 + i]);
    }
    put(gpu::kMPsFinalAbcd, d[8]);
    put(gpu::kMPsFinalEfgh, d[9]);
    put(gpu::kMPsCompareMode, d[42]);
    put(gpu::kMPsFinalConstant0, d[43]);
    put(gpu::kMPsFinalConstant1, d[44]);
    put(gpu::kMPsCombinerCount, d[53]);
    put(gpu::kMPsDotMapping, d[55]);
    put(gpu::kMPsInputTexture, d[56]);
    SetComplex(gpu::kRsPsTextureModes, d[54]);
    return 0;
}

// D3DDevice_SetPixelShaderConstant(register, data, count)
/* QWC 0018B640 (XbSymbolDatabase D3DDevice_SetPixelShaderConstant); its XDK body reads the current shader from the device,
 * which holds this HLE's handle, not the XDK's object */
HLE(0018B640, 3) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t reg = A(0), src = A(1), n = A(2);
    for (uint32_t i = 0; i < n && reg + i < 16; i++) std::memcpy(g_state.psc[reg + i].data(), HostPtr(src + i * 16), 16);
    // xboxrecomp (QWC bring-up): each distinct constant a title sets, once, to see what the depth of field asks for
    {
        static std::map<std::tuple<uint32_t, uint32_t, uint32_t>, int> seen;
        for (uint32_t i = 0; i < n && reg + i < 16 && seen.size() < 96; i++) {
            const auto& v = g_state.psc[reg + i];
            uint32_t packed = gpu::PackColor(v);
            if (seen.emplace(std::make_tuple(g_state.ps ? g_state.ps->handle : 0u, reg + i, packed), 1).second)
                std::fprintf(stderr, "[D3D] SetPixelShaderConstant ps %08X c%u = %.3f %.3f %.3f %.3f from %08X\n",
                             g_state.ps ? g_state.ps->handle : 0u, reg + i, v[0], v[1], v[2], v[3], R32(g_esp));
        }
    }
    gpu::ApplyPixelConstants(g_state, reg, n);
    return 0;
}

// drawing

// xboxrecomp debug: pressing F12 also logs the next frame's small undepth-tested draws from the title's side ([HUD]
// lines): their screen rectangle, texture, and the title's return addresses found on the stack, to find what draws
// each HUD element
namespace {
void HudTrace(uint32_t prim, uint32_t count, uint32_t verts, uint32_t stride) {
    if (!g_hud_trace.load() || count > 32 || g_state.rs[gpu::kRsZEnable]) return;
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    if (verts && stride >= 8) {
        for (uint32_t v = 0; v < count; v++) {
            float xy[2];
            std::memcpy(xy, HostPtr(verts + v * stride), 8);
            x0 = std::min(x0, xy[0]), y0 = std::min(y0, xy[1]), x1 = std::max(x1, xy[0]), y1 = std::max(y1, xy[1]);
        }
    }
    fprintf(stderr, "[HUD] %04u prim %u count %u vs %08X tex %08X rect %.1f %.1f %.1f %.1f rets", g_hud_n++, prim, count,
            g_state.vs_handle, g_state.textures[0], x0, y0, x1, y1);
    int found = 0;
    for (uint32_t i = 0; i < 256 && found < 10; i++) {
        uint32_t v = R32(g_esp + 4 * i);
        if (v < 0x11005 || v >= 0x187794) continue;  // xref-free: the end of QWC's .text (0x11000 + 0x176794, XBE section table)
        if (R8(v - 5) == 0xE8 || R8(v - 2) == 0xFF || R8(v - 3) == 0xFF || R8(v - 6) == 0xFF) {
            fprintf(stderr, " %08X", v);
            found++;
        }
    }
    fprintf(stderr, "\n");
}

// the draw's vertices for HudTrace: stream 0 from start
uint32_t StreamVertices(uint32_t start) {
    const auto& st = g_state.streams[0];
    if (!st.vb || !st.stride) return 0;
    return mem::VirtualFromPhysical(R32(st.vb + 4)) + start * st.stride;
}
}  // namespace

// D3DDevice_DrawVertices(primitive, start, count)
HLE(0018A200, 3) {
    HudTrace(A(0), A(2), StreamVertices(A(1)), g_state.streams[0].stride);
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    SyncDeferred();
    g_state.caller = R32(g_esp);
    if (g_backend) g_backend->Draw(g_state, A(0), A(1), A(2), nullptr);
    return 0;
}

// D3DDevice_DrawIndexedVertices(primitive, count, indices)
HLE(0018A2A0, 3) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    SyncDeferred();
    const uint8_t* indices = A(2) ? static_cast<const uint8_t*>(HostPtr(A(2))) : nullptr;
    g_state.caller = R32(g_esp);
    if (g_backend) g_backend->Draw(g_state, A(0), 0, A(1), indices);
    return 0;
}

// DrawVerticesUP(prim, count, vertices, stride): the vertices are copied to a ring the render thread reads, stream 0
// points there through a vertex buffer header for the draw. A half of the ring is written again once the draws
// that read it are done.
namespace {
constexpr uint32_t kUpRing = 4u << 20, kUpHalf = kUpRing / 2;
uint32_t g_up_ring = 0, g_up_pos = 0, g_up_header = 0, g_up_fence[2] = {};

uint32_t UpVerticesFrom(const void* src, uint32_t bytes) {
    if (!g_up_ring) {
        g_up_ring = mem::AllocContiguous(kUpRing, 0, 0xFFFFFFFF, 0x1000);
        g_up_header = mem::AllocSystem(20);
        std::memset(HostPtr(g_up_header), 0, 20);
        W32(g_up_header, 1);
    }
    bytes = std::min(bytes, kUpHalf);
    uint32_t room = (bytes + 63) & ~63u;
    uint32_t pos = g_up_pos + room > kUpRing ? 0 : g_up_pos;
    uint32_t from = g_up_pos ? (g_up_pos - 1) / kUpHalf : 1, to = (pos + room - 1) / kUpHalf;
    if (to != from) {
        g_up_fence[from] = g_backend->Fence();
        g_backend->WaitFence(g_up_fence[to]);
    }
    std::memcpy(HostPtr(g_up_ring + pos), src, bytes);
    g_up_pos = pos + room;
    W32(g_up_header + 4, mem::PhysicalFromVirtual(g_up_ring + pos));
    return g_up_header;
}

uint32_t UpVertices(uint32_t src, uint32_t bytes) { return UpVerticesFrom(HostPtr(src), bytes); }
}  // namespace

// D3DDevice_DrawVerticesUP(primitive, count, vertices, stride)
HLE(0018A090, 4) {
    HudTrace(A(0), A(1), A(2), A(3));
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (!g_backend || !A(1) || !A(3)) return 0;
    SyncDeferred();
    auto stream = g_state.streams[0];
    g_state.streams[0] = {UpVertices(A(2), A(1) * A(3)), A(3)};
    g_state.caller = R32(g_esp);
    g_backend->Draw(g_state, A(0), 0, A(1), nullptr);
    g_state.streams[0] = stream;
    return 0;
}

// D3DDevice_DrawIndexedVerticesUP(primitive, count, indices, vertices, stride) (from hp2): the vertices up to the
// largest index go through the same ring
#if 0  /* GoF: PoA 00269640 has no counterpart found in GoF yet */
HLE(00269640, 5) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t count = A(1), stride = A(4);
    if (!g_backend || !count || !stride || !A(2)) return 0;
    SyncDeferred();
    const uint16_t* idx = static_cast<const uint16_t*>(HostPtr(A(2)));
    uint32_t top = 0;
    for (uint32_t i = 0; i < count; i++) top = std::max<uint32_t>(top, idx[i]);
    auto stream = g_state.streams[0];
    g_state.streams[0] = {UpVertices(A(3), (top + 1) * stride), stride};
    g_state.caller = R32(g_esp);
    g_backend->Draw(g_state, A(0), 0, count, reinterpret_cast<const uint8_t*>(idx));
    g_state.streams[0] = stream;
    return 0;
}
#endif

// immediate mode (gpu/immediate.h): Begin opens a list, SetVertexData* set registers and D3DVSDE_VERTEX emits a
// vertex, End draws the list as one UP draw in the current FVF / declaration layout (the primitive passes through:
// the assembler takes Xbox primitive types, quads included)
namespace {
gpu::Immediate g_imm;
uint32_t g_imm_caller = 0;
}  // namespace

HLE(0018A540, 1) {  // D3DDevice_Begin(primitive)
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_imm.Begin(A(0));
    g_imm_caller = R32(g_esp);
    return 0;
}
HLE(0018A500, 3) {  // D3DDevice_SetVertexData2f(register, a, b)
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_imm.Set(A(0), ArgF(A(1)), ArgF(A(2)), 0.0f, 1.0f);
    return 0;
}
#if 0  /* GoF: PoA 00269AC0 has no counterpart found in GoF yet */
HLE(00269AC0, 5) {  // D3DDevice_SetVertexData4f(register, a, b, c, d)
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_imm.Set(A(0), ArgF(A(1)), ArgF(A(2)), ArgF(A(3)), ArgF(A(4)));
    return 0;
}
#endif
HLE(0018A580, 0) {  // D3DDevice_End
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_imm.Overflowed()) LOG_FIRST(4, "d3d: immediate mode list over %u vertices (from %08X)",
                                      unsigned(gpu::Immediate::kMaxVertices), g_imm_caller);
    if (g_backend && g_imm.Open() && g_imm.Count()) {
        gpu::VertexShader fvf;
        const gpu::VertexShader* layout = &fvf;
        if (g_state.vs_handle & 1)
            layout = g_state.vs.get();
        else
            gpu::FvfInputs(g_state.vs_handle, fvf);
        std::vector<uint8_t> packed;
        uint32_t bad = 0;
        if (!layout || !layout->stream_stride[0]) {
            LOG_FIRST(4, "d3d: immediate mode without a stream-0 layout (from %08X)", g_imm_caller);
        } else if (!g_imm.Pack(*layout, packed, &bad)) {
            LOG_FIRST(4, "d3d: immediate mode can't write vertex type %02X (from %08X)", bad, g_imm_caller);
        } else {
            LOG_FIRST(8, "d3d: immediate mode prim %u, %u vertices, stride %u (from %08X)", g_imm.Prim(),
                      unsigned(g_imm.Count()), layout->stream_stride[0], g_imm_caller);
            SyncDeferred();
            auto stream = g_state.streams[0];
            g_state.streams[0] = {UpVerticesFrom(packed.data(), uint32_t(packed.size())), layout->stream_stride[0]};
            g_state.caller = g_imm_caller;
            g_backend->Draw(g_state, g_imm.Prim(), 0, uint32_t(g_imm.Count()), nullptr);
            g_state.streams[0] = stream;
        }
    }
    g_imm.End();
    return 0;
}
