// TvC Stars installer: one exe = this stub + appended zip (tools + source) + 16-byte trailer {u64 offset, u32 files, u32 'TVCS'}.
// Asks only for the user's game disc (ISO/RVZ/WIA/WBFS/GCZ/CISO) and a folder; builds the native PC version there with the bundled toolchain.
// Also: update (GitHub releases, or this installer's newer payload), uninstall, links. Uses only what Windows ships (tar.exe, WinHTTP).
// No game files are included. Build: clang++ -O2 -municode -mwindows installer.cpp -lgdiplus -lole32 -lshell32 -lwinhttp -ldwmapi -luuid -static
#define UNICODE
#define _WIN32_WINNT 0x0A00
#define WINVER 0x0A00
#define _UNICODE
#include <windows.h>
#include <windowsx.h>
#include <algorithm>
namespace Gdiplus { using std::min; using std::max; }
#include <gdiplus.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <winhttp.h>
#include <string>
#include <vector>
#include <mutex>
#include <atomic>
#include <cstdio>
#include <cstdint>
#include <cmath>
using namespace Gdiplus;
using std::wstring;

static const wchar_t* VER = L"0.4.3";
static const wchar_t* APP = L"TvC Stars";
static const wchar_t* GH_REPO = L"FRaccie/TvC-Stars";   // releases checked by the updater (fork)
static const wchar_t* URL_GH = L"https://github.com/FRaccie/TvC-Stars";
static const wchar_t* REG = L"Software\\TvC Stars";
static const wchar_t* REG_UN = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\TvC Stars";
static const float W = 920, H = 600;

// ---------- state ----------
static HWND hwnd; static float S = 1;
static wstring iso, iso_info, dest, inst_dir, inst_ver, me;
static int iso_ok = -1;                 // -1 none, 0 not supported, 1 ok
static uint64_t pay_off; static uint32_t pay_files;
enum { IDLE, WORK, DONE, FAIL } mode = IDLE; static bool want_hd = true;
static std::mutex mu; static wstring st_title, st_detail; static float prog = -1;   // -1 = indeterminate
static std::atomic<HANDLE> child{0}; static std::atomic<bool> cancel{false};
static wstring logpath; static FILE* glog;
static float mx = -1, my = -1; static int hot = -1, down = -1; static DWORD t0;
static bool auto_update, auto_install;
static bool launcher() { return !pay_off && !inst_dir.empty(); }   // installed stub (no payload): game launcher
static std::mutex nv_mu; static wstring new_ver;                    // newer release on GitHub, if any
static void play();

// ---------- command line mode (--prepare / --play / --probe): no window, progress as "@" lines on stdout ----------
// Used by launchers (Ember Games Launcher, RecompLauncher). Protocol: docs/FORK.md, "Installer command line".
static bool cli;                                 // no window, no registry, no shortcuts
static wstring tools_dir, src_dir, data_dir;     // --tools, --source, and a disc given as an extracted folder
static std::vector<wstring> cmake_args;          // --cmake -DNAME=value (all builds of one release must match)
static std::string disc_ids;                     // --disc-ids: the discs the caller accepts (empty: every supported one)
static HANDLE out_h = INVALID_HANDLE_VALUE, job;
static float out_prog = -2;
static std::string w2u(const wstring& s);
static void out(const std::string& line) {
    if (!cli || out_h == INVALID_HANDLE_VALUE) return;
    std::string l = line; for (char& c : l) if (c == '\n' || c == '\r') c = ' '; l += '\n';
    static std::mutex om; std::lock_guard<std::mutex> g(om); DWORD n; WriteFile(out_h, l.data(), (DWORD)l.size(), &n, 0);
}
static void out_progress(float p) {   // only real changes, so a compile does not flood the pipe
    if (p == out_prog || (p >= 0 && out_prog >= 0 && fabsf(p - out_prog) < 0.002f && p < 1)) return;
    out_prog = p; char b[32]; snprintf(b, sizeof b, "@progress %.3f", p < 0 ? -1.f : p); out(b);
}
static void set_status(const wstring& t, const wstring& d, float p) { { std::lock_guard<std::mutex> l(mu); st_title = t; st_detail = d; prog = p; } if (!d.empty()) out("@detail " + w2u(d)); out_progress(p); }
static void set_step(const char* id, const wstring& t, const wstring& d, float p) { out(std::string("@step ") + id + " " + w2u(t)); set_status(t, d, p); }
static void set_detail(const wstring& d) { { std::lock_guard<std::mutex> l(mu); st_detail = d; } out("@detail " + w2u(d)); }
static void set_prog(float p) { { std::lock_guard<std::mutex> l(mu); prog = p; } out_progress(p); }
static void logw(const char* s) { if (glog) { fputs(s, glog); fflush(glog); } }
static bool exists(const wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
static wstring u2w(const std::string& s) { int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, 0, 0); wstring w(n ? n - 1 : 0, 0); if (n) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n); return w; }
static std::string w2u(const wstring& s) { int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), -1, 0, 0, 0, 0); std::string o(n ? n - 1 : 0, 0); if (n) WideCharToMultiByte(CP_UTF8, 0, s.c_str(), -1, &o[0], n, 0, 0); return o; }
static int vcmp(const wstring& a, const wstring& b) { int x[3] = {}, y[3] = {}; swscanf(a.c_str(), L"%d.%d.%d", x, x + 1, x + 2); swscanf(b.c_str(), L"%d.%d.%d", y, y + 1, y + 2);
    for (int i = 0; i < 3; i++) if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1; return 0; }

// ---------- registry ----------
static wstring reg_get(const wchar_t* key, const wchar_t* name) { wchar_t b[1024]; DWORD n = sizeof b; if (RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_SZ, 0, b, &n) == ERROR_SUCCESS) return b; return L""; }
static void reg_set(HKEY k, const wchar_t* name, const wstring& v) { RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)v.c_str(), DWORD((v.size() + 1) * 2)); }
static void load_install() { inst_dir = reg_get(REG, L"InstallDir"); inst_ver = reg_get(REG, L"Version"); if (!inst_dir.empty() && !exists(inst_dir + L"\\TvC_Stars\\tvc.exe")) inst_dir.clear(), inst_ver.clear(); }

// ---------- disc probe ----------
static std::string iso_id, iso_state;   // the disc's ID and, for --probe / --prepare: ok, unsupported, not-tvc, not-wii, unreadable
static void probe_id(const char* id, double gb) {
    wchar_t t[200]; iso_id = id;
    bool known = !strcmp(id, "STKP08") || !strcmp(id, "STKE08") || !strcmp(id, "STKJ08");
    bool wanted = disc_ids.empty() || disc_ids.find(id) != std::string::npos;
    const wchar_t* region = id[3] == 'E' ? L"USA" : id[3] == 'J' ? L"Japan" : L"Europe";
    if (known && wanted) { iso_ok = 1; iso_state = "ok"; if (gb > 0) swprintf(t, 200, L"Tatsunoko vs. Capcom: Ultimate All-Stars · %ls · %.1f GB", region, gb); else swprintf(t, 200, L"Tatsunoko vs. Capcom: Ultimate All-Stars · %ls", region); }
    else if (known) { iso_state = "unsupported"; swprintf(t, 200, L"Version %hs (%ls) is not supported by this build; it needs %hs.", id, region, disc_ids.c_str()); }
    else if (!strncmp(id, "STK", 3)) { iso_state = "unsupported"; swprintf(t, 200, L"Version %hs: the European (STKP08), American (STKE08) and Japanese (STKJ08) versions are supported.", id); }
    else { iso_state = "not-tvc"; swprintf(t, 200, L"This disc (%hs) is not Tatsunoko vs. Capcom.", id); }
    iso_info = t;
}
// The data partition of an extracted disc: <folder>\sys\main.dol or <folder>\DATA\sys\main.dol (Dolphin's "Extract Entire Partition").
static wstring data_of(const wstring& f) { if (exists(f + L"\\sys\\main.dol")) return f; if (exists(f + L"\\DATA\\sys\\main.dol")) return f + L"\\DATA"; return L""; }
// The disc formats: ISO, RVZ and WIA (disc header copied at 0x58), WBFS (at 0x200) and CISO (first block at 0x8000) are
// read here at once. GCZ (compressed blocks) and anything else go through DolphinTool's "header", which reads every format
// Dolphin does; without DolphinTool yet (the full installer's tools are in its payload) a GCZ is checked when the build starts.
static const wchar_t* DISC_FORMATS = L"ISO, RVZ, WIA, WBFS, GCZ or CISO";
template <class F> static int run(const wstring& cmd, const wstring& cwd, F fn);
static bool vcrt_present(wstring& have);
static void cli_disc();
static bool iso_tool;                    // the ID is still to be read by DolphinTool (build() does it before anything else)
static wstring lower(wstring s) { for (auto& c : s) c = towlower(c); return s; }
static wstring dolphin_tool() {
    for (const wstring& d : {tools_dir, dest + L"\\tools"}) if (!d.empty() && exists(d + L"\\dolphin\\DolphinTool.exe")) return d + L"\\dolphin\\DolphinTool.exe";
    return L"";
}
// DolphinTool header -j: {"game_id":"STKP08",...}. False when it cannot read the file.
static bool probe_with_tool(const wstring& tool, double gb) {
    std::string js; int rc = run(L"\"" + tool + L"\" header -j -i \"" + iso + L"\"", L"", [&](const std::string& l) { js += l; });
    size_t p = js.find("\"game_id\":\""); if (rc != 0 || p == std::string::npos || js.size() < p + 17) return false;
    char id[7] = {}; memcpy(id, js.c_str() + p + 11, 6);
    for (char c : std::string(id)) if (!isalnum((unsigned char)c)) return false;
    iso_tool = false; probe_id(id, gb); return true;
}
static void probe_iso() {
    iso_ok = 0; iso_info = L"Cannot read the file."; iso_state = "unreadable"; iso_id.clear(); data_dir.clear(); iso_tool = false;
    DWORD a = GetFileAttributesW(iso.c_str());
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) {   // an extracted disc
        wstring d = data_of(iso); char id[7] = {};
        FILE* f = d.empty() ? 0 : _wfopen((d + L"\\sys\\boot.bin").c_str(), L"rb");
        if (!f) { iso_state = "not-wii"; iso_info = L"No sys\\main.dol in this folder: pick the extracted data partition (the folder with sys and files)."; return; }
        size_t n = fread(id, 1, 6, f); fclose(f); if (n != 6) return;
        data_dir = d; probe_id(id, 0); return;
    }
    wstring name = lower(iso), ext = name.substr(name.find_last_of(L".\\/") == wstring::npos ? name.size() : name.find_last_of(L".\\/"));
    // A split WBFS (name.wbfs + name.wbf1, name.wbf2, ...): one part is not a disc, and the parts are not read together here.
    bool part = ext.size() == 5 && ext.compare(0, 4, L".wbf") == 0 && iswdigit(ext[4]);
    if (part || (ext == L".wbfs" && exists(iso.substr(0, iso.size() - 1) + L"1"))) {
        iso_state = "split"; iso_info = L"This is a split WBFS image (.wbfs with .wbf1 parts). Join the parts or convert the disc to RVZ with Dolphin, then pick that file."; return; }
    FILE* f = _wfopen(iso.c_str(), L"rb"); if (!f) return;
    static unsigned char b[0x8400]; memset(b, 0, sizeof b); size_t n = fread(b, 1, sizeof b, f); _fseeki64(f, 0, SEEK_END); double gb = _ftelli64(f) / 1073741824.0; fclose(f);
    if (n == 0) { iso_info = L"The file is empty or cannot be read."; return; }
    bool raw = true; size_t o = 0;   // raw: the disc's own first bytes (ISO, CISO), where an NKit image leaves its mark
    if (!memcmp(b, "RVZ\x01", 4) || !memcmp(b, "WIA\x01", 4)) o = 0x58, raw = false; else if (!memcmp(b, "WBFS", 4)) o = 0x200, raw = false;
    else if (!memcmp(b, "CISO", 4)) { if (!b[8]) { iso_info = L"This CISO image does not start with the disc header: convert it to RVZ with Dolphin."; return; } o = 0x8000; }
    bool gcz = b[0] == 0x01 && b[1] == 0xC0 && b[2] == 0x0B && b[3] == 0xB1;
    bool nkit = name.find(L".nkit.") != wstring::npos;
    bool wii = n >= o + 0x60 && b[o + 0x18] == 0x5D && b[o + 0x19] == 0x1C && b[o + 0x1A] == 0x9E && b[o + 0x1B] == 0xA3;
    if (wii && raw && n >= o + 0x204 && !memcmp(b + o + 0x200, "NKIT", 4)) nkit = true;
    if (nkit) { iso_state = "nkit"; iso_info = L"NKit images are not supported: they can be missing parts of the disc. Dump the disc again as RVZ or ISO (Dolphin)."; return; }
    if (wii) { char id[7] = {}; memcpy(id, b + o, 6); probe_id(id, gb); return; }
    wstring tool = dolphin_tool();
    if (!tool.empty()) {
        if (probe_with_tool(tool, gb)) return;
        iso_state = "not-wii"; iso_info = wstring(L"DolphinTool cannot read this file as a disc image: it is damaged, encrypted in a way Dolphin does not know, or not a Wii disc (use ") + DISC_FORMATS + L").";
        return;
    }
    if (gcz && !cli) { iso_ok = 1; iso_state = "ok"; iso_tool = true; iso_info = L"GCZ image: the disc is checked when the install starts."; return; }   // the payload's DolphinTool reads it in build()
    if (gcz) { iso_state = "needs-tools"; iso_info = L"A GCZ image is read with DolphinTool: give --tools <folder>."; return; }
    iso_state = "not-wii"; iso_info = wstring(L"Not a Wii disc image (use ") + DISC_FORMATS + L").";
}

// ---------- processes ----------
// runs cmd hidden, feeds every output line to fn; returns exit code (-1 = could not start / cancelled)
template <class F> static int run(const wstring& cmd, const wstring& cwd, F fn) {
    SECURITY_ATTRIBUTES sa = {sizeof sa, 0, TRUE}; HANDLE rd, wr; if (!CreatePipe(&rd, &wr, &sa, 0)) return -1; SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si = {sizeof si}; si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE; si.hStdOutput = si.hStdError = wr; si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    static HANDLE nul = INVALID_HANDLE_VALUE; if (cli) { if (nul == INVALID_HANDLE_VALUE) nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, 0); si.hStdInput = nul; }   // never the caller's pipe
    PROCESS_INFORMATION pi; wstring c = cmd; { std::string l = "\n> " + w2u(cmd) + "\n"; logw(l.c_str()); }
    if (!CreateProcessW(0, &c[0], 0, 0, TRUE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, 0, cwd.empty() ? 0 : cwd.c_str(), &si, &pi)) { CloseHandle(rd); CloseHandle(wr); logw("(could not start)\n"); return -1; }
    CloseHandle(wr); child = pi.hProcess; std::string line; char buf[4096]; DWORD got;
    while (ReadFile(rd, buf, sizeof buf, &got, 0) && got) { if (glog) fwrite(buf, 1, got, glog);
        for (DWORD i = 0; i < got; i++) { char ch = buf[i]; if (ch == '\n' || ch == '\r') { if (!line.empty()) fn(line); line.clear(); } else line += ch; } }
    if (!line.empty()) fn(line); if (glog) fflush(glog);
    WaitForSingleObject(pi.hProcess, INFINITE); DWORD rc = 1; GetExitCodeProcess(pi.hProcess, &rc); child = 0; CloseHandle(pi.hProcess); CloseHandle(pi.hThread); CloseHandle(rd);
    return cancel ? -1 : (int)rc;
}
static int run0(const wstring& cmd, const wstring& cwd) { return run(cmd, cwd, [](const std::string&) {}); }
static void rmtree(const wstring& p) { if (!exists(p)) return; wstring z = p + L'\0'; SHFILEOPSTRUCTW op = {}; op.wFunc = FO_DELETE; op.pFrom = z.c_str(); op.fFlags = FOF_NO_UI; SHFileOperationW(&op); }
static bool copytree(const wstring& s, const wstring& d) { CreateDirectoryW(d.c_str(), 0); WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((s + L"\\*").c_str(), &fd); if (h == INVALID_HANDLE_VALUE) return false; bool ok = true;
    do { wstring n = fd.cFileName; if (n == L"." || n == L"..") continue; if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ok &= copytree(s + L"\\" + n, d + L"\\" + n); else ok &= !!CopyFileW((s + L"\\" + n).c_str(), (d + L"\\" + n).c_str(), FALSE); } while (FindNextFileW(h, &fd));
    FindClose(h); return ok; }
static void shortcut(const wstring& lnk, const wstring& target, const wstring& dir, const wstring& args, const wstring& icon) {
    IShellLinkW* s = 0; if (FAILED(CoCreateInstance(CLSID_ShellLink, 0, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&s))) return;
    s->SetPath(target.c_str()); s->SetWorkingDirectory(dir.c_str()); if (!args.empty()) s->SetArguments(args.c_str()); if (!icon.empty()) s->SetIconLocation(icon.c_str(), 0);
    IPersistFile* pf = 0; if (SUCCEEDED(s->QueryInterface(IID_IPersistFile, (void**)&pf))) { pf->Save(lnk.c_str(), TRUE); pf->Release(); } s->Release(); }
static wstring known(REFKNOWNFOLDERID id) { wchar_t* p = 0; wstring r; if (SUCCEEDED(SHGetKnownFolderPath(id, 0, 0, &p))) r = p; CoTaskMemFree(p); return r; }

// ---------- build progress: phases, elapsed time, ETA ----------
// The build is a row of phases, each with the seconds it took on DEV (16 threads, the release build tools; install.log's
// "build times" line records every build's own). What is left is the sum of the phases still to come, at the speed this
// PC has shown so far (the finished phases against their DEV times), plus what is left of the current one:
// - disc: the bytes written against the data partition's size;
// - compile: the recompiled game code (gen\rc_*.c) sets its length: each file takes about RC_SECS_PER_MB seconds per MB
//   on one thread, the largest one ends last (the rest runs beside it on the other threads, or after it on few). The
//   seconds per MB are learned from each file as ninja reports it finished ("[n/N]" lines come at the end of an object);
// - link: starts when every object is done;
// - the others: their DEV time at this PC's speed.
// The overall fraction is elapsed / (elapsed + left); the ETA is "left", smoothed so it does not jump. Protocol:
// docs/FORK.md, "@phase".
struct Phase { const char* id; double ref; };
static const Phase PHASES[] = {{"tools", 10}, {"source", 0.5}, {"disc", 6}, {"check", 0.3}, {"translate", 8.5}, {"configure", 3}, {"compile", 150}, {"link", 1.5}, {"setup", 1.5}};
enum { PH_N = sizeof PHASES / sizeof *PHASES };
static const double DISC_BYTES = 1453842302;  // the extracted data partition of STKP08 (the others are about the same size)
static const double RC_SECS_PER_MB = 10;      // one gen\rc_*.c object on DEV (the largest, 15 MB, ends the compile)
static std::mutex pm; static bool ph_on[PH_N]; static int ph_cur = -1; static float ph_frac; static double ph_t0, ph_start, ph_secs[PH_N];
static double eta = -1, eta_at, eta_logged, eta_at60 = -1; static float ph_shown; static wstring st_time; static std::atomic<bool> ph_tick{false}; static HANDLE ph_thread;
static wstring ph_dir;
struct RcFile { std::string name; double mb; bool done; };
static std::vector<RcFile> rc_files; static double rc_spm; static int ph_slots = 1;   // compile: the files, seconds per MB seen, ninja's jobs
static double now_s() { return GetTickCount64() / 1000.0; }
static int ph_index(const char* id) { for (int i = 0; i < PH_N; i++) if (!strcmp(PHASES[i].id, id)) return i; return -1; }
static std::string fmt_secs(double s) { char b[32]; int m = (int)(s / 60); snprintf(b, sizeof b, "%d:%02d", m, (int)s - m * 60); return b; }
// This PC against DEV: the finished phases' time against their DEV time (1 until a few seconds are known). Damped (square
// root): those phases are short and single-threaded, so a moment of load elsewhere slows them far more than the compile.
static double ph_speed() {
    double ref = 0, real = 0; for (int i = 0; i < ph_cur; i++) if (ph_on[i] && strcmp(PHASES[i].id, "tools")) { ref += PHASES[i].ref; real += ph_secs[i]; }
    return ref >= 5 ? sqrt(std::min(5.0, std::max(0.3, real / ref))) : 1;
}
// The seconds the compile takes in all, from what is known now.
static double compile_total(double speed) {
    if (rc_files.empty()) return PHASES[ph_index("compile")].ref * speed;
    // A file's time per MB is an upper bound (it may have waited for a thread): it can only lower the usual rate.
    double prior = RC_SECS_PER_MB * speed, spm = rc_spm > 0 ? std::min(rc_spm, prior) : prior, biggest = 0, sum = 0;
    for (auto& f : rc_files) { sum += f.mb; if (!f.done) biggest = std::max(biggest, f.mb); }
    return std::max(spm * biggest, spm * sum / std::max(1, ph_slots)) + 3;
}
// Seconds left in phase i (the current one: from its own progress), and in all.
static double ph_left_locked(double t, double* cur_left) {
    double speed = ph_speed(), left = 0;
    for (int i = std::max(0, ph_cur); i < PH_N; i++) {
        if (!ph_on[i]) continue;
        const char* id = PHASES[i].id; double whole = !strcmp(id, "compile") ? compile_total(speed) : PHASES[i].ref * speed;
        if (i != ph_cur) { left += whole; continue; }
        double in = t - ph_t0, l;
        if (!strcmp(id, "disc") && ph_frac > 0.05f) l = in * (1 - ph_frac) / ph_frac;
        else l = std::max(whole - in, 0.0);
        // Past its expected time (a slower or busy PC): what is left grows with what it has taken, never a fixed floor.
        l = std::max(l, (!strcmp(id, "compile") || !strcmp(id, "link") ? 0.15 : 0.1) * in);
        l = std::max(l, 0.5);
        if (cur_left) *cur_left = l;
        left += l;
    }
    return left;
}
// Called with pm held: the overall fraction, the elapsed time and the smoothed ETA, out as @progress and @phase.
static void ph_report_locked() {
    if (ph_cur < 0) return;
    double t = now_s(), el = t - ph_start, cur_left = 0, raw = ph_left_locked(t, &cur_left);
    double in = t - ph_t0; float pf = !strcmp(PHASES[ph_cur].id, "disc") ? ph_frac : (float)(in / std::max(0.1, in + cur_left));
    ph_frac = std::max(ph_frac, std::min(0.99f, pf));
    float f = (float)(el / std::max(0.1, el + raw)); ph_shown = std::max(ph_shown, std::min(0.99f, f));
    if (el < 10) eta = -1;
    else if (eta < 0) eta = raw;
    else { double pred = std::max(0.0, eta - (t - eta_at)); eta = pred + (raw < pred ? 0.4 : 0.12) * (raw - pred); }   // quicker down than up
    eta_at = t;
    if (eta_at60 < 0 && el >= 60 && eta >= 0) eta_at60 = el + eta;
    if (el - eta_logged >= 15 && eta >= 0) { eta_logged = el; char b[200]; snprintf(b, sizeof b, "\n[progress] %s elapsed, %s, %.0f%%, about %.0f s left: %.0f s in all\n", fmt_secs(el).c_str(), PHASES[ph_cur].id, ph_shown * 100, eta, el + eta); logw(b); }
    char b[96]; snprintf(b, sizeof b, "@phase %s %.3f %.0f %.0f", PHASES[ph_cur].id, ph_frac, el, eta < 0 ? -1.0 : eta); out(b);
    wstring tm = L"Elapsed " + u2w(fmt_secs(el)) + (eta < 0 ? wstring(L"  ·  estimating…") : L"  ·  about " + std::to_wstring(std::max(1, (int)ceil(eta / 60))) + L" min left");
    { std::lock_guard<std::mutex> l(mu); st_time = tm; prog = ph_shown; }
    out_progress(ph_shown);
}
static void ph_progress(float f) { std::lock_guard<std::mutex> g(pm); ph_frac = std::max(ph_frac, std::min(1.f, f)); }
static void ph_begin(const char* id) {
    std::lock_guard<std::mutex> g(pm); double t = now_s(); int i = ph_index(id); if (i < 0) return;
    if (ph_cur >= 0) ph_secs[ph_cur] += t - ph_t0; else ph_start = t;
    ph_on[i] = true; ph_cur = i; ph_frac = 0; ph_t0 = t; ph_report_locked();
}
// compile: the gen\rc_*.c files and their sizes, before ninja starts.
static void ph_compile_files(const wstring& gen) {
    std::lock_guard<std::mutex> g(pm); rc_files.clear(); rc_spm = 0;
    WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((gen + L"\\rc_*.c").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) { do rc_files.push_back({w2u(fd.cFileName), (((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow) / 1048576.0, false}); while (FindNextFileW(h, &fd)); FindClose(h); }
    SYSTEM_INFO si; GetSystemInfo(&si); ph_slots = (int)si.dwNumberOfProcessors + 2;   // ninja's default -j
}
// compile: ninja said this object is done. A recompiled file tells the seconds per MB (an upper bound: it may have waited).
static void ph_object_done(const std::string& line) {
    std::lock_guard<std::mutex> g(pm); double in = now_s() - ph_t0;
    for (auto& f : rc_files) if (!f.done && line.find("/" + f.name + ".obj") != std::string::npos) {
        f.done = true; double spm = in / std::max(0.05, f.mb);
        double biggest = 0; for (auto& x : rc_files) biggest = std::max(biggest, x.mb);
        if (f.mb >= 0.4 * biggest && (rc_spm <= 0 || spm < rc_spm)) rc_spm = spm;   // small files wait for threads; only large ones tell
    }
}
static uint64_t dir_bytes(const wstring& d) { uint64_t n = 0; WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((d + L"\\*").c_str(), &fd); if (h == INVALID_HANDLE_VALUE) return 0;
    do { wstring s = fd.cFileName; if (s == L"." || s == L"..") continue; if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) n += dir_bytes(d + L"\\" + s); else n += ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow; } while (FindNextFileW(h, &fd)); FindClose(h); return n; }
// Twice a second: the disc read's bytes, and the times go out.
static DWORD WINAPI ph_ticker(LPVOID) {
    while (ph_tick) {
        Sleep(500); wstring disc;
        { std::lock_guard<std::mutex> g(pm); if (ph_cur >= 0 && !strcmp(PHASES[ph_cur].id, "disc")) disc = ph_dir; }
        uint64_t got = disc.empty() ? 0 : dir_bytes(disc);
        std::lock_guard<std::mutex> g(pm); if (ph_cur < 0) continue;
        if (!disc.empty() && !strcmp(PHASES[ph_cur].id, "disc")) ph_frac = std::max(ph_frac, (float)std::min(0.99, got / DISC_BYTES));
        ph_report_locked();
    }
    return 0;
}
// The phases this build runs (the others are left out of the time).
static void ph_start_build(bool tools, bool source, bool disc, const wstring& disc_dir) {
    std::lock_guard<std::mutex> g(pm);
    for (int i = 0; i < PH_N; i++) { ph_on[i] = true; ph_secs[i] = 0; }
    ph_on[ph_index("tools")] = tools; ph_on[ph_index("source")] = source; ph_on[ph_index("disc")] = disc;
    ph_cur = -1; ph_frac = 0; ph_shown = 0; eta = -1; eta_logged = 0; eta_at60 = -1; ph_dir = disc_dir; rc_files.clear(); rc_spm = 0;
    if (!ph_tick.exchange(true)) ph_thread = CreateThread(0, 0, ph_ticker, 0, 0, 0);
}
// The time of each phase, in install.log (a later version can learn from them) and as @times.
static void ph_finish(bool ok) {
    if (ph_tick.exchange(false) && ph_thread) { WaitForSingleObject(ph_thread, 2000); CloseHandle(ph_thread); ph_thread = 0; }
    std::lock_guard<std::mutex> g(pm); if (ph_cur < 0) return;
    double t = now_s(); ph_secs[ph_cur] += t - ph_t0; double total = t - ph_start;
    std::string l = std::string("\nbuild times (") + (ok ? "done" : "stopped") + "):";
    for (int i = 0; i < PH_N; i++) if (ph_on[i]) { char b[64]; snprintf(b, sizeof b, " %s %.1f s (%.0f%%),", PHASES[i].id, ph_secs[i], total > 0 ? 100 * ph_secs[i] / total : 0); l += b; }
    char b[200]; snprintf(b, sizeof b, " total %.1f s", total); l += b;
    if (rc_spm > 0) { snprintf(b, sizeof b, "; game code %.2f s per MB on %d jobs", rc_spm, ph_slots); l += b; }
    if (eta_at60 >= 0) { snprintf(b, sizeof b, "; predicted at 1:00: %.0f s (%+.0f%%)", eta_at60, 100 * (eta_at60 - total) / total); l += b; }
    l += "\n"; logw(l.c_str()); out("@times" + l.substr(l.find(':') + 1, l.size() - l.find(':') - 2));
    ph_cur = -1;
}
// set_step with the phase it starts.
static void phase_step(const char* phase, const char* id, const wstring& t, const wstring& d) { ph_begin(phase); float f; { std::lock_guard<std::mutex> g(pm); f = ph_shown; } set_step(id, t, d, f); }

// ---------- install / update ----------
static wstring fail_msg;
static bool step_fail(const wstring& m) { fail_msg = m; return false; }

// ---------- the Microsoft Visual C++ runtime ----------
// DolphinTool.exe (Dolphin 2609b) and TvC Ember's overlay are built with MSVC 14.51 and need its x64 runtime, 14.51 or
// later. The build tools carry Microsoft's redistributable as vcredist\vc_redist.x64.exe; when the runtime is missing
// or older, it is installed with Windows' permission (UAC). TVCS_VCRT_FORCE=1 treats the runtime as missing (tests:
// the redistributable then runs on a PC that has it, and answers 0 or 1638).
static const wchar_t* VCRT_URL = L"https://aka.ms/vc14/vc_redist.x64.exe";
static bool vcrt_present(wstring& have) {
    HKEY k; DWORD inst = 0, maj = 0, mnr = 0, bld = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\VisualStudio\\14.0\\VC\\Runtimes\\x64", 0, KEY_READ | KEY_WOW64_64KEY, &k) == ERROR_SUCCESS) {
        DWORD n = 4; RegQueryValueExW(k, L"Installed", 0, 0, (BYTE*)&inst, &n); n = 4; RegQueryValueExW(k, L"Major", 0, 0, (BYTE*)&maj, &n);
        n = 4; RegQueryValueExW(k, L"Minor", 0, 0, (BYTE*)&mnr, &n); n = 4; RegQueryValueExW(k, L"Bld", 0, 0, (BYTE*)&bld, &n); RegCloseKey(k);
    }
    have = inst ? std::to_wstring(maj) + L"." + std::to_wstring(mnr) + L"." + std::to_wstring(bld) : L"none";
    return inst == 1 && (maj > 14 || (maj == 14 && mnr >= 51));
}
static bool vcrt_forced() { wchar_t b[8]; DWORD n = GetEnvironmentVariableW(L"TVCS_VCRT_FORCE", b, 8); return n && n < 8 && b[0] != L'0'; }
// tools: the build tools folder; needed: false when nothing this run starts needs the runtime yet (a missing
// redistributable is then only logged).
static bool ensure_vcrt(const wstring& tools, bool needed) {
    wstring have; bool ok = vcrt_present(have), forced = vcrt_forced();
    { std::string l = "\nMicrosoft Visual C++ runtime (x64): " + w2u(have) + (ok ? " (14.51 or later)" : " (missing or older than 14.51)") + (forced ? ", TVCS_VCRT_FORCE: installing anyway" : "") + "\n"; logw(l.c_str()); }
    if (ok && !forced) return true;
    wstring exe = tools + L"\\vcredist\\vc_redist.x64.exe";
    if (!exists(exe)) {
        if (!needed) { logw("(no vcredist\\vc_redist.x64.exe in the build tools)\n"); return true; }
        return step_fail(L"The Microsoft Visual C++ runtime (x64, 14.51 or later) is missing. Install it from " + wstring(VCRT_URL) + L", then try again.");
    }
    set_step("vcruntime", L"Installing the Microsoft Visual C++ runtime (needs your permission)…", L"TvC Ember and the disc reader need this Microsoft runtime. Windows asks for your permission to install it.", -1);
    wstring args = L"/install /quiet /norestart";
    { std::string l = "> \"" + w2u(exe) + "\" " + w2u(args) + "\n"; logw(l.c_str()); }
    SHELLEXECUTEINFOW se = {sizeof se}; se.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI; se.lpFile = exe.c_str(); se.lpParameters = args.c_str(); se.nShow = SW_HIDE;
    if (!ShellExecuteExW(&se) || !se.hProcess) {
        DWORD e = GetLastError(); { std::string l = "(could not start: " + std::to_string(e) + ")\n"; logw(l.c_str()); }
        if (e == ERROR_CANCELLED) return step_fail(L"The Microsoft Visual C++ runtime was not installed: the permission was refused. TvC Ember needs it: run the setup again and allow it.");
        return step_fail(L"Could not start the Microsoft Visual C++ runtime's installer (error " + std::to_wstring(e) + L"). Install it from " + wstring(VCRT_URL) + L", then try again.");
    }
    while (WaitForSingleObject(se.hProcess, 250) == WAIT_TIMEOUT) if (cancel) { CloseHandle(se.hProcess); return step_fail(L"Cancelled."); }
    DWORD rc = 1; GetExitCodeProcess(se.hProcess, &rc); CloseHandle(se.hProcess);
    { std::string l = "(exit code " + std::to_string(rc) + ")\n"; logw(l.c_str()); }
    set_detail(L"The Microsoft Visual C++ runtime\x2019s installer answered " + std::to_wstring(rc) + L".");
    if (rc == 1602 || rc == 1223) return step_fail(L"The Microsoft Visual C++ runtime was not installed: it was cancelled. TvC Ember needs it: run the setup again and allow it.");
    if (rc != 0 && rc != 1638 && rc != 3010 && rc != 1641) return step_fail(L"Installing the Microsoft Visual C++ runtime failed (code " + std::to_wstring(rc) + L"). Install it from " + wstring(VCRT_URL) + L", then try again.");
    if (rc == 3010 || rc == 1641) set_detail(L"The Microsoft Visual C++ runtime is installed; Windows wants a restart later.");
    if (!vcrt_present(have)) {   // 1638 means a newer one is there: the key must say so now
        std::string l = "Microsoft Visual C++ runtime after the installer: " + w2u(have) + "\n"; logw(l.c_str());
        return step_fail(L"The Microsoft Visual C++ runtime is still missing after its installer (" + have + L"). Install it from " + wstring(VCRT_URL) + L", then try again.");
    }
    return true;
}
static bool extract_payload() {
    phase_step("tools", "tools", L"Copying the tools…", L"");
    wstring zip = dest + L"\\_setup.zip"; FILE* f = _wfopen(me.c_str(), L"rb"); FILE* o = _wfopen(zip.c_str(), L"wb"); if (!f || !o) { if (f) fclose(f); if (o) fclose(o); return step_fail(L"Cannot write to the chosen folder."); }
    _fseeki64(f, 0, SEEK_END); int64_t end = _ftelli64(f) - 16, left = end - (int64_t)pay_off; _fseeki64(f, (int64_t)pay_off, SEEK_SET); static char buf[1 << 20]; int64_t tot = left;
    while (left > 0) { size_t c = fread(buf, 1, left > (int64_t)sizeof buf ? sizeof buf : (size_t)left, f); if (!c || fwrite(buf, 1, c, o) != c) break; left -= c; ph_progress(0.25f * (1 - (float)left / tot)); }
    fclose(f); fclose(o); if (left) { DeleteFileW(zip.c_str()); return step_fail(L"Not enough free disk space."); }
    rmtree(dest + L"\\source"); rmtree(dest + L"\\fuente");   // stale sources from an older version ("fuente" = pre-rename name)
    if (exists(dest + L"\\herramientas") && !exists(dest + L"\\tools")) MoveFileExW((dest + L"\\herramientas").c_str(), (dest + L"\\tools").c_str(), 0);   // pre-rename tools folder: reuse it
    wchar_t sys[MAX_PATH]; GetSystemDirectoryW(sys, MAX_PATH); uint32_t n = 0;
    // -m: files get the extraction time. Zip times are the packer's local time without a time zone, so west of it they land in the
    // future and ninja's regeneration check (build.ninja older than CMakeLists.txt) never settles: "still dirty after 100 tries".
    int rc = run(L"\"" + wstring(sys) + L"\\tar.exe\" -xmvf \"" + zip + L"\" -C \"" + dest + L"\" --strip-components=1", L"", [&](const std::string& l) {
        if (l.size() > 2 && l[0] == 'x' && l[1] == ' ') { n++; if ((n & 63) == 0) { ph_progress(0.25f + 0.75f * std::min(1.f, (float)n / std::max(1u, pay_files))); set_detail(u2w(l.substr(2))); } } });
    DeleteFileW(zip.c_str()); if (rc != 0) return step_fail(L"Could not extract the files (enough free space?).");
    rmtree(dest + L"\\herramientas"); for (const wchar_t* old : {L"LEEME.txt", L"Mejorar_videos.bat"}) DeleteFileW((dest + L"\\" + old).c_str());   // pre-rename names
    return true;
}
static std::string game_id(const wstring& data) { char id[7] = {}; FILE* f = _wfopen((data + L"\\sys\\boot.bin").c_str(), L"rb"); if (f) { fread(id, 1, 6, f); fclose(f); } return id; }
static wstring game_dir(const wstring& GO) {   // game data + save live in "game"; installs made before the rename keep using "juego" in place (Play*.bat fall back to it)
    return GO + (!exists(GO + L"\\game\\DATA\\sys\\main.dol") && exists(GO + L"\\juego\\DATA\\sys\\main.dol") ? L"\\juego" : L"\\game"); }
// Every player's tvc.exe must be byte-identical (netplay peers compare builds), so the build sees only what the installer
// gives it. Variables a PC may have set for its own compilers change the output or break the build: the compilers' flags and
// search paths (clang: CPATH, C/CPLUS_INCLUDE_PATH, LIBRARY_PATH, CCC_OVERRIDE_OPTIONS, SOURCE_DATE_EPOCH; MSVC-style: CL, _CL_,
// LINK, INCLUDE, LIB), CMake's (CC, CXX, CFLAGS, CXXFLAGS, LDFLAGS, CMAKE_*), ninja's (NINJA_STATUS, which the progress reads),
// Python's (PYTHON*: the code translator) and the translator's own switches. Cleared for this process and what it starts; the
// names (never the values) go to the log.
static void clean_build_env() {
    static const wchar_t* names[] = {L"CFLAGS", L"CXXFLAGS", L"CPPFLAGS", L"LDFLAGS", L"ASMFLAGS", L"RCFLAGS", L"CC", L"CXX", L"ASM", L"RC",
        L"CPATH", L"C_INCLUDE_PATH", L"CPLUS_INCLUDE_PATH", L"OBJC_INCLUDE_PATH", L"OBJCPLUS_INCLUDE_PATH", L"LIBRARY_PATH", L"COMPILER_PATH",
        L"GCC_EXEC_PREFIX", L"SOURCE_DATE_EPOCH", L"CL", L"_CL_", L"LINK", L"_LINK_", L"INCLUDE", L"EXTERNAL_INCLUDE", L"LIB", L"LIBPATH",
        L"VERBOSE", L"DESTDIR", L"MAKEFLAGS", L"STATS_ONLY", L"TVC_FRAMEPROF_BUILD"};
    static const wchar_t* prefixes[] = {L"CMAKE_", L"CCC_", L"CLANG_", L"LLVM_", L"LLD_", L"NINJA_", L"PYTHON", L"PKG_CONFIG", L"CCACHE_", L"SCCACHE_"};
    std::vector<wstring> found; wchar_t* env = GetEnvironmentStringsW();
    for (const wchar_t* e = env; e && *e; e += wcslen(e) + 1) {
        const wchar_t* eq = wcschr(e + 1, L'='); if (*e == L'=' || !eq) continue;   // "=C:=C:\..." drive entries
        wstring n(e, eq - e); bool hit = false;
        for (auto* x : names) hit |= !_wcsicmp(n.c_str(), x);
        for (auto* p : prefixes) hit |= !_wcsnicmp(n.c_str(), p, wcslen(p));
        if (hit) found.push_back(n);
    }
    if (env) FreeEnvironmentStringsW(env);
    std::string l = "build environment: ";
    if (found.empty()) l += "nothing to clear"; else { l += "cleared"; for (auto& n : found) { SetEnvironmentVariableW(n.c_str(), 0); l += " " + w2u(n); } }
    logw((l + "\n").c_str());
}
static bool build(bool update) {
    wstring HT = tools_dir.empty() ? dest + L"\\tools" : tools_dir, TC = HT + L"\\toolchain", PY = L"\"" + TC + L"\\python\\python.exe\"", SRC = dest + L"\\source", WK = dest + L"\\work", GO = dest + L"\\TvC_Stars";
    rmtree(dest + L"\\trabajo");   // pre-rename work folder
    wchar_t sys[MAX_PATH]; GetSystemDirectoryW(sys, MAX_PATH); wstring path = TC + L"\\bin;" + sys + L";" + wstring(sys).substr(0, wcslen(sys) - 9); SetEnvironmentVariableW(L"PATH", path.c_str());
    clean_build_env();
    if (!src_dir.empty()) {   // --source: build this tree instead of the payload's (a copy: gen\ is made inside the source folder)
        phase_step("source", "source", L"Copying the source…", src_dir); rmtree(SRC);
        if (!copytree(src_dir, SRC) || !exists(SRC + L"\\CMakeLists.txt")) return step_fail(L"Could not copy the source (" + src_dir + L").");
    }
    wstring GD = game_dir(GO);
    wstring data, dol = GD + L"\\DATA\\sys\\main.dol";
    { bool image = !(update && exists(dol)) && data_dir.empty(); if (!ensure_vcrt(HT, image)) return false; }
    if (iso_tool && data_dir.empty() && !(update && exists(dol))) {   // a GCZ picked before DolphinTool was at hand: its ID, before it is read
        set_step("disc", L"Checking your copy of the game…", iso, -1);
        if (!probe_with_tool(HT + L"\\dolphin\\DolphinTool.exe", 0)) return step_fail(wstring(L"DolphinTool cannot read this file as a disc image: it is damaged, encrypted in a way Dolphin does not know, or not a Wii disc (use ") + DISC_FORMATS + L").");
        cli_disc(); if (iso_ok != 1) return step_fail(iso_info);
    }
    if (update && exists(dol)) data = GD + L"\\DATA";
    else if (!data_dir.empty()) data = data_dir;   // an extracted disc: read in place, copied into the game folder at the end
    else {
        phase_step("disc", "disc", L"Reading your copy of the game…", iso); rmtree(WK); CreateDirectoryW(WK.c_str(), 0);
        if (run0(L"\"" + HT + L"\\dolphin\\DolphinTool.exe\" extract -i \"" + iso + L"\" -o \"" + WK + L"\\disc\" -q", L"") != 0) return step_fail(L"Could not read the game disc.");
        if (exists(WK + L"\\disc\\DATA\\sys\\main.dol")) data = WK + L"\\disc\\DATA"; else if (exists(WK + L"\\disc\\sys\\main.dol")) data = WK + L"\\disc"; else return step_fail(L"The file does not look like a valid Wii disc.");
    }
    CreateDirectoryW(WK.c_str(), 0); phase_step("check", "check", L"Checking the game…", L"");
    if (run0(PY + L" tools\\checkdol.py \"" + data + L"\\sys\\main.dol\"", SRC) != 0) return step_fail(L"This is not the right game: the European (STKP08), American (STKE08) or Japanese (STKJ08) version is required.");
    phase_step("translate", "translate", L"Translating the game code to C…", L"About a minute; the bar follows the usual time.");
    rmtree(SRC + L"\\gen"); if (run0(PY + L" tools\\emit.py \"" + data + L"\\sys\\main.dol\" gen", SRC) != 0 || run0(PY + L" tools\\postpatch.py gen", SRC) != 0) return step_fail(L"Translating the code failed.");
    phase_step("configure", "compile", L"Compiling the PC version…", L"Preparing the build…");
    wstring extra; for (auto& a : cmake_args) extra += L" \"" + a + L"\"";
    if (run0(L"cmake -S . -B \"" + WK + L"\\build\" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_SUPPRESS_REGENERATION=ON" + extra, SRC) != 0) return step_fail(L"Preparing the build failed.");
    // ninja: "[finished/total] description" as each object is done. The link of tvc.exe starts when every object is.
    ph_compile_files(SRC + L"\\gen");
    double c0 = now_s(); bool timing = _wgetenv(L"TVCS_TIMING") != 0, linking = false;
    phase_step("compile", "compile", L"Compiling the PC version…", L"This can take a few minutes; that is normal.");
    int rc = run(L"cmake --build \"" + WK + L"\\build\"", SRC, [&](const std::string& l) { int a, b; if (l[0] == '[' && sscanf(l.c_str(), "[%d/%d]", &a, &b) == 2 && b > 0) {
        if (timing) { char tb[300]; snprintf(tb, sizeof tb, "[t %.1f s] %s\n", now_s() - c0, l.c_str()); logw(tb); }
        ph_object_done(l);
        if (a >= b - 1 && !linking) { linking = true; phase_step("link", "compile", L"Compiling the PC version…", L"Linking tvc.exe…"); return; }
        size_t p = l.find_last_of("/\\ ");
        set_detail(L"Compiled " + std::to_wstring(a) + L" of " + std::to_wstring(b) + L"  ·  " + u2w(p == std::string::npos ? l : l.substr(p + 1))); } });
    if (rc != 0) return step_fail(L"Compiling failed.");
    rmtree(SRC + L"\\gen");
    phase_step("setup", "setup", L"Setting up the game folder…", L"");
    CreateDirectoryW(GO.c_str(), 0); wstring ini = GO + L"\\tvc.ini", keep = WK + L"\\tvc.ini.keep"; bool had = exists(ini); if (had) CopyFileW(ini.c_str(), keep.c_str(), FALSE);
    if (!copytree(SRC + L"\\dist", GO)) return step_fail(L"Could not copy the game files.");
    if (had) CopyFileW(keep.c_str(), ini.c_str(), FALSE);
    for (const wchar_t* old : {L"Jugar.bat", L"Jugar_online.bat", L"Jugar_diagnostico.bat", L"LEEME.txt", L"textures\\LEEME.txt"}) DeleteFileW((GO + L"\\" + old).c_str());   // pre-rename names
    DeleteFileW((GO + L"\\Play_Online.bat").c_str());   // fork: upstream online off (left by older installs; online play is TvC Ember Netplay)
    if (!CopyFileW((WK + L"\\build\\tvc.exe").c_str(), (GO + L"\\tvc.exe").c_str(), FALSE)) return step_fail(L"Could not copy tvc.exe (is the game running?).");
    // tvc.exe only runs the disc it was built from: a DATA folder of the other region is replaced (saves in nand are kept)
    if (exists(dol) && game_id(data) != game_id(GD + L"\\DATA")) rmtree(GD + L"\\DATA");
    if (!exists(dol)) { CreateDirectoryW(GD.c_str(), 0);
        if (data == data_dir) { set_detail(L"Copying the game data…"); if (!copytree(data, GD + L"\\DATA")) { rmtree(GD + L"\\DATA"); return step_fail(L"Could not copy the game data (enough free space?)."); } }   // the player's folder is never moved
        else if (!MoveFileExW(data.c_str(), (GD + L"\\DATA").c_str(), MOVEFILE_COPY_ALLOWED)) return step_fail(L"Could not move the game data."); }
    if (cli) {   // what this folder was built from, for the caller's "rebuild only when needed"
        FILE* s = _wfopen((GO + L"\\tvcs-build.txt").c_str(), L"w");
        if (s) { fprintf(s, "installer=%s\ndisc=%s\ncmake=", w2u(VER).c_str(), game_id(GD + L"\\DATA").c_str()); for (auto& a : cmake_args) fprintf(s, "%s ", w2u(a).c_str()); fprintf(s, "\n"); fclose(s); }
    }
    rmtree(WK); return true;
}
static void finish_install() {
    // the stub (this exe without payload) stays as "TvC Stars Setup.exe" for update / uninstall
    wstring stub = dest + L"\\TvC Stars Setup.exe";
    if (pay_off && _wcsicmp(me.c_str(), stub.c_str())) { FILE* f = _wfopen(me.c_str(), L"rb"); FILE* o = 0; for (int i = 0; i < 50 && !(o = _wfopen(stub.c_str(), L"wb")); i++) Sleep(100); if (f && o) { static char b[1 << 16]; uint64_t left = pay_off; while (left) { size_t c = fread(b, 1, left > sizeof b ? sizeof b : (size_t)left, f); if (!c) break; fwrite(b, 1, c, o); left -= c; } } if (f) fclose(f); if (o) fclose(o); }
    inst_dir = dest; inst_ver = VER; if (_wgetenv(L"TVC_SETUP_TEST")) return;   // test runs: no registry / shortcuts
    HKEY k; if (RegCreateKeyExW(HKEY_CURRENT_USER, REG, 0, 0, 0, KEY_WRITE, 0, &k, 0) == ERROR_SUCCESS) { reg_set(k, L"InstallDir", dest); reg_set(k, L"Version", VER); RegCloseKey(k); }
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REG_UN, 0, 0, 0, KEY_WRITE, 0, &k, 0) == ERROR_SUCCESS) { reg_set(k, L"DisplayName", L"TvC Stars"); reg_set(k, L"DisplayVersion", VER); reg_set(k, L"Publisher", L"TvC Stars fork");
        reg_set(k, L"InstallLocation", dest); reg_set(k, L"DisplayIcon", dest + L"\\TvC_Stars\\tvc.exe"); reg_set(k, L"UninstallString", L"\"" + stub + L"\" /uninstall"); reg_set(k, L"URLInfoAbout", URL_GH);
        DWORD one = 1; RegSetValueExW(k, L"NoModify", 0, REG_DWORD, (BYTE*)&one, 4); RegSetValueExW(k, L"NoRepair", 0, REG_DWORD, (BYTE*)&one, 4); RegCloseKey(k); }
    wstring desk = known(FOLDERID_Desktop), sm = known(FOLDERID_Programs) + L"\\TvC Stars", out = dest + L"\\TvC_Stars", ico = out + L"\\tvc.exe";
    for (const wchar_t* old : {L"TvC Stars - Preparar.lnk", L"TvC Stars - Jugar.lnk", L"TvC Stars - Online.lnk", L"TvC Stars Online.lnk"}) DeleteFileW((desk + L"\\" + old).c_str());
    CreateDirectoryW(sm.c_str(), 0); DeleteFileW((sm + L"\\TvC Stars Online.lnk").c_str());   // no online shortcut (fork: online play is TvC Ember Netplay)
    shortcut(desk + L"\\TvC Stars.lnk", stub, dest, L"", ico);   // the launcher: Play / Update / Uninstall
    shortcut(sm + L"\\TvC Stars.lnk", stub, dest, L"", ico);
    shortcut(sm + L"\\TvC Stars (direct, no launcher).lnk", out + L"\\Play.bat", out, L"", ico);
    for (const wchar_t* old : {L"Update or uninstall TvC Stars.lnk", L"Actualizar o desinstalar TvC Stars.lnk"}) DeleteFileW((sm + L"\\" + old).c_str());   // old names

    inst_dir = dest; inst_ver = VER;
}
static DWORD WINAPI worker(LPVOID p) {
    bool update = p != 0; CoInitializeEx(0, COINIT_APARTMENTTHREADED);
    SHCreateDirectoryExW(0, dest.c_str(), 0); logpath = dest + L"\\install.log"; glog = _wfopen(logpath.c_str(), L"w");
    ph_start_build(pay_off != 0, false, !update, dest + L"\\work\\disc");
    bool ok = (!pay_off || extract_payload()) && build(update); ph_finish(ok); if (ok) finish_install();
    if (glog) { fclose(glog); glog = 0; }
    bool hd = ok && want_hd && !update; if (hd) ShellExecuteW(0, L"open", (inst_dir + L"\\Enhance_Videos.bat").c_str(), 0, inst_dir.c_str(), SW_SHOWMINNOACTIVE);
    if (ok) { set_status(update ? L"Updated!" : L"Ready to play!", hd ? L"The HD videos are being made in the background (minimized window). You can play now." : L"Shortcuts on the desktop. Optional: «HD videos» upscales the videos with AI (30-90 min).", 1); mode = DONE; }
    else { set_status(cancel ? L"Installation cancelled" : L"Could not finish", cancel ? L"" : fail_msg, -2); mode = FAIL; }
    InvalidateRect(hwnd, 0, FALSE); CoUninitialize(); return 0;
}
static void start(bool update) { cancel = false; mode = WORK; t0 = GetTickCount(); { std::lock_guard<std::mutex> l(mu); st_time.clear(); } set_status(L"Preparing…", L"", -1); CloseHandle(CreateThread(0, 0, worker, update ? (LPVOID)1 : 0, 0, 0)); }

// ---------- uninstall ----------
static void uninstall() {
    if (inst_dir.empty()) { MessageBoxW(hwnd, L"TvC Stars is not installed on this PC.", APP, MB_ICONINFORMATION); return; }
    if (MessageBoxW(hwnd, (L"TvC Stars will be removed from:\n" + inst_dir + L"\n\nThis includes the saves, screenshots and the game data copied there. Your original ISO/RVZ file is not touched.\n\nUninstall?").c_str(), APP, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
    wstring desk = known(FOLDERID_Desktop); DeleteFileW((desk + L"\\TvC Stars.lnk").c_str()); DeleteFileW((desk + L"\\TvC Stars Online.lnk").c_str()); rmtree(known(FOLDERID_Programs) + L"\\TvC Stars");
    RegDeleteTreeW(HKEY_CURRENT_USER, REG); RegDeleteTreeW(HKEY_CURRENT_USER, REG_UN);
    wstring d = inst_dir; inst_dir.clear(); inst_ver.clear();
    if (me.size() > d.size() && !_wcsnicmp(me.c_str(), d.c_str(), d.size())) {   // running from inside: finish after exit
        wchar_t sys[MAX_PATH]; GetSystemDirectoryW(sys, MAX_PATH); wstring c = L"\"" + wstring(sys) + L"\\cmd.exe\" /c timeout /t 2 /nobreak >nul & rmdir /s /q \"" + d + L"\"";
        STARTUPINFOW si = {sizeof si}; PROCESS_INFORMATION pi; wchar_t tmp[MAX_PATH]; GetTempPathW(MAX_PATH, tmp);
        if (CreateProcessW(0, &c[0], 0, 0, FALSE, CREATE_NO_WINDOW, 0, tmp, &si, &pi)) { CloseHandle(pi.hProcess); CloseHandle(pi.hThread); }
        MessageBoxW(hwnd, L"TvC Stars has been uninstalled.", APP, MB_ICONINFORMATION); PostQuitMessage(0); return; }
    rmtree(d); MessageBoxW(hwnd, L"TvC Stars has been uninstalled.", APP, MB_ICONINFORMATION); InvalidateRect(hwnd, 0, FALSE);
}

// ---------- update ----------
static std::string http_get(const wchar_t* host, const wstring& path, const wchar_t* file = 0, std::atomic<float>* pr = 0, DWORD* status = 0) {
    std::string r; HINTERNET s = WinHttpOpen(L"TvCStars-Setup", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, 0, 0, 0); if (!s) return r;
    HINTERNET c = WinHttpConnect(s, host, INTERNET_DEFAULT_HTTPS_PORT, 0), q = c ? WinHttpOpenRequest(c, L"GET", path.c_str(), 0, 0, 0, WINHTTP_FLAG_SECURE) : 0;
    DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS; if (q) WinHttpSetOption(q, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof redir);
    if (q && WinHttpSendRequest(q, L"Accept: application/vnd.github+json\r\n", (DWORD)-1, 0, 0, 0, 0) && WinHttpReceiveResponse(q, 0)) {
        DWORD code = 0, sz = 4; WinHttpQueryHeaders(q, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, 0, &code, &sz, 0); if (status) *status = code;
        wchar_t cl[32]; DWORD cn = sizeof cl; double total = WinHttpQueryHeaders(q, WINHTTP_QUERY_CONTENT_LENGTH, 0, cl, &cn, 0) ? _wtof(cl) : 0, got = 0;
        FILE* f = (code == 200 && file) ? _wfopen(file, L"wb") : 0; char b[1 << 16]; DWORD n;
        while (code == 200 && !cancel && WinHttpReadData(q, b, sizeof b, &n) && n) { if (f) fwrite(b, 1, n, f); else r.append(b, n); got += n; if (pr && total > 0) *pr = (float)(got / total); }
        if (f) { fclose(f); r = got > 0 && (!total || got == total) ? "ok" : ""; } }
    if (q) WinHttpCloseHandle(q); if (c) WinHttpCloseHandle(c); WinHttpCloseHandle(s); return r;
}
static std::string json_str(const std::string& j, const char* key, size_t from = 0) { size_t p = j.find(std::string("\"") + key + "\"", from); if (p == std::string::npos) return ""; p = j.find('"', j.find(':', p) + 1); size_t e = j.find('"', p + 1); return p == std::string::npos || e == std::string::npos ? "" : j.substr(p + 1, e - p - 1); }
static std::atomic<float> dl_prog{0};
static DWORD WINAPI updater(LPVOID) {
    set_status(L"Checking for updates…", URL_GH, -1);
    DWORD http = 0; std::string j = http_get(L"api.github.com", L"/repos/" + wstring(GH_REPO) + L"/releases/latest", 0, 0, &http);
    bool none = http == 404;   // no release published yet: nothing to update to
    wstring tag = u2w(json_str(j, "tag_name")); if (!tag.empty() && (tag[0] == L'v' || tag[0] == L'V')) tag = tag.substr(1);
    // asset: TvC_Stars_Installer_<ver>.exe (or _v<ver>.exe), else the first .exe of the release
    std::string url, want = "/TvC_Stars_Installer_" + w2u(tag) + ".exe", want_v = "/TvC_Stars_Installer_v" + w2u(tag) + ".exe";
    for (size_t p = 0; (p = j.find("\"browser_download_url\"", p)) != std::string::npos; p++) { std::string u = json_str(j, "browser_download_url", p);
        auto ends = [&](const std::string& w) { return u.size() > w.size() && !_stricmp(u.c_str() + u.size() - w.size(), w.c_str()); };
        if (ends(want) || ends(want_v)) { url = u; break; }
        if (url.empty() && u.size() > 4 && !_stricmp(u.c_str() + u.size() - 4, ".exe")) url = u; }
    wstring have = inst_ver.empty() ? VER : inst_ver;
    if (!tag.empty() && vcmp(tag, have) > 0 && vcmp(tag, VER) > 0 && !url.empty()) {
        wchar_t tmp[MAX_PATH]; GetTempPathW(MAX_PATH, tmp); wstring file = wstring(tmp) + L"TvC_Stars_Installer_" + tag + L".exe"; size_t h = url.find("://"), sl = url.find('/', h + 3);
        set_status(L"Downloading version " + tag + L"…", u2w(url), 0); dl_prog = 0;
        std::atomic<bool> fin{false}; HANDLE t = CreateThread(0, 0, [](LPVOID a) -> DWORD { auto* f = (std::atomic<bool>*)a; while (!*f) { set_prog(dl_prog * 0.99f); Sleep(100); } return 0; }, &fin, 0, 0);
        std::string ok = http_get(u2w(url.substr(h + 3, sl - h - 3)).c_str(), u2w(url.substr(sl)), file.c_str(), &dl_prog); fin = true; WaitForSingleObject(t, INFINITE); CloseHandle(t);
        if (ok == "ok") { ShellExecuteW(0, L"open", file.c_str(), (L"/update \"" + inst_dir + L"\"").c_str(), 0, SW_SHOWNORMAL); mode = DONE; PostMessageW(hwnd, WM_CLOSE, 0, 0); return 0; }   // not WORK, or WM_CLOSE asks "cancel?" and the window stays at 99%
        set_status(L"Could not download the update", L"Check your connection or download it from GitHub.", -2); mode = FAIL; InvalidateRect(hwnd, 0, FALSE); return 0; }
    if (pay_off && vcmp(VER, have) > 0) { dest = inst_dir; return worker((LPVOID)1); }   // this installer is newer than the installed copy
    bool unreachable = tag.empty() && !none;
    set_status(unreachable ? L"Could not reach GitHub" : L"You have the latest version", unreachable ? L"Check your internet connection." : L"TvC Stars " + have, -2); mode = unreachable ? FAIL : DONE; InvalidateRect(hwnd, 0, FALSE); return 0;
}
static DWORD WINAPI check_new(LPVOID) {
    std::string j = http_get(L"api.github.com", L"/repos/" + wstring(GH_REPO) + L"/releases/latest"); wstring tag = u2w(json_str(j, "tag_name")); if (!tag.empty() && (tag[0] == L'v' || tag[0] == L'V')) tag = tag.substr(1);
    if (!tag.empty() && vcmp(tag, inst_ver.empty() ? VER : inst_ver) > 0) { { std::lock_guard<std::mutex> l(nv_mu); new_ver = tag; } InvalidateRect(hwnd, 0, FALSE); }
    return 0;
}
static void play() {   // game\DATA\sys, or juego\DATA\sys for an install made with the old names
    wstring o = inst_dir + L"\\TvC_Stars"; const wchar_t* d = exists(o + L"\\game\\DATA\\sys\\main.dol") || !exists(o + L"\\juego\\DATA\\sys\\main.dol") ? L"\"game\\DATA\\sys\"" : L"\"juego\\DATA\\sys\"";
    ShellExecuteW(0, L"open", (o + L"\\tvc.exe").c_str(), d, o.c_str(), SW_SHOWNORMAL); PostMessageW(hwnd, WM_CLOSE, 0, 0);
}
static void update() {
    if (inst_dir.empty()) { MessageBoxW(hwnd, L"Install the game first.", APP, MB_ICONINFORMATION); return; }
    if (auto_update && pay_off) { dest = inst_dir; start(true); return; }
    cancel = false; mode = WORK; t0 = GetTickCount(); CloseHandle(CreateThread(0, 0, updater, 0, 0, 0));
}

// ---------- pickers ----------
static bool pick(bool folder, wstring& out) {
    IFileOpenDialog* d = 0; if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, 0, CLSCTX_INPROC_SERVER, IID_IFileOpenDialog, (void**)&d))) return false;
    DWORD o; d->GetOptions(&o); d->SetOptions(o | FOS_FORCEFILESYSTEM | (folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST));
    if (folder) d->SetTitle(L"Choose where to install (a «TvC Stars» folder will be created)");
    else { COMDLG_FILTERSPEC f[2] = {{L"Wii disc (ISO, RVZ, WIA, WBFS, GCZ, CISO)", L"*.iso;*.rvz;*.wia;*.wbfs;*.gcz;*.ciso"}, {L"All files", L"*.*"}}; d->SetFileTypes(2, f); d->SetTitle(L"Choose your copy of Tatsunoko vs. Capcom"); }
    bool ok = false; if (SUCCEEDED(d->Show(hwnd))) { IShellItem* it = 0; if (SUCCEEDED(d->GetResult(&it))) { wchar_t* p = 0; if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) { out = p; CoTaskMemFree(p); ok = true; } it->Release(); } }
    d->Release(); return ok;
}

// ---------- drawing ----------
static Color C(uint32_t rgb, int a = 255) { return Color((BYTE)a, (BYTE)(rgb >> 16), (BYTE)(rgb >> 8), (BYTE)rgb); }
static void rrect(GraphicsPath& p, RectF r, float rad) { float d = rad * 2; p.AddArc(r.X, r.Y, d, d, 180, 90); p.AddArc(r.GetRight() - d, r.Y, d, d, 270, 90); p.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0, 90); p.AddArc(r.X, r.GetBottom() - d, d, d, 90, 90); p.CloseFigure(); }
static void fill_rr(Graphics& g, RectF r, float rad, const Brush& b) { GraphicsPath p; rrect(p, r, rad); g.FillPath(&b, &p); }
static void line_rr(Graphics& g, RectF r, float rad, const Pen& pn) { GraphicsPath p; rrect(p, r, rad); g.DrawPath(&pn, &p); }
static Font *fTitle, *fSub, *fLabel, *fText, *fBtn, *fBig, *fSmall, *fStatus;
static void text(Graphics& g, const wstring& s, Font* f, Color c, RectF r, StringAlignment ha = StringAlignmentNear, StringAlignment va = StringAlignmentCenter) {
    StringFormat sf; sf.SetAlignment(ha); sf.SetLineAlignment(va); sf.SetTrimming(StringTrimmingEllipsisPath); sf.SetFormatFlags(StringFormatFlagsNoWrap); SolidBrush b(c); g.DrawString(s.c_str(), -1, f, r, &sf, &b); }

enum { B_MIN, B_CLOSE, B_ISO, B_DIR, B_INSTALL, B_UPDATE, B_UNINST, B_GH, B_TW, B_PT, B_LOG, B_FOLDER, B_BACK, B_VIDEO, B_HD, B_N };
struct Btn { RectF r; bool on; };
static Btn bt[B_N];
static void layout() {
    for (auto& b : bt) b.on = false;
    bt[B_MIN] = {RectF(W - 84, 10, 34, 28), true}; bt[B_CLOSE] = {RectF(W - 46, 10, 34, 28), true};
    bool idle = mode == IDLE;
    bt[B_ISO] = {RectF(W - 48 - 120, 264, 120, 40), idle}; bt[B_DIR] = {RectF(W - 48 - 120, 356, 120, 40), idle};
    bt[B_INSTALL] = {RectF(48, 440, 300, 58), mode != WORK}; bt[B_UPDATE] = {RectF(364, 440, 180, 58), idle}; bt[B_UNINST] = {RectF(560, 440, 180, 58), idle};
    bt[B_LOG] = {RectF(364, 440, 180, 58), mode == FAIL && !logpath.empty()}; bt[B_FOLDER] = {RectF(364, 440, 180, 58), mode == DONE && !inst_dir.empty()};
    bt[B_BACK] = {RectF(560, 440, 180, 58), mode == DONE || mode == FAIL}; bt[B_VIDEO] = {RectF(756, 440, 116, 58), mode == DONE && !inst_dir.empty()}; bt[B_HD] = {RectF(48, 508, 620, 26), idle && pay_off};
    if (launcher() && idle) {
        bt[B_INSTALL] = {RectF(48, 352, 340, 78), true}; bt[B_UPDATE] = {RectF(404, 352, 220, 78), true}; bt[B_UNINST] = {RectF(640, 352, 232, 78), true};
        bt[B_FOLDER] = {RectF(48, 446, 200, 40), true}; bt[B_VIDEO] = {RectF(264, 446, 200, 40), true};
    }
    bt[B_GH] = {RectF(W - 48 - 118, H - 52, 118, 34), true}; bt[B_TW] = {RectF(0, 0, 0, 0), false}; bt[B_PT] = {RectF(0, 0, 0, 0), false};   // fork: no Twitch/Patreon links
}
static bool can_install() { return pay_off && iso_ok == 1 && !dest.empty(); }
static void draw_btn(Graphics& g, int id, const wstring& label, int kind, bool enabled = true) {   // kind 0 primary, 1 secondary, 2 ghost
    RectF r = bt[id].r; bool h = hot == id && enabled, d = down == id && enabled; if (d) r.Offset(0, 1);
    if (kind == 0) { LinearGradientBrush lb(PointF(r.X, r.Y), PointF(r.GetRight(), r.GetBottom()), enabled ? C(h ? 0xFF4B45 : 0xE8322E) : C(0x3A3D52), enabled ? C(h ? 0xFF9A3C : 0xF07A22) : C(0x34374A)); fill_rr(g, r, 12, lb);
        if (enabled) { Pen pn(C(0xFFFFFF, 60), 1); line_rr(g, RectF(r.X + .5f, r.Y + .5f, r.Width - 1, r.Height - 1), 12, pn); } }
    else if (kind == 1) { SolidBrush sb(C(h ? 0x2E3350 : 0x23263C)); fill_rr(g, r, 12, sb); Pen pn(C(h ? 0x5865A8 : 0x363B5C), 1); line_rr(g, r, 12, pn); }
    else { SolidBrush sb(C(0xFFFFFF, h ? 24 : 10)); fill_rr(g, r, 8, sb); }
    text(g, label, kind == 0 ? fBig : fBtn, enabled ? C(0xFFFFFF) : C(0x8288A8), r, StringAlignmentCenter);
}
static void draw_link(Graphics& g, int id, const wchar_t* label, uint32_t col) {
    RectF r = bt[id].r; bool h = hot == id; SolidBrush sb(h ? C(col) : C(col, 40)); fill_rr(g, r, 17, sb); Pen pn(C(col, h ? 255 : 140), 1.2f); line_rr(g, r, 17, pn);
    SolidBrush dot(C(h ? 0xFFFFFF : col)); g.FillEllipse(&dot, r.X + 14, r.Y + r.Height / 2 - 4, 8.f, 8.f); text(g, label, fBtn, C(0xFFFFFF), RectF(r.X + 26, r.Y, r.Width - 32, r.Height), StringAlignmentCenter);
}
static void card(Graphics& g, float y, const wchar_t* label, const wstring& value, const wstring& sub, uint32_t subcol) {
    RectF r(48, y, W - 96, 76); SolidBrush sb(C(0x1A1D30)); fill_rr(g, r, 14, sb); Pen pn(C(0x2C3150), 1); line_rr(g, r, 14, pn);
    text(g, label, fLabel, C(0x8D93B8), RectF(68, y + 10, 600, 18), StringAlignmentNear, StringAlignmentNear);
    text(g, value, fText, C(0xF2F3FA), RectF(68, y + 28, W - 96 - 170, 24), StringAlignmentNear, StringAlignmentNear);
    text(g, sub, fSmall, C(subcol), RectF(68, y + 52, W - 96 - 170, 18), StringAlignmentNear, StringAlignmentNear);
}
static void paint(HDC dc) {
    RECT cr; GetClientRect(hwnd, &cr); Bitmap bmp(cr.right, cr.bottom, PixelFormat32bppPARGB); Graphics g(&bmp);
    g.SetSmoothingMode(SmoothingModeAntiAlias); g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit); g.SetPixelOffsetMode(PixelOffsetModeHalf); g.ScaleTransform(S, S);
    layout(); float t = (GetTickCount() - t0) / 1000.f;
    // background + hero: red vs blue split by a slanted bolt
    SolidBrush bg(C(0x10121F)); g.FillRectangle(&bg, 0.f, 0.f, W, H);
    { LinearGradientBrush red(PointF(0, 0), PointF(W * 0.6f, 230), C(0xD7262E), C(0x6E0F22)); PointF pr[4] = {PointF(0, 0), PointF(W * 0.62f, 0), PointF(W * 0.48f, 230), PointF(0, 230)}; g.FillPolygon(&red, pr, 4);
      LinearGradientBrush blu(PointF(W * 0.4f, 0), PointF(W, 230), C(0x123A9A), C(0x1E6BFF)); PointF pb[4] = {PointF(W * 0.62f, 0), PointF(W, 0), PointF(W, 230), PointF(W * 0.48f, 230)}; g.FillPolygon(&blu, pb, 4);
      SolidBrush bolt(C(0xFFFFFF, 230)); PointF pz[6] = {PointF(W * 0.615f, 0), PointF(W * 0.632f, 0), PointF(W * 0.56f, 112), PointF(W * 0.585f, 112), PointF(W * 0.475f, 230), PointF(W * 0.54f, 104)}; g.FillPolygon(&bolt, pz, 6);
      for (int i = 0; i < 14; i++) { float x = fmodf(i * 97.f + t * (mode == WORK ? 40 : 12), W + 200) - 100; Pen sp(C(0xFFFFFF, 14 + (i % 3) * 6), 2); g.DrawLine(&sp, x, 230.f, x + 120, 0.f); }
      LinearGradientBrush fade(PointF(0, 150), PointF(0, 232), C(0x10121F, 0), C(0x10121F)); g.FillRectangle(&fade, 0.f, 150.f, W, 82.f); }
    text(g, L"TATSUNOKO VS. CAPCOM · ULTIMATE ALL-STARS", fLabel, C(0xFFFFFF, 210), RectF(52, 46, 600, 20), StringAlignmentNear, StringAlignmentNear);
    { SolidBrush sh(C(0x000000, 90)); StringFormat sf; g.DrawString(L"TvC STARS", -1, fTitle, PointF(50, 66), &sf, &sh); SolidBrush wb(C(0xFFFFFF)); g.DrawString(L"TvC STARS", -1, fTitle, PointF(47, 62), &sf, &wb); }
    text(g, launcher() ? L"Native PC port  ·  launcher" : L"Native PC port  ·  installer", fSub, C(0xFFFFFF, 220), RectF(52, 146, 600, 26), StringAlignmentNear, StringAlignmentNear);
    { RectF v(W - 160, 54, 112, 26); SolidBrush vb(C(0x000000, 90)); fill_rr(g, v, 13, vb); text(g, wstring(L"version ") + (launcher() && !inst_ver.empty() ? inst_ver : wstring(VER)), fSmall, C(0xFFFFFF), v, StringAlignmentCenter); }
    for (int id : {B_MIN, B_CLOSE}) { RectF r = bt[id].r; if (hot == id) { SolidBrush hb(id == B_CLOSE ? C(0xE81123) : C(0xFFFFFF, 40)); fill_rr(g, r, 6, hb); }
        Pen pn(C(0xFFFFFF), 1.4f); float cx = r.X + r.Width / 2, cy = r.Y + r.Height / 2; if (id == B_MIN) g.DrawLine(&pn, cx - 6, cy, cx + 6, cy); else { g.DrawLine(&pn, cx - 5, cy - 5, cx + 5, cy + 5); g.DrawLine(&pn, cx - 5, cy + 5, cx + 5, cy - 5); } }
    if (mode == IDLE && launcher()) {
        wstring nv; { std::lock_guard<std::mutex> l(nv_mu); nv = new_ver; }
        card(g, 250, L"INSTALLED", L"TvC Stars " + (inst_ver.empty() ? wstring(VER) : inst_ver) + L"   ·   " + inst_dir,
             nv.empty() ? L"Online play: TvC Ember Netplay (separate project)." : L"A new version is available (" + nv + L")! Press Update to install it.", nv.empty() ? 0x8D93B8 : 0x4ADE80);
        draw_btn(g, B_INSTALL, L"PLAY", 0);
        draw_btn(g, B_UPDATE, nv.empty() ? L"Update" : L"Update to " + nv, nv.empty() ? 1 : 0); draw_btn(g, B_UNINST, L"Uninstall", 1);
        draw_btn(g, B_FOLDER, L"Open folder", 2); draw_btn(g, B_VIDEO, L"HD videos (AI)", 2);
    } else if (mode == IDLE) {
        card(g, 250, L"YOUR GAME", iso.empty() ? L"Choose your copy or drag it onto this window" : iso, iso.empty() ? L"ISO, RVZ, WIA, WBFS, GCZ or CISO (STKP08, STKE08 or STKJ08). The game is not included." : (iso_ok == 1 ? L"✓  " : L"✕  ") + iso_info,
             iso.empty() ? 0x8D93B8 : iso_ok == 1 ? 0x4ADE80 : 0xFF6B6B);
        wstring dsub = inst_dir.empty() ? L"About 4 GB of free space is needed." : L"Installed: version " + inst_ver + L" in " + inst_dir;
        card(g, 342, L"INSTALL FOLDER", dest, dsub, 0x8D93B8);
        draw_btn(g, B_ISO, L"Choose…", 1); draw_btn(g, B_DIR, L"Change…", 1);
        draw_btn(g, B_INSTALL, !pay_off ? L"INSTALL" : (!inst_dir.empty() && !_wcsicmp(inst_dir.c_str(), dest.c_str())) ? L"REINSTALL" : L"INSTALL", 0, can_install());
        draw_btn(g, B_UPDATE, L"Update", 1, !inst_dir.empty()); draw_btn(g, B_UNINST, L"Uninstall", 1, !inst_dir.empty());
        if (pay_off) { RectF b(50, 512, 18, 18); SolidBrush bb(C(want_hd ? 0xF2542D : 0x1A1D30)); fill_rr(g, b, 4, bb); Pen bp(C(hot == B_HD ? 0xFFFFFF : 0x6B7199), 1.2f); line_rr(g, b, 4, bp);
            if (want_hd) { Pen ck(C(0xFFFFFF), 2.2f); g.DrawLine(&ck, 54.f, 521.f, 58.f, 525.f); g.DrawLine(&ck, 58.f, 525.f, 64.f, 516.f); }
            text(g, L"Upscale the videos to HD with AI when done (uses your graphics card; 30-90 min, you can play meanwhile)", fSmall, C(0xC9CDE6), RectF(78, 510, 600, 22), StringAlignmentNear); }
        if (!pay_off) text(g, L"To install, download the full installer from GitHub.", fSmall, C(0x8D93B8), RectF(48, 506, 700, 20), StringAlignmentNear);
    } else {
        wstring ti, de; float p; { std::lock_guard<std::mutex> l(mu); ti = st_title; de = st_detail; p = prog; }
        RectF r(48, 250, W - 96, 168); SolidBrush sb(C(0x1A1D30)); fill_rr(g, r, 14, sb); Pen pn(C(0x2C3150), 1); line_rr(g, r, 14, pn);
        text(g, ti, fStatus, C(mode == FAIL ? 0xFF8A8A : mode == DONE ? 0x6EE7A0 : 0xF2F3FA), RectF(72, 270, W - 300, 34), StringAlignmentNear);
        if (p > -2) { RectF tr(72, 322, W - 144, 12); SolidBrush tb(C(0x2A2E48)); fill_rr(g, tr, 6, tb);
            if (p >= 0) { RectF fr(72, 322, std::max(12.f, (W - 144) * std::min(1.f, p)), 12); LinearGradientBrush lb(PointF(72, 0), PointF(W - 72, 0), C(0xE8322E), C(0x1E6BFF)); fill_rr(g, fr, 6, lb);
                wchar_t pc[16]; swprintf(pc, 16, L"%d %%", (int)(std::min(1.f, p) * 100 + .5f)); text(g, pc, fStatus, C(0xF2F3FA), RectF(W - 220, 270, 148, 34), StringAlignmentFar); }
            else { float x = fmodf(t * 260, W - 144 + 180) - 180, a = std::max(0.f, x), b = std::min(W - 144, x + 180); if (b > a) { RectF fr(72 + a, 322, b - a, 12); LinearGradientBrush lb(PointF(72 + x, 0), PointF(72 + x + 180, 0), C(0xE8322E), C(0x1E6BFF)); fill_rr(g, fr, 6, lb); } } }
        text(g, de, fSmall, C(0x9AA0C4), RectF(72, 348, W - 144, 40), StringAlignmentNear, StringAlignmentNear);
        if (mode == WORK) { wstring tm; { std::lock_guard<std::mutex> l(mu); tm = st_time; }
            text(g, (tm.empty() ? L"" : tm + L"   ·   ") + L"You can keep using the PC. Do not close this window.", fSmall, C(0x6C7298), RectF(72, 386, W - 144, 20), StringAlignmentNear); }
        if (mode == DONE) draw_btn(g, B_INSTALL, L"PLAY!", 0); if (mode == FAIL) draw_btn(g, B_INSTALL, L"Retry", 0, can_install() || !inst_dir.empty());
        if (bt[B_LOG].on) draw_btn(g, B_LOG, L"View log", 1); if (bt[B_FOLDER].on) draw_btn(g, B_FOLDER, L"Open folder", 1); if (bt[B_BACK].on) draw_btn(g, B_BACK, L"Back", 1); if (bt[B_VIDEO].on) draw_btn(g, B_VIDEO, L"HD videos", 1);
    }
    { Pen sep(C(0x23263C), 1); g.DrawLine(&sep, 48.f, H - 70, W - 48, H - 70); }
    text(g, L"Non-profit fan project.\nNo game files are included.", fSmall, C(0x6C7298), RectF(48, H - 58, 360, 44), StringAlignmentNear);
    draw_link(g, B_GH, L"GitHub", 0x8B949E);
    Graphics out(dc); out.DrawImage(&bmp, 0, 0);
}

// ---------- input ----------
static int hit(float x, float y) { layout(); for (int i = B_N - 1; i >= 0; i--) if (bt[i].on && bt[i].r.Contains(x, y)) {
    if (i == B_INSTALL && mode == IDLE && !can_install() && !launcher()) return -1; if (i == B_INSTALL && mode == FAIL && !(can_install() || !inst_dir.empty())) return -1;
    if ((i == B_UPDATE || i == B_UNINST) && inst_dir.empty()) return -1; return i; } return -1; }
static void set_iso(const wstring& p) { iso = p; probe_iso(); InvalidateRect(hwnd, 0, FALSE); }
static void click(int id) {
    switch (id) {
    case B_MIN: ShowWindow(hwnd, SW_MINIMIZE); break;
    case B_CLOSE: PostMessageW(hwnd, WM_CLOSE, 0, 0); break;
    case B_ISO: { wstring p; if (pick(false, p)) set_iso(p); break; }
    case B_DIR: { wstring p; if (pick(true, p)) { dest = p; size_t n = dest.size(); if (n < 10 || _wcsicmp(dest.c_str() + n - 9, L"TvC Stars")) dest += (dest.back() == L'\\' ? L"" : L"\\") + wstring(L"TvC Stars"); } break; }
    case B_INSTALL:
        if (mode == DONE || (mode == IDLE && launcher())) play();
        else if (mode == FAIL && !can_install()) update(); else start(false); break;
    case B_UPDATE: update(); break;
    case B_UNINST: uninstall(); break;
    case B_LOG: ShellExecuteW(0, L"open", logpath.c_str(), 0, 0, SW_SHOWNORMAL); break;
    case B_FOLDER: ShellExecuteW(0, L"open", inst_dir.c_str(), 0, 0, SW_SHOWNORMAL); break;
    case B_BACK: mode = IDLE; break;
    case B_HD: want_hd = !want_hd; break;
    case B_VIDEO: ShellExecuteW(0, L"open", (inst_dir + L"\\Enhance_Videos.bat").c_str(), 0, inst_dir.c_str(), SW_SHOWNORMAL); break;
    case B_GH: ShellExecuteW(0, L"open", URL_GH, 0, 0, SW_SHOWNORMAL); break;
    }
    InvalidateRect(hwnd, 0, FALSE);
}
static LRESULT CALLBACK wp(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_NCHITTEST: { POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)}; ScreenToClient(h, &p); float x = p.x / S, y = p.y / S; if (y < 230 && hit(x, y) < 0) return HTCAPTION; return HTCLIENT; }
    case WM_MOUSEMOVE: { mx = GET_X_LPARAM(l) / S; my = GET_Y_LPARAM(l) / S; int n = hit(mx, my); if (n != hot) { hot = n; InvalidateRect(h, 0, FALSE); } TRACKMOUSEEVENT te = {sizeof te, TME_LEAVE, h, 0}; TrackMouseEvent(&te); return 0; }
    case WM_MOUSELEAVE: hot = -1; InvalidateRect(h, 0, FALSE); return 0;
    case WM_SETCURSOR: if (LOWORD(l) == HTCLIENT) { SetCursor(LoadCursor(0, hot >= 0 ? IDC_HAND : IDC_ARROW)); return TRUE; } break;
    case WM_LBUTTONDOWN: down = hit(GET_X_LPARAM(l) / S, GET_Y_LPARAM(l) / S); SetCapture(h); InvalidateRect(h, 0, FALSE); return 0;
    case WM_LBUTTONUP: { ReleaseCapture(); int u = hit(GET_X_LPARAM(l) / S, GET_Y_LPARAM(l) / S), d = down; down = -1; if (u >= 0 && u == d) click(u); InvalidateRect(h, 0, FALSE); return 0; }
    case WM_DROPFILES: { wchar_t p[MAX_PATH * 2]; if (mode == IDLE && DragQueryFileW((HDROP)w, 0, p, MAX_PATH * 2)) set_iso(p); DragFinish((HDROP)w); return 0; }
    case WM_TIMER: if (mode == WORK || mode == IDLE) InvalidateRect(h, 0, FALSE); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); paint(dc); EndPaint(h, &ps); return 0; }
    case WM_CLOSE:
        if (mode == WORK) { if (MessageBoxW(h, L"The installation is running. Cancel it and quit?", APP, MB_YESNO | MB_ICONWARNING) != IDYES) return 0; cancel = true; HANDLE c = child; if (c) TerminateProcess(c, 1); }
        DestroyWindow(h); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// ---------- command line mode ----------
static void cli_open_out() {
    out_h = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!out_h || out_h == INVALID_HANDLE_VALUE || GetFileType(out_h) == FILE_TYPE_UNKNOWN) {   // started from a console: write there
        out_h = AttachConsole(ATTACH_PARENT_PROCESS) ? CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_WRITE, 0, OPEN_EXISTING, 0, 0) : INVALID_HANDLE_VALUE;
    }
    if (out_h != INVALID_HANDLE_VALUE) SetHandleInformation(out_h, HANDLE_FLAG_INHERIT, 0);   // the tools started below never hold the caller's pipe
}
static int cli_fail(const char* code, const wstring& msg, int rc = 1) { out(std::string("@error ") + code + " " + w2u(msg)); return rc; }
static void cli_disc() { out("@disc " + (iso_id.empty() ? std::string("-") : iso_id) + " " + iso_state + " " + w2u(iso_info)); }
// Stops the build when the caller goes away: everything this process started is in a job that ends with it.
static DWORD WINAPI parent_watch(LPVOID h) { WaitForSingleObject((HANDLE)h, INFINITE); cancel = true; HANDLE c = child; if (c) TerminateProcess(c, 1); if (job) TerminateJobObject(job, 3); ExitProcess(3); }
static int cli_prepare(const wstring& disc, const wstring& dir, DWORD parent) {
    job = CreateJobObjectW(0, 0);
    if (job) { JOBOBJECT_EXTENDED_LIMIT_INFORMATION li = {}; li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE; SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof li); AssignProcessToJobObject(job, GetCurrentProcess()); }
    if (parent) { HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, parent); if (!p) return cli_fail("usage", L"--parent: no such process"); CloseHandle(CreateThread(0, 0, parent_watch, p, 0, 0)); }
    dest = dir; while (dest.size() > 3 && (dest.back() == L'\\' || dest.back() == L'/')) dest.pop_back();
    wstring GO = dest + L"\\TvC_Stars", have = game_dir(GO) + L"\\DATA";
    bool update = false;
    if (disc == L"-") {   // no disc: the data already in the folder (an update, or a rebuild with other source)
        if (!exists(have + L"\\sys\\main.dol")) return cli_fail("no-data", L"There is no game data in " + GO + L" yet: give your disc.");
        iso = have; probe_iso(); cli_disc(); if (iso_ok != 1) return cli_fail(("disc-" + iso_state).c_str(), iso_info);
        update = true; data_dir.clear();
    } else {
        iso = disc; probe_iso(); cli_disc();
        if (iso_ok != 1) return cli_fail(("disc-" + iso_state).c_str(), iso_info);
        if (exists(have + L"\\sys\\main.dol") && game_id(have) == iso_id) { update = true; data_dir.clear(); }   // same disc already there: no need to read it again
    }
    if (tools_dir.empty() && !pay_off && !exists(dest + L"\\tools\\toolchain\\bin")) return cli_fail("no-tools", L"No tools: give --tools <folder> or use the full installer.");
    if (!tools_dir.empty() && !exists(tools_dir + L"\\toolchain\\python\\python.exe")) return cli_fail("no-tools", L"--tools: no toolchain\\python\\python.exe in " + tools_dir);
    if (!tools_dir.empty() && !exists(tools_dir + L"\\dolphin\\DolphinTool.exe") && !update && data_dir.empty()) return cli_fail("no-tools", L"--tools: no dolphin\\DolphinTool.exe in " + tools_dir);
    if (!src_dir.empty() && !exists(src_dir + L"\\CMakeLists.txt")) return cli_fail("usage", L"--source: no CMakeLists.txt in " + src_dir);
    if (src_dir.empty() && !pay_off && !exists(dest + L"\\source\\CMakeLists.txt")) return cli_fail("usage", L"No source: give --source <folder> or use the full installer.");
    if (SHCreateDirectoryExW(0, dest.c_str(), 0) != ERROR_SUCCESS && !exists(dest)) return cli_fail("folder", L"Cannot create " + dest);
    logpath = dest + L"\\install.log"; glog = _wfopen(logpath.c_str(), L"w"); out("@log " + w2u(logpath));
    ph_start_build(tools_dir.empty() && pay_off, !src_dir.empty(), !update && data_dir.empty(), dest + L"\\work\\disc");
    bool ok = (!tools_dir.empty() || !pay_off || extract_payload()) && build(update); ph_finish(ok);
    if (glog) { fclose(glog); glog = 0; }
    if (!ok) return cancel ? cli_fail("cancelled", L"Cancelled.", 3) : cli_fail("build", fail_msg);
    out_progress(1); out("@done " + w2u(GO)); return 0;
}
// Starts the game the way Play.bat does: tvc.exe <game data>\sys from its own folder.
static int cli_play(const wstring& dir, const std::vector<wstring>& args, bool wait) {
    wstring GO = exists(dir + L"\\tvc.exe") ? dir : dir + L"\\TvC_Stars";
    if (!exists(GO + L"\\tvc.exe")) return cli_fail("not-installed", L"No tvc.exe in " + GO);
    wstring GD = game_dir(GO);
    if (!exists(GD + L"\\DATA\\sys\\main.dol")) return cli_fail("no-data", L"No game data in " + GO);
    wstring cmd = L"\"" + GO + L"\\tvc.exe\" \"" + GD.substr(GO.size() + 1) + L"\\DATA\\sys\""; for (auto& a : args) cmd += L" \"" + a + L"\"";
    STARTUPINFOW si = {sizeof si}; PROCESS_INFORMATION pi;
    if (!CreateProcessW(0, &cmd[0], 0, 0, FALSE, 0, 0, GO.c_str(), &si, &pi)) return cli_fail("start", L"Could not start tvc.exe");
    out("@pid " + std::to_string(pi.dwProcessId)); CloseHandle(pi.hThread);
    DWORD rc = 0; if (wait) { WaitForSingleObject(pi.hProcess, INFINITE); GetExitCodeProcess(pi.hProcess, &rc); out("@exit " + std::to_string(rc)); }
    CloseHandle(pi.hProcess); return (int)rc;
}
// --prepare <disc|folder|-> <dir> | --probe <disc|folder> | --play <dir> [--wait] [-- <tvc.exe args>] | --vcruntime --tools <dir>;
static int cli_main(int argc, wchar_t** argv) {
    int verb = 0; wstring a1, a2; DWORD parent = 0; bool wait = false, bad = false; std::vector<wstring> pass;
    for (int i = 1; i < argc; i++) {
        wstring a = argv[i]; auto need = [&](int n) { return i + n < argc; };
        if (a == L"--prepare" && need(2)) { verb = 1; a1 = argv[++i]; a2 = argv[++i]; }
        else if (a == L"--probe" && need(1)) { verb = 2; a1 = argv[++i]; }
        else if (a == L"--play" && need(1)) { verb = 3; a1 = argv[++i]; }
        else if (a == L"--vcruntime") verb = 4;
        else if (a == L"--tools" && need(1)) tools_dir = argv[++i];
        else if (a == L"--source" && need(1)) src_dir = argv[++i];
        else if (a == L"--cmake" && need(1)) cmake_args.push_back(argv[++i]);
        else if (a == L"--disc-ids" && need(1)) disc_ids = w2u(argv[++i]);
        else if (a == L"--parent" && need(1)) parent = wcstoul(argv[++i], 0, 10);
        else if (a == L"--wait") wait = true;
        else if (a == L"--") { while (++i < argc) pass.push_back(argv[i]); }
        else if (a.rfind(L"--", 0) == 0) bad = true;
    }
    bool any = verb != 0 || bad || !tools_dir.empty() || !src_dir.empty();
    if (!any) return -1;
    cli = true; cli_open_out(); out("@tvcs 1 " + w2u(VER));
    if (verb <= 0 || bad) return cli_fail("usage", L"usage: --prepare <disc|extracted folder|-> <install folder> [--tools <dir>] [--source <dir>] [--cmake -DNAME=value]... [--disc-ids STKP08,...] [--parent <pid>] | --probe <disc|folder> [--tools <dir>] | --play <install folder> [--wait] [-- args] | --vcruntime --tools <dir>", 2);
    for (auto& c : cmake_args) {   // only -DNAME=value, so nothing else reaches cmake's command line
        bool ok = c.size() > 3 && c.rfind(L"-D", 0) == 0 && c.find(L'=') != wstring::npos && c.find(L'"') == wstring::npos;
        for (size_t k = 2; ok && c[k] != L'='; k++) ok = iswalnum(c[k]) || c[k] == L'_' || c[k] == L':';
        if (!ok) return cli_fail("usage", L"--cmake takes -DNAME=value, not " + c, 2);
    }
    if (verb == 2) { iso = a1; probe_iso(); cli_disc(); return iso_ok == 1 ? 0 : 1; }
    if (verb == 3) return cli_play(a1, pass, wait);
    if (verb == 4) {   // --vcruntime --tools <dir>: only the Microsoft Visual C++ runtime check (and install), for a launcher that skips the build
        if (tools_dir.empty()) return cli_fail("usage", L"--vcruntime needs --tools <dir>", 2);
        if (!ensure_vcrt(tools_dir, true)) return cli_fail("vcruntime", fail_msg);
        out("@done vcruntime"); return 0;
    }
    return cli_prepare(a1, a2, parent);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); CoInitializeEx(0, COINIT_APARTMENTTHREADED);
    wchar_t mp[MAX_PATH * 2]; GetModuleFileNameW(0, mp, MAX_PATH * 2); me = mp;
    { FILE* f = _wfopen(me.c_str(), L"rb"); if (f) { struct { uint64_t off; uint32_t n, magic; } tr = {}; _fseeki64(f, -16, SEEK_END); if (fread(&tr, 16, 1, f) == 1 && tr.magic == 0x53435654u) { pay_off = tr.off; pay_files = tr.n; } fclose(f); } }
    { int argc; wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc); int rc = cli_main(argc, argv); if (rc >= 0) { CoUninitialize(); return rc; } }
    load_install(); dest = !inst_dir.empty() ? inst_dir : known(FOLDERID_Profile) + L"\\Games\\TvC Stars";
    int argc; wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc); bool want_un = false;
    for (int i = 1; i < argc; i++) { if (!_wcsicmp(argv[i], L"/uninstall")) want_un = true; else if (!_wcsicmp(argv[i], L"/install") && i + 2 < argc) { iso = argv[++i]; dest = argv[++i]; probe_iso(); auto_install = true; } else if (!_wcsicmp(argv[i], L"/update") && i + 1 < argc) { dest = inst_dir = argv[++i]; auto_update = true; } }
    GdiplusStartupInput gi; ULONG_PTR tok; GdiplusStartup(&tok, &gi, 0);
    { FontFamily ff(L"Bahnschrift"); bool bahn = ff.IsAvailable(); fTitle = new Font(bahn ? L"Bahnschrift" : L"Segoe UI", 76, bahn ? FontStyleBold : FontStyleBold, UnitPixel); }
    fSub = new Font(L"Segoe UI", 18, FontStyleRegular, UnitPixel); fLabel = new Font(L"Segoe UI Semibold", 12, FontStyleRegular, UnitPixel); fText = new Font(L"Segoe UI", 16, FontStyleRegular, UnitPixel);
    fBtn = new Font(L"Segoe UI Semibold", 14, FontStyleRegular, UnitPixel); fBig = new Font(L"Segoe UI Semibold", 19, FontStyleRegular, UnitPixel); fSmall = new Font(L"Segoe UI", 13, FontStyleRegular, UnitPixel);
    fStatus = new Font(L"Segoe UI Semibold", 22, FontStyleRegular, UnitPixel);
    WNDCLASSW wc = {CS_DROPSHADOW, wp, 0, 0, hi, LoadIconW(hi, MAKEINTRESOURCEW(1)), LoadCursor(0, IDC_ARROW), 0, 0, L"TvCSetup"}; RegisterClassW(&wc);
    POINT pt = {GetSystemMetrics(SM_CXSCREEN) / 2, GetSystemMetrics(SM_CYSCREEN) / 2}; HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY); UINT dx = 96, dy = 96;
    { typedef HRESULT(WINAPI * GDFM)(HMONITOR, int, UINT*, UINT*); HMODULE sh = LoadLibraryW(L"shcore.dll"); GDFM g = sh ? (GDFM)(void*)GetProcAddress(sh, "GetDpiForMonitor") : 0; if (g) g(mon, 0, &dx, &dy); } S = dx / 96.f;
    MONITORINFO mi = {sizeof mi}; GetMonitorInfoW(mon, &mi); int ww = (int)(W * S), hh = (int)(H * S);
    hwnd = CreateWindowExW(WS_EX_APPWINDOW | WS_EX_ACCEPTFILES, L"TvCSetup", launcher() ? L"TvC Stars" : L"TvC Stars - Installer", WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU, (mi.rcWork.left + mi.rcWork.right - ww) / 2, (mi.rcWork.top + mi.rcWork.bottom - hh) / 2, ww, hh, 0, 0, hi, 0);
    DWORD corner = 2; DwmSetWindowAttribute(hwnd, 33, &corner, sizeof corner); BOOL dark = TRUE; DwmSetWindowAttribute(hwnd, 20, &dark, sizeof dark);
    ShowWindow(hwnd, SW_SHOW); SetTimer(hwnd, 1, 33, 0); t0 = GetTickCount();
    if (launcher() && !want_un && !auto_update) CloseHandle(CreateThread(0, 0, check_new, 0, 0, 0));
    if (want_un) uninstall(); else if (auto_update) update(); else if (auto_install && can_install()) start(false);
    MSG msg; while (GetMessageW(&msg, 0, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    GdiplusShutdown(tok); return 0;
}
