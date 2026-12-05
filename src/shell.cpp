// HP Collection shell: one window for the four Harry Potter recomps. It draws a menu in the style of the early
// 2000s console menus and starts the chosen game with RECOMP_EMBED_HWND set to this window, so the game's renderer
// opens as a child filling it (src/video/fb_present.c of each port). When the game's process ends, the menu
// comes back. Nothing from the games is in here: every shape is drawn, the text uses Windows' own fonts.
//
// collection.exe [--windowed] [--shot out.png [selected]]
// collection.ini beside the exe: [game1]..[game4] with title, subtitle and exe (relative to the ini or absolute).

#ifndef UNICODE
#define UNICODE
#endif
#include <windows.h>
#include <d2d1.h>
#include <d2d1helper.h>
#include <dwrite_1.h>
#include <wincodec.h>
#include <xinput.h>
#include <mmsystem.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace {

constexpr float kW = 1920.0f, kH = 1080.0f;  // design size, scaled to the window
constexpr float kPi = 3.14159265f;

struct Game {
    std::wstring numeral, title, subtitle, exe;
    bool found = false;
};

template <class T> void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

// ---------------------------------------------------------------------------------------------------------------
// configuration

std::wstring ExeDir() {
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    std::wstring s(p);
    return s.substr(0, s.find_last_of(L"\\/") + 1);
}

std::wstring Absolute(const std::wstring& base, const std::wstring& path) {
    if (path.size() > 1 && (path[1] == L':' || (path[0] == L'\\' && path[1] == L'\\'))) return path;
    wchar_t full[MAX_PATH];
    GetFullPathNameW((base + path).c_str(), MAX_PATH, full, nullptr);
    return full;
}

std::vector<Game> LoadGames() {
    const std::wstring dir = ExeDir(), ini = dir + L"collection.ini";
    struct Def { const wchar_t *num, *title, *sub, *exe; };
    static const Def defs[4] = {
        {L"I", L"La Piedra Filosofal", L"Primer curso", L"games\\hp1\\hpps.exe"},
        {L"II", L"La Cámara Secreta", L"Segundo curso", L"games\\hp2\\hpcos.exe"},
        {L"III", L"El Prisionero de Azkaban", L"Tercer curso", L"games\\hp3\\hppoa.exe"},
        {L"IV", L"El Cáliz de Fuego", L"Cuarto curso", L"games\\gof\\hppoa.exe"},
    };
    const bool fresh = GetFileAttributesW(ini.c_str()) == INVALID_FILE_ATTRIBUTES;
    std::vector<Game> games;
    for (int i = 0; i < 4; i++) {
        wchar_t sec[16], buf[MAX_PATH];
        swprintf(sec, 16, L"game%d", i + 1);
        if (fresh) {
            WritePrivateProfileStringW(sec, L"title", defs[i].title, ini.c_str());
            WritePrivateProfileStringW(sec, L"subtitle", defs[i].sub, ini.c_str());
            WritePrivateProfileStringW(sec, L"exe", defs[i].exe, ini.c_str());
        }
        Game g;
        g.numeral = defs[i].num;
        GetPrivateProfileStringW(sec, L"title", defs[i].title, buf, MAX_PATH, ini.c_str()), g.title = buf;
        GetPrivateProfileStringW(sec, L"subtitle", defs[i].sub, buf, MAX_PATH, ini.c_str()), g.subtitle = buf;
        GetPrivateProfileStringW(sec, L"exe", defs[i].exe, buf, MAX_PATH, ini.c_str()), g.exe = Absolute(dir, buf);
        g.found = GetFileAttributesW(g.exe.c_str()) != INVALID_FILE_ATTRIBUTES;
        games.push_back(g);
    }
    return games;
}

// ---------------------------------------------------------------------------------------------------------------
// sounds: made here, in the manner of the era's menu blips and chimes

std::vector<uint8_t> MakeWav(float seconds, float (*fn)(float t)) {
    const int rate = 22050, n = int(seconds * rate);
    std::vector<uint8_t> w(44 + n * 2);
    auto put32 = [&](int at, uint32_t v) { memcpy(&w[at], &v, 4); };
    auto put16 = [&](int at, uint16_t v) { memcpy(&w[at], &v, 2); };
    memcpy(&w[0], "RIFF", 4), put32(4, 36 + n * 2), memcpy(&w[8], "WAVEfmt ", 8);
    put32(16, 16), put16(20, 1), put16(22, 1), put32(24, rate), put32(28, rate * 2), put16(32, 2), put16(34, 16);
    memcpy(&w[36], "data", 4), put32(40, n * 2);
    for (int i = 0; i < n; i++) {
        float s = fn(float(i) / rate);
        s = s < -1 ? -1 : s > 1 ? 1 : s;
        put16(44 + i * 2, uint16_t(int16_t(s * 30000)));
    }
    return w;
}

float Bell(float t, float f) {
    return (std::sin(2 * kPi * f * t) * 0.6f + std::sin(2 * kPi * f * 2.76f * t) * 0.25f +
            std::sin(2 * kPi * f * 5.4f * t) * 0.1f) * std::exp(-t * 7.0f);
}
float MoveSound(float t) { return Bell(t, 1760.0f) * 0.45f * std::min(1.0f, t * 400.0f); }
float SelectSound(float t) {
    float s = Bell(t, 1046.5f);
    if (t > 0.07f) s += Bell(t - 0.07f, 1318.5f);
    if (t > 0.14f) s += Bell(t - 0.14f, 1568.0f);
    if (t > 0.21f) s += Bell(t - 0.21f, 2093.0f) * 0.8f;
    return s * 0.3f;
}
float BackSound(float t) { return Bell(t, 880.0f) * 0.4f + (t > 0.06f ? Bell(t - 0.06f, 659.3f) * 0.4f : 0.0f); }

std::vector<uint8_t> g_snd_move, g_snd_select, g_snd_back;
void Play(const std::vector<uint8_t>& w) { PlaySoundW((LPCWSTR)w.data(), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT); }

// ---------------------------------------------------------------------------------------------------------------
// drawing

ID2D1Factory* g_d2d;
IDWriteFactory* g_dw;
IWICImagingFactory* g_wic;

struct Mote { float x, y, speed, phase, size, sway; };

struct Res {
    ID2D1SolidColorBrush* solid = nullptr;
    ID2D1SolidColorBrush* ink = nullptr;       // text fills (solid is busy with shadows)
    ID2D1LinearGradientBrush* gold = nullptr;     // title fill, vertical
    ID2D1RadialGradientBrush* sky = nullptr;
    ID2D1RadialGradientBrush* glow = nullptr;     // soft dot, scaled per use
    ID2D1RadialGradientBrush* moon = nullptr;
    ID2D1LinearGradientBrush* bar = nullptr;      // selection band, horizontal
    IDWriteTextFormat *head = nullptr, *title = nullptr, *row = nullptr, *sub = nullptr, *num = nullptr,
                      *hint = nullptr, *btn = nullptr, *small = nullptr;
    ID2D1PathGeometry* castle = nullptr;
    std::vector<D2D1_RECT_F> windows;            // lit castle windows

    void Release() {
        SafeRelease(solid), SafeRelease(ink), SafeRelease(gold), SafeRelease(sky), SafeRelease(glow), SafeRelease(moon), SafeRelease(bar);
        SafeRelease(head), SafeRelease(title), SafeRelease(row), SafeRelease(sub), SafeRelease(num);
        SafeRelease(hint), SafeRelease(btn), SafeRelease(small), SafeRelease(castle);
    }
};

IDWriteTextFormat* Font(float size, DWRITE_FONT_WEIGHT w, DWRITE_FONT_STYLE st, DWRITE_TEXT_ALIGNMENT al) {
    IDWriteTextFormat* f = nullptr;
    g_dw->CreateTextFormat(L"Palatino Linotype", nullptr, w, st, DWRITE_FONT_STRETCH_NORMAL, size, L"es-es", &f);
    if (f) f->SetTextAlignment(al), f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    return f;
}

D2D1_COLOR_F Rgb(uint32_t c, float a = 1.0f) {
    return D2D1::ColorF(((c >> 16) & 255) / 255.0f, ((c >> 8) & 255) / 255.0f, (c & 255) / 255.0f, a);
}

ID2D1GradientStopCollection* Stops(ID2D1RenderTarget* rt, std::initializer_list<D2D1_GRADIENT_STOP> s) {
    ID2D1GradientStopCollection* c = nullptr;
    rt->CreateGradientStopCollection(s.begin(), UINT32(s.size()), &c);
    return c;
}

// a castle on a hill against the sky: towers with pointed roofs, generic, drawn from numbers
void MakeCastle(Res& r) {
    g_d2d->CreatePathGeometry(&r.castle);
    ID2D1GeometrySink* s = nullptr;
    r.castle->Open(&s);
    s->SetFillMode(D2D1_FILL_MODE_WINDING);
    // the hill
    s->BeginFigure(D2D1::Point2F(0, kH), D2D1_FIGURE_BEGIN_FILLED);
    s->AddLine(D2D1::Point2F(0, 930));
    s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(420, 860), D2D1::Point2F(900, 880), D2D1::Point2F(1240, 900)));
    s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(1560, 915), D2D1::Point2F(1760, 950), D2D1::Point2F(kW, 940)));
    s->AddLine(D2D1::Point2F(kW, kH));
    s->EndFigure(D2D1_FIGURE_END_CLOSED);
    struct Tower { float x, w, top, roof; };
    static const Tower t[] = {
        {1180, 46, 700, 90}, {1236, 70, 640, 130}, {1318, 40, 735, 70}, {1372, 88, 600, 150}, {1470, 52, 690, 100},
        {1534, 36, 760, 60}, {1585, 64, 670, 120}, {1660, 44, 740, 80}, {1715, 30, 790, 55},
        {300, 40, 800, 70}, {350, 58, 760, 105}, {420, 34, 820, 60},
    };
    for (const Tower& q : t) {
        s->BeginFigure(D2D1::Point2F(q.x, 920), D2D1_FIGURE_BEGIN_FILLED);
        s->AddLine(D2D1::Point2F(q.x, q.top));
        s->AddLine(D2D1::Point2F(q.x - 6, q.top));
        s->AddLine(D2D1::Point2F(q.x + q.w / 2, q.top - q.roof));
        s->AddLine(D2D1::Point2F(q.x + q.w + 6, q.top));
        s->AddLine(D2D1::Point2F(q.x + q.w, q.top));
        s->AddLine(D2D1::Point2F(q.x + q.w, 920));
        s->EndFigure(D2D1_FIGURE_END_CLOSED);
        for (float y = q.top + 24; y < 880; y += 46)
            if ((int(q.x + y) / 7) % 3 != 0) r.windows.push_back(D2D1::RectF(q.x + q.w / 2 - 4, y, q.x + q.w / 2 + 4, y + 13));
    }
    // the walls between the towers
    s->BeginFigure(D2D1::Point2F(1170, 920), D2D1_FIGURE_BEGIN_FILLED);
    for (float x = 1170; x < 1760; x += 22) {
        s->AddLine(D2D1::Point2F(x, 790)), s->AddLine(D2D1::Point2F(x + 11, 790));
        s->AddLine(D2D1::Point2F(x + 11, 800)), s->AddLine(D2D1::Point2F(x + 22, 800));
    }
    s->AddLine(D2D1::Point2F(1760, 920));
    s->EndFigure(D2D1_FIGURE_END_CLOSED);
    s->Close();
    s->Release();
}

void MakeRes(ID2D1RenderTarget* rt, Res& r) {
    rt->CreateSolidColorBrush(Rgb(0xffffff), &r.solid);
    rt->CreateSolidColorBrush(Rgb(0xffffff), &r.ink);
    ID2D1GradientStopCollection* c;
    c = Stops(rt, {{0.0f, Rgb(0xfff6d0)}, {0.45f, Rgb(0xf0c869)}, {0.55f, Rgb(0xc8902f)}, {1.0f, Rgb(0x8a5a1c)}});
    rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(0, 1)), c, &r.gold);
    c->Release();
    c = Stops(rt, {{0.0f, Rgb(0x26314f)}, {0.55f, Rgb(0x111829)}, {1.0f, Rgb(0x040509)}});
    rt->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(D2D1::Point2F(1500, 260), D2D1::Point2F(0, 0), 1500, 1100), c, &r.sky);
    c->Release();
    c = Stops(rt, {{0.0f, Rgb(0xffe9a8, 1.0f)}, {0.35f, Rgb(0xf2c45a, 0.55f)}, {1.0f, Rgb(0xf2c45a, 0.0f)}});
    rt->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(0, 0), 1, 1), c, &r.glow);
    c->Release();
    c = Stops(rt, {{0.0f, Rgb(0xfdf8e4, 1.0f)}, {0.22f, Rgb(0xe9e3c8, 1.0f)}, {0.25f, Rgb(0xb8c4e0, 0.35f)}, {1.0f, Rgb(0x8fa0c8, 0.0f)}});
    rt->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(D2D1::Point2F(1560, 190), D2D1::Point2F(0, 0), 260, 260), c, &r.moon);
    c->Release();
    c = Stops(rt, {{0.0f, Rgb(0xd9a441, 0.0f)}, {0.25f, Rgb(0xd9a441, 0.28f)}, {0.75f, Rgb(0xd9a441, 0.28f)}, {1.0f, Rgb(0xd9a441, 0.0f)}});
    rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(1, 0)), c, &r.bar);
    c->Release();
    r.head = Font(30, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER);
    r.title = Font(118, DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER);
    r.row = Font(44, DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);
    r.sub = Font(24, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_ITALIC, DWRITE_TEXT_ALIGNMENT_LEADING);
    r.num = Font(34, DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER);
    r.hint = Font(28, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);
    r.btn = Font(24, DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER);
    r.small = Font(22, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_ITALIC, DWRITE_TEXT_ALIGNMENT_CENTER);
    MakeCastle(r);
}

struct State {
    std::vector<Game> games;
    int sel = 0;
    float cursor = 0;        // drawn selection, eases toward sel
    float fade = 1.0f;       // black over everything, 1 = black
    float t = 0;
    std::vector<Mote> motes;
    std::wstring status;     // a line under the panel
};

void Glow(ID2D1RenderTarget* rt, Res& r, float x, float y, float radius, float alpha) {
    r.glow->SetCenter(D2D1::Point2F(x, y));
    r.glow->SetRadiusX(radius), r.glow->SetRadiusY(radius);
    r.glow->SetOpacity(alpha);
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), radius, radius), r.glow);
}

// text with the period's look: a dark drop shadow, a soft warm halo and a fill
void FancyText(ID2D1RenderTarget* rt, Res& r, const std::wstring& s, IDWriteTextFormat* f, D2D1_RECT_F box,
               ID2D1Brush* fill, float halo, float shadow = 4.0f) {
    if (!f) return;
    r.solid->SetColor(Rgb(0x000000, 0.75f));
    rt->DrawText(s.c_str(), UINT32(s.size()), f, D2D1::RectF(box.left + shadow, box.top + shadow, box.right + shadow, box.bottom + shadow), r.solid);
    if (halo > 0) {
        r.solid->SetColor(Rgb(0xf0b850, 0.10f * halo));
        for (int i = 0; i < 12; i++) {
            float a = i * kPi / 6, d = 3.5f;
            rt->DrawText(s.c_str(), UINT32(s.size()), f,
                         D2D1::RectF(box.left + std::cos(a) * d, box.top + std::sin(a) * d, box.right + std::cos(a) * d, box.bottom + std::sin(a) * d), r.solid);
        }
    }
    rt->DrawText(s.c_str(), UINT32(s.size()), f, box, fill);
}

void Spaced(ID2D1RenderTarget* rt, IDWriteTextFormat* f, const std::wstring& s, D2D1_RECT_F box, ID2D1Brush* b, float spacing) {
    IDWriteTextLayout* l = nullptr;
    g_dw->CreateTextLayout(s.c_str(), UINT32(s.size()), f, box.right - box.left, box.bottom - box.top, &l);
    if (!l) return;
    IDWriteTextLayout1* l1 = nullptr;
    if (SUCCEEDED(l->QueryInterface(__uuidof(IDWriteTextLayout1), (void**)&l1)) && l1) {
        l1->SetCharacterSpacing(spacing / 2, spacing / 2, 0, DWRITE_TEXT_RANGE{0, UINT32(s.size())});
        l1->Release();
    }
    rt->DrawTextLayout(D2D1::Point2F(box.left, box.top), l, b);
    l->Release();
}

void Frame(ID2D1RenderTarget* rt, Res& r, float x0, float y0, float x1, float y1) {
    // a dark glass panel in a double gold frame with studs at the corners
    r.solid->SetColor(Rgb(0x05070d, 0.74f));
    rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x0, y0, x1, y1), 14, 14), r.solid);
    r.solid->SetColor(Rgb(0xd9a441));
    rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x0, y0, x1, y1), 14, 14), r.solid, 3.0f);
    r.gold->SetStartPoint(D2D1::Point2F(0, y0 - 14)), r.gold->SetEndPoint(D2D1::Point2F(0, y0 + 14));
    r.solid->SetColor(Rgb(0xc8902f, 0.6f));
    rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x0 + 9, y0 + 9, x1 - 9, y1 - 9), 9, 9), r.solid, 1.2f);
    const D2D1_POINT_2F corners[4] = {{x0, y0}, {x1, y0}, {x0, y1}, {x1, y1}};
    for (const auto& c : corners) {
        D2D1_MATRIX_3X2_F m;
        rt->GetTransform(&m);
        rt->SetTransform(D2D1::Matrix3x2F::Rotation(45, c) * m);
        r.solid->SetColor(Rgb(0x1a1206));
        rt->FillRectangle(D2D1::RectF(c.x - 13, c.y - 13, c.x + 13, c.y + 13), r.solid);
        rt->FillRectangle(D2D1::RectF(c.x - 11, c.y - 11, c.x + 11, c.y + 11), r.gold);
        r.solid->SetColor(Rgb(0x5a3a10));
        rt->FillRectangle(D2D1::RectF(c.x - 5, c.y - 5, c.x + 5, c.y + 5), r.solid);
        rt->SetTransform(m);
    }
    // a flourish centred on the top edge
    float cx = (x0 + x1) / 2;
    r.solid->SetColor(Rgb(0x05070d));
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, y0), 22, 12), r.solid);
    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, y0), 22, 12), r.gold, 2.0f);
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, y0), 6, 6), r.gold);
}

void Button(ID2D1RenderTarget* rt, Res& r, float x, float y, uint32_t color, const wchar_t* letter) {
    // the console's coloured face buttons, glossy as they were drawn then
    r.solid->SetColor(Rgb(0x000000, 0.6f));
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x + 2, y + 3), 21, 21), r.solid);
    r.solid->SetColor(Rgb(color));
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), 21, 21), r.solid);
    r.solid->SetColor(Rgb(0xffffff, 0.35f));
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y - 8), 14, 8), r.solid);
    r.solid->SetColor(Rgb(0x000000, 0.5f));
    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), 21, 21), r.solid, 1.5f);
    r.solid->SetColor(Rgb(0xffffff));
    rt->DrawText(letter, 1, r.btn, D2D1::RectF(x - 21, y - 22, x + 21, y + 20), r.solid);
}

void Draw(ID2D1RenderTarget* rt, Res& r, State& st, bool running) {
    const D2D1_SIZE_F size = rt->GetSize();
    const float sc = std::min(size.width / kW, size.height / kH);
    const float ox = (size.width - kW * sc) / 2, oy = (size.height - kH * sc) / 2;
    rt->SetTransform(D2D1::Matrix3x2F::Identity());
    rt->Clear(Rgb(0x000000));
    if (running) {  // the game opens over this; until it does, a quiet line
        rt->SetTransform(D2D1::Matrix3x2F::Scale(sc, sc) * D2D1::Matrix3x2F::Translation(ox, oy));
        r.solid->SetColor(Rgb(0xc8a35a, 0.5f + 0.3f * std::sin(st.t * 3)));
        rt->DrawText(L"Cargando…", 9, r.small, D2D1::RectF(0, kH - 140, kW, kH - 100), r.solid);
        return;
    }
    rt->SetTransform(D2D1::Matrix3x2F::Scale(sc, sc) * D2D1::Matrix3x2F::Translation(ox, oy));
    const float t = st.t;

    // night sky, stars, the moon
    rt->FillRectangle(D2D1::RectF(-ox / sc, -oy / sc, kW + ox / sc, kH + oy / sc), r.sky);
    for (int i = 0; i < 140; i++) {
        float x = std::fmod(i * 733.7f, kW), y = std::fmod(i * 419.3f, 760.0f);
        float tw = 0.35f + 0.35f * std::sin(t * (0.6f + (i % 7) * 0.23f) + i);
        r.solid->SetColor(Rgb(0xdfe6ff, tw * (i % 3 == 0 ? 0.9f : 0.5f)));
        float s = i % 11 == 0 ? 1.8f : 1.0f;
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), s, s), r.solid);
    }
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(1560, 190), 260, 260), r.moon);

    // drifting clouds of mist across the moon
    for (int i = 0; i < 3; i++) {
        float x = std::fmod(t * (14 + i * 6) + i * 700, kW + 900) - 450, y = 160 + i * 70;
        r.solid->SetColor(Rgb(0x1b2238, 0.55f));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), 260, 26), r.solid);
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x + 140, y - 16), 170, 22), r.solid);
    }

    // the castle and its lit windows
    r.solid->SetColor(Rgb(0x06080f));
    rt->FillGeometry(r.castle, r.solid);
    for (size_t i = 0; i < r.windows.size(); i++) {
        float flick = 0.65f + 0.35f * std::sin(t * (2.0f + (i % 5)) + i * 1.7f);
        r.solid->SetColor(Rgb(0xffc65a, 0.85f * flick));
        rt->FillRectangle(r.windows[i], r.solid);
        Glow(rt, r, (r.windows[i].left + r.windows[i].right) / 2, (r.windows[i].top + r.windows[i].bottom) / 2, 16, 0.25f * flick);
    }

    // gold motes rising
    for (Mote& m : st.motes) {
        float y = std::fmod(m.y - t * m.speed + 4000.0f, kH + 60) - 30;
        float x = m.x + std::sin(t * m.sway + m.phase) * 24;
        float a = 0.25f + 0.55f * (0.5f + 0.5f * std::sin(t * 2.3f + m.phase));
        Glow(rt, r, x, y, m.size * 5, a * 0.5f);
        r.solid->SetColor(Rgb(0xfff2c0, a));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), m.size * 0.6f, m.size * 0.6f), r.solid);
    }

    // header
    r.solid->SetColor(Rgb(0xd8bf86, 0.9f));
    Spaced(rt, r.head, L"LA COLECCIÓN", D2D1::RectF(0, 70, kW, 112), r.solid, 14.0f);
    r.gold->SetStartPoint(D2D1::Point2F(0, 120)), r.gold->SetEndPoint(D2D1::Point2F(0, 245));
    FancyText(rt, r, L"Harry Potter", r.title, D2D1::RectF(0, 112, kW, 252), r.gold, 1.0f + 0.25f * std::sin(t * 1.5f), 6.0f);
    // a thin rule with a diamond, under the title
    r.solid->SetColor(Rgb(0xc8902f, 0.8f));
    rt->DrawLine(D2D1::Point2F(700, 270), D2D1::Point2F(935, 270), r.solid, 1.5f);
    rt->DrawLine(D2D1::Point2F(985, 270), D2D1::Point2F(1220, 270), r.solid, 1.5f);
    {
        D2D1_MATRIX_3X2_F m;
        rt->GetTransform(&m);
        rt->SetTransform(D2D1::Matrix3x2F::Rotation(45, D2D1::Point2F(960, 270)) * m);
        rt->FillRectangle(D2D1::RectF(952, 262, 968, 278), r.gold);
        rt->SetTransform(m);
    }

    // the panel and its four volumes
    const float px0 = 520, px1 = 1400, py0 = 320, rowh = 132, py1 = py0 + 40 + rowh * 4 + 20;
    Frame(rt, r, px0, py0, px1, py1);
    const float cy = py0 + 40 + rowh * st.cursor;
    rt->FillRectangle(D2D1::RectF(px0 + 20, cy + 6, px1 - 20, cy + rowh - 6), (r.bar->SetStartPoint(D2D1::Point2F(px0 + 20, 0)),
                      r.bar->SetEndPoint(D2D1::Point2F(px1 - 20, 0)), r.bar));
    r.solid->SetColor(Rgb(0xf0c869, 0.55f));
    rt->DrawLine(D2D1::Point2F(px0 + 60, cy + 6), D2D1::Point2F(px1 - 60, cy + 6), r.solid, 1.0f);
    rt->DrawLine(D2D1::Point2F(px0 + 60, cy + rowh - 6), D2D1::Point2F(px1 - 60, cy + rowh - 6), r.solid, 1.0f);

    for (int i = 0; i < int(st.games.size()); i++) {
        const Game& g = st.games[i];
        const bool on = i == st.sel;
        const float y = py0 + 40 + rowh * i, mx = px0 + 110, my = y + rowh / 2;
        const float pulse = on ? 0.5f + 0.5f * std::sin(t * 4) : 0;
        // the medallion with the volume's numeral
        if (on) Glow(rt, r, mx, my, 70 + pulse * 10, 0.45f);
        r.solid->SetColor(Rgb(0x0b0d16));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(mx, my), 44, 44), r.solid);
        r.gold->SetStartPoint(D2D1::Point2F(0, my - 44)), r.gold->SetEndPoint(D2D1::Point2F(0, my + 44));
        if (g.found) {
            rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(mx, my), 44, 44), r.gold, on ? 4.0f : 2.5f);
            r.solid->SetColor(Rgb(0xc8902f, 0.7f));
            rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(mx, my), 37, 37), r.solid, 1.0f);
        } else {
            r.solid->SetColor(Rgb(0x55565c));
            rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(mx, my), 44, 44), r.solid, 2.5f);
        }
        r.gold->SetStartPoint(D2D1::Point2F(0, my - 20)), r.gold->SetEndPoint(D2D1::Point2F(0, my + 20));
        if (g.found) {
            rt->DrawText(g.numeral.c_str(), UINT32(g.numeral.size()), r.num, D2D1::RectF(mx - 44, my - 24, mx + 44, my + 20), r.gold);
        } else {
            r.solid->SetColor(Rgb(0x6a6b70));
            rt->DrawText(g.numeral.c_str(), UINT32(g.numeral.size()), r.num, D2D1::RectF(mx - 44, my - 24, mx + 44, my + 20), r.solid);
        }
        // its title and line
        const D2D1_RECT_F tb = D2D1::RectF(mx + 80, my - 46, px1 - 40, my + 8);
        if (!g.found) {
            r.ink->SetColor(Rgb(0x707178));
            FancyText(rt, r, g.title, r.row, tb, r.ink, 0, 3);
            r.solid->SetColor(Rgb(0x8a6a5a));
            rt->DrawText(L"Disco no encontrado", 19, r.sub, D2D1::RectF(mx + 82, my + 8, px1 - 40, my + 42), r.solid);
        } else if (on) {
            r.gold->SetStartPoint(D2D1::Point2F(0, my - 40)), r.gold->SetEndPoint(D2D1::Point2F(0, my + 4));
            FancyText(rt, r, g.title, r.row, tb, r.gold, 0.8f + pulse * 0.6f, 3);
            r.solid->SetColor(Rgb(0xe8d8b0));
            rt->DrawText(g.subtitle.c_str(), UINT32(g.subtitle.size()), r.sub, D2D1::RectF(mx + 82, my + 8, px1 - 40, my + 42), r.solid);
        } else {
            r.ink->SetColor(Rgb(0xb9a782));
            FancyText(rt, r, g.title, r.row, tb, r.ink, 0, 3);
            r.solid->SetColor(Rgb(0x8c7f66));
            rt->DrawText(g.subtitle.c_str(), UINT32(g.subtitle.size()), r.sub, D2D1::RectF(mx + 82, my + 8, px1 - 40, my + 42), r.solid);
        }
        // a few sparks circling the chosen medallion
        if (on) {
            for (int k = 0; k < 5; k++) {
                float a = t * 1.6f + k * 2 * kPi / 5, rr = 56 + 4 * std::sin(t * 3 + k);
                float sx = mx + std::cos(a) * rr, sy = my + std::sin(a) * rr * 0.92f;
                Glow(rt, r, sx, sy, 9, 0.8f);
                r.solid->SetColor(Rgb(0xfffbe8));
                rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(sx, sy), 1.8f, 1.8f), r.solid);
            }
        }
    }

    // button hints, the way the console's own screens showed them
    const float hy = py1 + 70;
    Button(rt, r, 760, hy, 0x3fa234, L"A");
    r.solid->SetColor(Rgb(0xe8d8b0));
    rt->DrawText(L"Jugar", 5, r.hint, D2D1::RectF(792, hy - 22, 960, hy + 20), r.solid);
    Button(rt, r, 1010, hy, 0xc8302a, L"B");
    rt->DrawText(L"Salir", 5, r.hint, D2D1::RectF(1042, hy - 22, 1200, hy + 20), r.solid);
    if (!st.status.empty()) {
        r.solid->SetColor(Rgb(0xd0a070, 0.9f));
        rt->DrawText(st.status.c_str(), UINT32(st.status.size()), r.small, D2D1::RectF(0, hy + 40, kW, hy + 80), r.solid);
    }

    // vignette
    {
        ID2D1GradientStopCollection* c = Stops(rt, {{0.0f, Rgb(0, 0.0f)}, {0.7f, Rgb(0, 0.0f)}, {1.0f, Rgb(0, 0.65f)}});
        ID2D1RadialGradientBrush* v = nullptr;
        rt->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(D2D1::Point2F(kW / 2, kH / 2), D2D1::Point2F(0, 0), kW * 0.62f, kH * 0.75f), c, &v);
        if (v) rt->FillRectangle(D2D1::RectF(-ox / sc, -oy / sc, kW + ox / sc, kH + oy / sc), v), v->Release();
        c->Release();
    }
    if (st.fade > 0.001f) {
        rt->SetTransform(D2D1::Matrix3x2F::Identity());
        r.solid->SetColor(Rgb(0, st.fade));
        rt->FillRectangle(D2D1::RectF(0, 0, size.width, size.height), r.solid);
    }
}

void InitMotes(State& st) {
    for (int i = 0; i < 70; i++) {
        Mote m;
        m.x = std::fmod(i * 271.3f + 50, kW);
        m.y = std::fmod(i * 157.9f, kH);
        m.speed = 12 + (i % 9) * 5;
        m.phase = i * 0.7f;
        m.size = 1.5f + (i % 4) * 0.8f;
        m.sway = 0.3f + (i % 5) * 0.12f;
        st.motes.push_back(m);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// screenshot of the menu without a window (--shot): for previews

int Shot(const wchar_t* path, int sel) {
    IWICBitmap* bmp = nullptr;
    g_wic->CreateBitmap(1920, 1080, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bmp);
    ID2D1RenderTarget* rt = nullptr;
    g_d2d->CreateWicBitmapRenderTarget(bmp, D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)), &rt);
    if (!rt) return 1;
    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    Res r;
    MakeRes(rt, r);
    State st;
    st.games = LoadGames();
    st.sel = sel, st.cursor = float(sel), st.fade = 0, st.t = 2.6f;
    InitMotes(st);
    rt->BeginDraw();
    Draw(rt, r, st, false);
    HRESULT hr = rt->EndDraw();
    IWICStream* s = nullptr;
    IWICBitmapEncoder* enc = nullptr;
    IWICBitmapFrameEncode* fr = nullptr;
    g_wic->CreateStream(&s);
    s->InitializeFromFilename(path, GENERIC_WRITE);
    g_wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc);
    enc->Initialize(s, WICBitmapEncoderNoCache);
    enc->CreateNewFrame(&fr, nullptr);
    fr->Initialize(nullptr);
    fr->WriteSource(bmp, nullptr);
    fr->Commit();
    enc->Commit();
    fr->Release(), enc->Release(), s->Release();
    r.Release();
    rt->Release(), bmp->Release();
    return FAILED(hr);
}

// ---------------------------------------------------------------------------------------------------------------
// the window

HWND g_hwnd;
ID2D1HwndRenderTarget* g_rt;
Res g_res;
State g_st;
enum class Mode { Menu, FadeOut, Running, FadeIn, Quit } g_mode = Mode::FadeIn;
PROCESS_INFORMATION g_proc{};
int g_pending = -1;  // the game to start once faded out

void MakeTarget() {
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    g_d2d->CreateHwndRenderTarget(D2D1::RenderTargetProperties(),
                                  D2D1::HwndRenderTargetProperties(g_hwnd, D2D1::SizeU(rc.right, rc.bottom)), &g_rt);
    if (g_rt) MakeRes(g_rt, g_res);
}

void Move(int d) {
    int n = int(g_st.games.size());
    g_st.sel = (g_st.sel + d + n) % n;
    Play(g_snd_move);
}

void Choose() {
    const Game& g = g_st.games[g_st.sel];
    if (!g.found) {
        g_st.status = L"No se encuentra " + g.exe + L" (collection.ini)";
        Play(g_snd_back);
        return;
    }
    Play(g_snd_select);
    g_pending = g_st.sel;
    g_mode = Mode::FadeOut;
}

void Launch() {
    const Game& g = g_st.games[g_pending];
    wchar_t hex[32];
    swprintf(hex, 32, L"%llx", (unsigned long long)(uintptr_t)g_hwnd);
    SetEnvironmentVariableW(L"RECOMP_EMBED_HWND", hex);
    std::wstring dir = g.exe.substr(0, g.exe.find_last_of(L"\\/"));
    std::wstring cmd = L"\"" + g.exe + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    if (CreateProcessW(g.exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &g_proc)) {
        g_mode = Mode::Running;
        g_st.status.clear();
    } else {
        g_st.status = L"No se pudo abrir " + g.exe;
        g_mode = Mode::FadeIn;
    }
    SetEnvironmentVariableW(L"RECOMP_EMBED_HWND", nullptr);
}

void Back() {
    Play(g_snd_back);
    g_pending = -1;
    g_mode = Mode::FadeOut;
}

LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_SIZE:
        if (g_rt) g_rt->Resize(D2D1::SizeU(LOWORD(l), HIWORD(l)));
        return 0;
    case WM_KEYDOWN:
        if (g_mode == Mode::Menu) {
            if (w == VK_UP) Move(-1);
            else if (w == VK_DOWN) Move(1);
            else if (w == VK_RETURN || w == VK_SPACE) Choose();
            else if (w == VK_ESCAPE) Back();
        }
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_CLOSE:
        if (g_mode == Mode::Running) TerminateProcess(g_proc.hProcess, 0);
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

struct Pad {
    WORD prev = 0;
    double held_since = 0, last_repeat = 0;
    int dir = 0;
};

void PollPad(Pad& p, double now) {
    XINPUT_STATE xs{};
    WORD b = 0;
    for (DWORD i = 0; i < 4; i++)
        if (XInputGetState(i, &xs) == ERROR_SUCCESS) {
            b |= xs.Gamepad.wButtons;
            if (xs.Gamepad.sThumbLY > 16000) b |= XINPUT_GAMEPAD_DPAD_UP;
            if (xs.Gamepad.sThumbLY < -16000) b |= XINPUT_GAMEPAD_DPAD_DOWN;
        }
    const WORD pressed = b & ~p.prev;
    if (g_mode == Mode::Menu) {
        int dir = (b & XINPUT_GAMEPAD_DPAD_UP) ? -1 : (b & XINPUT_GAMEPAD_DPAD_DOWN) ? 1 : 0;
        if (dir && dir != p.dir) Move(dir), p.held_since = p.last_repeat = now;
        else if (dir && now - p.held_since > 0.4 && now - p.last_repeat > 0.13) Move(dir), p.last_repeat = now;
        p.dir = dir;
        if (pressed & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_START)) Choose();
        else if (pressed & XINPUT_GAMEPAD_B) Back();
    } else {
        p.dir = 0;
    }
    p.prev = b;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &g_d2d);
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&g_dw);
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&g_wic));

    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool windowed = false;
    for (int i = 1; i < argc; i++) {
        if (!wcscmp(argv[i], L"--shot") && i + 1 < argc) return Shot(argv[i + 1], i + 2 < argc ? _wtoi(argv[i + 2]) : 0);
        if (!wcscmp(argv[i], L"--windowed")) windowed = true;
    }

    g_snd_move = MakeWav(0.25f, MoveSound);
    g_snd_select = MakeWav(0.9f, SelectSound);
    g_snd_back = MakeWav(0.5f, BackSound);
    g_st.games = LoadGames();
    InitMotes(g_st);

    WNDCLASSW wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = L"HPCollection";
    RegisterClassW(&wc);
    POINT pt{0, 0};
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY), &mi);
    RECT r = mi.rcMonitor;
    DWORD style = WS_POPUP | WS_CLIPCHILDREN;
    if (windowed) {
        r = {0, 0, 1280, 720};
        AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
        OffsetRect(&r, 100 - r.left, 100 - r.top);
        style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    }
    g_hwnd = CreateWindowExW(0, wc.lpszClassName, L"Harry Potter: La Colección", style, r.left, r.top,
                             r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);
    ShowWindow(g_hwnd, SW_SHOW);
    MakeTarget();
    if (!windowed) ShowCursor(FALSE);

    LARGE_INTEGER freq, t0, now;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    double last = 0;
    Pad pad;
    MSG msg;
    for (;;) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) return 0;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        QueryPerformanceCounter(&now);
        const double secs = double(now.QuadPart - t0.QuadPart) / double(freq.QuadPart);
        const float dt = float(std::min(0.1, secs - last));
        last = secs;
        g_st.t = float(secs);
        if (GetForegroundWindow() == g_hwnd || g_mode != Mode::Running) PollPad(pad, secs);

        switch (g_mode) {
        case Mode::FadeIn:
            g_st.fade = std::max(0.0f, g_st.fade - dt * 2.2f);
            if (g_st.fade <= 0) g_mode = Mode::Menu;
            break;
        case Mode::FadeOut:
            g_st.fade = std::min(1.0f, g_st.fade + dt * 2.8f);
            if (g_st.fade >= 1) {
                if (g_pending < 0) { g_mode = Mode::Quit; DestroyWindow(g_hwnd); continue; }
                else Launch();
            }
            break;
        case Mode::Running:
            if (WaitForSingleObject(g_proc.hProcess, 0) == WAIT_OBJECT_0) {
                CloseHandle(g_proc.hProcess), CloseHandle(g_proc.hThread);
                g_proc = {};
                g_st.fade = 1.0f;
                g_mode = Mode::FadeIn;
                SetForegroundWindow(g_hwnd);
                SetFocus(g_hwnd);
            }
            break;
        default:
            break;
        }
        g_st.cursor += (float(g_st.sel) - g_st.cursor) * std::min(1.0f, dt * 14.0f);

        if (g_mode == Mode::Running) {
            // the game's window covers this one; draw rarely, just the loading line until it opens
            static double drawn;
            if (secs - drawn < 0.1) { Sleep(10); continue; }
            drawn = secs;
        }
        if (g_rt) {
            g_rt->BeginDraw();
            Draw(g_rt, g_res, g_st, g_mode == Mode::Running);
            if (g_rt->EndDraw() == D2DERR_RECREATE_TARGET) g_res.Release(), SafeRelease(g_rt), MakeTarget();
        }
    }
}
