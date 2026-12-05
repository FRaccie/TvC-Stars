# Reference screenshots from Dolphin: builds a .dtm movie from a TVC_INPUT-style script,
# runs Dolphin, captures the render window every N seconds.
# usage: python refshot.py "<script>" seconds interval outprefix
import sys, struct, subprocess, time, ctypes, os
from ctypes import wintypes
from PIL import Image
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
DOL = os.path.join(ROOT, 'tools', 'dolphin', 'Dolphin-x64', 'Dolphin.exe')
GAME = os.path.join(ROOT, 'game', 'Tatsunoko vs. Capcom - Ultimate All-Stars (Europe).rvz')
KEYS = {'L': (1, 0x01), 'R': (1, 0x02), 'D': (0, 0x80), 'U': (0, 0x40), 'Z': (0, 0x20), 'A': (0, 0x02), 'B': (0, 0x04),
        'X': (0, 0x08), 'Y': (0, 0x10), 'S': (0, 0x01)}

def states(script):
    ph = 0
    for seg in script.split(','):
        if not seg: continue
        n, _, ks = seg.partition(':'); pulse = '*' in ks
        for _ in range(int(n)):
            ph += 1
            st = bytearray([0, 0x40, 0, 0, 128, 128, 128, 128])
            if not pulse or ph % 20 < 5:
                for k in ks:
                    if k in KEYS: b, m = KEYS[k]; st[b] |= m
                    if k == 'L': st[4] = 0
                    if k == 'R': st[4] = 255
                    if k == 'U': st[5] = 255
                    if k == 'D': st[5] = 0
            yield bytes(st)

def dtm(script, path):
    body = b''.join(states(script)); n = len(body) // 8
    h = bytearray(256); h[0:4] = b'DTM\x1a'; h[4:10] = b'STKP08'; h[10] = 1; h[11] = 1
    struct.pack_into('<QQ', h, 13, n, n)
    open(path, 'wb').write(bytes(h) + body)

u32 = ctypes.windll.user32
def find_render(pid):
    res = []
    @ctypes.WINFUNCTYPE(ctypes.c_bool, wintypes.HWND, wintypes.LPARAM)
    def cb(h, _):
        buf = ctypes.create_unicode_buffer(256); u32.GetWindowTextW(h, buf, 256); t = buf.value
        p = wintypes.DWORD(); u32.GetWindowThreadProcessId(h, ctypes.byref(p))
        if p.value == pid and u32.IsWindowVisible(h) and 'STKP08' in t: res.append(h)
        return True
    u32.EnumWindows(cb, 0); return res[0] if res else None

def grab(h, path):
    r = wintypes.RECT(); u32.GetClientRect(h, ctypes.byref(r)); w, hh = r.right, r.bottom
    if w < 10: return
    g = ctypes.windll.gdi32; dc = u32.GetDC(h); mdc = g.CreateCompatibleDC(dc); bm = g.CreateCompatibleBitmap(dc, w, hh); g.SelectObject(mdc, bm)
    u32.PrintWindow(h, mdc, 3)
    bi = struct.pack('<IiiHHIIiiII', 40, w, -hh, 1, 32, 0, 0, 0, 0, 0, 0); buf = ctypes.create_string_buffer(w * hh * 4)
    g.GetDIBits(mdc, bm, 0, hh, buf, bi, 0)
    Image.frombuffer('RGBA', (w, hh), buf, 'raw', 'BGRA', 0, 1).convert('RGB').save(path)
    g.DeleteObject(bm); g.DeleteDC(mdc); u32.ReleaseDC(h, dc)

SC = {'A': 0x64, 'B': 0x65, 'S': 0x66, 'X': 0x73, 'Y': 0x7E, 'Z': 0x94, 'U': 0x70, 'D': 0x79, 'L': 0x7B, 'R': 0x7D}
class KI(ctypes.Structure): _fields_ = [('vk', wintypes.WORD), ('sc', wintypes.WORD), ('fl', wintypes.DWORD), ('t', wintypes.DWORD), ('ex', ctypes.c_size_t), ('pad', ctypes.c_byte * 8)]
class INP(ctypes.Structure): _fields_ = [('type', wintypes.DWORD), ('ki', KI)]
def key(sc, up):
    i = INP(1, KI(0, sc, 8 | (2 if up else 0), 0, 0)); u32.SendInput(1, ctypes.byref(i), ctypes.sizeof(INP))
def frames(script):  # yields set of keys per 1/60 s
    ph = 0
    for seg in script.split(','):
        if not seg: continue
        n, _, ks = seg.partition(':'); pulse = '*' in ks
        for _ in range(int(n)):
            ph += 1; yield set(k for k in ks if k in SC) if (not pulse or ph % 20 < 5) else set()

if __name__ == '__main__':
    script, secs, iv, out = sys.argv[1], float(sys.argv[2]), float(sys.argv[3]), sys.argv[4]
    p = subprocess.Popen([DOL, '-b', '-e', GAME])
    t0 = time.time(); k = 0; nxt = t0 + iv; held = set(); it = frames(script); fr = 0
    try:
        while time.time() - t0 < secs:
            cur = next(it, set())
            for c in cur - held: key(SC[c], 0)
            for c in held - cur: key(SC[c], 1)
            held = cur; fr += 1
            if time.time() >= nxt:
                nxt += iv; h = find_render(p.pid)
                if h: grab(h, '%s_%03d.png' % (out, k)); k += 1
            d = t0 + fr / 60 - time.time()
            if d > 0: time.sleep(d)
    finally:
        for c in held: key(SC[c], 1)
        p.kill()
