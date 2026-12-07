// In-game options menu (F1 / pad Back). Drawing adapted from the GTI Club port's options panel (GDI+).
#include <windows.h>
#include <algorithm>
#include <initializer_list>
#include <utility>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <cwchar>
#include <gdiplus.h>
struct MenuRow {
    enum Kind { Choice, Toggle, Action } kind = Choice;
    const wchar_t* label = L""; const wchar_t* value = L""; const wchar_t* note = L"";
    bool on = false, restart = false, pending = false;
};
struct MenuPage {
    const wchar_t* tabs[8] = {}; int nTabs = 0, tab = 0;
    const MenuRow* rows = nullptr; int nRows = 0, sel = 0;
    const wchar_t* help = L""; const wchar_t* status = L"";
    bool pending = false, pad = false;
};
namespace {
void gdip_start() {
    static ULONG_PTR token = 0;
    if (!token) { Gdiplus::GdiplusStartupInput in; Gdiplus::GdiplusStartup(&token, &in, nullptr); }
}
using Gdiplus::Color; using Gdiplus::RectF; using Gdiplus::PointF;
void round_rect(Gdiplus::GraphicsPath& p, float x, float y, float w, float h, float r) {
    r = std::min(r, std::min(w, h) / 2);
    if (r <= 0.5f) { p.AddRectangle(RectF(x, y, w, h)); return; }
    const float d = 2 * r;
    p.AddArc(x, y, d, d, 180, 90); p.AddArc(x + w - d, y, d, d, 270, 90);
    p.AddArc(x + w - d, y + h - d, d, d, 0, 90); p.AddArc(x, y + h - d, d, d, 90, 90);
    p.CloseFigure();
}
void fill_round(Gdiplus::Graphics& g, const Gdiplus::Brush& b, float x, float y, float w, float h, float r) {
    Gdiplus::GraphicsPath p; round_rect(p, x, y, w, h, r); g.FillPath(&b, &p);
}
void stroke_round(Gdiplus::Graphics& g, Color c, float width, float x, float y, float w, float h, float r) {
    Gdiplus::GraphicsPath p; round_rect(p, x, y, w, h, r); Gdiplus::Pen pen(c, width); g.DrawPath(&pen, &p);
}
float text_w(Gdiplus::Graphics& g, const wchar_t* s, const Gdiplus::Font& f) {
    RectF r; g.MeasureString(s, -1, &f, PointF(0, 0), Gdiplus::StringFormat::GenericTypographic(), &r);
    return r.Width;
}
// one line of text, vertically centred on cy; align 0 left of x, 1 centred on x, 2 right of x
void text(Gdiplus::Graphics& g, const wchar_t* s, const Gdiplus::Font& f, Color c, float x, float cy, int align = 0) {
    Gdiplus::SolidBrush b(c);
    const float tw = text_w(g, s, f), h = f.GetHeight(&g);
    const float tx = align == 0 ? x : align == 1 ? x - tw / 2 : x - tw;
    g.DrawString(s, -1, &f, PointF(tx, cy - h / 2), Gdiplus::StringFormat::GenericTypographic(), &b);
}
const Color kAccent(255, 226, 38, 46), kAccent2(255, 255, 112, 40), kAmber(255, 255, 184, 64);
const Color kText(255, 244, 246, 250), kDim(255, 150, 160, 180), kFaint(255, 98, 108, 128);
// a key cap: a word ("Intro"), or a drawn controller symbol (1 cross, 2 circle, 3 d-pad)
float keycap(Gdiplus::Graphics& g, const wchar_t* s, int symbol, const Gdiplus::Font& f, float x, float cy, float hgt) {
    const float pad = hgt * 0.32f;
    const float w = symbol ? hgt : std::max(hgt, text_w(g, s, f) + 2 * pad);
    Gdiplus::SolidBrush bg(Color(40, 255, 255, 255));
    fill_round(g, bg, x, cy - hgt / 2, w, hgt, hgt * 0.22f);
    stroke_round(g, Color(70, 255, 255, 255), 1.f, x, cy - hgt / 2, w, hgt, hgt * 0.22f);
    const float cx = x + w / 2, r = hgt * 0.26f;
    Gdiplus::Pen pen(kText, std::max(1.5f, hgt * 0.09f));
    pen.SetStartCap(Gdiplus::LineCapRound); pen.SetEndCap(Gdiplus::LineCapRound);
    if (symbol == 1) { g.DrawLine(&pen, cx - r, cy - r, cx + r, cy + r); g.DrawLine(&pen, cx - r, cy + r, cx + r, cy - r); }
    else if (symbol == 2) g.DrawEllipse(&pen, cx - r, cy - r, 2 * r, 2 * r);
    else if (symbol == 3) {
        Gdiplus::SolidBrush b(kText);
        const float a = r * 0.42f, l = r * 1.15f;
        g.FillRectangle(&b, cx - a, cy - l, 2 * a, 2 * l); g.FillRectangle(&b, cx - l, cy - a, 2 * l, 2 * a);
    } else text(g, s, f, kText, cx, cy, 1);
    return w;
}
bool host_menu_bitmap(const MenuPage& pg, int w, int h, uint32_t* out) {
    if (w < 64 || h < 64) return false;
    gdip_start();
    std::memset(out, 0, size_t(w) * h * 4);
    Gdiplus::Bitmap bmp(w, h, w * 4, PixelFormat32bppPARGB, reinterpret_cast<BYTE*>(out));
    Gdiplus::Graphics g(&bmp);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    const float u = float(h) / 100.f;                // layout unit: 1 % of the panel height
    const float m = 1.6f * u;                         // margin for the shadow
    const float X = m, Y = m, W = float(w) - 2 * m, H = float(h) - 2 * m, R = 2.2f * u;
    const float px = X + 4.2f * u, pr = X + W - 4.2f * u;   // content left and right
    Gdiplus::FontFamily fam(L"Segoe UI");
    Gdiplus::Font fBrand(&fam, 4.6f * u, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font fSub(&fam, 2.1f * u, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font fTab(&fam, 2.7f * u, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font fRow(&fam, 3.0f * u, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font fVal(&fam, 2.8f * u, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font fSmall(&fam, 2.2f * u, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font fBadge(&fam, 1.55f * u, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font fKey(&fam, 1.9f * u, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

    // shadow, panel, border
    for (int k = 6; k >= 1; --k) {
        Gdiplus::SolidBrush s(Color(BYTE(14), 0, 0, 0));
        const float e = k * m / 6;
        fill_round(g, s, X - e, Y - e + m * 0.3f, W + 2 * e, H + 2 * e, R + e);
    }
    {
        Gdiplus::LinearGradientBrush bg(PointF(0, Y), PointF(0, Y + H), Color(246, 20, 25, 38), Color(250, 9, 11, 18));
        fill_round(g, bg, X, Y, W, H, R);
        stroke_round(g, Color(36, 255, 255, 255), 1.f, X + 0.5f, Y + 0.5f, W - 1, H - 1, R);
    }
    // header: name, section, status; then a red-orange stripe
    const float hy = Y + 7.2f * u;
    {
        text(g, L"TvC", fBrand, kText, px, hy);
        const float bw = text_w(g, L"TvC", fBrand);
        text(g, L"PC", fBrand, kAccent, px + bw + 0.4f * u, hy);
        const float sx = px + bw + 0.4f * u + text_w(g, L"PC", fBrand) + 2.2f * u;
        Gdiplus::SolidBrush sep(Color(60, 255, 255, 255));
        g.FillRectangle(&sep, sx, hy - 2.2f * u, std::max(1.f, 0.18f * u), 4.4f * u);
        text(g, L"OPTIONS", fSub, kDim, sx + 2.0f * u, hy);
        text(g, pg.status, fSmall, kFaint, pr, hy, 2);
    }
    const float sy = Y + 13.4f * u;
    {
        Gdiplus::LinearGradientBrush st(PointF(X, 0), PointF(X + W, 0), kAccent, Color(0, 255, 112, 40));
        Gdiplus::Color cs[3] = {kAccent, kAccent2, Color(0, 255, 112, 40)}; Gdiplus::REAL ps[3] = {0.f, 0.45f, 1.f};
        st.SetInterpolationColors(cs, ps, 3);
        g.FillRectangle(&st, X, sy, W, 0.45f * u);
    }
    // tabs
    const float ty = Y + 19.2f * u;
    {
        const float capH = 3.4f * u;
        float x = px;
        if (pg.nTabs > 1) x += (pg.pad ? keycap(g, L"L1", 0, fKey, x, ty, capH) : keycap(g, L"Q", 0, fKey, x, ty, capH)) + 2.4f * u;
        for (int t = 0; t < pg.nTabs; ++t) {
            const float tw = text_w(g, pg.tabs[t], fTab);
            if (t == pg.tab) {
                Gdiplus::SolidBrush on(Color(26, 255, 255, 255));
                fill_round(g, on, x - 1.8f * u, ty - 2.8f * u, tw + 3.6f * u, 5.6f * u, 1.0f * u);
                Gdiplus::SolidBrush ul(kAccent);
                fill_round(g, ul, x - 0.6f * u, ty + 2.8f * u - 0.5f * u, tw + 1.2f * u, 0.5f * u, 0.25f * u);
            }
            text(g, pg.tabs[t], fTab, t == pg.tab ? kText : kDim, x, ty);
            x += tw + 5.0f * u;
        }
        if (pg.nTabs > 1) { x += -2.6f * u; pg.pad ? keycap(g, L"R1", 0, fKey, x, ty, capH) : keycap(g, L"E", 0, fKey, x, ty, capH); }
    }
    // rows
    const float rowH = 7.4f * u, r0 = Y + 26.0f * u;   // up to 6 rows above the help box (Y + 70.8)
    for (int i = 0; i < pg.nRows; ++i) {
        const MenuRow& r = pg.rows[i];
        const float top = r0 + i * rowH, cy = top + rowH / 2;
        const bool sel = i == pg.sel;
        if (sel) {
            Gdiplus::LinearGradientBrush hb(PointF(X + 2.0f * u, 0), PointF(X + W - 2.0f * u, 0), Color(235, 206, 32, 44), Color(170, 120, 20, 34));
            fill_round(g, hb, X + 2.0f * u, top + 0.5f * u, W - 4.0f * u, rowH - 1.0f * u, 1.3f * u);
            Gdiplus::SolidBrush bar(Color(255, 255, 255, 255));
            fill_round(g, bar, X + 2.0f * u, top + 2.1f * u, 0.5f * u, rowH - 4.2f * u, 0.25f * u);
        } else if (i > 0) {
            Gdiplus::SolidBrush sep(Color(16, 255, 255, 255));
            g.FillRectangle(&sep, px, top, pr - px, std::max(1.f, 0.12f * u));
        }
        // label + "reinicio" badge (amber dot when it is waiting for the restart)
        text(g, r.label, fRow, sel ? Color(255, 255, 255, 255) : kText, px, cy);
        if (r.restart) {
            const float bx = px + text_w(g, r.label, fRow) + 1.6f * u, bw = text_w(g, L"RESTART", fBadge) + 1.8f * u, bh = 2.4f * u;
            const Color bc = sel ? Color(220, 255, 255, 255) : (r.pending ? kAmber : Color(255, 120, 130, 150));
            stroke_round(g, bc, std::max(1.f, 0.14f * u), bx, cy - bh / 2, bw, bh, bh / 2);
            if (r.pending) { Gdiplus::SolidBrush d(bc); fill_round(g, d, bx, cy - bh / 2, bw, bh, bh / 2); }
            text(g, L"RESTART", fBadge, r.pending ? Color(255, 24, 18, 10) : bc, bx + bw / 2, cy, 1);
        }
        // value
        if (r.kind == MenuRow::Toggle) {
            const float sw = 6.6f * u, sh = 3.4f * u, sx = pr - sw;
            Gdiplus::SolidBrush track(r.on ? (sel ? Color(255, 255, 255, 255) : kAccent) : Color(70, 255, 255, 255));
            fill_round(g, track, sx, cy - sh / 2, sw, sh, sh / 2);
            const float kr = sh / 2 - 0.45f * u, kx = r.on ? sx + sw - sh / 2 : sx + sh / 2;
            Gdiplus::SolidBrush knob(r.on && sel ? kAccent : Color(255, 250, 250, 252));
            g.FillEllipse(&knob, kx - kr, cy - kr, 2 * kr, 2 * kr);
            text(g, r.on ? L"On" : L"Off", fVal, sel ? kText : (r.on ? kText : kDim), sx - 1.6f * u, cy, 2);
        } else if (r.kind == MenuRow::Action) {
            const float bw = text_w(g, r.value, fVal) + 4.4f * u, bh = 5.0f * u, bx = pr - bw;
            if (sel) { Gdiplus::SolidBrush b(Color(255, 255, 255, 255)); fill_round(g, b, bx, cy - bh / 2, bw, bh, 1.0f * u); }
            else stroke_round(g, Color(120, 255, 255, 255), std::max(1.f, 0.15f * u), bx, cy - bh / 2, bw, bh, 1.0f * u);
            text(g, r.value, fVal, sel ? Color(255, 190, 24, 36) : kText, bx + bw / 2, cy, 1);
        } else {
            const float vw = text_w(g, r.value, fVal), aw = 2.4f * u;
            const float vr = pr - aw, vx = vr - vw;
            const Color ac = sel ? Color(255, 255, 255, 255) : Color(120, 255, 255, 255);
            text(g, L"›", fVal, ac, pr, cy - 0.25f * u, 2);
            text(g, r.value, fVal, kText, vr - 0.8f * u, cy, 2);
            text(g, L"‹", fVal, ac, vx - 1.6f * u, cy - 0.25f * u, 2);
            if (r.note && *r.note) text(g, r.note, fSmall, sel ? Color(220, 255, 255, 255) : kAmber, vx - 4.2f * u, cy, 2);
        }
    }
    // description of the highlighted option
    const float dy = Y + 70.8f * u;
    {
        Gdiplus::SolidBrush box(Color(20, 255, 255, 255));
        fill_round(g, box, px - 1.0f * u, dy, pr - px + 2.0f * u, 9.6f * u, 1.2f * u);
        const float ic = 1.5f * u, icx = px + 1.6f * u, icy = dy + 4.8f * u;
        Gdiplus::SolidBrush ib(Color(255, 120, 170, 255));
        g.FillEllipse(&ib, icx - ic, icy - ic, 2 * ic, 2 * ic);
        text(g, L"i", fKey, Color(255, 14, 18, 30), icx, icy, 1);
        Gdiplus::SolidBrush tb(Color(255, 196, 204, 220));
        Gdiplus::StringFormat sf; sf.SetLineAlignment(Gdiplus::StringAlignmentCenter); sf.SetTrimming(Gdiplus::StringTrimmingEllipsisWord);
        g.DrawString(pg.help, -1, &fSmall, RectF(icx + ic + 1.6f * u, dy + 0.4f * u, pr - (icx + ic + 1.6f * u), 8.8f * u), &sf, &tb);
    }
    // banner: something waits for the restart
    const float by = Y + 82.6f * u;
    if (pg.pending) {
        Gdiplus::SolidBrush b(Color(40, 255, 184, 64));
        fill_round(g, b, px - 1.0f * u, by, pr - px + 2.0f * u, 4.6f * u, 1.0f * u);
        Gdiplus::SolidBrush d(kAmber);
        g.FillEllipse(&d, px + 0.6f * u, by + 1.6f * u, 1.4f * u, 1.4f * u);
        text(g, L"Some changes apply after a restart:  System  ›  Apply changes", fSmall, kAmber, px + 3.0f * u, by + 2.3f * u);
    }
    // controls
    {
        const float fy = Y + H - 5.0f * u, capH = 3.4f * u, gap = 0.6f * u, after = 3.0f * u;
        Gdiplus::SolidBrush line(Color(22, 255, 255, 255));
        g.FillRectangle(&line, X + 2.0f * u, fy - 3.6f * u, W - 4.0f * u, std::max(1.f, 0.12f * u));
        float x = px;
        auto hint = [&](std::initializer_list<std::pair<const wchar_t*, int>> caps, const wchar_t* what) {
            for (const auto& c : caps) x += keycap(g, c.first, c.second, fKey, x, fy, capH) + gap;
            x += 0.6f * u;
            text(g, what, fSmall, kDim, x, fy);
            x += text_w(g, what, fSmall) + after;
        };
        if (pg.pad) {
            hint({{L"", 3}}, L"Select and change");
            hint({{L"L1", 0}, {L"R1", 0}}, L"Tab");
            hint({{L"", 1}}, L"OK");
            hint({{L"", 2}}, L"Close");
        } else {
            hint({{L"↑", 0}, {L"↓", 0}}, L"Select");
            hint({{L"←", 0}, {L"→", 0}}, L"Change");
            hint({{L"Q", 0}, {L"E", 0}}, L"Tab");
            hint({{L"Enter", 0}}, L"OK");
            hint({{L"F1", 0}, {L"Esc", 0}}, L"Close");
        }
    }
    g.Flush(Gdiplus::FlushIntentionSync);
    return true;
}

} // namespace
// ------------------------------------------------------------------ logic
extern "C" {
extern int cfg_renderer, cfg_scale, cfg_fullscreen, cfg_widescreen, cfg_lang, cfg_vsync, cfg_aniso, cfg_msaa, cfg_outline, cfg_p2, cfg_filter, cfg_sharp, cfg_hires, cfg_padicons;
void cfg_set(const char* k, int v);
int si_cfg(const char*, const char*);
void r_set_fullscreen(int on);
void r_set_vsync(int on);
int r_is_fullscreen(void);
#include "region.h"
}
enum { oScale, oFull, oAspect, oVsync, oMsaa, oAniso, oFilter, oSharp, oOutline, oHires, oLang, oP2, oJoy1, oJoy2, oIcons, oApply, oQuit, oRenderer, oCount };
static const int kOrder[] = {oScale, oFull, oAspect, oVsync, oRenderer, oMsaa, oAniso, oFilter, oSharp, oOutline, oHires, oLang, oP2, oJoy1, oJoy2, oIcons, oApply, oQuit};
static const int kTabStart[] = {0, 4, 11, 16};
static const wchar_t* const kTabs[] = {L"Display", L"Graphics", L"Game", L"System"};
static const int kTabs_n = 4, kCount = int(sizeof kOrder / sizeof kOrder[0]);
static volatile int mOpen;
static volatile LONG mDirty = 1;
static int mSel, joy[2] = {-1, -1};
static int start[oCount];   // values at start, for the "restart" badges
static bool started;
static wchar_t gpu[128] = L"";
static int tab_of(int i) { int t = 0; while (t + 1 < kTabs_n && i >= kTabStart[t + 1]) ++t; return t; }
static int* var(int id) {
    switch (id) {
    case oScale: return &cfg_scale; case oAspect: return &cfg_widescreen; case oVsync: return &cfg_vsync; case oMsaa: return &cfg_msaa; case oRenderer: return &cfg_renderer;
    case oAniso: return &cfg_aniso; case oFilter: return &cfg_filter; case oSharp: return &cfg_sharp; case oOutline: return &cfg_outline;
    case oHires: return &cfg_hires; case oLang: return &cfg_lang; case oP2: return &cfg_p2; case oJoy1: return &joy[0]; case oJoy2: return &joy[1]; case oIcons: return &cfg_padicons;
    }
    return nullptr;
}
static bool needs_restart(int id) { return id == oRenderer || id == oScale || id == oAspect || id == oMsaa || id == oHires || id == oLang || id == oIcons; }
static void snap() { if (started) return; started = true; for (int i = 0; i < oCount; ++i) if (int* v = var(i)) start[i] = *v; }
static bool pending_any() { for (int i = 0; i < oCount; ++i) if (needs_restart(i) && *var(i) != start[i]) return true; return false; }
static int step(const int* list, int n, int cur, int d) { int i = 0; while (i < n && list[i] != cur) ++i; if (i == n) i = 0; else i = (i + d + n) % n; return list[i]; }
static void restart_now() {
    wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH);
    STARTUPINFOW si = {sizeof si}; PROCESS_INFORMATION pi;
    wchar_t* cl = _wcsdup(GetCommandLineW()); wchar_t dir[MAX_PATH]; GetCurrentDirectoryW(MAX_PATH, dir);
    if (CreateProcessW(exe, cl, nullptr, nullptr, FALSE, 0, nullptr, dir, &si, &pi)) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); ExitProcess(0); }
}
static void change(int id, int d) {
    static const int scales[] = {1, 2, 3, 4, 5, 6}, msaa[] = {1, 2, 4, 8}, aniso[] = {1, 2, 4, 8, 16}, filt[] = {0, 1, 2}, langs[] = {1, 5, 4, 3, 6};
    static const int sharp[] = {0, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100}, outl[] = {0, 25, 50, 75, 100, 125, 150, 175, 200}, joys[] = {-1, 0, 1, 2, 3};
    switch (id) {
    case oScale: cfg_scale = step(scales, 6, cfg_scale, d); cfg_set("scale", cfg_scale); break;
    case oFull: r_set_fullscreen(!r_is_fullscreen()); cfg_fullscreen = r_is_fullscreen(); cfg_set("fullscreen", cfg_fullscreen); break;
    case oAspect: cfg_widescreen = !cfg_widescreen; cfg_set("widescreen", cfg_widescreen); break;
    case oVsync: cfg_vsync = !cfg_vsync; r_set_vsync(cfg_vsync); cfg_set("vsync", cfg_vsync); break;
    case oMsaa: cfg_msaa = step(msaa, 4, cfg_msaa, d); cfg_set("msaa", cfg_msaa); break;
    case oRenderer: { static const int rr[] = {1, 2, 0}; cfg_renderer = step(rr, 3, cfg_renderer, d); cfg_set("renderer", cfg_renderer); break; }
    case oAniso: cfg_aniso = step(aniso, 5, cfg_aniso, d); cfg_set("aniso", cfg_aniso); break;
    case oFilter: cfg_filter = step(filt, 3, cfg_filter, d); cfg_set("filter", cfg_filter); break;
    case oSharp: cfg_sharp = step(sharp, 11, cfg_sharp, d); cfg_set("sharpness", cfg_sharp); break;
    case oOutline: cfg_outline = step(outl, 9, cfg_outline, d); cfg_set("outline", cfg_outline); break;
    case oHires: cfg_hires = !cfg_hires; cfg_set("hires", cfg_hires); break;
    case oLang: if (g_region->lang >= 0) break; cfg_lang = step(langs, 5, cfg_lang, d); cfg_set("language", cfg_lang); break;
    case oP2: cfg_p2 = !cfg_p2; cfg_set("p2", cfg_p2); break;
    case oJoy1: case oJoy2: {
        int p = id == oJoy2; joy[p] = step(joys, 5, joy[p], d); char k[16], v[8]; snprintf(k, 16, "p%d.joy", p + 1); snprintf(v, 8, "%d", joy[p]);
        si_cfg(k, v); cfg_set(k, joy[p]); break; }
    case oIcons: { static const int ic[] = {-1, 1, 0, 2}; int i = 0; while (i < 4 && ic[i] != cfg_padicons) ++i; i = (i + (d < 0 ? 3 : 1)) % 4; cfg_padicons = ic[i]; cfg_set("pads", cfg_padicons); break; }
    case oApply: if (d == 0) restart_now(); break;
    case oQuit: if (d == 0) ExitProcess(0); break;
    }
}
static wchar_t vbuf[oCount][48];
static const wchar_t* value_of(int id) {
    wchar_t* b = vbuf[id];
    switch (id) {
    case oScale: { static const wchar_t* n[] = {L"", L"480p", L"960p", L"1440p", L"1920p (4K)", L"2400p", L"2880p (5K)"}; swprintf(b, 48, L"%dx · %ls", cfg_scale, n[std::clamp(cfg_scale, 1, 6)]); return b; }
    case oAspect: return cfg_widescreen ? L"16:9" : L"4:3";
    case oRenderer: return cfg_renderer == 1 ? L"Vulkan" : cfg_renderer == 2 ? L"DirectX 11" : L"OpenGL";
    case oMsaa: if (cfg_msaa <= 1) return L"Off"; swprintf(b, 48, L"%dx MSAA", cfg_msaa); return b;
    case oAniso: if (cfg_aniso <= 1) return L"Off"; swprintf(b, 48, L"%dx", cfg_aniso); return b;
    case oFilter: return cfg_filter == 1 ? L"Sharpen" : cfg_filter == 2 ? L"CRT" : L"None";
    case oSharp: swprintf(b, 48, L"%d %%", cfg_sharp); return b;
    case oOutline: if (!cfg_outline) return L"Original"; swprintf(b, 48, L"%d %%", cfg_outline); return b;
    case oLang: if (g_region->lang == 0) return L"Japanese"; return cfg_lang == 5 ? L"Español" : cfg_lang == 4 ? L"Français" : cfg_lang == 3 ? L"Deutsch" : cfg_lang == 6 ? L"Italiano" : L"English";
    case oJoy1: case oJoy2: { int j = joy[id == oJoy2]; if (j < 0) return L"Off"; swprintf(b, 48, L"Controller %d", j + 1); return b; }
    case oIcons: return cfg_padicons == 1 ? L"PlayStation" : cfg_padicons == 0 ? L"Xbox" : cfg_padicons == 2 ? L"Switch" : L"Automatic";
    case oApply: return L"Restart";
    case oQuit: return L"Quit";
    }
    return L"";
}
static const wchar_t* label_of(int id) {
    static const wchar_t* L_[] = {L"Internal resolution", L"Fullscreen (borderless)", L"Aspect ratio", L"Vertical sync", L"Antialiasing", L"Anisotropic filtering",
        L"Screen filter", L"Sharpening strength", L"Outline thickness", L"HD textures", L"Language", L"Player 2", L"DirectInput controller P1", L"DirectInput controller P2",
        L"Button icons", L"Apply changes", L"Quit game", L"Renderer"};
    return L_[id];
}
static const wchar_t* help_of(int id) {
    static const wchar_t* H[] = {
        L"Resolution the game is drawn at (the Wii uses 1x). Higher = sharper, but more work for the graphics card.",
        L"Switches between window and fullscreen. Also with F11 or Alt+Enter.",
        L"16:9 widescreen or 4:3 like an old TV. The game adapts menus and camera.",
        L"Syncs to the monitor refresh to avoid tearing. The game always runs at 60 fps.",
        L"Smooths jagged edges on characters and stages. 4x is a good balance.",
        L"Keeps textures seen at an angle sharp, like the stage floors.",
        L"Sharpen: brings out detail without halos. CRT: scanlines like a tube TV. None: original image.",
        L"How much the sharpen filter brings out detail.",
        L"Thickness of the character outlines (cel-shading style). 100 % matches the look of the Wii on a TV.",
        L"Loads Dolphin high-resolution texture packs from the textures folder next to the executable.",
        L"Language of the game texts and menus.",
        L"Enables player 2: second Xbox controller or the numeric keypad.",
        L"Uses a PlayStation or generic (DirectInput) controller for player 1. Turn it off with Xbox controllers to avoid double input.",
        L"Uses a PlayStation or generic (DirectInput) controller for player 2.",
        L"Button icons the game shows. Automatic picks them from the controller; with adapters (8BitDo) pick your controller by hand. Needs a restart.",
        L"Saves the settings and restarts the game to apply the options marked RESTART.",
        L"Closes the game. The settings are already saved.",
        L"Vulkan: faster and lighter on the GPU (recommended). DirectX 11 and OpenGL: alternatives if Vulkan has problems. Needs a restart."};
    return H[id];
}
extern "C" int lobby_is_open(void); extern "C" void lobby_open(void); extern "C" int g_net; extern "C" void lobby_nav(int vk); extern "C" const uint32_t* lobby_frame(int, int, int*, int*, int*, int*);
extern "C" int menu_open(void) { return mOpen || lobby_is_open(); }
extern "C" void menu_set_gpu(const char* s) { MultiByteToWideChar(CP_UTF8, 0, s, -1, gpu, 128); wchar_t* p = wcschr(gpu, L'/'); if (p) *p = 0; }
static void toggle() { snap(); mOpen = !mOpen; InterlockedExchange(&mDirty, 1); }
static void nav(int vk) {
    if (lobby_is_open() && !mOpen) { lobby_nav(vk); return; }
    const int id = kOrder[mSel];
    switch (vk) {
    case VK_UP: mSel = (mSel - 1 + kCount) % kCount; break;
    case VK_DOWN: mSel = (mSel + 1) % kCount; break;
    case 'Q': mSel = kTabStart[(tab_of(mSel) + kTabs_n - 1) % kTabs_n]; break;
    case 'E': mSel = kTabStart[(tab_of(mSel) + 1) % kTabs_n]; break;
    case VK_LEFT: if (id < oApply) change(id, -1); break;
    case VK_RIGHT: if (id < oApply) change(id, 1); break;
    case VK_RETURN: case VK_SPACE: change(id, id < oApply ? 1 : 0); break;
    case VK_ESCAPE: case VK_BACK: mOpen = 0; break;
    default: return;
    }
    InterlockedExchange(&mDirty, 1);
}
// keyboard (window thread). Returns 1 if the key was used by the menu.
extern "C" int det_nolive(void);
extern "C" int menu_key(int vk) {
    if (det_nolive()) return 0;   // reproducible test runs: real keyboard/pads must not open the overlay (it zeroes game input / can quit)
    if (vk == VK_F1) { toggle(); return 1; }
#ifdef TVC_UPSTREAM_ONLINE   // fork: upstream online off (F2 is not taken)
    if (vk == VK_F2 && !mOpen) { if (!g_net) lobby_open(); return 1; }
#endif
    if (!mOpen && !lobby_is_open()) return 0;
    nav(vk); return 1;
}
// controller: Back/View toggles; while open the d-pad / stick, A, B, LB/RB drive the menu
typedef DWORD(WINAPI* XGS)(DWORD, void*);
static XGS xgs; static bool padSeen;
static void poll_pad() {
    if (det_nolive()) return;
    static bool init; if (!init) { init = true; HMODULE m = LoadLibraryA("xinput1_4.dll"); if (!m) m = LoadLibraryA("xinput9_1_0.dll"); if (m) xgs = (XGS)GetProcAddress(m, "XInputGetState"); }
    if (!xgs) return;
    struct { DWORD pk; WORD b; BYTE lt, rt; SHORT lx, ly, rx, ry; } s;
    static WORD prev; static DWORD held; static int rep;
    WORD b = 0; bool any = false;
    static int miss[4];  // a missing pad costs ~0.2 ms per query: retry once a second
    for (DWORD i = 0; i < 4; ++i) if (miss[i] > 0) --miss[i]; else if (xgs(i, &s) != 0) miss[i] = 60; else { any = true; b |= s.b; if (s.ly > 20000) b |= 1; if (s.ly < -20000) b |= 2; if (s.lx < -20000) b |= 4; if (s.lx > 20000) b |= 8; }
    if (any != padSeen) { padSeen = any; InterlockedExchange(&mDirty, 1); }
    const WORD dn = b & ~prev; prev = b;
    if (dn & 0x20) { toggle(); return; }
    if (!mOpen && !lobby_is_open()) return;
    if (b & 0xF) { if (dn & 0xF) { held = GetTickCount(); rep = 0; } else if (GetTickCount() - held > 400 + 90u * rep) { ++rep; const WORD r = b & 0xF; if (r & 1) nav(VK_UP); else if (r & 2) nav(VK_DOWN); else if (r & 4) nav(VK_LEFT); else nav(VK_RIGHT); } }
    if (dn & 1) nav(VK_UP); if (dn & 2) nav(VK_DOWN); if (dn & 4) nav(VK_LEFT); if (dn & 8) nav(VK_RIGHT);
    if (lobby_is_open() && !mOpen) {   // online lobby: same buttons as the game's menus (right face = OK, bottom face = back), Start = OK
        if (dn & 0x2000) nav(VK_RETURN); if (dn & 0x1000) nav(VK_ESCAPE); if (dn & 0x10) nav(VK_RETURN);
    } else { if (dn & 0x1000) nav(VK_RETURN); if (dn & 0x2000) nav(VK_ESCAPE); } if (dn & 0x100) nav('Q'); if (dn & 0x200) nav('E');
}
// called once per presented frame (render thread). Returns the panel bitmap (premultiplied BGRA, top-down) when it changed, else null.
extern "C" const uint32_t* menu_frame(int winw, int winh, int* pw, int* ph, int* px, int* py) {
    { static bool t0; if (!t0) { t0 = true; if (const char* e = getenv("TVC_MENU")) { mSel = std::clamp(atoi(e) - 1, 0, kCount - 1); toggle(); } } }
    { static DWORD t1 = GetTickCount(); const char* e = getenv("TVC_MENUCLOSE"); if (e && mOpen && GetTickCount() - t1 > (DWORD)atoi(e)) { mOpen = 0; } }
    poll_pad();
    if (!mOpen) return lobby_frame(winw, winh, pw, ph, px, py);
    int h = std::min(int(winh * 0.86f), int(winw * 0.92f / 1.5f)), w = int(h * 1.5f);
    *pw = w; *ph = h; *px = (winw - w) / 2; *py = (winh - h) / 2;
    static int lw, lh; static uint32_t* buf;
    if (!InterlockedExchange(&mDirty, 0) && w == lw && h == lh) return nullptr;
    if (w != lw || h != lh) { free(buf); buf = (uint32_t*)malloc(size_t(w) * h * 4); lw = w; lh = h; }
    snap();
    const int t = tab_of(mSel);
    static MenuRow rows[8];
    int n = 0;
    for (int i = kTabStart[t]; i < (t + 1 < kTabs_n ? kTabStart[t + 1] : kCount); ++i) {
        const int id = kOrder[i]; MenuRow& r = rows[n++]; r = MenuRow();
        r.label = label_of(id);
        if (id == oFull || id == oAspect || id == oVsync || id == oHires || id == oP2) {
            r.kind = MenuRow::Toggle;
            r.on = id == oFull ? r_is_fullscreen() != 0 : *var(id) != 0;
            if (id == oAspect) { r.kind = MenuRow::Choice; r.value = value_of(id); }
        } else if (id >= oApply) { r.kind = MenuRow::Action; r.value = value_of(id); }
        else r.value = value_of(id);
        r.restart = needs_restart(id); r.pending = r.restart && *var(id) != start[id];
        if (id == oSharp && cfg_filter != 1) r.note = L"only with Sharpen";
    }
    MenuPage pg;
    for (int i = 0; i < kTabs_n; ++i) pg.tabs[i] = kTabs[i];
    pg.nTabs = kTabs_n; pg.tab = t; pg.rows = rows; pg.nRows = n; pg.sel = mSel - kTabStart[t];
    pg.help = help_of(kOrder[mSel]); pg.status = gpu; pg.pending = pending_any(); pg.pad = padSeen;
    host_menu_bitmap(pg, w, h, buf);
    return buf;
}
