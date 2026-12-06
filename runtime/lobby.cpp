// Online lobby (opened from the game's "Nintendo Wi-Fi Connection" menu entry, renamed ONLINE ROLLBACK).
// Direct games: the host shows room codes (its IPs scrambled, like the old Jugar_online.bat), the guest types one.
// If the routers block the first packet, the guest shows a reply code that the host types, and the host punches
// through (UDP hole punching). Once both see each other, both games restart in online mode (net.c, rollback).
// Optional room-list server (tools/lobby) when tvc.ini has lobby=. Drawn in the style of the game's dialogs.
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
void net_mkcode(uint32_t ip, uint16_t port, char* o);
int net_rdcode(const char* s, uint32_t* ip, uint16_t* port);
void cfg_set_str(const char* key, const char* val);
}
using Gdiplus::Color; using Gdiplus::RectF; using Gdiplus::PointF;

namespace {
enum St { Off, Root, DHost, DReply, DEdit, DName, DJoin, Connecting, List, Hosting, Joining, Matched, Failed };
constexpr int DPORT = 7777, JPORT = 7778;   // host listens on 7777; the guest uses 7778 in the lobby and in the game
volatile St st = Off;
volatile LONG dirty = 1;
CRITICAL_SECTION cs; bool cs_ok;
int rsel;
char dip[48];                 // code (or IP) typed by the guest
char rbuf[24];                // reply code typed by the host
char nbuf[LB_NAME];           // name being edited
wchar_t codes[6][80]; int ncodes;   // host: room codes to show
char my_reply[16];            // guest: own reply code (STUN mapping), shown when the direct attempt fails
volatile LONG show_reply;
volatile LONG punch_set; sockaddr_in punch_to; char punch_code[16];
wchar_t peer_name[LB_NAME + 1];
LbRoom rooms[LB_MAXROOMS]; int nrooms; int sel;          // server rooms: row 0 = "Crear sala"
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

// ---------- direct games ----------
#pragma pack(push, 1)
struct DProbe { char m[4]; uint64_t key; char name[LB_NAME]; };   // "TVCQ" ask, "TVCA" accept, "TVCX" other version, "TVCP" punch
#pragma pack(pop)
void utf8w(const char* s, wchar_t* o, int n) { char t[LB_NAME + 1] = {}; memcpy(t, s, LB_NAME); MultiByteToWideChar(CP_UTF8, 0, t, -1, o, n); }

// public address of a UDP socket as seen from the internet (STUN binding request)
int stun(SOCKET s, uint32_t* ip, uint16_t* port) {
    static const char* S[][2] = {{"stun.l.google.com", "19302"}, {"stun.cloudflare.com", "3478"}, {"stun1.l.google.com", "19302"}, {"global.stun.twilio.com", "3478"}, {"stun.nextcloud.com", "443"}};
    for (auto& sv : S) {
        addrinfo h = {}, *r = nullptr; h.ai_family = AF_INET; h.ai_socktype = SOCK_DGRAM; if (getaddrinfo(sv[0], sv[1], &h, &r) || !r) continue;
        uint8_t q[20] = {0, 1, 0, 0, 0x21, 0x12, 0xA4, 0x42}; for (int i = 8; i < 20; i++) q[i] = (uint8_t)rand();
        for (int t = 0; t < 2; t++) {
            sendto(s, (const char*)q, 20, 0, r->ai_addr, (int)r->ai_addrlen);
            DWORD t0 = GetTickCount();
            while (GetTickCount() - t0 < 600) {
                fd_set fs; FD_ZERO(&fs); FD_SET(s, &fs); timeval tv = {0, 100000}; if (select(0, &fs, nullptr, nullptr, &tv) <= 0) continue;
                uint8_t b[512]; sockaddr_in f; int fl = sizeof f; int n = recvfrom(s, (char*)b, sizeof b, 0, (sockaddr*)&f, &fl);
                if (n < 20 || b[0] != 1 || b[1] != 1 || memcmp(b + 8, q + 8, 12)) continue;
                for (int o = 20; o + 8 <= n;) { int ty = b[o] << 8 | b[o + 1], ln = b[o + 2] << 8 | b[o + 3];
                    if (ty == 0x20 && ln >= 8) { *port = (uint16_t)((b[o + 6] << 8 | b[o + 7]) ^ 0x2112); *ip = ((uint32_t)b[o + 8] << 24 | b[o + 9] << 16 | b[o + 10] << 8 | b[o + 11]) ^ 0x2112A442u; freeaddrinfo(r); return 1; }
                    o += 4 + ((ln + 3) & ~3); }
            }
        }
        freeaddrinfo(r);
    }
    return 0;
}
void add_code(const wchar_t* label, uint32_t ip, uint16_t port) {
    if (ncodes >= 6) return; char c[16]; net_mkcode(ip, port, c);
    swprintf(codes[ncodes++], 80, L"%hs     %ls", c, label); InterlockedExchange(&dirty, 1);
}
void local_codes() {
    char hn[256]; if (gethostname(hn, sizeof hn)) return;
    addrinfo hints = {}, *r = nullptr; hints.ai_family = AF_INET; if (getaddrinfo(hn, nullptr, &hints, &r)) return;
    for (addrinfo* a = r; a; a = a->ai_next) {
        uint32_t ip = ntohl(((sockaddr_in*)a->ai_addr)->sin_addr.s_addr); if ((ip >> 24) == 127 || (ip >> 16) == 0xA9FE) continue;
        add_code((ip >> 24) == 26 ? L"(Radmin VPN)" : (ip >> 24) == 25 ? L"(Hamachi)" : ((ip >> 24) == 10 || (ip >> 16) == 0xC0A8 || (ip >> 20) == 0xAC1) ? L"(misma red / VPN)" : L"", ip, DPORT);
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
// typed text -> address: a room code, or a plain IP[:port]
int parse_target(const char* t, sockaddr_in* to) {
    to->sin_family = AF_INET; uint32_t ip; uint16_t port;
    if (strchr(t, '.')) { char h[48]; snprintf(h, sizeof h, "%s", t); int p = DPORT; if (char* c = strchr(h, ':')) { p = atoi(c + 1); *c = 0; }
        to->sin_addr.s_addr = inet_addr(h); to->sin_port = htons((uint16_t)p); return to->sin_addr.s_addr != INADDR_NONE && h[0]; }
    if (!net_rdcode(t, &ip, &port)) return 0;
    to->sin_addr.s_addr = htonl(ip); to->sin_port = htons(port); return 1;
}
DWORD WINAPI direct_thread(void*) {
    WSADATA w; WSAStartup(MAKEWORD(2, 2), &w);
    const bool host = st == DHost; const uint64_t key = net_key();
    sk = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in a = {}; a.sin_family = AF_INET;
    if (host && !getenv("TVC_NOFW")) fw_rule();   // TVC_NOFW: tests
    a.sin_port = htons(host ? DPORT : JPORT);
    if (bind(sk, (sockaddr*)&a, sizeof a)) {
        if (host) { set_msg(L"No se pudo abrir el puerto 7777 (¿hay otra partida abierta?)."); st = Failed; closesocket(sk); sk = INVALID_SOCKET; return 0; }
        a.sin_port = 0; bind(sk, (sockaddr*)&a, sizeof a);
    }
    sockaddr_in to = {};
    if (!host && !parse_target(dip, &to)) { set_msg(L"Ese código no es válido."); st = Failed; closesocket(sk); sk = INVALID_SOCKET; return 0; }
    fprintf(stderr, "[lobby] direct %s %s\n", host ? "host" : "join", host ? "" : dip);
    if (host) local_codes();
    {   // internet code (host) / reply code (guest)
        uint32_t ip; uint16_t port;
        if (stun(sk, &ip, &port)) { if (host) add_code(L"(internet)", ip, port); else { net_mkcode(ip, port, my_reply); InterlockedExchange(&dirty, 1); } }
        else if (host) { set_msg(L"Sin respuesta de internet: solo valen los códigos de red local / VPN."); }
    }
    DProbe me = {{'T', 'V', 'C', 'Q'}, key, {0}}; memcpy(me.name, cfg_name, LB_NAME);
    DWORD t0 = GetTickCount(), tq = 0;
    while (!want_quit) {
        const DWORD now = GetTickCount();
        if (now - tq > 300) { tq = now;
            if (!host) { me.m[3] = 'Q'; sendto(sk, (char*)&me, sizeof me, 0, (sockaddr*)&to, sizeof to); if (now - t0 > 4000 && my_reply[0] && !show_reply) { InterlockedExchange(&show_reply, 1); InterlockedExchange(&dirty, 1); } }
            else if (punch_set) { me.m[3] = 'P'; sendto(sk, (char*)&me, sizeof me, 0, (sockaddr*)&punch_to, sizeof punch_to); }
        }
        if (!host && now - t0 > 180000) { set_msg(L"No responde. ¿Tu rival ha elegido \"Crear partida\"? Revisad el código."); st = Failed; break; }
        fd_set fs; FD_ZERO(&fs); FD_SET(sk, &fs); timeval tv = {0, 100000};
        if (select(0, &fs, nullptr, nullptr, &tv) <= 0) continue;
        DProbe b; sockaddr_in f; int fl = sizeof f; int n = recvfrom(sk, (char*)&b, sizeof b, 0, (sockaddr*)&f, &fl);
        if (n != (int)sizeof b || memcmp(b.m, "TVC", 3)) continue;
        if (host && b.m[3] == 'Q') {
            DProbe r = me; r.m[3] = b.key == key ? 'A' : 'X';
            for (int i = 0; i < 5; ++i) sendto(sk, (char*)&r, sizeof r, 0, (sockaddr*)&f, sizeof f);
            if (b.key != key) { set_msg(L"Tu rival tiene otra versión del juego o del port."); continue; }
            utf8w(b.name, peer_name, LB_NAME + 1); wchar_t t[160]; swprintf(t, 160, L"¡Rival encontrado: %ls! Preparando el combate online...", peer_name); set_msg(t); Sleep(1200);
            closesocket(sk); sk = INVALID_SOCKET; wchar_t ar[96];
            if (punch_set) swprintf(ar, 96, L"--host %d --lan --punch %hs", DPORT, punch_code); else swprintf(ar, 96, L"--host %d --lan", DPORT);
            relaunch_with(ar); return 0;
        }
        if (!host && b.m[3] == 'P' && f.sin_addr.s_addr == to.sin_addr.s_addr) to = f;   // host punched us: answer from where it came
        if (!host && f.sin_addr.s_addr == to.sin_addr.s_addr) {
            if (b.m[3] == 'X') { set_msg(L"Tu rival tiene otra versión del juego o del port."); st = Failed; break; }
            if (b.m[3] == 'A') {
                char p[MAX_PATH]; ip_file(p); if (FILE* fo = fopen(p, "w")) { fputs(dip, fo); fclose(fo); }
                utf8w(b.name, peer_name, LB_NAME + 1); wchar_t t[160]; swprintf(t, 160, L"¡Conectado con %ls! Preparando el combate online...", peer_name); set_msg(t); Sleep(800);
                const uint32_t ip = ntohl(f.sin_addr.s_addr); const int port = ntohs(f.sin_port);
                closesocket(sk); sk = INVALID_SOCKET; wchar_t ar[128];
                swprintf(ar, 128, L"--join %u.%u.%u.%u:%d --lan --lport %d", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255, port, JPORT);
                relaunch_with(ar); return 0;
            }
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
                LbMatch* m = (LbMatch*)b; token = m->token; role = m->role; utf8w(m->peer, peer, LB_NAME + 1); st = Matched;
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
    Gdiplus::SolidBrush bg(Color(242, 28, 28, 32)); g.FillPath(&bg, &p);
    Gdiplus::LinearGradientBrush lg(PointF(0, y), PointF(0, y + h), Color(255, 238, 240, 244), Color(255, 120, 124, 132));
    Gdiplus::Pen outer(&lg, u * 0.45f); g.DrawPath(&outer, &p);
    Gdiplus::GraphicsPath p2; rr(p2, x + u * 0.55f, y + u * 0.55f, w - u * 1.1f, h - u * 1.1f, u * 0.8f);
    Gdiplus::Pen inner(Color(160, 200, 204, 212), u * 0.12f); g.DrawPath(&inner, &p2);
    Gdiplus::SolidBrush stud(Color(255, 220, 222, 228));
    const float s = u * 0.55f; const float cx[2] = {x, x + w}, cy[2] = {y, y + h};
    for (float ax : cx) for (float ay : cy) { PointF d[4] = {PointF(ax, ay - s), PointF(ax + s, ay), PointF(ax, ay + s), PointF(ax - s, ay)}; g.FillPolygon(&stud, d, 4); }
}
void bar(Gdiplus::Graphics& g, float x, float y, float w, float h, bool on) {
    if (on) { Gdiplus::LinearGradientBrush b(PointF(x, 0), PointF(x + w, 0), Color(255, 46, 44, 160), Color(255, 104, 100, 210)); g.FillRectangle(&b, x, y, w, h); }
    else { Gdiplus::SolidBrush b(Color(70, 60, 60, 90)); g.FillRectangle(&b, x, y, w, h); }
}
int root_rows() { return cfg_lobby[0] ? 4 : 3; }

void draw(int W, int H, uint32_t* out) {
    Gdiplus::Bitmap bm(W, H, W * 4, PixelFormat32bppPARGB, (BYTE*)out);
    Gdiplus::Graphics g(&bm); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias); g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    g.Clear(Color(0, 0, 0, 0));
    const float u = H / 30.f;
    frame(g, u, u, W - 2 * u, H - 2 * u, u);
    Gdiplus::FontFamily ff(L"Arial");
    Gdiplus::Font title(&ff, u * 1.5f, Gdiplus::FontStyleBoldItalic, Gdiplus::UnitPixel), body(&ff, u * 0.95f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel),
        small(&ff, u * 0.75f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel), big(&ff, u * 1.25f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    const Color white(255, 245, 246, 250), dim(255, 160, 164, 176), cyan(255, 120, 220, 255), yellow(255, 255, 220, 110);
    txt(g, L"ONLINE ROLLBACK", title, white, u * 2.6f, u * 3.2f, 0);
    { wchar_t wn[LB_NAME + 1], nm[64]; utf8w(cfg_name, wn, LB_NAME + 1); swprintf(nm, 64, L"Jugador: %ls", wn); txt(g, nm, small, dim, W - u * 2.6f, u * 3.2f, 2); }
    Gdiplus::Pen sep(Color(120, 200, 204, 212), u * 0.08f); g.DrawLine(&sep, u * 2.4f, u * 4.6f, W - u * 2.4f, u * 4.6f);
    const float lx = u * 2.6f, lw = W - u * 5.2f, rh = u * 1.7f; float y = u * 5.6f;
    Gdiplus::StringFormat sf; Gdiplus::SolidBrush hb(dim);
    if (st == Root || st == DEdit || st == DName) {
        for (int i = 0; i < root_rows(); ++i) {
            const bool on = i == rsel; bar(g, lx, y, lw, rh * 0.86f, on);
            wchar_t t[128];
            if (i == 0) wcscpy(t, L"Crear partida");
            else if (i == 1) { if (st == DEdit) swprintf(t, 128, L"Código de sala:  %hs_", dip); else if (dip[0]) swprintf(t, 128, L"Unirse con código   (último: %hs)", dip); else wcscpy(t, L"Unirse con código"); }
            else if (i == 2) { wchar_t wn[LB_NAME + 1]; utf8w(st == DName ? nbuf : cfg_name, wn, LB_NAME + 1); swprintf(t, 128, st == DName ? L"Tu nombre:  %ls_" : L"Nombre:  %ls", wn); }
            else wcscpy(t, L"Salas online (servidor)");
            txt(g, t, body, on ? white : cyan, lx + u, y + rh * 0.43f, 0); y += rh;
        }
        y += rh * 0.4f;
        const wchar_t* help = st == DEdit ? L"Escribe el código que te ha pasado tu rival (teclado o Ctrl+V). También vale una IP."
            : st == DName ? L"Escribe tu nombre (máximo 15 letras) y pulsa Intro. Con mando: arriba/abajo cambia la letra, derecha añade, izquierda borra."
            : rsel == 0 ? L"Te dará un código de sala para pasárselo a tu rival. Si no conectáis, usad Radmin VPN o Hamachi y el código marcado como tal."
            : rsel == 1 ? L"Escribe el código de sala de tu rival." : rsel == 2 ? L"El nombre que verá tu rival." : L"Lista de salas en el servidor del lobby.";
        g.DrawString(help, -1, &small, RectF(lx, y, lw, rh * 2.4f), &sf, &hb);
    }
    if (st == DHost || st == DReply) {
        txt(g, L"Esperando a tu rival...  Pásale uno de estos códigos de sala:", body, white, lx, y + rh * 0.43f, 0); y += rh * 1.2f;
        for (int i = 0; i < ncodes; ++i) { txt(g, codes[i], big, yellow, lx + u, y + rh * 0.4f, 0); y += rh * 1.05f; }
        if (!ncodes) { txt(g, L"Buscando tus direcciones...", small, dim, lx + u, y + rh * 0.4f, 0); y += rh; }
        y += rh * 0.3f;
        bar(g, lx, y, lw, rh * 0.86f, true);
        wchar_t t[128];
        if (st == DReply) swprintf(t, 128, L"Código de respuesta de tu rival:  %hs_", rbuf);
        else if (punch_set) swprintf(t, 128, L"Conectando con el código de respuesta %hs...  (OK para cambiarlo)", punch_code);
        else wcscpy(t, L"¿No conecta? OK: escribir el código de respuesta de tu rival");
        txt(g, t, body, white, lx + u, y + rh * 0.43f, 0);
    }
    if (st == DJoin) {
        wchar_t t[128]; swprintf(t, 128, L"Conectando con la sala %hs...", dip); txt(g, t, body, white, lx, y + rh * 0.43f, 0); y += rh * 1.6f;
        if (show_reply) {
            g.DrawString(L"Si no conecta en unos segundos, pásale a tu rival este código de respuesta (él lo escribe en su pantalla):", -1, &small, RectF(lx, y, lw, rh * 1.6f), &sf, &hb); y += rh * 1.3f;
            wchar_t c[32]; swprintf(c, 32, L"%hs", my_reply); txt(g, c, big, yellow, lx + u, y + rh * 0.4f, 0);
        }
    }
    if (st == List || st == Hosting || st == Joining) {
        EnterCriticalSection(&cs);
        const int vis = 11; int first = std::max(0, std::min(sel - vis / 2, nrooms + 1 - vis));
        for (int i = first; i < std::min(nrooms + 1, first + vis); ++i) {
            const bool on = i == sel && st == List;
            bar(g, lx, y, lw, rh * 0.86f, on);
            if (i == 0) txt(g, st == Hosting ? L"Cancelar mi sala" : L"+  Crear sala", body, on ? white : cyan, lx + u, y + rh * 0.43f, 0);
            else { wchar_t wn[LB_NAME + 1]; utf8w(rooms[i - 1].name, wn, LB_NAME + 1);
                txt(g, wn, body, white, lx + u, y + rh * 0.43f, 0); txt(g, L"Esperando rival", small, dim, lx + lw - u, y + rh * 0.43f, 2); }
            y += rh;
        }
        if (nrooms == 0 && st == List) txt(g, L"No hay salas abiertas. Crea una y espera a un rival.", small, dim, W / 2.f, y + rh, 1);
        LeaveCriticalSection(&cs);
        if (st == Hosting) { bar(g, lx, u * 5.6f, lw, rh * 0.86f, true); txt(g, L"Cancelar mi sala", body, white, lx + u, u * 5.6f + rh * 0.43f, 0); }
    }
    if (msg[0]) txt(g, msg, body, st == Failed ? Color(255, 255, 120, 110) : white, W / 2.f, H - u * 5.0f, 1);
    if (st == Connecting) txt(g, L"Conectando con el servidor...", body, white, W / 2.f, H / 2.f, 1);
    g.DrawLine(&sep, u * 2.4f, H - u * 3.6f, W - u * 2.4f, H - u * 3.6f);
    txt(g, st == DEdit || st == DName || st == DReply ? L"Intro / OK: Aceptar      Esc / Atrás: Cancelar" : L"✚ Elegir      OK / Intro: Aceptar      Atrás / Esc: Volver",
        small, dim, W - u * 2.6f, H - u * 2.6f, 2);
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
    InterlockedExchange(&want_quit, 1); if (th) { WaitForSingleObject(th, 3000); CloseHandle(th); th = nullptr; }
}
static void start(St s) {
    stop_thread(); nrooms = 0; sel = 0; msg[0] = 0; want_quit = want_host = want_unhost = want_join = 0;
    ncodes = 0; my_reply[0] = 0; show_reply = 0; punch_set = 0; rbuf[0] = 0; st = s;
    th = CreateThread(nullptr, 0, s == Connecting ? net_thread : direct_thread, nullptr, 0, nullptr); InterlockedExchange(&dirty, 1);
}
static void lobby_close() { fprintf(stderr, "[lobby] close\n"); stop_thread(); st = Off; InterlockedExchange(&dirty, 1); }
static void to_root() { stop_thread(); msg[0] = 0; st = Root; InterlockedExchange(&dirty, 1); }

// one-line text editor shared by the code / name / reply fields. Returns 1 if the key was used.
static int edit(char* b, size_t cap, int vk, bool name) {
    size_t L = strlen(b);
    static const char cyc_code[] = "0123456789.ABCDEFGHJKLMNPQRSTUVWXYZ", cyc_name[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_ ";
    const char* cyc = name ? cyc_name : cyc_code; const int nc = (int)strlen(cyc);
    if (vk == VK_BACK || vk == VK_LEFT || vk == VK_DELETE) { if (L) b[L - 1] = 0; return 1; }
    if (vk == 'V' && (GetKeyState(VK_CONTROL) & 0x8000)) {
        if (OpenClipboard(nullptr)) { if (HANDLE h = GetClipboardData(CF_TEXT)) if (const char* t = (const char*)GlobalLock(h)) { L = 0;
            for (; *t && L < cap - 1; ++t) if (isalnum((unsigned char)*t) || *t == '.' || *t == ':' || *t == '-' || (name && (*t == '_' || *t == ' '))) b[L++] = *t;
            b[L] = 0; GlobalUnlock(h); } CloseClipboard(); }
        return 1;
    }
    char c = 0;
    if (vk >= '0' && vk <= '9') c = char(vk);
    else if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) c = char('0' + vk - VK_NUMPAD0);
    else if (vk >= 'A' && vk <= 'Z') { const bool up = ((GetKeyState(VK_SHIFT) & 0x8000) != 0) != ((GetKeyState(VK_CAPITAL) & 1) != 0); c = char(name && !up ? vk + 32 : vk); }
    else if (vk == VK_OEM_PERIOD || vk == VK_DECIMAL) c = '.';
    else if (vk == VK_OEM_MINUS || vk == VK_SUBTRACT) c = name && (GetKeyState(VK_SHIFT) & 0x8000) ? '_' : '-';
    else if (vk == VK_SPACE && name) c = ' ';
    else if (vk == 0xBA && !name) c = ':';
    if (c) { if (L < cap - 1) { b[L] = c; b[L + 1] = 0; } return 1; }
    if (vk == VK_RIGHT) { if (L < cap - 1) { b[L] = cyc[0]; b[L + 1] = 0; } return 1; }
    if (vk == VK_UP || vk == VK_DOWN) {
        if (!L) { b[0] = cyc[0]; b[1] = 0; L = 1; }
        const char* p = strchr(cyc, b[L - 1]); int i = p ? int(p - cyc) : 0; b[L - 1] = cyc[(i + (vk == VK_UP ? 1 : nc - 1)) % nc]; return 1;
    }
    return 0;
}
// vk-style navigation from keyboard / pad (menu.cpp routes input here while the lobby is open)
extern "C" void lobby_nav(int vk);
extern "C" void lobby_nav(int vk) {
    if (GetTickCount() - t_open < 400) return;   // the press that opened the lobby must not also pick an option
    const bool ok = vk == VK_RETURN, back = vk == VK_ESCAPE;
    if (st == Root) {
        const int n = root_rows();
        if (back || vk == VK_BACK) { lobby_close(); return; }
        else if (vk == VK_UP) rsel = (rsel + n - 1) % n;
        else if (vk == VK_DOWN) rsel = (rsel + 1) % n;
        else if (ok || vk == VK_SPACE) { if (rsel == 0) start(DHost); else if (rsel == 1) st = DEdit; else if (rsel == 2) { memcpy(nbuf, cfg_name, LB_NAME); nbuf[LB_NAME - 1] = 0; st = DName; } else start(Connecting); }
        else return;
        InterlockedExchange(&dirty, 1); return;
    }
    if (st == DEdit) {
        if (back) st = Root;
        else if (ok) { if (dip[0]) start(DJoin); }
        else if (!edit(dip, 24, vk, false)) return;
        InterlockedExchange(&dirty, 1); return;
    }
    if (st == DName) {
        if (back) st = Root;
        else if (ok) { size_t L = strlen(nbuf); while (L && nbuf[L - 1] == ' ') nbuf[--L] = 0;
            if (L) { memcpy(cfg_name, nbuf, LB_NAME); cfg_name[LB_NAME - 1] = 0; cfg_set_str("online_name", cfg_name); } st = Root; }
        else if (!edit(nbuf, LB_NAME, vk, true)) return;
        InterlockedExchange(&dirty, 1); return;
    }
    if (st == DReply) {
        if (back) st = DHost;
        else if (ok) { uint32_t ip; uint16_t port;
            if (net_rdcode(rbuf, &ip, &port)) { punch_to.sin_family = AF_INET; punch_to.sin_addr.s_addr = htonl(ip); punch_to.sin_port = htons(port); snprintf(punch_code, sizeof punch_code, "%s", rbuf); InterlockedExchange(&punch_set, 1); msg[0] = 0; st = DHost; }
            else set_msg(L"Ese código de respuesta no es válido."); }
        else if (!edit(rbuf, 16, vk, false)) return;
        InterlockedExchange(&dirty, 1); return;
    }
    if (st == DHost) { if (back || vk == VK_BACK) to_root(); else if (ok || vk == VK_SPACE) { rbuf[0] = 0; st = DReply; } else return; InterlockedExchange(&dirty, 1); return; }
    if (st == DJoin) { if (back || vk == VK_BACK) to_root(); else return; InterlockedExchange(&dirty, 1); return; }
    if (st == Failed && (back || vk == VK_BACK || ok || vk == VK_SPACE)) { to_root(); return; }
    switch (vk) {
    case VK_ESCAPE: case VK_BACK:
        if (st == Hosting) InterlockedExchange(&want_unhost, 1); else if (st != Matched) to_root(); break;
    case VK_UP: if (st == List) sel = (sel + nrooms) % (nrooms + 1); break;
    case VK_DOWN: if (st == List) sel = (sel + 1) % (nrooms + 1); break;
    case VK_RETURN: case VK_SPACE:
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
    {   // test aid: TVC_LOBBYAUTO=dh (host) | d<code or ip> (join) | r (open only) | host | join (server rooms)
        static const char* au = getenv("TVC_LOBBYAUTO"); extern int g_net; static DWORD t0 = GetTickCount();
        if (au && !g_net && st == Off && GetTickCount() - t0 > 15000) { t0 = GetTickCount() + 3600000; lobby_open(); t_open = 0;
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
