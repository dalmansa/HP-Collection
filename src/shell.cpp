// HP Collection shell: one window for the four Harry Potter recomps. It draws a menu in the style of the early
// 2000s console menus and starts the chosen game with RECOMP_EMBED_HWND set to this window, so the game's renderer
// opens as a child filling it (src/video/fb_present.c of each port). When the game's process ends, the menu
// comes back. Nothing from the games is in here: every shape is drawn, the text uses Windows' own fonts.
//
// Installing, adding the player's discs and updates come from the Barthes Launcher's modules
// (third_party/barthes-launcher, MIT): each game lives in games\<id>\ beside the exe (or the folder= collection.ini
// gives it), its build comes from its GitHub releases, its disc image is unpacked into its game\ folder.
//
// collection.exe [--windowed] [--shot out.png [selected [welcome|update]]] [--identify image out.txt]
//                [--releases out.txt]
// collection.ini beside the exe: [hp1] [hp2] [hp3] [gof] (folder=, release_project=) and [collection].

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
#include <shobjidl.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <string>
#include <vector>

#include "../third_party/barthes-launcher/games.h"

namespace {

constexpr float kW = 1920.0f, kH = 1080.0f;  // design size, scaled to the window
constexpr float kPi = 3.14159265f;
constexpr const char* kVersion = "0.2.0";  // the collection's own version, against its releases

struct Game {
    std::wstring numeral, title, subtitle;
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

std::wstring IniFile() { return ExeDir() + L"collection.ini"; }

std::wstring IniRead(const wchar_t* sec, const wchar_t* key, const wchar_t* def = L"") {
    wchar_t buf[1024];
    GetPrivateProfileStringW(sec, key, def, buf, 1024, IniFile().c_str());
    return buf;
}

void IniWrite(const wchar_t* sec, const wchar_t* key, const std::wstring& v) {
    WritePrivateProfileStringW(sec, key, v.c_str(), IniFile().c_str());
}

// the four volumes, in games.cpp's order (hp1, hp2, hp3, gof)
std::vector<Game> LoadGames() {
    static const Game defs[4] = {
        {L"I", L"La Piedra Filosofal", L"Primer curso"},
        {L"II", L"La Cámara Secreta", L"Segundo curso"},
        {L"III", L"El Prisionero de Azkaban", L"Tercer curso"},
        {L"IV", L"El Cáliz de Fuego", L"Cuarto curso"},
    };
    games_Load();
    games_RefreshAll();
    return std::vector<Game>(defs, defs + std::min(4, games_Count()));
}

// a game that Play can start: its build, its disc, and the disc is its own
bool Ready(int i) {
    const GameState& s = games_State(i);
    return s.installed && s.has_disc && !s.wrong_game;
}

bool Busy(int i) { return games_Job().running && games_Job().game == i; }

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
                      *hint = nullptr, *btn = nullptr, *small = nullptr, *para = nullptr, *line = nullptr;
    ID2D1PathGeometry* castle = nullptr;
    std::vector<D2D1_RECT_F> windows;            // lit castle windows

    void Release() {
        SafeRelease(solid), SafeRelease(ink), SafeRelease(gold), SafeRelease(sky), SafeRelease(glow), SafeRelease(moon), SafeRelease(bar);
        SafeRelease(head), SafeRelease(title), SafeRelease(row), SafeRelease(sub), SafeRelease(num);
        SafeRelease(hint), SafeRelease(btn), SafeRelease(small), SafeRelease(para), SafeRelease(line), SafeRelease(castle);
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
    r.para = Font(30, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER);
    r.line = Font(24, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_ITALIC, DWRITE_TEXT_ALIGNMENT_LEADING);
    if (r.line) r.line->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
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
    enum { kNone, kWelcome, kSelfUpdate } overlay = kNone;
    std::wstring update_version;  // the collection's newer release, for kSelfUpdate
    bool queued[8] = {};          // a job waits for the game (a folder of discs added at once)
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

// a small dark pill with a word, the console's Back and Start buttons
float Pill(ID2D1RenderTarget* rt, Res& r, float x, float y, const wchar_t* word) {
    const float w = 22.0f + 13.0f * float(wcslen(word));
    r.solid->SetColor(Rgb(0x000000, 0.6f));
    rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x + 2, y - 13, x + w + 2, y + 17), 15, 15), r.solid);
    r.solid->SetColor(Rgb(0x2a2c33));
    rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y - 15, x + w, y + 15), 15, 15), r.solid);
    r.solid->SetColor(Rgb(0xc8c8d0, 0.8f));
    rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, y - 15, x + w, y + 15), 15, 15), r.solid, 1.2f);
    r.solid->SetColor(Rgb(0xffffff));
    rt->DrawText(word, UINT32(wcslen(word)), r.btn, D2D1::RectF(x, y - 16, x + w, y + 14), r.solid);
    return w;
}

// what a volume's row says under its title; warn: something is missing
std::wstring RowLine(const State& st, int i, bool* warn) {
    const GameState& s = games_State(i);
    *warn = false;
    if (Busy(i)) {
        std::string line;
        games_JobProgress(line);
        return Widen(line);
    }
    if (st.queued[i]) return L"En cola…";
    *warn = true;
    if (!s.installed) {
        if (s.has_release) return L"Sin instalar · A descarga la versión " + Widen(s.release.version);
        if (!s.release_checked) return L"Sin instalar · buscando la última versión…";
        if (!s.release_error.empty()) return L"Sin instalar · no se pudo consultar GitHub";
        return L"Sin instalar · aún no hay una versión publicada";
    }
    if (s.wrong_game) return L"Su carpeta tiene el disco de otro juego · X para cambiarlo";
    if (!s.has_disc) return L"Falta tu disco · A para elegir su imagen .iso";
    if (games_BuildMismatch(i))
        return L"Esta versión es para el disco " + Widen(s.build_edition) + L" · Y instala la de tu disco";
    *warn = false;
    if (games_UpdateAvailable(i)) return st.games[i].subtitle + L" · versión " + Widen(s.release.version) + L" disponible (Y)";
    return st.games[i].subtitle;
}

void DrawOverlay(ID2D1RenderTarget* rt, Res& r, const State& st) {
    r.solid->SetColor(Rgb(0x000000, 0.6f));
    rt->FillRectangle(D2D1::RectF(-400, -400, kW + 400, kH + 400), r.solid);
    const float x0 = 460, x1 = 1460, y0 = 300, y1 = 880;
    r.solid->SetColor(Rgb(0x070910));  // the menu's panel must not show through this one
    rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x0, y0, x1, y1), 14, 14), r.solid);
    Frame(rt, r, x0, y0, x1, y1);
    std::wstring head, body, yes, no;
    if (st.overlay == State::kWelcome) {
        head = L"Bienvenido a la colección";
        body = L"Para jugar necesitas tus propios discos de Xbox. Elige la carpeta donde guardas sus imágenes "
               L"(.iso): la colección reconocerá cada juego, descargará su versión y lo dejará todo preparado.\n\n"
               L"Más tarde puedes añadir un disco con X, o buscar en otra carpeta con Back.";
        yes = L"Elegir carpeta", no = L"Más tarde";
    } else {
        head = L"Nueva versión de la colección";
        body = L"Está disponible la versión " + st.update_version + L" (tienes la " + Widen(kVersion) +
               L"). Tus juegos, discos y partidas no se tocan.";
        yes = L"Actualizar ahora", no = L"Más tarde";
    }
    r.gold->SetStartPoint(D2D1::Point2F(0, y0 + 40)), r.gold->SetEndPoint(D2D1::Point2F(0, y0 + 100));
    if (r.row) r.row->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    FancyText(rt, r, head, r.row, D2D1::RectF(x0 + 40, y0 + 40, x1 - 40, y0 + 110), r.gold, 0.8f, 3);
    if (r.row) r.row->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    r.solid->SetColor(Rgb(0xe8d8b0));
    rt->DrawText(body.c_str(), UINT32(body.size()), r.para, D2D1::RectF(x0 + 70, y0 + 140, x1 - 70, y1 - 130), r.solid);
    const float hy = y1 - 70;
    Button(rt, r, 740, hy, 0x3fa234, L"A");
    r.solid->SetColor(Rgb(0xe8d8b0));
    rt->DrawText(yes.c_str(), UINT32(yes.size()), r.hint, D2D1::RectF(772, hy - 22, 1010, hy + 20), r.solid);
    Button(rt, r, 1050, hy, 0xc8302a, L"B");
    rt->DrawText(no.c_str(), UINT32(no.size()), r.hint, D2D1::RectF(1082, hy - 22, 1300, hy + 20), r.solid);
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
        static const wchar_t kHint[] = L"Mantén Back + Start para volver a la colección";
        r.solid->SetColor(Rgb(0xc8a35a, 0.45f));
        rt->DrawText(kHint, UINT32(wcslen(kHint)), r.small, D2D1::RectF(0, kH - 95, kW, kH - 55), r.solid);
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
        const bool on = i == st.sel, found = Ready(i);
        const float y = py0 + 40 + rowh * i, mx = px0 + 110, my = y + rowh / 2;
        const float pulse = on ? 0.5f + 0.5f * std::sin(t * 4) : 0;
        // the medallion with the volume's numeral
        if (on) Glow(rt, r, mx, my, 70 + pulse * 10, 0.45f);
        r.solid->SetColor(Rgb(0x0b0d16));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(mx, my), 44, 44), r.solid);
        r.gold->SetStartPoint(D2D1::Point2F(0, my - 44)), r.gold->SetEndPoint(D2D1::Point2F(0, my + 44));
        if (found) {
            rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(mx, my), 44, 44), r.gold, on ? 4.0f : 2.5f);
            r.solid->SetColor(Rgb(0xc8902f, 0.7f));
            rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(mx, my), 37, 37), r.solid, 1.0f);
        } else {
            r.solid->SetColor(Rgb(0x55565c));
            rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(mx, my), 44, 44), r.solid, 2.5f);
        }
        r.gold->SetStartPoint(D2D1::Point2F(0, my - 20)), r.gold->SetEndPoint(D2D1::Point2F(0, my + 20));
        if (found) {
            rt->DrawText(g.numeral.c_str(), UINT32(g.numeral.size()), r.num, D2D1::RectF(mx - 44, my - 24, mx + 44, my + 20), r.gold);
        } else {
            r.solid->SetColor(Rgb(0x6a6b70));
            rt->DrawText(g.numeral.c_str(), UINT32(g.numeral.size()), r.num, D2D1::RectF(mx - 44, my - 24, mx + 44, my + 20), r.solid);
        }
        // its title and line
        const D2D1_RECT_F tb = D2D1::RectF(mx + 80, my - 46, px1 - 40, my + 8);
        bool warn = false;
        const std::wstring line = RowLine(st, i, &warn);
        const D2D1_RECT_F lb = D2D1::RectF(mx + 82, my + 8, px1 - 30, my + 42);
        if (!found) {
            r.ink->SetColor(Rgb(on ? 0x9a9ba2 : 0x707178));
            FancyText(rt, r, g.title, r.row, tb, r.ink, 0, 3);
            r.solid->SetColor(Rgb(warn ? (on ? 0xd8a070 : 0x8a6a5a) : 0xd8c8a0));
        } else if (on) {
            r.gold->SetStartPoint(D2D1::Point2F(0, my - 40)), r.gold->SetEndPoint(D2D1::Point2F(0, my + 4));
            FancyText(rt, r, g.title, r.row, tb, r.gold, 0.8f + pulse * 0.6f, 3);
            r.solid->SetColor(Rgb(warn ? 0xd8a070 : 0xe8d8b0));
        } else {
            r.ink->SetColor(Rgb(0xb9a782));
            FancyText(rt, r, g.title, r.row, tb, r.ink, 0, 3);
            r.solid->SetColor(Rgb(warn ? 0x9a7a5a : 0x8c7f66));
        }
        rt->DrawText(line.c_str(), UINT32(line.size()), r.line, lb, r.solid);
        if (Busy(i)) {  // the job's progress, a thin gold bar under the line
            std::string unused;
            const float p = games_JobProgress(unused), bx0 = mx + 82, bx1 = px1 - 60, by = my + 48;
            r.solid->SetColor(Rgb(0x000000, 0.5f));
            rt->FillRectangle(D2D1::RectF(bx0, by, bx1, by + 6), r.solid);
            float a = bx0, b = bx0 + (bx1 - bx0) * p;
            if (p < 0) {  // size unknown: a short piece sweeping back and forth
                const float k = 0.5f + 0.5f * std::sin(t * 3);
                a = bx0 + (bx1 - bx0) * 0.7f * k, b = a + (bx1 - bx0) * 0.3f;
            }
            r.solid->SetColor(Rgb(0xf0c869));
            rt->FillRectangle(D2D1::RectF(a, by, b, by + 6), r.solid);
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
    if (st.overlay == State::kNone) {
        const int i = st.sel;
        const GameState& s = games_State(i);
        struct Hint { uint32_t color; const wchar_t *key, *label; };
        std::vector<Hint> hints;
        const wchar_t* a = Busy(i) || st.queued[i] ? nullptr
                         : Ready(i) ? L"Jugar"
                         : !s.installed ? (s.has_release ? L"Instalar" : nullptr)
                         : !s.has_disc ? L"Añadir disco" : nullptr;
        if (a) hints.push_back({0x3fa234, L"A", a});
        if (!Busy(i)) hints.push_back({0x2f62c8, L"X", L"Disco"});
        if (!Busy(i) && s.installed && s.has_release && (games_UpdateAvailable(i) || games_BuildMismatch(i)))
            hints.push_back({0xd8b020, L"Y", L"Actualizar"});
        hints.push_back({0, L"Back", L"Buscar discos"});
        hints.push_back({0xc8302a, L"B", games_Job().running ? L"Cancelar" : L"Salir"});
        auto key_w = [](const Hint& h) { return h.color ? 50.0f : 30.0f + 13.0f * float(wcslen(h.key)); };
        auto text_w = [&](const wchar_t* t) {
            IDWriteTextLayout* l = nullptr;
            float w = 15.0f * float(wcslen(t));
            if (r.hint && SUCCEEDED(g_dw->CreateTextLayout(t, UINT32(wcslen(t)), r.hint, 2000, 60, &l)) && l) {
                DWRITE_TEXT_METRICS m;
                if (SUCCEEDED(l->GetMetrics(&m))) w = m.widthIncludingTrailingWhitespace;
                l->Release();
            }
            return w;
        };
        float total = 0;
        for (const Hint& h : hints) total += key_w(h) + text_w(h.label) + 50.0f;
        float x = (kW - total) / 2;
        for (const Hint& h : hints) {
            if (h.color) Button(rt, r, x + 21, hy, h.color, h.key);
            else Pill(rt, r, x, hy, h.key);
            const float w = key_w(h), lw = text_w(h.label);
            r.solid->SetColor(Rgb(0xe8d8b0));
            rt->DrawText(h.label, UINT32(wcslen(h.label)), r.hint, D2D1::RectF(x + w + 6, hy - 22, x + w + lw + 40, hy + 20), r.solid);
            x += w + lw + 50;
        }
    }
    if (!st.status.empty()) {
        r.solid->SetColor(Rgb(0xd0a070, 0.9f));
        rt->DrawText(st.status.c_str(), UINT32(st.status.size()), r.small, D2D1::RectF(0, hy + 40, kW, hy + 80), r.solid);
    }

    if (st.overlay != State::kNone) DrawOverlay(rt, r, st);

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

int Shot(const wchar_t* path, int sel, const wchar_t* overlay) {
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
    if (overlay && !wcscmp(overlay, L"welcome")) st.overlay = State::kWelcome;
    if (overlay && !wcscmp(overlay, L"update")) st.overlay = State::kSelfUpdate, st.update_version = L"0.3.0";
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
int g_pending = -1;  // the game to start once faded out
bool g_windowed = false;

// jobs waiting for the one running (a folder of discs: each disc unpacked, then each build installed)
struct Queued {
    JobKind kind;
    int game;
    std::wstring source;
};
std::deque<Queued> g_queue;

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

void Say(const std::wstring& s) { g_st.status = s; }

// the Windows file dialog over the menu, with the pointer shown while it is open
std::wstring PickPath(bool folder) {
    std::wstring out;
    IFileOpenDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d))) || !d) return out;
    DWORD opts = 0;
    d->GetOptions(&opts);
    d->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | (folder ? FOS_PICKFOLDERS : 0));
    if (folder) {
        d->SetTitle(L"Carpeta con tus imágenes de disco (.iso)");
    } else {
        const COMDLG_FILTERSPEC types[] = {{L"Imagen de disco de Xbox (*.iso, *.xiso)", L"*.iso;*.xiso"},
                                           {L"Juego ya extraído (default.xbe)", L"default.xbe"}};
        d->SetFileTypes(2, types);
        d->SetTitle((L"Disco de " + g_st.games[g_st.sel].title).c_str());
    }
    if (!g_windowed) ShowCursor(TRUE);
    if (SUCCEEDED(d->Show(g_hwnd))) {
        IShellItem* it = nullptr;
        if (SUCCEEDED(d->GetResult(&it)) && it) {
            PWSTR p = nullptr;
            if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p)) && p) out = p, CoTaskMemFree(p);
            it->Release();
        }
    }
    if (!g_windowed) ShowCursor(FALSE);
    d->Release();
    return out;
}

void Enqueue(JobKind kind, int i, const std::wstring& source = {}) {
    g_queue.push_back({kind, i, source});
    g_st.queued[i] = true;
}

// starts the next waiting job once none runs; an install waits for the release check
void PumpQueue() {
    while (!g_queue.empty() && !games_Job().running) {
        Queued q = g_queue.front();
        const GameState& s = games_State(q.game);
        if (q.kind == JOB_INSTALL && !s.release_checked) return;
        g_queue.pop_front();
        g_st.queued[q.game] = false;
        for (const Queued& o : g_queue) g_st.queued[o.game] |= o.game == q.game;
        std::string error;
        if (q.kind == JOB_INSTALL) {
            if (!s.has_release) Say(g_st.games[q.game].title + L": no hay una versión publicada que instalar.");
            else games_StartInstall(q.game);
        } else if (!games_StartImport(q.game, q.source, error)) {
            Say(g_st.games[q.game].title + L": " + Widen(error));
        }
    }
}

void AddDisc(int i) {
    std::wstring path = PickPath(false);
    if (path.empty()) return;
    if (games_Job().running) {
        Enqueue(JOB_UNPACK, i, path);
        Say(L"El disco se extraerá cuando termine lo que está en marcha.");
        return;
    }
    std::string error;
    if (games_StartImport(i, path, error)) Play(g_snd_select), Say(L"");
    else Play(g_snd_back), Say(Widen(error));
}

void FindImages(const std::wstring& dir, int depth, std::vector<std::wstring>& out) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        std::wstring n = fd.cFileName;
        if (n == L"." || n == L"..") continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (depth > 0) FindImages(dir + L"\\" + n, depth - 1, out);
            continue;
        }
        size_t dot = n.find_last_of(L'.');
        std::wstring ext = dot == std::wstring::npos ? L"" : n.substr(dot);
        if (!_wcsicmp(ext.c_str(), L".iso") || !_wcsicmp(ext.c_str(), L".xiso")) out.push_back(dir + L"\\" + n);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

// a folder of disc images: each one known is unpacked into its game's folder (the build's edition follows the
// disc, so its install comes after)
void ScanFolder() {
    std::wstring dir = PickPath(true);
    if (dir.empty()) return;
    std::vector<std::wstring> images;
    FindImages(dir, 1, images);
    const int n = int(g_st.games.size());
    std::vector<std::wstring> found(n);
    int unknown = 0;
    for (const std::wstring& img : images) {
        int i = games_IdentifyImage(img, nullptr);
        if (i < 0 || i >= n) unknown++;
        else if (found[i].empty()) found[i] = img;
    }
    std::wstring names;
    int count = 0;
    for (int i = 0; i < n; i++) {
        if (found[i].empty()) continue;
        const GameState& s = games_State(i);
        count++;
        names += (names.empty() ? L"" : L", ") + g_st.games[i].numeral;
        if (!s.has_disc || s.wrong_game) Enqueue(JOB_UNPACK, i, found[i]);
        if (!s.installed) Enqueue(JOB_INSTALL, i);
    }
    if (!count) {
        Play(g_snd_back);
        Say(images.empty() ? L"No hay imágenes .iso en esa carpeta."
                           : L"Ninguna de las imágenes de esa carpeta es un disco conocido de la colección.");
        return;
    }
    Play(g_snd_select);
    Say(L"Discos encontrados: " + names + (unknown ? L" (otras " + std::to_wstring(unknown) + L" imágenes no son de la colección)" : L""));
    PumpQueue();
}

void Choose() {
    const int i = g_st.sel;
    const GameState& s = games_State(i);
    if (Busy(i) || g_st.queued[i]) { Play(g_snd_back); return; }
    if (Ready(i)) {
        Play(g_snd_select);
        g_pending = i;
        g_mode = Mode::FadeOut;
        return;
    }
    if (!s.installed) {
        if (!s.has_release) { Play(g_snd_back); return; }
        if (games_Job().running) Enqueue(JOB_INSTALL, i), Say(L"Se instalará cuando termine lo que está en marcha.");
        else games_StartInstall(i), Say(L"");
        Play(g_snd_select);
        return;
    }
    AddDisc(i);
}

void Update() {
    const int i = g_st.sel;
    const GameState& s = games_State(i);
    if (Busy(i) || !s.installed || !s.has_release || !(games_UpdateAvailable(i) || games_BuildMismatch(i))) return;
    Play(g_snd_select);
    if (games_Job().running) Enqueue(JOB_INSTALL, i);
    else games_StartInstall(i), Say(L"");
}

void Launch() {
    const int i = g_pending;
    wchar_t hex[32];
    swprintf(hex, 32, L"%llx", (unsigned long long)(uintptr_t)g_hwnd);
    SetEnvironmentVariableW(L"RECOMP_EMBED_HWND", hex);
    std::string error;
    if (games_Play(i, false, error)) {
        g_mode = Mode::Running;
        Say(L"");
    } else {
        Say(Widen(error));
        g_st.fade = 1.0f;
        g_mode = Mode::FadeIn;
    }
    SetEnvironmentVariableW(L"RECOMP_EMBED_HWND", nullptr);
}

void Back() {
    if (games_Job().running || !g_queue.empty()) {  // B stops the work first, then leaves
        g_queue.clear();
        for (bool& q : g_st.queued) q = false;
        games_CancelJob();
        Play(g_snd_back);
        return;
    }
    Play(g_snd_back);
    g_pending = -1;
    g_mode = Mode::FadeOut;
}

// ---------------------------------------------------------------------------------------------------------------
// the collection's own updates: its newest release replaces collection.exe and the files beside it (never games\
// or collection.ini), then starts again

volatile LONG g_self_ready = 0;  // 1: a newer release found, 2: shown
Release g_self_release;
volatile LONG g_self_state = 0;  // 1: updating, 2: failed
std::string g_self_error;

std::string SelfProject() { return Narrow(IniRead(L"collection", L"release_project", L"")); }

int CompareVersion(const std::string& a, const std::string& b) {
    const char *p = a.c_str(), *q = b.c_str();
    while (*p || *q) {
        long x = strtol(p, (char**)&p, 10), y = strtol(q, (char**)&q, 10);
        if (x != y) return x < y ? -1 : 1;
        while (*p && !isdigit((unsigned char)*p)) p++;
        while (*q && !isdigit((unsigned char)*q)) q++;
    }
    return 0;
}

DWORD WINAPI SelfCheckThread(void*) {
    std::string project = SelfProject(), error;
    Release r;
    if (!project.empty() && net_LatestRelease(project, r, error) && CompareVersion(r.version, kVersion) > 0) {
        g_self_release = r;
        InterlockedExchange(&g_self_ready, 1);
    }
    return 0;
}

bool RunTar(const std::wstring& zip, const std::wstring& dir) {
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    std::wstring tar = std::wstring(sys) + L"\\tar.exe", cmd = L"\"" + tar + L"\" -xf \"" + zip + L"\" -C \"" + dir + L"\"";
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(tar.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, dir.c_str(), &si, &pi))
        return false;
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread), CloseHandle(pi.hProcess);
    return code == 0;
}

// copies src's files over dst; the running exe is moved aside first (Windows lets a running exe be renamed)
bool PlaceTree(const std::wstring& src, const std::wstring& dst, bool top) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((src + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return true;
    bool ok = true;
    do {
        std::wstring n = fd.cFileName;
        if (n == L"." || n == L"..") continue;
        if (top && (!_wcsicmp(n.c_str(), L"games") || !_wcsicmp(n.c_str(), L"collection.ini"))) continue;
        std::wstring s = src + L"\\" + n, d = dst + L"\\" + n;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            CreateDirectoryW(d.c_str(), nullptr);
            ok = PlaceTree(s, d, false);
            continue;
        }
        if (top && !_wcsicmp(n.c_str(), L"collection.exe")) {
            DeleteFileW((dst + L"\\collection.old.exe").c_str());
            MoveFileExW(d.c_str(), (dst + L"\\collection.old.exe").c_str(), MOVEFILE_REPLACE_EXISTING);
        }
        ok = MoveFileExW(s.c_str(), d.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED) != 0;
    } while (ok && FindNextFileW(h, &fd));
    FindClose(h);
    return ok;
}

DWORD WINAPI SelfUpdateThread(void*) {
    const Release& r = g_self_release;
    std::wstring dir = ExeDir(), work = dir + L".update", zip = work + L"\\" + Widen(r.zip_name), staging = work + L"\\staging";
    CreateDirectoryW(work.c_str(), nullptr);
    std::string error;
    Transfer t;
    bool ok = net_Download(Widen(r.zip_url), zip, &t, error);
    if (ok && !r.sha256_url.empty()) {
        std::string want;
        ok = net_Get(Widen(r.sha256_url), want, error);
        want = want.substr(0, want.find_first_of(" \t\r\n"));
        for (char& c : want) c = char(tolower((unsigned char)c));
        if (ok && net_Sha256File(zip, nullptr) != want) ok = false, error = "La descarga llegó dañada.";
    }
    CreateDirectoryW(staging.c_str(), nullptr);
    if (ok && !(ok = RunTar(zip, staging))) error = "No se pudo descomprimir la descarga.";
    // the zip holds the files at its top or in one folder
    std::wstring root = staging;
    {
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((staging + L"\\*").c_str(), &fd);
        int dirs = 0, files = 0;
        std::wstring only;
        if (h != INVALID_HANDLE_VALUE) {
            do {
                std::wstring n = fd.cFileName;
                if (n == L"." || n == L"..") continue;
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) dirs++, only = n;
                else files++;
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
        if (dirs == 1 && !files) root = staging + L"\\" + only;
    }
    if (ok && !(ok = PlaceTree(root, dir.substr(0, dir.size() - 1), true))) error = "No se pudieron colocar los archivos nuevos.";
    g_self_error = error;
    InterlockedExchange(&g_self_state, ok ? 3 : 2);
    return 0;
}

void Restart() {
    std::wstring exe = ExeDir() + L"collection.exe", cmd = L"\"" + exe + L"\"" + (g_windowed ? L" --windowed" : L"");
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, ExeDir().c_str(), &si, &pi))
        CloseHandle(pi.hThread), CloseHandle(pi.hProcess);
}

// ---------------------------------------------------------------------------------------------------------------
// input: pad and keyboard both come here

enum class Btn { Up, Down, A, B, X, Y, Back };

void Act(Btn b) {
    if (g_mode != Mode::Menu) return;
    if (g_st.overlay != State::kNone) {
        if (b != Btn::A && b != Btn::B) return;
        const auto which = g_st.overlay;
        g_st.overlay = State::kNone;
        Play(b == Btn::A ? g_snd_select : g_snd_back);
        if (which == State::kWelcome) {
            IniWrite(L"collection", L"welcomed", L"1");
            if (b == Btn::A) ScanFolder();
        } else if (b == Btn::A && !g_self_state) {
            InterlockedExchange(&g_self_state, 1);
            Say(L"Actualizando la colección…");
            if (HANDLE t = CreateThread(nullptr, 0, SelfUpdateThread, nullptr, 0, nullptr)) CloseHandle(t);
        }
        return;
    }
    switch (b) {
    case Btn::Up: Move(-1); break;
    case Btn::Down: Move(1); break;
    case Btn::A: Choose(); break;
    case Btn::B: Back(); break;
    case Btn::X: if (!Busy(g_st.sel)) AddDisc(g_st.sel); break;
    case Btn::Y: Update(); break;
    case Btn::Back: ScanFolder(); break;
    }
}

LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_SIZE:
        if (g_rt) g_rt->Resize(D2D1::SizeU(LOWORD(l), HIWORD(l)));
        return 0;
    case WM_KEYDOWN:
        if (w == VK_UP) Act(Btn::Up);
        else if (w == VK_DOWN) Act(Btn::Down);
        else if (w == VK_RETURN || w == VK_SPACE) Act(Btn::A);
        else if (w == VK_ESCAPE) Act(Btn::B);
        else if (w == 'X') Act(Btn::X);
        else if (w == 'Y') Act(Btn::Y);
        else if (w == VK_TAB) Act(Btn::Back);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_CLOSE:
        if (g_mode == Mode::Running && games_Process()) TerminateProcess(games_Process(), 0);
        games_CancelJob();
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
    double combo_since = -1, close_sent = -1;  // Back + Start held while a game runs: back to the collection
};

// asks the running game to end the way its own window's close button does; a game that is still there 3 s later
// is ended outright
void ReturnFromGame(Pad& p, double now) {
    HANDLE proc = games_Process();
    if (p.close_sent < 0) {
        p.close_sent = now;
        if (HWND child = FindWindowExW(g_hwnd, nullptr, L"XboxRecompFramebuffer", nullptr))
            PostMessageW(child, WM_CLOSE, 0, 0);
        else if (proc)
            TerminateProcess(proc, 0);
    } else if (now - p.close_sent > 3.0 && proc) {
        TerminateProcess(proc, 0);
    }
}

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
        if (g_st.overlay != State::kNone) dir = 0;
        if (dir && dir != p.dir) Act(dir < 0 ? Btn::Up : Btn::Down), p.held_since = p.last_repeat = now;
        else if (dir && now - p.held_since > 0.4 && now - p.last_repeat > 0.13)
            Act(dir < 0 ? Btn::Up : Btn::Down), p.last_repeat = now;
        p.dir = dir;
        if (pressed & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_START)) Act(Btn::A);
        else if (pressed & XINPUT_GAMEPAD_B) Act(Btn::B);
        else if (pressed & XINPUT_GAMEPAD_X) Act(Btn::X);
        else if (pressed & XINPUT_GAMEPAD_Y) Act(Btn::Y);
        else if (pressed & XINPUT_GAMEPAD_BACK) Act(Btn::Back);
    } else {
        p.dir = 0;
    }
    const WORD combo = XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_START;
    if (g_mode == Mode::Running && (b & combo) == combo) {
        if (p.combo_since < 0) p.combo_since = now;
        if (now - p.combo_since > 1.5) ReturnFromGame(p, now);
    } else {
        p.combo_since = -1;
        if (g_mode != Mode::Running) p.close_sent = -1;
        else if (p.close_sent >= 0) ReturnFromGame(p, now);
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
        if (!wcscmp(argv[i], L"--shot") && i + 1 < argc)
            return Shot(argv[i + 1], i + 2 < argc ? _wtoi(argv[i + 2]) : 0, i + 3 < argc ? argv[i + 3] : nullptr);
        // checks without a window, for testing: which game a disc image holds; each game's newest release
        if (!wcscmp(argv[i], L"--identify") && i + 2 < argc) {
            games_Load();
            const char* ed = nullptr;
            int g = games_IdentifyImage(argv[i + 1], &ed);
            if (FILE* f = _wfopen(argv[i + 2], L"wb"))
                fprintf(f, "%s %s\n", g >= 0 ? games_Info(g).id : "unknown", ed ? ed : "-"), fclose(f);
            return g >= 0 ? 0 : 1;
        }
        // the whole first-time path for one disc, without a window: unpack it, then install the build for it
        if (!wcscmp(argv[i], L"--setup-test") && i + 2 < argc) {
            FILE* f = _wfopen(argv[i + 2], L"wb");
            if (!f) return 2;
            games_Load();
            games_RefreshAll();
            int g = games_IdentifyImage(argv[i + 1], nullptr);
            fprintf(f, "identify: %s\n", g >= 0 ? games_Info(g).id : "unknown"), fflush(f);
            if (g < 0) return fclose(f), 1;
            auto wait = [&](const char* what) {
                while (!games_Job().finished) Sleep(200);
                fprintf(f, "%s: ok=%d %s\n", what, games_Job().ok, games_Job().result.c_str()), fflush(f);
                bool ok = games_Job().ok;
                games_FinishJob();
                return ok;
            };
            std::string error;
            if (!games_StartImport(g, argv[i + 1], error)) fprintf(f, "import refused: %s\n", error.c_str());
            else wait("import");
            games_CheckReleasesAsync();
            for (int k = 0; k < 300 && !games_State(g).release_checked; k++) Sleep(100), games_Poll();
            fprintf(f, "release: %s\n", games_State(g).has_release ? games_State(g).release.tag.c_str() : "none");
            if (games_StartInstall(g)) wait("install");
            games_Refresh(g);
            const GameState& s = games_State(g);
            fprintf(f, "state: installed=%d version=%s disc=%d edition=%s wrong=%d build=%s\n", s.installed,
                    s.version.c_str(), s.has_disc, games_DiscEdition(g) ? games_DiscEdition(g) : "-", s.wrong_game,
                    s.build_edition.c_str());
            fclose(f);
            return 0;
        }
        if (!wcscmp(argv[i], L"--releases") && i + 1 < argc) {
            FILE* f = _wfopen(argv[i + 1], L"wb");
            for (int g = 0; f && g < games_Count(); g++) {
                Release r;
                std::string error;
                bool ok = games_Info(g).project[0] && net_LatestRelease(games_Info(g).project, r, error);
                fprintf(f, "%s %s %s %s\n", games_Info(g).id, ok ? r.tag.c_str() : "-", ok ? r.zip_name.c_str() : "-", error.c_str());
            }
            if (f) fclose(f);
            return 0;
        }
        if (!wcscmp(argv[i], L"--windowed")) windowed = true;
    }
    g_windowed = windowed;
    DeleteFileW((ExeDir() + L"collection.old.exe").c_str());  // left by an update

    g_snd_move = MakeWav(0.25f, MoveSound);
    g_snd_select = MakeWav(0.9f, SelectSound);
    g_snd_back = MakeWav(0.5f, BackSound);
    g_st.games = LoadGames();
    InitMotes(g_st);
    games_CheckReleasesAsync();
    if (HANDLE th = CreateThread(nullptr, 0, SelfCheckThread, nullptr, 0, nullptr)) CloseHandle(th);
    {
        bool any = false;
        for (int i = 0; i < int(g_st.games.size()); i++) any |= games_State(i).has_disc;
        if (!any && IniRead(L"collection", L"welcomed") != L"1") g_st.overlay = State::kWelcome;
    }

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

        // background work: release checks, jobs finishing, the queue, the collection's own update
        games_Poll();
        if (games_Job().finished) {
            Job& j = games_Job();
            const int gi = j.game;
            const bool ok = j.ok;
            std::wstring result = Widen(j.result);
            games_FinishJob();
            if (gi >= 0 && gi < int(g_st.games.size()))
                Say(g_st.games[gi].title + L": " + (result.empty() ? (ok ? L"listo." : L"no se pudo terminar.") : result));
            Play(ok ? g_snd_select : g_snd_back);
        }
        PumpQueue();
        if (g_self_ready == 1 && g_mode == Mode::Menu && g_st.overlay == State::kNone) {
            g_self_ready = 2;
            g_st.update_version = Widen(g_self_release.version);
            g_st.overlay = State::kSelfUpdate;
        }
        if (g_self_state == 3) {  // updated: the new collection takes over
            Restart();
            DestroyWindow(g_hwnd);
            continue;
        }
        if (g_self_state == 2) {
            g_self_state = 0;
            Say(L"No se pudo actualizar la colección: " + Widen(g_self_error));
        }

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
            if (!games_Running()) {
                games_Refresh(g_pending);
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
