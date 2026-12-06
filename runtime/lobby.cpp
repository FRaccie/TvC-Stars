// Online lobby (opened from the game's "Nintendo Wi-Fi Connection" menu entry): room list, create / join a room.
// When two players are matched both games restart in online mode (--match), the server introduces them and the
// fight runs peer to peer with rollback (net.c). Drawn over the game in the style of the game's own dialog windows.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <gdiplus.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <cwchar>
extern "C" {
extern int g_net;
#include "lobby_proto.h"
extern char cfg_lobby[128], cfg_name[LB_NAME];
uint64_t net_key(void);
}
using Gdiplus::Color; using Gdiplus::RectF; using Gdiplus::PointF;

namespace {
enum St { Off, Connecting, List, Hosting, Joining, Matched, Failed };
volatile St st = Off;
volatile LONG dirty = 1;
CRITICAL_SECTION cs; bool cs_ok;
LbRoom rooms[LB_MAXROOMS]; int nrooms; int sel;          // row 0 = "Crear sala", rows 1.. = rooms
wchar_t msg[160], peer[LB_NAME + 1];
uint64_t token; int role; char server[128];
SOCKET sk = INVALID_SOCKET; sockaddr_in srv;
volatile LONG want_host, want_unhost, want_join, want_quit; uint32_t join_id;
HANDLE th;

void set_msg(const wchar_t* m) { wcsncpy(msg, m, 159); msg[159] = 0; InterlockedExchange(&dirty, 1); }
void send_srv(const void* b, int n) { sendto(sk, (const char*)b, n, 0, (sockaddr*)&srv, sizeof srv); }

int resolve(const char* hostport, sockaddr_in* out) {
    char h[128]; snprintf(h, sizeof h, "%s", hostport); int port = LB_PORT;
    if (char* c = strrchr(h, ':')) { port = atoi(c + 1); *c = 0; }
    addrinfo hints = {}, *r = nullptr; hints.ai_family = AF_INET; hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(h, nullptr, &hints, &r) || !r) return 0;
    *out = *(sockaddr_in*)r->ai_addr; out->sin_port = htons((uint16_t)port); freeaddrinfo(r); return 1;
}

void relaunch() {
    // same exe, same data folder, plus --match <server> <token> <role>
    wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH);
    int argc = 0; wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    wchar_t cl[2048]; swprintf(cl, 2048, L"\"%ls\" \"%ls\" --match %hs %016llX %d", exe, argc > 1 ? argv[1] : L"juego\\DATA\\sys", server, (unsigned long long)token, role);
    STARTUPINFOW si = {sizeof si}; PROCESS_INFORMATION pi; wchar_t dir[MAX_PATH]; GetCurrentDirectoryW(MAX_PATH, dir);
    if (CreateProcessW(exe, cl, nullptr, nullptr, FALSE, 0, nullptr, dir, &si, &pi)) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); ExitProcess(0); }
    set_msg(L"No se pudo reiniciar el juego en modo online."); st = Failed;
}

DWORD WINAPI net_thread(void*) {
    WSADATA w; WSAStartup(MAKEWORD(2, 2), &w);
    snprintf(server, sizeof server, "%s", cfg_lobby[0] ? cfg_lobby : "localhost");
    if (!resolve(server, &srv)) { set_msg(L"No se encuentra el servidor del lobby. Comprueba tu conexión a internet."); st = Failed; return 0; }
    sk = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    LbHello h = {C_HELLO, net_key(), {0}}; memcpy(h.name, cfg_name, LB_NAME); h.name[LB_NAME - 1] = 0;
    DWORD t_hello = 0, t_list = 0, t_keep = 0, t_start = GetTickCount(), t_last = GetTickCount();
    bool welcomed = false;
    while (!want_quit) {
        DWORD now = GetTickCount();
        if (!welcomed && now - t_hello > 500) { send_srv(&h, sizeof h); t_hello = now; if (now - t_start > 8000) { set_msg(L"El servidor del lobby no responde. Inténtalo más tarde."); st = Failed; break; } }
        if (welcomed) {
            if (InterlockedExchange(&want_host, 0)) { uint8_t c = C_HOST; send_srv(&c, 1); st = Hosting; set_msg(L"Sala creada. Esperando a un rival..."); }
            if (InterlockedExchange(&want_unhost, 0)) { uint8_t c = C_UNHOST; send_srv(&c, 1); st = List; set_msg(L""); }
            if (InterlockedExchange(&want_join, 0)) { LbJoin j = {C_JOIN, join_id}; send_srv(&j, sizeof j); st = Joining; set_msg(L"Uniéndose a la sala..."); }
            if (st == List && now - t_list > 1500) { uint8_t c = C_LIST; send_srv(&c, 1); t_list = now; }
            if (now - t_keep > 2000) { uint8_t c = C_KEEP; send_srv(&c, 1); t_keep = now; }
            if (now - t_last > LB_TIMEOUT_MS) { set_msg(L"Se perdió la conexión con el servidor del lobby."); st = Failed; break; }
        }
        fd_set s; FD_ZERO(&s); FD_SET(sk, &s); timeval tv = {0, 100000};
        if (select(0, &s, nullptr, nullptr, &tv) <= 0) continue;
        uint8_t b[2048]; sockaddr_in f; int fl = sizeof f; int n = recvfrom(sk, (char*)b, sizeof b, 0, (sockaddr*)&f, &fl);
        if (n < 1 || f.sin_addr.s_addr != srv.sin_addr.s_addr) continue;
        t_last = GetTickCount();
        switch (b[0]) {
        case S_WELCOME: if (!welcomed) { welcomed = true; st = List; set_msg(L""); } break;
        case S_ROOMS: if (n >= 2) { EnterCriticalSection(&cs); nrooms = std::min<int>(b[1], LB_MAXROOMS); memcpy(rooms, b + 2, std::min<size_t>(n - 2, sizeof rooms)); if (sel > nrooms) sel = nrooms; LeaveCriticalSection(&cs); InterlockedExchange(&dirty, 1); } break;
        case S_GONE: st = List; set_msg(L"Esa sala ya no está disponible."); break;
        case S_MATCH: if (n >= (int)sizeof(LbMatch) && st != Matched) {
                LbMatch* m = (LbMatch*)b; token = m->token; role = m->role; char pn[LB_NAME + 1] = {}; memcpy(pn, m->peer, LB_NAME);
                MultiByteToWideChar(CP_UTF8, 0, pn, -1, peer, LB_NAME + 1); st = Matched;
                wchar_t t[160]; swprintf(t, 160, L"Rival: %ls. Preparando el combate online...", peer); set_msg(t);
                Sleep(1500); { uint8_t c = C_LEAVE; send_srv(&c, 1); } relaunch(); }
            break;
        }
    }
    if (st != Failed) { uint8_t c = C_LEAVE; send_srv(&c, 1); }
    closesocket(sk); sk = INVALID_SOCKET; return 0;
}

// ---------- drawing: dark panel, silver bevel frame, violet selection bar (the game's dialog look) ----------
void rr(Gdiplus::GraphicsPath& p, float x, float y, float w, float h, float r) {
    const float d = 2 * r; p.AddArc(x, y, d, d, 180, 90); p.AddArc(x + w - d, y, d, d, 270, 90);
    p.AddArc(x + w - d, y + h - d, d, d, 0, 90); p.AddArc(x, y + h - d, d, d, 90, 90); p.CloseFigure();
}
void txt(Gdiplus::Graphics& g, const wchar_t* s, const Gdiplus::Font& f, Color c, float x, float cy, int align) {
    Gdiplus::SolidBrush b(c); RectF r; g.MeasureString(s, -1, &f, PointF(0, 0), Gdiplus::StringFormat::GenericTypographic(), &r);
    const float tx = align == 0 ? x : align == 1 ? x - r.Width / 2 : x - r.Width;
    g.DrawString(s, -1, &f, PointF(tx, cy - f.GetHeight(&g) / 2), Gdiplus::StringFormat::GenericTypographic(), &b);
}
void frame(Gdiplus::Graphics& g, float x, float y, float w, float h, float u) {
    Gdiplus::GraphicsPath p; rr(p, x, y, w, h, u * 1.2f);
    Gdiplus::SolidBrush bg(Color(235, 30, 30, 32)); g.FillPath(&bg, &p);
    Gdiplus::LinearGradientBrush lg(PointF(0, y), PointF(0, y + h), Color(255, 238, 240, 244), Color(255, 120, 124, 132));
    Gdiplus::Pen outer(&lg, u * 0.45f); g.DrawPath(&outer, &p);
    Gdiplus::GraphicsPath p2; rr(p2, x + u * 0.55f, y + u * 0.55f, w - u * 1.1f, h - u * 1.1f, u * 0.8f);
    Gdiplus::Pen inner(Color(160, 200, 204, 212), u * 0.12f); g.DrawPath(&inner, &p2);
    // corner studs
    Gdiplus::SolidBrush stud(Color(255, 220, 222, 228));
    const float s = u * 0.55f; const float cx[2] = {x, x + w}, cy[2] = {y, y + h};
    for (float ax : cx) for (float ay : cy) { PointF d[4] = {PointF(ax, ay - s), PointF(ax + s, ay), PointF(ax, ay + s), PointF(ax - s, ay)}; g.FillPolygon(&stud, d, 4); }
}
void bar(Gdiplus::Graphics& g, float x, float y, float w, float h, bool on) {
    if (on) { Gdiplus::LinearGradientBrush b(PointF(x, 0), PointF(x + w, 0), Color(255, 46, 44, 160), Color(255, 104, 100, 210)); g.FillRectangle(&b, x, y, w, h); }
    else { Gdiplus::SolidBrush b(Color(70, 60, 60, 90)); g.FillRectangle(&b, x, y, w, h); }
}

void draw(int W, int H, uint32_t* out) {
    Gdiplus::Bitmap bm(W, H, W * 4, PixelFormat32bppPARGB, (BYTE*)out);
    Gdiplus::Graphics g(&bm); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias); g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    g.Clear(Color(0, 0, 0, 0));
    const float u = H / 30.f;
    frame(g, u, u, W - 2 * u, H - 2 * u, u);
    Gdiplus::FontFamily ff(L"Arial");
    Gdiplus::Font title(&ff, u * 1.5f, Gdiplus::FontStyleBoldItalic, Gdiplus::UnitPixel), body(&ff, u * 0.95f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel), small(&ff, u * 0.75f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    const Color white(255, 245, 246, 250), dim(255, 160, 164, 176), cyan(255, 120, 220, 255);
    txt(g, L"ONLINE", title, white, u * 2.6f, u * 3.2f, 0);
    { wchar_t nm[64]; wchar_t wn[LB_NAME + 1]; MultiByteToWideChar(CP_UTF8, 0, cfg_name, -1, wn, LB_NAME + 1); swprintf(nm, 64, L"Jugador: %ls", wn); txt(g, nm, small, dim, W - u * 2.6f, u * 3.2f, 2); }
    Gdiplus::Pen sep(Color(120, 200, 204, 212), u * 0.08f); g.DrawLine(&sep, u * 2.4f, u * 4.6f, W - u * 2.4f, u * 4.6f);
    const float lx = u * 2.6f, lw = W - u * 5.2f, rh = u * 1.7f; float y = u * 5.6f;
    if (st == List || st == Hosting || st == Joining) {
        EnterCriticalSection(&cs);
        const int vis = 11; int first = std::max(0, std::min(sel - vis / 2, nrooms + 1 - vis));
        for (int i = first; i < std::min(nrooms + 1, first + vis); ++i) {
            const bool on = i == sel && st == List;
            bar(g, lx, y, lw, rh * 0.86f, on);
            if (i == 0) txt(g, st == Hosting ? L"Cancelar mi sala" : L"+  Crear sala", body, on ? white : cyan, lx + u, y + rh * 0.43f, 0);
            else { wchar_t wn[LB_NAME + 1]; char t[LB_NAME + 1] = {}; memcpy(t, rooms[i - 1].name, LB_NAME); MultiByteToWideChar(CP_UTF8, 0, t, -1, wn, LB_NAME + 1);
                txt(g, wn, body, white, lx + u, y + rh * 0.43f, 0); txt(g, L"Esperando rival", small, dim, lx + lw - u, y + rh * 0.43f, 2); }
            y += rh;
        }
        if (nrooms == 0 && st == List) txt(g, L"No hay salas abiertas. Crea una y espera a un rival.", small, dim, W / 2.f, y + rh, 1);
        LeaveCriticalSection(&cs);
        if (st == Hosting) { bar(g, lx, u * 5.6f, lw, rh * 0.86f, true); txt(g, L"Cancelar mi sala", body, white, lx + u, u * 5.6f + rh * 0.43f, 0); }
    }
    if (msg[0]) txt(g, msg, body, st == Failed ? Color(255, 255, 120, 110) : white, W / 2.f, H - u * 5.2f, 1);
    if (st == Connecting) txt(g, L"Conectando con el servidor...", body, white, W / 2.f, H / 2.f, 1);
    g.DrawLine(&sep, u * 2.4f, H - u * 3.6f, W - u * 2.4f, H - u * 3.6f);
    txt(g, st == List ? L"✚ Elegir    Ⓐ Aceptar    Ⓑ Salir" : L"Ⓑ Volver", small, dim, W - u * 2.6f, H - u * 2.6f, 2);
}
} // namespace

extern "C" int lobby_is_open(void) { return st != Off; }
extern "C" void lobby_open(void) {
    if (st != Off) return;
    if (!cs_ok) { InitializeCriticalSection(&cs); cs_ok = true; }
    nrooms = 0; sel = 0; msg[0] = 0; want_quit = want_host = want_unhost = want_join = 0; st = Connecting; InterlockedExchange(&dirty, 1);
    th = CreateThread(nullptr, 0, net_thread, nullptr, 0, nullptr);
}
static void lobby_close() {
    if (st == Hosting) { InterlockedExchange(&want_unhost, 1); Sleep(150); }
    InterlockedExchange(&want_quit, 1); if (th) { WaitForSingleObject(th, 2000); CloseHandle(th); th = nullptr; }
    st = Off; InterlockedExchange(&dirty, 1);
}
// vk-style navigation from keyboard / pad (menu.cpp routes input here while the lobby is open)
extern "C" void lobby_nav(int vk);
extern "C" void lobby_nav(int vk) {
    switch (vk) {
    case VK_ESCAPE: case VK_BACK:
        if (st == Hosting) InterlockedExchange(&want_unhost, 1); else if (st != Matched) lobby_close(); break;
    case VK_UP: if (st == List) sel = (sel + nrooms) % (nrooms + 1); break;
    case VK_DOWN: if (st == List) sel = (sel + 1) % (nrooms + 1); break;
    case VK_RETURN: case VK_SPACE:
        if (st == Failed) { lobby_close(); break; }
        if (st == Hosting) { InterlockedExchange(&want_unhost, 1); break; }
        if (st != List) break;
        if (sel == 0) InterlockedExchange(&want_host, 1);
        else { EnterCriticalSection(&cs); if (sel - 1 < nrooms) { join_id = rooms[sel - 1].id; InterlockedExchange(&want_join, 1); } LeaveCriticalSection(&cs); }
        break;
    default: return;
    }
    InterlockedExchange(&dirty, 1);
}
extern "C" const uint32_t* lobby_frame(int winw, int winh, int* pw, int* ph, int* px, int* py) {
    {   // test aid: TVC_LOBBYAUTO=host|join opens the lobby by itself and hosts / joins the first room
        static const char* au = getenv("TVC_LOBBYAUTO"); extern int g_net; static DWORD t0 = GetTickCount();
        if (au && !g_net && st == Off && GetTickCount() - t0 > 15000) { t0 = GetTickCount() + 3600000; lobby_open(); }
        if (au && st == List) { if (au[0] == 'h') { sel = 0; lobby_nav(VK_RETURN); } else if (nrooms > 0) { sel = 1; lobby_nav(VK_RETURN); } }
    }
    if (st == Off) return nullptr;
    int h = std::min(int(winh * 0.78f), int(winw * 0.9f / 1.45f)), w = int(h * 1.45f);
    *pw = w; *ph = h; *px = (winw - w) / 2; *py = (winh - h) / 2;
    static int lw, lh; static uint32_t* buf;
    if (!InterlockedExchange(&dirty, 0) && w == lw && h == lh) return nullptr;
    if (w != lw || h != lh) { free(buf); buf = (uint32_t*)malloc(size_t(w) * h * 4); lw = w; lh = h; }
    draw(w, h, buf);
    return buf;
}
