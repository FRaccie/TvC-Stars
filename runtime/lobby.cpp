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
enum St { Off, Root, DHost, DEdit, DJoin, Connecting, List, Hosting, Joining, Matched, Failed };
constexpr int DPORT = 7777;   // direct (IP) games: the host listens here
int rsel; char dip[48]; wchar_t ips[6][64]; int nips; St back_to = Off;
volatile St st = Off;
volatile LONG dirty = 1;
CRITICAL_SECTION cs; bool cs_ok;
LbRoom rooms[LB_MAXROOMS]; int nrooms; int sel;          // row 0 = "Crear sala", rows 1.. = rooms
wchar_t msg[160], peer[LB_NAME + 1];
uint64_t token; int role; char server[128];
SOCKET sk = INVALID_SOCKET; sockaddr_in srv;
volatile LONG want_host, want_unhost, want_join, want_quit; uint32_t join_id;
HANDLE th;

void set_msg(const wchar_t* m) { fprintf(stderr, "[lobby] %ls\n", m); wcsncpy(msg, m, 159); msg[159] = 0; InterlockedExchange(&dirty, 1); }
void send_srv(const void* b, int n) { sendto(sk, (const char*)b, n, 0, (sockaddr*)&srv, sizeof srv); }

int resolve(const char* hostport, sockaddr_in* out) {
    char h[128]; snprintf(h, sizeof h, "%s", hostport); int port = LB_PORT;
    if (char* c = strrchr(h, ':')) { port = atoi(c + 1); *c = 0; }
    addrinfo hints = {}, *r = nullptr; hints.ai_family = AF_INET; hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(h, nullptr, &hints, &r) || !r) return 0;
    *out = *(sockaddr_in*)r->ai_addr; out->sin_port = htons((uint16_t)port); freeaddrinfo(r); return 1;
}

void relaunch_with(const wchar_t* extra) {
    // same exe, same data folder, plus the online arguments
    wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH);
    int argc = 0; wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    wchar_t cl[2048]; swprintf(cl, 2048, L"\"%ls\" \"%ls\" %ls", exe, argc > 1 ? argv[1] : L"juego\\DATA\\sys", extra);
    STARTUPINFOW si = {sizeof si}; PROCESS_INFORMATION pi; wchar_t dir[MAX_PATH]; GetCurrentDirectoryW(MAX_PATH, dir);
    if (CreateProcessW(exe, cl, nullptr, nullptr, FALSE, 0, nullptr, dir, &si, &pi)) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); ExitProcess(0); }
    set_msg(L"No se pudo reiniciar el juego en modo online."); st = Failed;
}
void relaunch() { wchar_t a[256]; swprintf(a, 256, L"--match %hs %016llX %d", server, (unsigned long long)token, role); relaunch_with(a); }

// ---------- direct games by IP (Radmin VPN / Hamachi / ZeroTier or an open port): no server needed ----------
// probe "TVCQ" ask, "TVCA" accept, "TVCX" other version
#pragma pack(push, 1)
struct DProbeP { char m[4]; uint64_t key; };
#pragma pack(pop)
void list_ips() {
    nips = 0; char hn[256]; if (gethostname(hn, sizeof hn)) return;
    addrinfo hints = {}, *r = nullptr; hints.ai_family = AF_INET; if (getaddrinfo(hn, nullptr, &hints, &r)) return;
    for (addrinfo* a = r; a && nips < 6; a = a->ai_next) {
        uint32_t ip = ntohl(((sockaddr_in*)a->ai_addr)->sin_addr.s_addr); if ((ip >> 24) == 127 || (ip >> 16) == 0xA9FE) continue;
        const wchar_t* k = (ip >> 24) == 26 ? L"Radmin VPN" : (ip >> 24) == 25 ? L"Hamachi" : ((ip >> 24) == 10 || (ip >> 16) == 0xC0A8 || (ip >> 20) == 0xAC1) ? L"red local / VPN" : L"";
        swprintf(ips[nips++], 64, L"%u.%u.%u.%u   %ls", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255, k);
    }
    freeaddrinfo(r);
}
void ip_file(char* p) { GetModuleFileNameA(nullptr, p, MAX_PATH); if (char* q = strrchr(p, '\\')) strcpy(q + 1, "online_ip.txt"); }
// the host must receive the first packet: allow tvc.exe through the Windows firewall once (one admin prompt), as the old online launcher did
int run_hidden(const wchar_t* verb, const wchar_t* args) {
    SHELLEXECUTEINFOW e = {sizeof e}; e.fMask = SEE_MASK_NOCLOSEPROCESS; e.lpVerb = verb; e.lpFile = L"netsh"; e.lpParameters = args; e.nShow = SW_HIDE;
    if (!ShellExecuteExW(&e) || !e.hProcess) return -1;
    WaitForSingleObject(e.hProcess, 30000); DWORD c = 1; GetExitCodeProcess(e.hProcess, &c); CloseHandle(e.hProcess); return (int)c;
}
void fw_rule() {
    if (run_hidden(nullptr, L"advfirewall firewall show rule name=\"TvC Stars online\"") == 0) return;
    set_msg(L"Windows pedirá permiso para dejar pasar las partidas online por el cortafuegos (solo esta vez).");
    wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH); wchar_t a[MAX_PATH + 200];
    swprintf(a, MAX_PATH + 200, L"advfirewall firewall add rule name=\"TvC Stars online\" dir=in action=allow protocol=UDP enable=yes profile=any program=\"%ls\"", exe);
    run_hidden(L"runas", a); set_msg(L"");
}
DWORD WINAPI direct_thread(void*) {
    WSADATA w; WSAStartup(MAKEWORD(2, 2), &w);
    sk = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); const uint64_t key = net_key();
    sockaddr_in a = {}; a.sin_family = AF_INET;
    const bool host = st == DHost;
    if (host && !getenv("TVC_NOFW")) fw_rule();   // TVC_NOFW: tests
    if (host) { a.sin_port = htons(DPORT); if (bind(sk, (sockaddr*)&a, sizeof a)) { set_msg(L"No se pudo abrir el puerto 7777 (¿hay otra partida abierta?)."); st = Failed; closesocket(sk); sk = INVALID_SOCKET; return 0; } }
    else bind(sk, (sockaddr*)&a, sizeof a);
    sockaddr_in to = {};
    if (!host) { char h[48]; snprintf(h, sizeof h, "%s", dip); int port = DPORT; if (char* c = strchr(h, ':')) { port = atoi(c + 1); *c = 0; }
        to.sin_family = AF_INET; to.sin_port = htons((uint16_t)port); to.sin_addr.s_addr = inet_addr(h);
        if (to.sin_addr.s_addr == INADDR_NONE || !h[0]) { set_msg(L"Esa IP no es válida."); st = Failed; closesocket(sk); sk = INVALID_SOCKET; return 0; } }
    DWORD t0 = GetTickCount(), tq = 0;
    fprintf(stderr, "[lobby] direct %s %s\n", host ? "host" : "join", host ? "" : dip);
    while (!want_quit) {
        if (!host) { DWORD now = GetTickCount(); if (now - tq > 300) { DProbeP q = {{'T', 'V', 'C', 'Q'}, key}; sendto(sk, (char*)&q, sizeof q, 0, (sockaddr*)&to, sizeof to); tq = now; }
            if (now - t0 > 60000) { set_msg(L"No responde. ¿Tu rival ha elegido \"Crear partida\"? Revisad la IP y el cortafuegos."); st = Failed; break; } }
        fd_set fs; FD_ZERO(&fs); FD_SET(sk, &fs); timeval tv = {0, 100000};
        if (select(0, &fs, nullptr, nullptr, &tv) <= 0) continue;
        DProbeP b; sockaddr_in f; int fl = sizeof f; int n = recvfrom(sk, (char*)&b, sizeof b, 0, (sockaddr*)&f, &fl);
        if (n != (int)sizeof b || memcmp(b.m, "TVC", 3)) continue;
        if (host && b.m[3] == 'Q') {
            DProbeP r = {{'T', 'V', 'C', b.key == key ? 'A' : 'X'}, key};
            for (int i = 0; i < 5; ++i) sendto(sk, (char*)&r, sizeof r, 0, (sockaddr*)&f, sizeof f);
            if (b.key != key) { set_msg(L"Tu rival tiene otra versión del juego o del port."); continue; }
            set_msg(L"¡Rival encontrado! Preparando el combate online..."); Sleep(800);
            closesocket(sk); sk = INVALID_SOCKET; wchar_t ar[64]; swprintf(ar, 64, L"--host %d --lan", DPORT); relaunch_with(ar); return 0;
        }
        if (!host && f.sin_addr.s_addr == to.sin_addr.s_addr) {
            if (b.m[3] == 'X') { set_msg(L"Tu rival tiene otra versión del juego o del port."); st = Failed; break; }
            if (b.m[3] == 'A') { char p[MAX_PATH]; ip_file(p); if (FILE* fo = fopen(p, "w")) { fputs(dip, fo); fclose(fo); }
                set_msg(L"¡Conectado! Preparando el combate online..."); Sleep(500);
                closesocket(sk); sk = INVALID_SOCKET; wchar_t ar[96]; swprintf(ar, 96, L"--join %hs%hs --lan", dip, strchr(dip, ':') ? "" : ":7777"); relaunch_with(ar); return 0; }
        }
    }
    closesocket(sk); sk = INVALID_SOCKET; return 0;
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
    if (st == Root || st == DEdit) {
        const bool srv = cfg_lobby[0] != 0; const int n = srv ? 3 : 2;
        for (int i = 0; i < n; ++i) {
            const bool on = i == rsel; bar(g, lx, y, lw, rh * 0.86f, on);
            wchar_t t[128];
            if (i == 0) wcscpy(t, L"Crear partida (esperar a un rival)");
            else if (i == 1) { if (st == DEdit) swprintf(t, 128, L"IP del rival:  %hs_", dip); else swprintf(t, 128, L"Unirse por IP%ls%hs", dip[0] ? L"   (última: " : L"", dip[0] ? dip : ""); if (st != DEdit && dip[0]) wcscat(t, L")"); }
            else wcscpy(t, L"Salas online (servidor)");
            txt(g, t, body, on ? white : cyan, lx + u, y + rh * 0.43f, 0); y += rh;
        }
        y += rh * 0.4f;
        const wchar_t* help = st == DEdit ? L"Escribe la IP (teclado o Ctrl+V). Con mando: ✚ arriba/abajo cambia la cifra, derecha añade, izquierda borra."
            : rsel == 0 ? L"Tu rival elige \"Unirse por IP\" y escribe tu IP. Para jugar por internet sin abrir puertos usad Radmin VPN o Hamachi."
            : rsel == 1 ? L"Escribe la IP de tu rival (la de Radmin VPN / Hamachi si la usáis)." : L"Lista de salas en el servidor del lobby.";
        Gdiplus::StringFormat sf; Gdiplus::SolidBrush hb(dim); g.DrawString(help, -1, &small, RectF(lx, y, lw, rh * 2.4f), &sf, &hb);
    }
    if (st == DHost || st == DJoin) {
        txt(g, st == DHost ? L"Esperando a tu rival..." : L"Conectando...", body, white, lx, y + rh * 0.43f, 0); y += rh * 1.3f;
        if (st == DHost) {
            txt(g, L"Pásale a tu rival una de estas IPs (puerto 7777 UDP):", small, dim, lx, y, 0); y += rh * 0.9f;
            for (int i = 0; i < nips; ++i) { txt(g, ips[i], body, cyan, lx + u, y, 0); y += rh * 0.8f; }
            if (!nips) txt(g, L"(no se encontró ninguna IP)", small, dim, lx + u, y, 0);
        } else { wchar_t t[96]; swprintf(t, 96, L"IP: %hs", dip); txt(g, t, body, cyan, lx + u, y, 0); }
    }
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
    txt(g, st == List || st == Root ? L"✚ Elegir    Ⓐ Aceptar    Ⓑ Salir" : st == DEdit ? L"Ⓐ / Intro Conectar    Ⓑ / Esc Volver" : L"Ⓑ Volver", small, dim, W - u * 2.6f, H - u * 2.6f, 2);
}
} // namespace

extern "C" int lobby_is_open(void) { return st != Off; }
static DWORD t_open;
extern "C" void lobby_open(void) {
    if (st != Off) return;
    t_open = GetTickCount(); fprintf(stderr, "[lobby] open\n");
    if (!cs_ok) { InitializeCriticalSection(&cs); cs_ok = true; }
    msg[0] = 0; rsel = 0; st = Root; InterlockedExchange(&dirty, 1);
    if (!dip[0]) { char p[MAX_PATH]; ip_file(p); if (FILE* f = fopen(p, "r")) { if (fgets(dip, sizeof dip, f)) dip[strcspn(dip, "\r\n ")] = 0; fclose(f); } }
}
static void stop_thread() {
    if (st == Hosting) { InterlockedExchange(&want_unhost, 1); Sleep(150); }
    InterlockedExchange(&want_quit, 1); if (th) { WaitForSingleObject(th, 2000); CloseHandle(th); th = nullptr; }
}
static void start(St s) {
    stop_thread(); nrooms = 0; sel = 0; msg[0] = 0; want_quit = want_host = want_unhost = want_join = 0; st = s;
    if (s == DHost) list_ips();
    th = CreateThread(nullptr, 0, s == Connecting ? net_thread : direct_thread, nullptr, 0, nullptr); InterlockedExchange(&dirty, 1);
}
static void lobby_close() { fprintf(stderr, "[lobby] close\n"); stop_thread(); st = Off; InterlockedExchange(&dirty, 1); }
static void to_root() { stop_thread(); msg[0] = 0; st = Root; InterlockedExchange(&dirty, 1); }
// vk-style navigation from keyboard / pad (menu.cpp routes input here while the lobby is open)
extern "C" void lobby_nav(int vk);
extern "C" void lobby_nav(int vk) {
    if (GetTickCount() - t_open < 400) return;   // the press that opened the lobby must not also pick an option
    if (st == Root) {
        const int n = cfg_lobby[0] ? 3 : 2;
        switch (vk) {
        case VK_ESCAPE: case VK_BACK: lobby_close(); return;
        case VK_UP: rsel = (rsel + n - 1) % n; break;
        case VK_DOWN: rsel = (rsel + 1) % n; break;
        case VK_RETURN: case VK_SPACE: if (rsel == 0) start(DHost); else if (rsel == 1) st = DEdit; else start(Connecting); break;
        default: return;
        }
        InterlockedExchange(&dirty, 1); return;
    }
    if (st == DEdit) {
        size_t L = strlen(dip); static const char cyc[] = "0123456789.";
        if (vk == VK_ESCAPE) st = Root;
        else if (vk == VK_RETURN || vk == VK_SPACE) { if (L) start(DJoin); }
        else if (vk == VK_BACK || vk == VK_LEFT || vk == VK_DELETE) { if (L) dip[L - 1] = 0; }
        else if (vk == 'V' && (GetKeyState(VK_CONTROL) & 0x8000)) {
            if (OpenClipboard(nullptr)) { if (HANDLE h = GetClipboardData(CF_TEXT)) if (const char* t = (const char*)GlobalLock(h)) { dip[0] = 0; L = 0;
                for (; *t && L < sizeof dip - 1; ++t) if ((*t >= '0' && *t <= '9') || *t == '.' || *t == ':') dip[L++] = *t; dip[L] = 0; GlobalUnlock(h); } CloseClipboard(); }
        }
        else if (L < 21 && ((vk >= '0' && vk <= '9') || (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) || vk == VK_OEM_PERIOD || vk == VK_DECIMAL)) {
            dip[L] = vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9 ? char('0' + vk - VK_NUMPAD0) : (vk == VK_OEM_PERIOD || vk == VK_DECIMAL) ? '.' : char(vk); dip[L + 1] = 0; }
        else if (vk == VK_RIGHT) { if (L < 21) { dip[L] = '0'; dip[L + 1] = 0; } }
        else if (vk == VK_UP || vk == VK_DOWN) { if (!L) { dip[0] = '0'; dip[1] = 0; L = 1; } const char* c = strchr(cyc, dip[L - 1]); int i = c ? int(c - cyc) : 0; dip[L - 1] = cyc[(i + (vk == VK_UP ? 1 : 10)) % 11]; }
        else return;
        InterlockedExchange(&dirty, 1); return;
    }
    if (st == DHost || st == DJoin) { if (vk == VK_ESCAPE || vk == VK_BACK) to_root(); else if ((vk == VK_RETURN || vk == VK_SPACE) && st == DHost) {} InterlockedExchange(&dirty, 1); return; }
    if (st == Failed && back_to == Off && (vk == VK_ESCAPE || vk == VK_BACK || vk == VK_RETURN || vk == VK_SPACE)) { to_root(); return; }
    switch (vk) {
    case VK_ESCAPE: case VK_BACK:
        if (st == Hosting) InterlockedExchange(&want_unhost, 1); else if (st != Matched) to_root(); break;
    case VK_UP: if (st == List) sel = (sel + nrooms) % (nrooms + 1); break;
    case VK_DOWN: if (st == List) sel = (sel + 1) % (nrooms + 1); break;
    case VK_RETURN: case VK_SPACE:
        if (st == Failed) { to_root(); break; }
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
        if (au && !g_net && st == Off && GetTickCount() - t0 > 15000) { t0 = GetTickCount() + 3600000; lobby_open();
            if (au[0] == 'd' && au[1] == 'h') start(DHost); else if (au[0] == 'd') { snprintf(dip, sizeof dip, "%s", au + 1); start(DJoin); } else if (au[0] != 'r') start(Connecting); }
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
