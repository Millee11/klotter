// Klotter - ritar ovanpå skärmen. Ren Win32, ingen GPU-kontext, inga hooks, ingen polling.
//
// Fönster (varje ägs av det förra så z-ordningen håller):
//   ink   - alltid genomklickbart, visar bläcket. Dolt när det inte finns något att visa.
//   input - nästan osynligt, fångar musen. Visas bara när ett ritverktyg är valt.
//   bar   - verktygsfältet.
// Bläck = base (färdiga objekt) + live (det som ritas nu, som täckningsmask) -> front -> skärmen.
#define NOMINMAX
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <objidl.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <set>
#include <string>
#include <vector>
using std::max; using std::min;
#include <gdiplus.h>

// ---------------------------------------------------------------- kommandon
enum { INK, CURSOR, PEN, HIGH, ERASE, LINE, ARROW, RECTT, ELLIPSE, TEXTT, SHOT, UNDO, REDO, CLEARALL,
       SIZEUP, SIZEDOWN, FADE, WHITEB, BLACKB, HALO, LASTCOL, BAR, COL0, NHOT = COL0 + 6, COLEND = COL0 + 16,
       PICK = COLEND, MENU, NCMD };
#define CS(k) MAKEWORD(k, HOTKEYF_CONTROL | HOTKEYF_SHIFT)
#define AS(k) MAKEWORD(k, HOTKEYF_ALT | HOTKEYF_SHIFT)
bool swedish = false;
const wchar_t* tr(const wchar_t* en, const wchar_t* sv) { return swedish ? sv : en; }
struct Cmd { const wchar_t *en, *sv; WORD hot; const wchar_t* name() const { return tr(en, sv); } };
const Cmd cmds[NCMD] = {
    {L"Show/hide ink", L"Visa/dölj bläck", CS('1')}, {L"Mouse pointer", L"Muspekare", CS('2')}, {L"Pen", L"Penna", CS('3')}, {L"Highlighter", L"Överstrykning", CS('4')},
    {L"Eraser", L"Sudd", CS('5')}, {L"Line", L"Linje", CS('L')}, {L"Arrow", L"Pil", CS('A')}, {L"Rectangle", L"Rektangel", CS('R')}, {L"Ellipse", L"Ellips", CS('E')},
    {L"Text", L"Text", CS('T')}, {L"Screenshot (drag an area, click = full screen)", L"Skärmbild (dra område, klick = hel skärm)", CS(VK_SNAPSHOT)}, {L"Undo", L"Ångra", CS('6')},
    {L"Redo", L"Gör om", CS('8')}, {L"Clear all", L"Rensa allt", CS('7')}, {L"Larger", L"Större", CS(VK_OEM_6)}, {L"Smaller", L"Mindre", CS(VK_OEM_4)},
    {L"Fading ink", L"Tonande bläck", CS('F')}, {L"Whiteboard", L"Whiteboard", CS('W')}, {L"Blackboard", L"Blackboard", CS('B')}, {L"Highlight pointer", L"Markera muspekaren", 0},
    {L"Previous color", L"Förra färgen", CS('9')}, {L"Show/hide toolbar", L"Visa/dölj verktygsfält", CS('0')},
    {L"Color 1", L"Färg 1", AS('1')}, {L"Color 2", L"Färg 2", AS('2')}, {L"Color 3", L"Färg 3", AS('3')}, {L"Color 4", L"Färg 4", AS('4')}, {L"Color 5", L"Färg 5", AS('5')},
    {L"Color 6", L"Färg 6", AS('6')}, {L"Color 7", L"Färg 7", 0}, {L"Color 8", L"Färg 8", 0}, {L"Color 9", L"Färg 9", 0}, {L"Color 10", L"Färg 10", 0}, {L"Color 11", L"Färg 11", 0},
    {L"Color 12", L"Färg 12", 0}, {L"Color 13", L"Färg 13", 0}, {L"Color 14", L"Färg 14", 0}, {L"Color 15", L"Färg 15", 0}, {L"Color 16", L"Färg 16", 0},
    {L"Custom color", L"Egen färg", 0}, {L"Menu", L"Meny", 0}};

// ---------------------------------------------------------------- bildytor och rasterisering
struct P { float x, y, w; };  // w = tryck, 0..1
struct Img { uint32_t* p = nullptr; RECT a{}; int w = 0; uint32_t* at(int x, int y) const { return p + (size_t)(y - a.top) * w + (x - a.left); } };
struct Mask { uint8_t* p = nullptr; RECT a{}; int w = 0; uint8_t* at(int x, int y) const { return p + (size_t)(y - a.top) * w + (x - a.left); } };

RECT inter(RECT a, RECT b) { RECT r; IntersectRect(&r, &a, &b); return r; }
RECT join(RECT a, RECT b) { RECT r; UnionRect(&r, &a, &b); return r; }
bool empty(RECT r) { return IsRectEmpty(&r); }

// Linje med runda ändar. max() mot masken ger jämn täckning även där strecket korsar sig självt.
void capsule(const Mask& m, RECT clip, P a, P b, float ra, float rb) {
    float R = max(ra, rb) + 1, dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
    clip = inter(clip, m.a);
    int y0 = max((int)clip.top, (int)floorf(min(a.y, b.y) - R)), y1 = min((int)clip.bottom, (int)ceilf(max(a.y, b.y) + R) + 1);
    for (int y = y0; y < y1; y++) {
        float py = y + .5f, t0 = 0, t1 = 1;
        if (fabsf(dy) > .01f) {  // hoppa över pixlar på raden som linjen inte kan nå
            float u = (py - R - a.y) / dy, v = (py + R - a.y) / dy;
            t0 = std::clamp(min(u, v), 0.f, 1.f); t1 = std::clamp(max(u, v), 0.f, 1.f);
        }
        float xa = a.x + dx * t0, xb = a.x + dx * t1;
        int x0 = max((int)clip.left, (int)floorf(min(xa, xb) - R)), x1 = min((int)clip.right, (int)ceilf(max(xa, xb) + R) + 1);
        if (x0 >= x1) continue;
        uint8_t* q = m.at(x0, y);
        for (int x = x0; x < x1; x++, q++) {
            float px = x + .5f - a.x, qy = py - a.y;
            float t = l2 > 0 ? std::clamp((px * dx + qy * dy) / l2, 0.f, 1.f) : 0;
            float ex = px - dx * t, ey = qy - dy * t;
            float c = ra + (rb - ra) * t + .5f - sqrtf(ex * ex + ey * ey);
            if (c > 0) *q = max(*q, (uint8_t)(min(c, 1.f) * 255));
        }
    }
}

inline uint32_t over(uint32_t d, COLORREF c, uint32_t a) {
    auto ch = [&](uint32_t s, int sh) { return ((s * a + ((d >> sh) & 255) * (255 - a) + 127) / 255) << sh; };
    return ch(255, 24) | ch(GetRValue(c), 16) | ch(GetGValue(c), 8) | ch(GetBValue(c), 0);
}
void blend(const Img& d, const Mask& m, RECT r, COLORREF c, int alpha) {
    r = inter(inter(r, d.a), m.a);
    for (int y = r.top; y < r.bottom; y++) {
        uint32_t* p = d.at(r.left, y); uint8_t* q = m.at(r.left, y);
        for (int n = r.right - r.left; n--; p++, q++) if (*q) *p = over(*p, c, *q * alpha / 255);
    }
}
HBITMAP makeDib(int w, int h, uint32_t** bits) {
    BITMAPINFO bi{{sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB}};
    return CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, (void**)bits, nullptr, 0);
}

// ---------------------------------------------------------------- objekt
struct Item {
    int type = PEN; COLORREF rgb = 0; float w = 4; int alpha = 255;
    std::vector<P> p; std::wstring text;
    int hold = 0; double born = 0;  // hold > 0: ms innan det tonar bort
    RECT box{};
};
using Ptr = std::shared_ptr<Item>;
using List = std::vector<Ptr>;
const int FADE_MS = 600;

double now() {
    static LARGE_INTEGER f = [] { LARGE_INTEGER q; QueryPerformanceFrequency(&q); return q; }();
    LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart * 1000.0 / f.QuadPart;
}
P mid(P a, P b) { return {(a.x + b.x) / 2, (a.y + b.y) / 2, (a.w + b.w) / 2}; }

// Biten som tillkommer med punkt i (utjämnad kurva genom mittpunkterna).
template <class F> void penPiece(const std::vector<P>& p, size_t i, F f) {
    if (i == 0) return f(p[0], p[0]);
    if (i == 1) return f(p[0], mid(p[0], p[1]));
    P a = mid(p[i - 2], p[i - 1]), c = p[i - 1], b = mid(p[i - 1], p[i]), prev = a;
    int n = std::clamp((int)(hypotf(b.x - a.x, b.y - a.y) / 4), 1, 32);
    for (int k = 1; k <= n; k++) {
        float t = (float)k / n, u = 1 - t, A = u * u, B = 2 * u * t, C = t * t;
        P q{A * a.x + B * c.x + C * b.x, A * a.y + B * c.y + C * b.y, A * a.w + B * c.w + C * b.w};
        f(prev, q); prev = q;
    }
}
template <class F> void segments(const Item& it, F f) {
    if (it.p.empty() || it.type == TEXTT) return;
    P a = it.p.front(), b = it.p.back(); a.w = it.type <= HIGH ? a.w : 1; if (it.type > HIGH) b.w = 1;
    switch (it.type) {
    case PEN: case HIGH:
        for (size_t i = 0; i < it.p.size(); i++) penPiece(it.p, i, f);
        if (it.p.size() > 1) f(mid(it.p[it.p.size() - 2], b), b);
        break;
    case LINE: f(a, b); break;
    case ARROW: {
        f(a, b);
        float an = atan2f(b.y - a.y, b.x - a.x), L = max(14.f, it.w * 4);
        for (float s : {2.65f, -2.65f}) f(b, P{b.x + L * cosf(an + s), b.y + L * sinf(an + s), 1});
        break; }
    case RECTT: { P c{b.x, a.y, 1}, d{a.x, b.y, 1}; f(a, c); f(c, b); f(b, d); f(d, a); break; }
    case ELLIPSE: {
        float cx = (a.x + b.x) / 2, cy = (a.y + b.y) / 2, rx = fabsf(b.x - a.x) / 2, ry = fabsf(b.y - a.y) / 2;
        int n = std::clamp((int)((rx + ry) / 2), 24, 240); P prev{cx + rx, cy, 1};
        for (int i = 1; i <= n; i++) { float t = 6.2831853f * i / n; P q{cx + rx * cosf(t), cy + ry * sinf(t), 1}; f(prev, q); prev = q; }
        break; }
    }
}
HFONT textFont(float px) { return CreateFontW(-(int)px, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI"); }
const UINT DTF = DT_NOPREFIX | DT_EXPANDTABS | DT_NOCLIP;
void measure(Item& it) {
    if (it.type == TEXTT) {
        HDC dc = CreateCompatibleDC(nullptr); HFONT f = textFont(it.w); HGDIOBJ o = SelectObject(dc, f);
        RECT r{}; std::wstring s = it.text + L"|"; DrawTextW(dc, s.c_str(), -1, &r, DTF | DT_CALCRECT);
        SelectObject(dc, o); DeleteObject(f); DeleteDC(dc);
        int x = (int)it.p[0].x, y = (int)it.p[0].y; it.box = {x - 4, y - 2, x + r.right + 8, y + r.bottom + 2};
        return;
    }
    float l = 1e9f, t = 1e9f, r = -1e9f, b = -1e9f;
    segments(it, [&](P a, P c) { for (P q : {a, c}) { l = min(l, q.x); t = min(t, q.y); r = max(r, q.x); b = max(b, q.y); } });
    float e = it.w / 2 + 2; it.box = {(int)floorf(l - e), (int)floorf(t - e), (int)ceilf(r + e), (int)ceilf(b + e)};
}
void raster(const Item& it, const Mask& m, RECT clip, bool caret = false) {
    if (it.type != TEXTT) { segments(it, [&](P a, P b) { capsule(m, clip, a, b, a.w * it.w / 2, b.w * it.w / 2); }); return; }
    RECT c = inter(inter(clip, it.box), m.a); if (empty(c)) return;
    int w = c.right - c.left, h = c.bottom - c.top; Img im; im.a = c; im.w = w;
    HBITMAP bmp = makeDib(w, h, &im.p); if (!bmp) return;
    HDC dc = CreateCompatibleDC(nullptr); HGDIOBJ ob = SelectObject(dc, bmp); HFONT f = textFont(it.w); HGDIOBJ of = SelectObject(dc, f);
    SetTextColor(dc, RGB(255, 255, 255)); SetBkMode(dc, TRANSPARENT);
    std::wstring s = it.text + (caret ? L"|" : L""); RECT r{it.box.left + 4 - c.left, it.box.top + 2 - c.top, w, h};
    DrawTextW(dc, s.c_str(), (int)s.size(), &r, DTF); GdiFlush();
    for (int y = c.top; y < c.bottom; y++) for (int x = c.left; x < c.right; x++) *m.at(x, y) = max(*m.at(x, y), (uint8_t)(*im.at(x, y) >> 8));
    SelectObject(dc, of); SelectObject(dc, ob); DeleteObject(f); DeleteDC(dc); DeleteObject(bmp);
}
float segDist(float x, float y, P a, P b) {
    float dx = b.x - a.x, dy = b.y - a.y, l = dx * dx + dy * dy, t = l > 0 ? std::clamp(((x - a.x) * dx + (y - a.y) * dy) / l, 0.f, 1.f) : 0;
    return hypotf(x - a.x - dx * t, y - a.y - dy * t);
}
bool hits(const Item& it, float x, float y, float r) {
    RECT b = it.box; InflateRect(&b, (int)r, (int)r); POINT q{(int)x, (int)y};
    if (!PtInRect(&b, q)) return false;
    if (it.type == TEXTT) return true;
    bool h = false; segments(it, [&](P a, P c) { h = h || segDist(x, y, a, c) <= r + it.w / 2 * max(a.w, c.w); }); return h;
}
int fadeAlpha(const Item& it, double t) {
    if (!it.hold) return it.alpha;
    return (int)(it.alpha * std::clamp(1 - (t - it.born - it.hold) / FADE_MS, 0.0, 1.0));
}

// ---------------------------------------------------------------- dokument med ångra
struct Doc {
    List cur; std::vector<List> un, re;
    void push() { un.push_back(cur); re.clear(); if (un.size() > 200) un.erase(un.begin()); }
    bool step(std::vector<List>& from, std::vector<List>& to) {
        if (from.empty()) return false;
        to.push_back(std::move(cur)); cur = std::move(from.back()); from.pop_back(); return true;
    }
    void purge(double t) {  // borttonade objekt ska inte kunna ångras tillbaka
        auto dead = [&](const Ptr& i) { return i->hold && t >= i->born + i->hold + FADE_MS; };
        auto clean = [&](List& l) { l.erase(std::remove_if(l.begin(), l.end(), dead), l.end()); };
        clean(cur);
        for (auto* v : {&un, &re}) {
            for (auto& l : *v) clean(l);
            v->erase(std::unique(v->begin(), v->end()), v->end());
            while (!v->empty() && v->back() == cur) v->pop_back();
        }
    }
} doc;

// ---------------------------------------------------------------- tillstånd
HINSTANCE inst; HWND ink, input, bar, halo, tips;
RECT scr; HDC frontDC; HBITMAP frontBmp; HGDIOBJ oldBmp; Img base, front; Mask liveMask;
Ptr live; size_t eraseUndo; bool erasing, erasePushed, byPointer, inkOn = true, modal, haloDirty; P last; RECT dirty{};
double lastPresent, lastHalo; HWND prevFg;
int tool = CURSOR, shotReturn = CURSOR, board, boardScreen = -1, fadeMode, lastFade = 2;
int sizes[NCMD]; bool ownSize, wheelSize = true, haloOn, hotOn = true, saveFile = true, remember, barOn = true;
WORD hot[NHOT]; bool hotFail[NHOT];
COLORREF color = RGB(191, 33, 16), prevColor = RGB(0, 173, 239), palette[16] = {
    RGB(0,173,239), RGB(254,242,0), RGB(255,11,136), RGB(0,0,0), RGB(31,212,48), RGB(231,76,60), RGB(255,255,255), RGB(191,33,16),
    RGB(255,127,0), RGB(142,68,173), RGB(44,62,80), RGB(26,188,156), RGB(52,152,219), RGB(149,165,166), RGB(123,74,18), RGB(255,182,193)};
std::wstring dir, ini, shotDir; int barX = 40, barY = 120;
HCURSOR brushCur; NOTIFYICONDATAW tray; UINT wmTaskbar; const UINT WM_TRAY = WM_APP + 1, WM_SHOWBAR = WM_APP + 2;
const int fadeHold[] = {0, 1000, 3000, 7000};
const int widths[] = {2, 3, 5, 8, 12, 20, 32, 48}, fonts[] = {14, 18, 24, 32, 44, 60, 84, 120};

void cmd(int c); void drawBar(); void applyHotkeys(); void showMenu();
float width(int t) { int i = sizes[t]; return t == TEXTT ? fonts[i] : t == HIGH || t == ERASE ? widths[i] * 3 : widths[i]; }

// ---------------------------------------------------------------- rendering
void freeCanvas() {
    if (frontDC) { SelectObject(frontDC, oldBmp); DeleteDC(frontDC); frontDC = nullptr; }
    if (frontBmp) { DeleteObject(frontBmp); frontBmp = nullptr; }
    if (base.p) VirtualFree(base.p, 0, MEM_RELEASE);
    if (liveMask.p) VirtualFree(liveMask.p, 0, MEM_RELEASE);
    base.p = front.p = nullptr; liveMask.p = nullptr;
}
bool canvas();
void compose(RECT r) {  // front = base + live
    r = inter(r, scr); if (empty(r) || !front.p) return;
    int n = r.right - r.left;
    for (int y = r.top; y < r.bottom; y++) {
        if (inkOn) memcpy(front.at(r.left, y), base.at(r.left, y), n * 4); else memset(front.at(r.left, y), 0, n * 4);
    }
    if (live) blend(front, liveMask, inter(r, live->box), live->rgb, live->alpha);
    dirty = join(dirty, r);
}
void paint(const Item& it, RECT clip, double t) {
    RECT r = inter(inter(it.box, clip), scr); if (empty(r)) return;
    static std::vector<uint8_t> buf; Mask m; m.a = r; m.w = r.right - r.left;
    buf.assign((size_t)m.w * (r.bottom - r.top), 0); m.p = buf.data();
    raster(it, m, r); blend(base, m, r, it.rgb, fadeAlpha(it, t));
}
std::vector<RECT> monitors() {
    std::vector<RECT> v;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR, HDC, LPRECT r, LPARAM p) -> BOOL { ((std::vector<RECT>*)p)->push_back(*r); return TRUE; }, (LPARAM)&v);
    return v;
}
void render(RECT r) {  // rita om alla färdiga objekt i r
    r = inter(r, scr); if (empty(r) || !canvas()) return;
    for (int y = r.top; y < r.bottom; y++) memset(base.at(r.left, y), 0, (r.right - r.left) * 4);
    if (board) {
        auto ms = monitors(); RECT b = boardScreen >= 0 && boardScreen < (int)ms.size() ? ms[boardScreen] : scr; b = inter(b, r);
        for (int y = b.top; y < b.bottom; y++) std::fill_n(base.at(b.left, y), b.right - b.left, board == WHITEB ? 0xFFFFFFFFu : 0xFF16181Cu);
    }
    double t = now(); for (auto& i : doc.cur) paint(*i, r, t);
    compose(r);
}
bool canvas() {
    if (front.p) return true;
    int w = scr.right - scr.left, h = scr.bottom - scr.top;
    frontBmp = makeDib(w, h, &front.p); frontDC = CreateCompatibleDC(nullptr);
    base.p = (uint32_t*)VirtualAlloc(nullptr, (size_t)w * h * 4, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    liveMask.p = (uint8_t*)VirtualAlloc(nullptr, (size_t)w * h, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!frontBmp || !base.p || !liveMask.p) { if (!frontBmp) front.p = nullptr; oldBmp = nullptr; freeCanvas(); return false; }
    oldBmp = SelectObject(frontDC, frontBmp);
    base.a = front.a = liveMask.a = scr; base.w = front.w = liveMask.w = w;
    render(scr); return true;
}
bool visible() { return live || (inkOn && (board || !doc.cur.empty())); }
void present() {
    bool show = visible();
    if (show && canvas() && !empty(dirty)) {
        POINT dst{scr.left, scr.top}, src{}; SIZE sz{scr.right - scr.left, scr.bottom - scr.top};
        BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA}; RECT d = dirty; OffsetRect(&d, -scr.left, -scr.top);
        UPDATELAYEREDWINDOWINFO u{sizeof u, nullptr, &dst, &sz, frontDC, &src, 0, &bf, ULW_ALPHA, &d};
        UpdateLayeredWindowIndirect(ink, &u); SetRectEmpty(&dirty);
    }
    if (show != !!IsWindowVisible(ink)) SetWindowPos(ink, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | (show ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
    if (!show && tool == CURSOR) { freeCanvas(); SetRectEmpty(&dirty); }
    lastPresent = now();
}
void moveHalo() {
    POINT p; GetCursorPos(&p); RECT r; GetWindowRect(halo, &r); int s = (r.right - r.left) / 2;
    SetWindowPos(halo, HWND_TOPMOST, p.x - s, p.y - s, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOSENDCHANGING);
    haloDirty = false; lastHalo = now();
}
const double FRAME = 6;  // högst ~160 uppdateringar/s, oavsett musens polling-frekvens
void tick() {
    double t = now();
    if (visible() && !empty(dirty) && t - lastPresent >= FRAME) present();
    if (haloDirty && t - lastHalo >= FRAME) moveHalo();
}

// ---------------------------------------------------------------- tonande bläck
void scheduleFade() {
    double t = now(), next = 1e18;
    for (auto& i : doc.cur) if (i->hold) next = min(next, max(33.0, i->born + i->hold - t));
    if (next < 1e18) SetTimer(ink, 1, (UINT)next, nullptr); else KillTimer(ink, 1);
}
void fadeStep() {
    double t = now(); RECT r{}; for (auto& i : doc.cur) if (i->hold && t >= i->born + i->hold) r = join(r, i->box);
    doc.purge(t); if (!empty(r)) render(r);
    present(); scheduleFade();
}

// ---------------------------------------------------------------- ritande
void clearLive() {
    RECT r = inter(live->box, scr);
    if (liveMask.p) for (int y = r.top; y < r.bottom; y++) memset(liveMask.at(r.left, y), 0, r.right - r.left);
}
void redrawLive() {  // former och text ritas om helt
    RECT old = live->box; clearLive(); measure(*live); raster(*live, liveMask, scr, true); compose(old); compose(live->box);
}
void screenshot(RECT r);
void endLive(bool keep = true) {
    if (!live) { erasing = false; return; }
    Ptr it = live; clearLive(); live = nullptr; compose(it->box);
    if (tool == SHOT) {
        RECT r{(int)min(it->p[0].x, it->p[1].x), (int)min(it->p[0].y, it->p[1].y), (int)max(it->p[0].x, it->p[1].x), (int)max(it->p[0].y, it->p[1].y)};
        if (keep) screenshot(r); else present();
        return;
    }
    if (it->type == TEXTT) {
        while (!it->text.empty() && iswspace(it->text.back())) it->text.pop_back();
        keep = keep && !it->text.empty();
        if (GetForegroundWindow() == input && prevFg) SetForegroundWindow(prevFg);
    }
    if (keep) {
        doc.push(); it->born = now(); it->hold = fadeHold[fadeMode]; measure(*it); doc.cur.push_back(it);
        paint(*it, it->box, it->born); compose(it->box); if (it->hold) scheduleFade();
    }
    present();
}
void eraseAt(P a, P b) {
    float r = width(ERASE) / 2, d = hypotf(b.x - a.x, b.y - a.y); int n = max(1, (int)(d / max(2.f, r / 2))); RECT box{};
    List left;
    for (auto& i : doc.cur) {
        bool h = false; for (int k = 0; k <= n && !h; k++) h = hits(*i, a.x + (b.x - a.x) * k / n, a.y + (b.y - a.y) * k / n, r);
        if (h) box = join(box, i->box); else left.push_back(i);
    }
    if (left.size() == doc.cur.size()) return;
    if (!erasePushed || doc.un.size() != eraseUndo) { doc.push(); erasePushed = true; eraseUndo = doc.un.size(); }  // purge kan ha tagit bort steget
    doc.cur = std::move(left); render(box); tick();
}
void penDown(P p, bool eraser = false) {
    if (live) endLive();
    if (!canvas()) return;
    last = p;
    if (tool == ERASE || eraser) { erasing = true; erasePushed = false; eraseAt(p, p); return; }
    live = std::make_shared<Item>(); Item& i = *live;
    i.type = tool == SHOT ? RECTT : tool; i.rgb = tool == SHOT ? RGB(0, 173, 239) : color; i.w = tool == SHOT ? 2 : width(tool);
    i.alpha = tool == HIGH ? 100 : 255; i.p = {p};
    if (tool >= LINE && tool != TEXTT) i.p.push_back(p);
    measure(i);
    if (tool == TEXTT) {
        HWND f = GetForegroundWindow(); if (f != input) prevFg = f;
#ifndef TESTSKARM
        SetForegroundWindow(input); SetFocus(input);
#endif
    }
    redrawLive(); tick();
}
void penMove(P p) {
    if (erasing) { eraseAt(last, p); last = p; return; }
    if (!live || live->type == TEXTT) return;
    if (live->type > HIGH) { live->p[1] = p; redrawLive(); tick(); return; }
    if (hypotf(p.x - last.x, p.y - last.y) < 1.5f) return;
    last = p; live->p.push_back(p);
    float w = live->w, e = w / 2 + 2; float l = 1e9f, t = 1e9f, r = -1e9f, b = -1e9f;
    penPiece(live->p, live->p.size() - 1, [&](P a, P c) {
        capsule(liveMask, scr, a, c, a.w * w / 2, c.w * w / 2);
        for (P q : {a, c}) { l = min(l, q.x); t = min(t, q.y); r = max(r, q.x); b = max(b, q.y); }
    });
    RECT box{(int)floorf(l - e), (int)floorf(t - e), (int)ceilf(r + e), (int)ceilf(b + e)};
    live->box = join(live->box, box); compose(box); tick();
}
void penUp() { if (erasing) { erasing = false; present(); } else if (live && live->type != TEXTT) endLive(); }
void typeChar(wchar_t c) {
    if (!live || live->type != TEXTT) return;
    auto& s = live->text;
    if (c == 27) return endLive();
    if (c == 8) { if (!s.empty()) { bool lo = IS_LOW_SURROGATE(s.back()); s.pop_back(); if (lo && !s.empty()) s.pop_back(); } }
    else if (c == 13) s += L'\n';
    else if (c == 22) {
        if (OpenClipboard(input)) {
            if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) if (auto* t = (wchar_t*)GlobalLock(h)) { for (; *t && s.size() < 5000; t++) if (*t != '\r') s += *t; GlobalUnlock(h); }
            CloseClipboard();
        }
    } else if ((c >= 32 && c != 127) || c == 9) s += c; else return;
    redrawLive(); present();
}

// ---------------------------------------------------------------- skärmbild
void screenshot(RECT r) {
    if (r.right - r.left < 5 || r.bottom - r.top < 5) {  // klick = hela skärmen under pekaren
        MONITORINFO mi{sizeof mi}; GetMonitorInfoW(MonitorFromPoint({r.left, r.top}, MONITOR_DEFAULTTONEAREST), &mi); r = mi.rcMonitor;
    }
    ReleaseCapture(); ShowWindow(input, SW_HIDE); ShowWindow(bar, SW_HIDE); present(); DwmFlush(); DwmFlush();
    int w = r.right - r.left, h = r.bottom - r.top; uint32_t* bits;
    HDC sdc = GetDC(nullptr), dc = CreateCompatibleDC(sdc); HBITMAP bmp = makeDib(w, h, &bits); bool ok = false;
    if (bmp) {
        HGDIOBJ o = SelectObject(dc, bmp); ok = BitBlt(dc, 0, 0, w, h, sdc, r.left, r.top, SRCCOPY | CAPTUREBLT); SelectObject(dc, o);
        bool clip = false; for (int i = 0; ok && !clip && i < 10; i++) if (!(clip = OpenClipboard(bar))) Sleep(20);
        if (clip) {
            EmptyClipboard(); HBITMAP copy = (HBITMAP)CopyImage(bmp, IMAGE_BITMAP, 0, 0, 0);
            if (!SetClipboardData(CF_BITMAP, copy)) DeleteObject(copy);
            CloseClipboard();
        }
        if (!clip && !saveFile) ok = false;
        if (ok && saveFile) {
            Gdiplus::GdiplusStartupInput in; ULONG_PTR tok; Gdiplus::GdiplusStartup(&tok, &in, nullptr);
            {
                Gdiplus::Bitmap b(bmp, nullptr); CLSID png{0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0, 0, 0xf8, 0x1e, 0xf3, 0x2e}};
                SYSTEMTIME t; GetLocalTime(&t); wchar_t n[64]; swprintf(n, 64, L"\\Klotter %04d-%02d-%02d %02d%02d%02d-%03d.png", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
                ok = b.Save((shotDir + n).c_str(), &png, nullptr) == Gdiplus::Ok;
            }
            Gdiplus::GdiplusShutdown(tok);
        }
        DeleteObject(bmp);
    }
    DeleteDC(dc); ReleaseDC(nullptr, sdc);
    if (barOn) ShowWindow(bar, SW_SHOWNOACTIVATE);
    cmd(shotReturn);
    if (!ok) MessageBoxW(bar, (saveFile ? tr(L"The screenshot could not be saved in:\n", L"Skärmbilden kunde inte sparas i:\n") + shotDir : tr(L"The screenshot could not be copied, the clipboard is busy.", L"Skärmbilden kunde inte kopieras, urklipp är upptaget.")).c_str(), L"Klotter", MB_ICONWARNING);
}

// ---------------------------------------------------------------- verktyg och kommandon
void makeCursor() {  // hårdvarupekare som visar penselns storlek och färg
    if (brushCur) { DestroyCursor(brushCur); brushCur = nullptr; }
    if (tool != PEN && tool != HIGH && tool != ERASE) return;
    float r = max(3.f, width(tool) / 2); int n = (int)(2 * r) + 7; float c = n / 2.f; uint32_t* bits;
    HBITMAP col = makeDib(n, n, &bits), mono = CreateBitmap(n, n, 1, 1, nullptr); Img im{bits, {0, 0, n, n}, n};
    for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
        float d = hypotf(x + .5f - c, y + .5f - c);
        auto ring = [&](float q) { return std::clamp(1.f - fabsf(d - q), 0.f, 1.f); };
        uint32_t v = 0;
        if (tool != ERASE) v = over(v, color, (uint32_t)(std::clamp(r - d + .5f, 0.f, 1.f) * (tool == HIGH ? 90 : 255)));
        v = over(over(v, RGB(255, 255, 255), (uint32_t)(ring(r + 1.5f) * 230)), RGB(0, 0, 0), (uint32_t)(ring(r + .5f) * 230));
        uint32_t a = v >> 24; if (a) v = a << 24 | min(255u, (v >> 16 & 255) * 255 / a) << 16 | min(255u, (v >> 8 & 255) * 255 / a) << 8 | min(255u, (v & 255) * 255 / a);
        *im.at(x, y) = v;
    }
    ICONINFO ii{FALSE, (DWORD)(n / 2), (DWORD)(n / 2), mono, col}; brushCur = (HCURSOR)CreateIconIndirect(&ii);
    DeleteObject(col); DeleteObject(mono);
}
void setTool(int t) {
    if (t == SHOT && tool != SHOT) shotReturn = tool;
    tool = t;
    if (t != CURSOR && t != SHOT && !inkOn) { inkOn = true; compose(scr); }
    if (t != CURSOR) canvas();
    makeCursor();
    SetWindowPos(input, HWND_TOPMOST, scr.left, scr.top, scr.right - scr.left, scr.bottom - scr.top, SWP_NOACTIVATE | (t == CURSOR ? SWP_HIDEWINDOW : SWP_SHOWWINDOW));
    present();
}
void setColor(COLORREF c) { if (c != color) { prevColor = color; color = c; } if (live) { live->rgb = c; redrawLive(); present(); } makeCursor(); }
void setSize(int d) {
    int t = tool == CURSOR || tool == SHOT ? PEN : tool, s = std::clamp(sizes[t] + d, 0, 7);
    if (ownSize) sizes[t] = s; else std::fill(sizes, sizes + NCMD, s);
    if (live) { live->w = width(TEXTT); redrawLive(); present(); }
    makeCursor();
}
void showBar(bool on) {
    // Utan fungerande kortkommando skulle ett dolt fält inte gå att få fram i ritläge.
    if (!on && (!hotOn || !hot[BAR] || hotFail[BAR])) { MessageBeep(MB_ICONWARNING); on = true; }
    barOn = on; ShowWindow(bar, on ? SW_SHOWNOACTIVATE : SW_HIDE);
}
void setHalo(bool on) {
    haloOn = on; RAWINPUTDEVICE rd{1, 2, (DWORD)(on ? RIDEV_INPUTSINK : RIDEV_REMOVE), on ? bar : nullptr};
    RegisterRawInputDevices(&rd, 1, sizeof rd);
    if (on) {
        int n = 84 * GetDpiForSystem() / 96; Img im; im.a = {0, 0, n, n}; im.w = n; HBITMAP b = makeDib(n, n, &im.p); if (!b) return;
        for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
            float d = hypotf(x + .5f - n / 2.f, y + .5f - n / 2.f); *im.at(x, y) = over(0, RGB(255, 214, 0), (uint32_t)(std::clamp(n / 2.f - d, 0.f, 1.f) * 95));
        }
        HDC dc = CreateCompatibleDC(nullptr); HGDIOBJ o = SelectObject(dc, b); SIZE sz{n, n}; POINT z{}; BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        UpdateLayeredWindow(halo, nullptr, nullptr, &sz, dc, &z, 0, &bf, ULW_ALPHA); SelectObject(dc, o); DeleteDC(dc); DeleteObject(b); moveHalo();
    }
    ShowWindow(halo, on ? SW_SHOWNOACTIVATE : SW_HIDE);
}
void history(bool undo) {
    fadeStep(); List before = doc.cur;
    if (!(undo ? doc.step(doc.un, doc.re) : doc.step(doc.re, doc.un))) return;
    std::set<Ptr> a(before.begin(), before.end()), b(doc.cur.begin(), doc.cur.end()); RECT r{};
    for (auto& i : a) if (!b.count(i)) r = join(r, i->box);
    for (auto& i : b) if (!a.count(i)) r = join(r, i->box);
    render(r); scheduleFade();
}
bool pickColor(COLORREF& c) {
    static COLORREF custom[16]; CHOOSECOLORW cc{sizeof cc}; cc.hwndOwner = bar; cc.rgbResult = c; cc.lpCustColors = custom; cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    modal = true; bool ok = ChooseColorW(&cc); modal = false; if (ok) c = cc.rgbResult; return ok;
}
void cmd(int c) {
    if (modal) return;
    bool typing = live && live->type == TEXTT;
    if ((live || erasing) && !(typing && (c == SIZEUP || c == SIZEDOWN || c == LASTCOL || (c >= COL0 && c < COLEND)))) endLive(tool != SHOT);
    if ((c >= CURSOR && c <= TEXTT) || c == SHOT) setTool(c);
    else if (c >= COL0 && c < COLEND) setColor(palette[c - COL0]);
    else switch (c) {
    case INK: inkOn = !inkOn; if (!inkOn && tool != CURSOR) setTool(CURSOR); compose(scr); break;
    case UNDO: history(true); break;
    case REDO: history(false); break;
    case CLEARALL: if (!doc.cur.empty()) { doc.push(); doc.cur.clear(); render(scr); } break;
    case SIZEUP: setSize(1); break;
    case SIZEDOWN: setSize(-1); break;
    case FADE: if (fadeMode) { lastFade = fadeMode; fadeMode = 0; } else fadeMode = lastFade; break;
    case WHITEB: case BLACKB: board = board == c ? 0 : c; if (board) inkOn = true; render(scr); break;
    case HALO: setHalo(!haloOn); break;
    case LASTCOL: setColor(prevColor); break;
    case BAR: showBar(!barOn); break;
    case PICK: { COLORREF n = color; if (pickColor(n)) setColor(n); break; }
    case MENU: showMenu(); break;
    }
    if (!live) present();
    drawBar();
}

// ---------------------------------------------------------------- inställningar
int geti(const wchar_t* k, int d) { return (int)GetPrivateProfileIntW(L"klotter", k, d, ini.c_str()); }
void puts(const wchar_t* k, const std::wstring& v) { WritePrivateProfileStringW(L"klotter", k, v.c_str(), ini.c_str()); }
void puti(const wchar_t* k, long long v) { puts(k, std::to_wstring(v)); }
std::wstring key(const wchar_t* k, int i) { return k + std::to_wstring(i); }
struct Opt { const wchar_t* k; bool* v; } opts[] = {{L"egenStorlek", &ownSize}, {L"hjulStorlek", &wheelSize}, {L"pekarmarkering", &haloOn},
    {L"kortkommandon", &hotOn}, {L"sparaFil", &saveFile}, {L"minnsBlack", &remember}, {L"svenska", &swedish}};

template <class T> void wr(FILE* f, const T& v) { fwrite(&v, sizeof v, 1, f); }
template <class T> bool rd(FILE* f, T& v) { return fread(&v, sizeof v, 1, f) == 1; }
void saveInk() {
    std::wstring fn = dir + L"klotter.ink"; if (!remember) { DeleteFileW(fn.c_str()); return; }
    FILE* f = _wfopen(fn.c_str(), L"wb"); if (!f) return;
    wr(f, 0x31544C4Bu);
    for (auto& i : doc.cur) if (!i->hold) {
        wr(f, i->type); wr(f, i->rgb); wr(f, i->w); wr(f, i->alpha); wr(f, (uint32_t)i->p.size()); wr(f, (uint32_t)i->text.size());
        fwrite(i->p.data(), sizeof(P), i->p.size(), f); fwrite(i->text.data(), 2, i->text.size(), f);
    }
    fclose(f);
}
void loadInk() {
    FILE* f = _wfopen((dir + L"klotter.ink").c_str(), L"rb"); if (!f) return;
    uint32_t magic = 0, np, nt; rd(f, magic);
    while (magic == 0x31544C4Bu) {
        auto i = std::make_shared<Item>();
        if (!rd(f, i->type) || !rd(f, i->rgb) || !rd(f, i->w) || !rd(f, i->alpha) || !rd(f, np) || !rd(f, nt)) break;
        if (i->type < PEN || i->type > TEXTT || !(i->w > 0 && i->w <= 200) || i->alpha < 0 || i->alpha > 255 || np < (i->type >= LINE && i->type != TEXTT ? 2u : 1u) || np > 1000000 || nt > 10000) break;
        i->p.resize(np); i->text.resize(nt);
        if (fread(i->p.data(), sizeof(P), np, f) != np || fread(i->text.data(), 2, nt, f) != nt) break;
        if (!std::all_of(i->p.begin(), i->p.end(), [](P q) { return fabsf(q.x) < 1e5f && fabsf(q.y) < 1e5f && q.w >= 0 && q.w <= 1; })) break;
        measure(*i); doc.cur.push_back(i);
    }
    fclose(f);
}
void save() {
    if (GetFileAttributesW(ini.c_str()) == INVALID_FILE_ATTRIBUTES)  // BOM: annars tappar ini-API:t åäö i sökvägar
        if (FILE* f = _wfopen(ini.c_str(), L"wb")) { fwrite(L"\xFEFF[klotter]\r\n", 2, 12, f); fclose(f); }
    for (auto& o : opts) puti(o.k, *o.v);
    puti(L"x", barX); puti(L"y", barY); puti(L"farg", color); puti(L"tonlage", fadeMode); puti(L"tavelskarm", boardScreen); puts(L"bildmapp", shotDir);
    for (int i = PEN; i <= TEXTT; i++) puti(key(L"storlek", i).c_str(), sizes[i]);
    for (int i = 0; i < 16; i++) puti(key(L"palett", i).c_str(), palette[i]);
    for (int i = 0; i < NHOT; i++) puti(key(L"tangent", i).c_str(), hot[i]);
}
void load() {
    for (auto& o : opts) *o.v = geti(o.k, *o.v);
    barX = geti(L"x", barX); barY = geti(L"y", barY); color = geti(L"farg", color) & 0xFFFFFF;
    fadeMode = std::clamp(geti(L"tonlage", 0), 0, 3); boardScreen = geti(L"tavelskarm", -1);
    for (int i = 0; i < NCMD; i++) sizes[i] = std::clamp(geti(key(L"storlek", i >= PEN && i <= TEXTT ? i : PEN).c_str(), 2), 0, 7);
    for (int i = 0; i < 16; i++) palette[i] = geti(key(L"palett", i).c_str(), palette[i]) & 0xFFFFFF;
    for (int i = 0; i < NHOT; i++) hot[i] = (WORD)geti(key(L"tangent", i).c_str(), cmds[i].hot);
    wchar_t b[1024]; GetPrivateProfileStringW(L"klotter", L"bildmapp", L"", b, 1024, ini.c_str()); shotDir = b;
    if (shotDir.empty()) { PWSTR p = nullptr; if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &p))) shotDir = p; CoTaskMemFree(p); }
}

// ---------------------------------------------------------------- kortkommandon
std::wstring hotName(WORD h) {
    if (!h) return L"";
    std::wstring s; BYTE m = HIBYTE(h), v = LOBYTE(h);
    if (m & HOTKEYF_CONTROL) s += L"Ctrl+"; if (m & HOTKEYF_ALT) s += L"Alt+"; if (m & HOTKEYF_SHIFT) s += tr(L"Shift+", L"Skift+");
    if (v == VK_SNAPSHOT) return s + L"PrtSc";
    wchar_t n[64] = L""; GetKeyNameTextW(MapVirtualKeyW(v, MAPVK_VK_TO_VSC) << 16 | (m & HOTKEYF_EXT ? 1 << 24 : 0), n, 64); return s + n;
}
void dropHotkeys() { for (int i = 0; i < NHOT; i++) UnregisterHotKey(bar, i); }
void applyHotkeys() {
    dropHotkeys();
    for (int i = 0; i < NHOT; i++) {
        BYTE m = HIBYTE(hot[i]); UINT mod = (m & HOTKEYF_CONTROL ? MOD_CONTROL : 0) | (m & HOTKEYF_ALT ? MOD_ALT : 0) | (m & HOTKEYF_SHIFT ? MOD_SHIFT : 0);
        if (i != UNDO && i != REDO && i != SIZEUP && i != SIZEDOWN) mod |= MOD_NOREPEAT;
        hotFail[i] = hotOn && hot[i] && !RegisterHotKey(bar, i, mod, LOBYTE(hot[i]));
    }
    if (!barOn) showBar(hotOn && hot[BAR] && !hotFail[BAR] ? false : true);
}
INT_PTR CALLBACK hotDlg(HWND d, UINT m, WPARAM w, LPARAM) {
    static HFONT font; int s = GetDpiForWindow(d);
    auto px = [&](int v) { return MulDiv(v, s, 96); };
    const int rows = (NHOT + 1) / 2;
    if (m == WM_INITDIALOG) {
        SetWindowTextW(d, tr(L"Klotter – hotkeys", L"Klotter – kortkommandon"));
        font = CreateFontW(-px(12), 0, 0, 0, 400, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        auto mk = [&](const wchar_t* cls, const wchar_t* t, DWORD st, int x, int y, int cx, int cy, int id) {
            HWND h = CreateWindowExW(0, cls, t, WS_CHILD | WS_VISIBLE | st, px(x), px(y), px(cx), px(cy), d, (HMENU)(INT_PTR)id, inst, nullptr);
            SendMessageW(h, WM_SETFONT, (WPARAM)font, 0); return h; };
        for (int i = 0; i < NHOT; i++) {
            int x = 14 + (i / rows) * 330, y = 14 + (i % rows) * 28; std::wstring n = cmds[i].name(); if (i == SHOT) n = tr(L"Screenshot", L"Skärmbild");
            mk(L"STATIC", ((hotFail[i] ? tr(L"⚠ in use: ", L"⚠ upptagen: ") : L"") + n).c_str(), 0, x, y + 3, 165, 20, -1);
            SendMessageW(mk(HOTKEY_CLASSW, L"", WS_BORDER | WS_TABSTOP, x + 168, y, 140, 22, 100 + i), HKM_SETHOTKEY, hot[i], 0);
        }
        int y = 26 + rows * 28;
        mk(L"STATIC", tr(L"Click a field and press the keys. Backspace clears it.", L"Klicka i ett fält och tryck kombinationen. Backsteg tar bort den."), 0, 14, y + 5, 360, 20, -1);
        mk(L"BUTTON", tr(L"Defaults", L"Standard"), WS_TABSTOP, 388, y, 85, 26, 99); mk(L"BUTTON", tr(L"Cancel", L"Avbryt"), WS_TABSTOP, 479, y, 85, 26, IDCANCEL);
        mk(L"BUTTON", tr(L"Save", L"Spara"), WS_TABSTOP | BS_DEFPUSHBUTTON, 570, y, 85, 26, IDOK);
        RECT r{0, 0, px(669), px(y + 40)}; AdjustWindowRectExForDpi(&r, GetWindowLongW(d, GWL_STYLE), FALSE, GetWindowLongW(d, GWL_EXSTYLE), s);
        MONITORINFO mi{sizeof mi}; GetMonitorInfoW(MonitorFromWindow(bar, MONITOR_DEFAULTTONEAREST), &mi); RECT a = mi.rcWork; int cx = r.right - r.left, cy = r.bottom - r.top;
        SetWindowPos(d, nullptr, (a.left + a.right - cx) / 2, (a.top + a.bottom - cy) / 2, cx, cy, SWP_NOZORDER); SetForegroundWindow(d); return TRUE;
    }
    if (m == WM_DESTROY) DeleteObject(font);
    if (m != WM_COMMAND) return FALSE;
    if (LOWORD(w) == IDCANCEL) EndDialog(d, 0);
    if (LOWORD(w) == 99) for (int i = 0; i < NHOT; i++) SendDlgItemMessageW(d, 100 + i, HKM_SETHOTKEY, cmds[i].hot, 0);
    if (LOWORD(w) == IDOK) {
        WORD n[NHOT];
        for (int i = 0; i < NHOT; i++) {
            n[i] = (WORD)SendDlgItemMessageW(d, 100 + i, HKM_GETHOTKEY, 0, 0); BYTE v = LOBYTE(n[i]);
            const wchar_t* err = nullptr;
            if (v && !(HIBYTE(n[i]) & (HOTKEYF_CONTROL | HOTKEYF_ALT)) && !(v >= VK_F1 && v <= VK_F24) && v != VK_SNAPSHOT) err = tr(L"needs Ctrl or Alt, otherwise the key stops working in other programs.", L"behöver Ctrl eller Alt, annars går tangenten inte att använda i andra program.");
            for (int k = 0; k < i && v; k++) if (n[k] == n[i]) err = tr(L"uses the same keys as another command.", L"har samma kombination som ett annat kommando.");
            if (err) { MessageBoxW(d, (std::wstring(cmds[i].name()) + L" " + err).c_str(), L"Klotter", MB_ICONWARNING); SetFocus(GetDlgItem(d, 100 + i)); return TRUE; }
        }
        std::copy(n, n + NHOT, hot); EndDialog(d, 1);
    }
    return TRUE;
}
void editHotkeys() {
    struct { DLGTEMPLATE t; WORD z[3]; } t{{WS_POPUP | WS_CAPTION | WS_SYSMENU, WS_EX_TOPMOST, 0, 0, 0, 100, 100}, {0, 0, 0}};
    dropHotkeys(); modal = true; DialogBoxIndirectParamW(inst, &t.t, bar, hotDlg, 0); modal = false; applyHotkeys(); save();
    std::wstring bad; for (int i = 0; i < NHOT; i++) if (hotFail[i]) bad += std::wstring(L"\n") + hotName(hot[i]) + L"  –  " + cmds[i].name();
    if (!bad.empty()) MessageBoxW(bar, (tr(L"These are already used by another program:\n", L"De här används redan av ett annat program:\n") + bad).c_str(), L"Klotter", MB_ICONINFORMATION);
}

// ---------------------------------------------------------------- meny
const wchar_t* RUN = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
bool autostart() { return RegGetValueW(HKEY_CURRENT_USER, RUN, L"Klotter", RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS; }
void toggleAutostart() {
    if (autostart()) { RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN, L"Klotter"); return; }
    wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH); std::wstring v = L"\"" + std::wstring(p) + L"\"";
    RegSetKeyValueW(HKEY_CURRENT_USER, RUN, L"Klotter", REG_SZ, v.c_str(), (DWORD)(v.size() + 1) * 2);
}
void showMenu() {
    enum { FA = 1, SC = 10, OP = 40, HK = 60, DIR, AUTO, QUIT, LANG };
    HMENU m = CreatePopupMenu(), f = CreatePopupMenu(), b = CreatePopupMenu(), g = CreatePopupMenu(); auto ck = [](bool v) { return v ? MF_CHECKED : 0u; };
    const wchar_t* fn[] = {tr(L"Off", L"Av"), tr(L"Short (1 s)", L"Kort (1 s)"), tr(L"Medium (3 s)", L"Mellan (3 s)"), tr(L"Long (7 s)", L"Lång (7 s)")}; for (int i = 0; i < 4; i++) AppendMenuW(f, ck(fadeMode == i), FA + i, fn[i]);
    int n = min(20, (int)monitors().size()); AppendMenuW(b, ck(boardScreen < 0 || boardScreen >= n), SC, tr(L"All screens", L"Alla skärmar"));
    for (int i = 0; i < n; i++) AppendMenuW(b, ck(boardScreen == i), SC + 1 + i, key(tr(L"Screen ", L"Skärm "), i + 1).c_str());
    AppendMenuW(m, MF_POPUP, (UINT_PTR)f, cmds[FADE].name()); AppendMenuW(m, MF_POPUP, (UINT_PTR)b, tr(L"Show board on", L"Tavla visas på")); AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, ck(ownSize), OP, tr(L"Each tool remembers its size", L"Varje verktyg minns sin storlek")); AppendMenuW(m, ck(wheelSize), OP + 1, tr(L"Mouse wheel changes size", L"Mushjulet ändrar storlek"));
    AppendMenuW(m, ck(remember), OP + 5, tr(L"Remember ink until next start", L"Kom ihåg bläcket till nästa start")); AppendMenuW(m, ck(autostart()), AUTO, tr(L"Start with Windows", L"Starta med Windows")); AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, ck(saveFile), OP + 4, tr(L"Save screenshots as files", L"Spara skärmbilder som fil")); AppendMenuW(m, 0, DIR, tr(L"Screenshot folder…", L"Mapp för skärmbilder…")); AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, ck(hotOn), OP + 3, tr(L"Hotkeys on", L"Kortkommandon på")); AppendMenuW(m, 0, HK, tr(L"Change hotkeys…", L"Ändra kortkommandon…")); AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(g, ck(!swedish), LANG, L"English"); AppendMenuW(g, ck(swedish), LANG + 1, L"Svenska"); AppendMenuW(m, MF_POPUP, (UINT_PTR)g, tr(L"Language (språk)", L"Språk (language)"));
    AppendMenuW(m, 0, QUIT, tr(L"Quit Klotter", L"Avsluta Klotter"));
    HWND fg = GetForegroundWindow(); POINT p; GetCursorPos(&p); SetForegroundWindow(bar); modal = true;
    int c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, bar, nullptr); modal = false; DestroyMenu(m); PostMessageW(bar, WM_NULL, 0, 0);
    if (fg && c != HK && c != DIR) SetForegroundWindow(fg);
    if (c >= FA && c < FA + 4) { fadeMode = c - FA; if (fadeMode) lastFade = fadeMode; }
    else if (c >= SC && c < SC + 21) { boardScreen = c - SC - 1; if (board) render(scr); }
    else if (c >= OP && c < OP + 6) { bool& v = *opts[c - OP].v; v = !v; if (c == OP + 3) applyHotkeys(); }
    else if (c == HK) editHotkeys(); else if (c == AUTO) toggleAutostart(); else if (c >= LANG) swedish = c > LANG;
    else if (c == DIR) {
        BROWSEINFOW bi{}; bi.hwndOwner = bar; bi.lpszTitle = tr(L"Choose a folder for screenshots", L"Välj mapp för skärmbilder"); bi.ulFlags = BIF_NEWDIALOGSTYLE | BIF_RETURNONLYFSDIRS;
        modal = true; if (PIDLIST_ABSOLUTE id = SHBrowseForFolderW(&bi)) { wchar_t s[MAX_PATH]; if (SHGetPathFromIDListW(id, s)) shotDir = s; CoTaskMemFree(id); } modal = false;
    } else if (c == QUIT) { DestroyWindow(bar); return; }
    if (c) save();
}

// ---------------------------------------------------------------- verktygsfält
struct Btn { RECT r; int c; }; std::vector<Btn> btns; int barW, barH, hoverC = -1;
const wchar_t* glyphs[NCMD] = {};
int dp(int v) { return MulDiv(v, GetDpiForWindow(bar), 96); }
void layout() {
    static const int order[] = {CURSOR, PEN, HIGH, ERASE, LINE, ARROW, RECTT, ELLIPSE, TEXTT, SHOT, UNDO, REDO, CLEARALL, INK, WHITEB, BLACKB, FADE, HALO};
    btns.clear(); int m = dp(5), c = dp(34), y = dp(18), i = 0;
    for (int o : order) { int x = m + (i % 2) * c; btns.push_back({{x, y, x + c, y + c}, o}); if (i++ % 2) y += c; }
    y += dp(4); int t = dp(20); btns.push_back({{m, y, m + t, y + c}, SIZEDOWN}); btns.push_back({{m + 2 * c - t, y, m + 2 * c, y + c}, SIZEUP}); btns.push_back({{m + t, y, m + 2 * c - t, y + c}, PICK});
    y += c + dp(4); int q = 2 * c / 4;
    for (i = 0; i < 16; i++) { int x = m + (i % 4) * q; btns.push_back({{x, y, x + q, y + q}, COL0 + i}); if (i % 4 == 3) y += q; }
    btns.push_back({{m, y + dp(2), m + 2 * c, y + dp(26)}, MENU}); barW = 2 * (m + c); barH = y + dp(29);
    RECT want{barX, barY, barX + barW, barY + barH}; MONITORINFO mi{sizeof mi}; GetMonitorInfoW(MonitorFromRect(&want, MONITOR_DEFAULTTONEAREST), &mi); RECT a = mi.rcWork;
    barX = max((int)a.left, min(barX, (int)a.right - barW)); barY = max((int)a.top, min(barY, (int)a.bottom - barH));
    SetWindowPos(bar, HWND_TOPMOST, barX, barY, barW, barH, SWP_NOACTIVATE);
    for (size_t k = 0; k < NCMD; k++) { TOOLINFOW ti{sizeof ti, TTF_SUBCLASS, bar, k}; SendMessageW(tips, TTM_DELTOOLW, 0, (LPARAM)&ti); }
    for (auto& b : btns) { TOOLINFOW ti{sizeof ti, TTF_SUBCLASS, bar, (UINT_PTR)b.c, b.r, inst, LPSTR_TEXTCALLBACKW}; SendMessageW(tips, TTM_ADDTOOLW, 0, (LPARAM)&ti); }
}
void paintBar(HDC out) {
    Img im; im.a = {0, 0, barW, barH}; im.w = barW; HBITMAP bmp = makeDib(barW, barH, &im.p); if (!bmp) return;
    std::vector<uint8_t> buf((size_t)barW * barH); Mask m{buf.data(), im.a, barW};
    HDC dc = CreateCompatibleDC(out); HGDIOBJ ob = SelectObject(dc, bmp);
    std::fill_n(im.p, barW * barH, 0xFF202329u);
    const COLORREF fg = RGB(232, 234, 237), accent = RGB(38, 110, 190), hov = RGB(56, 61, 70); float u = dp(100) / 100.f;
    auto flush = [&](RECT r, COLORREF c) { blend(im, m, r, c, 255); for (int y = r.top; y < r.bottom; y++) memset(m.at(r.left, y), 0, r.right - r.left); };
    auto line = [&](RECT r, float x0, float y0, float x1, float y1, float w) { capsule(m, r, {x0, y0, 1}, {x1, y1, 1}, w / 2, w / 2); };
    line(im.a, barW / 2.f - 10 * u, 9 * u, barW / 2.f + 10 * u, 9 * u, 3 * u); flush(im.a, RGB(110, 116, 128));
    LOGFONTW lf{}; lf.lfHeight = -dp(17); lf.lfQuality = ANTIALIASED_QUALITY; lf.lfCharSet = DEFAULT_CHARSET; wcscpy(lf.lfFaceName, L"Segoe Fluent Icons");
    HFONT icons = CreateFontIndirectW(&lf); HGDIOBJ of = SelectObject(dc, icons); wchar_t face[64]; GetTextFaceW(dc, 64, face);
    if (wcscmp(face, lf.lfFaceName)) { SelectObject(dc, of); DeleteObject(icons); wcscpy(lf.lfFaceName, L"Segoe MDL2 Assets"); icons = CreateFontIndirectW(&lf); SelectObject(dc, icons); }
    SetBkMode(dc, TRANSPARENT); SetTextColor(dc, fg);
    for (auto& b : btns) {
        RECT r = b.r; float cx = (r.left + r.right) / 2.f, cy = (r.top + r.bottom) / 2.f, k = 7 * u; int c = b.c;
        if (c >= COL0 && c < COLEND) {
            line(r, cx, cy, cx, cy, 14 * u); flush(r, palette[c - COL0] == color || c == hoverC ? RGB(255, 255, 255) : RGB(80, 86, 96));
            line(r, cx, cy, cx, cy, 11 * u); flush(r, palette[c - COL0]); continue;
        }
        if (c == PICK) {
            int t = tool == CURSOR || tool == SHOT ? PEN : tool; float d = min(26.f * u, max(3.f, (t == TEXTT ? sizes[t] * 3 + 5 : width(t)) * u));
            line(r, cx, cy, cx, cy, d + 3 * u); flush(r, RGB(110, 116, 128)); line(r, cx, cy, cx, cy, d); flush(r, color); continue;
        }
        bool on = c == tool || (c == FADE && fadeMode) || (c == HALO && haloOn) || (board && c == board) || (c == INK && !inkOn);
        if (on || c == hoverC) {
            float q = 5 * u; for (float y = r.top + q + u; y <= r.bottom - q - u + .5f; y += 1) line(r, r.left + q + u, y, r.right - q - u, y, 2 * q - u);
            flush(r, on ? accent : hov);
        }
        const wchar_t* g = c == PEN ? L"\xE76D" : c == HIGH ? L"\xE7E6" : c == ERASE ? L"\xE75C" : c == SHOT ? L"\xE722" : c == UNDO ? L"\xE7A7" : c == REDO ? L"\xE7A6" :
            c == CLEARALL ? L"\xE74D" : c == INK ? (inkOn ? L"\xE7B3" : L"\xED1A") : c == FADE ? L"\xE916" : c == TEXTT ? L"\xE8D2" : c == MENU ? L"\xE712" : nullptr;
        if (g) { DrawTextW(dc, g, 1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP); GdiFlush(); continue; }
        float w = 1.7f * u; COLORREF col = fg;
        switch (c) {
        case CURSOR: { float q[][2] = {{-5, -8}, {-5, 6}, {-1.5f, 3}, {1, 8}, {3.2f, 7}, {1, 2}, {5.5f, 2}, {-5, -8}};
            for (int i = 0; i < 7; i++) line(r, cx + q[i][0] * u, cy + q[i][1] * u, cx + q[i + 1][0] * u, cy + q[i + 1][1] * u, 1.5f * u); break; }
        case LINE: line(r, cx - k, cy + k, cx + k, cy - k, w); break;
        case ARROW: line(r, cx - k, cy + k, cx + k, cy - k, w); line(r, cx + k, cy - k, cx - u, cy - k, w); line(r, cx + k, cy - k, cx + k, cy + u, w); break;
        case RECTT: case ELLIPSE: { Item it; it.type = c; it.w = w; it.p = {{cx - k - u, cy - k + u, 1}, {cx + k + u, cy + k - u, 1}}; raster(it, m, r); break; }
        case HALO: { Item it; it.type = ELLIPSE; it.w = w; it.p = {{cx - k, cy - k, 1}, {cx + k, cy + k, 1}}; raster(it, m, r); line(r, cx, cy, cx, cy, 6 * u); col = RGB(255, 214, 0); break; }
        case WHITEB: case BLACKB: line(r, cx - 5 * u, cy, cx + 5 * u, cy, 12 * u); flush(r, RGB(150, 156, 168)); line(r, cx - 5 * u, cy, cx + 5 * u, cy, 9.5f * u); col = c == WHITEB ? RGB(255, 255, 255) : RGB(0, 0, 0); break;
        case SIZEUP: line(r, cx, cy - 4 * u, cx, cy + 4 * u, w); [[fallthrough]];
        case SIZEDOWN: line(r, cx - 4 * u, cy, cx + 4 * u, cy, w); break;
        }
        flush(r, col);
    }
    BitBlt(out, 0, 0, barW, barH, dc, 0, 0, SRCCOPY); SelectObject(dc, of); DeleteObject(icons); SelectObject(dc, ob); DeleteDC(dc); DeleteObject(bmp);
}
void drawBar() { InvalidateRect(bar, nullptr, FALSE); }
int hitBar(LPARAM l) { POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)}; for (auto& b : btns) if (PtInRect(&b.r, p)) return b.c; return -1; }
void quit() { endLive(); save(); saveInk(); }

// ---------------------------------------------------------------- fönsterprocedurer
void screenChanged() {
    if (live) endLive(tool != SHOT);
    freeCanvas(); scr.left = GetSystemMetrics(SM_XVIRTUALSCREEN); scr.top = GetSystemMetrics(SM_YVIRTUALSCREEN);
    scr.right = scr.left + GetSystemMetrics(SM_CXVIRTUALSCREEN); scr.bottom = scr.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
#ifdef TESTSKARM  // testbygge: håll allt på en skärm till vänster om huvudskärmen och ta aldrig fokus
    scr = {-1920, 0, 0, 1080};
#endif
    dirty = scr; layout(); setTool(tool);
}
LRESULT CALLBACK barProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    static bool drag; static POINT grab; static int pressed = -1;
    if (m == wmTaskbar && wmTaskbar) { Shell_NotifyIconW(NIM_ADD, &tray); return 0; }
    switch (m) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); paintBar(dc); EndPaint(h, &ps); return 0; }
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: pressed = hitBar(l); SetCapture(h); if (pressed < 0) { drag = true; grab = {GET_X_LPARAM(l), GET_Y_LPARAM(l)}; } return 0;
    case WM_MOUSEMOVE: {
        if (drag) { POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)}; ClientToScreen(h, &p); barX = p.x - grab.x; barY = p.y - grab.y; SetWindowPos(h, nullptr, barX, barY, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE); return 0; }
        int c = hitBar(l); if (c != hoverC) { hoverC = c; drawBar(); TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h}; TrackMouseEvent(&t); } return 0; }
    case WM_MOUSELEAVE: hoverC = -1; drawBar(); return 0;
    case WM_LBUTTONUP: { int c = hitBar(l), p = pressed; pressed = -1; bool d = drag; drag = false; ReleaseCapture(); if (d) { layout(); drawBar(); } else if (c >= 0 && c == p) cmd(c); return 0; }
    case WM_CAPTURECHANGED: drag = false; return 0;
    case WM_RBUTTONUP: { int c = hitBar(l); if (modal) return 0; if (c >= COL0 && c < COLEND) { if (pickColor(palette[c - COL0])) { setColor(palette[c - COL0]); save(); drawBar(); } } else cmd(MENU); return 0; }
    case WM_MOUSEWHEEL: cmd(GET_WHEEL_DELTA_WPARAM(w) > 0 ? SIZEUP : SIZEDOWN); return 0;
    case WM_HOTKEY: cmd((int)w); return 0;
    case WM_INPUT: haloDirty = true; tick(); break;
    case WM_DPICHANGED: if (!drag) { layout(); drawBar(); } return 0;
    case WM_DISPLAYCHANGE: screenChanged(); drawBar(); return 0;
    case WM_SHOWBAR: showBar(true); return 0;
    case WM_TRAY: if (LOWORD(l) == WM_LBUTTONUP) cmd(BAR); else if (LOWORD(l) == WM_RBUTTONUP) cmd(MENU); return 0;
    case WM_NOTIFY: if (((NMHDR*)l)->code == TTN_GETDISPINFOW) {
        static std::wstring s; int c = (int)((NMHDR*)l)->idFrom; if (c < 0 || c >= NCMD) return 0; s = cmds[c].name();
        if (c >= COL0 && c < COLEND) s += tr(L" (right-click to change)", L" (högerklicka för att byta)");
        if (c < NHOT && hot[c] && hotOn) s += L"   " + hotName(hot[c]) + (hotFail[c] ? tr(L" – used by another program", L" – upptagen av annat program") : L"");
        ((NMTTDISPINFOW*)l)->lpszText = s.data(); return 0; } break;
    case WM_CLOSE: if (!modal) showBar(false); return 0;
    case WM_ENDSESSION: if (w) quit(); return 0;
    case WM_DESTROY: quit(); Shell_NotifyIconW(NIM_DELETE, &tray); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
P pointerPt(const POINTER_INFO& i, UINT32 pressure, bool has) { return {i.ptPixelLocation.x + .5f, i.ptPixelLocation.y + .5f, has ? .25f + .75f * min(pressure, 1024u) / 1024.f : 1.f}; }
LRESULT CALLBACK inputProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    auto pt = [&] { return P{(float)GET_X_LPARAM(l) + scr.left + .5f, (float)GET_Y_LPARAM(l) + scr.top + .5f, 1}; };
    switch (m) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_SETCURSOR: SetCursor(brushCur ? brushCur : LoadCursorW(nullptr, tool == TEXTT ? IDC_IBEAM : IDC_CROSS)); return TRUE;
    case WM_LBUTTONDOWN: if (!modal) { byPointer = false; SetCapture(h); penDown(pt()); } return 0;
    case WM_MOUSEMOVE: if ((live || erasing) && !byPointer) { if (w & MK_LBUTTON) penMove(pt()); else penUp(); } return 0;
    case WM_LBUTTONUP: if (live || erasing) penMove(pt()); penUp(); ReleaseCapture(); return 0;
    case WM_CAPTURECHANGED: penUp(); return 0;
    case WM_RBUTTONUP: if (tool == SHOT) { endLive(false); cmd(shotReturn); } return 0;
    case WM_MOUSEWHEEL: if (wheelSize && !erasing && (!live || live->type == TEXTT)) cmd(GET_WHEEL_DELTA_WPARAM(w) > 0 ? SIZEUP : SIZEDOWN); return 0;
    case WM_CLOSE: endLive(); return 0;  // Alt+F4 i textläge ska inte stänga appen
    case WM_CHAR: typeChar((wchar_t)w); return 0;
    case WM_KILLFOCUS: if (live && live->type == TEXTT) endLive(); return 0;
    case WM_POINTERACTIVATE: return PA_NOACTIVATE;
    // shortcut: bara första fingret/pennan ritar; samtidiga streck kräver en live-mask per pekare.
    case WM_POINTERDOWN: case WM_POINTERUPDATE: case WM_POINTERUP: {
        if (modal || !IS_POINTER_PRIMARY_WPARAM(w)) return 0;
        UINT32 id = GET_POINTERID_WPARAM(w); POINTER_INPUT_TYPE ty = PT_POINTER; GetPointerType(id, &ty); std::vector<P> v; bool eraser = false;
        if (ty == PT_PEN) {
            POINTER_PEN_INFO a[64]; UINT32 n = 64; if (!GetPointerPenInfoHistory(id, &n, a)) return 0;
            for (UINT32 i = min(n, 64u); i--;) v.push_back(pointerPt(a[i].pointerInfo, a[i].pressure, a[i].penMask & PEN_MASK_PRESSURE)); eraser = a[0].penFlags & (PEN_FLAG_ERASER | PEN_FLAG_INVERTED);
        } else { POINTER_INFO a[64]; UINT32 n = 64; if (!GetPointerInfoHistory(id, &n, a)) return 0; for (UINT32 i = min(n, 64u); i--;) v.push_back(pointerPt(a[i], 0, false)); }
        if (v.empty()) return 0;
        if (m == WM_POINTERDOWN) byPointer = true, penDown(v.back(), eraser); else if (m == WM_POINTERUP) penUp(); else if (IS_POINTER_INCONTACT_WPARAM(w)) for (P q : v) penMove(q);
        return 0; }
    case WM_POINTERCAPTURECHANGED: penUp(); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
LRESULT CALLBACK inkProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_TIMER) { fadeStep(); return 0; }
    return DefWindowProcW(h, m, w, l);
}

// ---------------------------------------------------------------- självtest: klotter.exe --selftest (felkod = rad)
int selftest() {
#define CHECK(x) if (!(x)) return __LINE__
    scr = {-100, 0, 300, 200};
    auto mk = [](int t, std::vector<P> p) { auto i = std::make_shared<Item>(); i->type = t; i->w = 10; i->p = p; measure(*i); return i; };
    auto a = mk(LINE, {{-50, 20, 1}, {100, 20, 1}}), b = mk(RECTT, {{50, 50, 1}, {150, 150, 1}});
    CHECK(hits(*a, 0, 27, 3)); CHECK(!hits(*a, 0, 40, 3)); CHECK(hits(*b, 50, 100, 2)); CHECK(!hits(*b, 100, 100, 5));
    Doc d; d.push(); d.cur.push_back(a); d.push(); d.cur.push_back(b); d.push(); d.cur.clear();
    CHECK(d.step(d.un, d.re) && d.cur.size() == 2); CHECK(d.step(d.un, d.re) && d.cur.size() == 1); CHECK(d.step(d.re, d.un) && d.cur.size() == 2);
    d.push(); CHECK(d.re.empty());
    b->hold = 1000; b->born = 0; CHECK(fadeAlpha(*b, 500) == 255); CHECK(fadeAlpha(*b, 1300) < 255); d.purge(1700);
    CHECK(d.cur.size() == 1); while (d.step(d.un, d.re)) for (auto& i : d.cur) CHECK(i != b);
    std::vector<uint8_t> mb(400 * 200); Mask m{mb.data(), scr, 400};  // korsande streck: jämn täckning, även vid negativt x
    raster(*mk(HIGH, {{-60, 60, 1}, {60, 60, 1}, {60, 120, 1}, {0, 120, 1}, {0, 0, 1}}), m, scr); CHECK(*m.at(-40, 60) == 255); CHECK(*m.at(0, 60) == 255); CHECK(*m.at(-90, 60) == 0);
    CHECK(over(0, RGB(255, 0, 0), 255) == 0xFFFF0000u); CHECK(over(0xFFFFFFFFu, 0, 0) == 0xFFFFFFFFu);
    return 0;
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR args, int) {
    inst = hi; if (wcsstr(args, L"--selftest")) return selftest();
    CreateMutexW(nullptr, FALSE, L"Local\\KlotterInstans");
    if (GetLastError() == ERROR_ALREADY_EXISTS) { PostMessageW(FindWindowW(L"KlotterBar", nullptr), WM_SHOWBAR, 0, 0); return 0; }
    wchar_t path[MAX_PATH]; GetModuleFileNameW(nullptr, path, MAX_PATH); dir = path; dir.resize(dir.rfind(L'\\') + 1); ini = dir + L"klotter.ini";
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); INITCOMMONCONTROLSEX ic{sizeof ic, ICC_HOTKEY_CLASS | ICC_BAR_CLASSES}; InitCommonControlsEx(&ic);
    load(); if (remember) loadInk();
    auto cls = [&](const wchar_t* n, WNDPROC p, bool black) { WNDCLASSW c{}; c.lpfnWndProc = p; c.hInstance = hi; c.lpszClassName = n; c.hCursor = LoadCursorW(nullptr, IDC_ARROW); c.hbrBackground = black ? (HBRUSH)GetStockObject(BLACK_BRUSH) : nullptr; RegisterClassW(&c); };
    cls(L"KlotterInk", inkProc, false); cls(L"KlotterInput", inputProc, true); cls(L"KlotterBar", barProc, false);
    const DWORD ex = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    ink = CreateWindowExW(ex | WS_EX_LAYERED | WS_EX_TRANSPARENT, L"KlotterInk", L"Klotter ink", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, hi, nullptr);
    input = CreateWindowExW(ex | WS_EX_LAYERED, L"KlotterInput", L"Klotter canvas", WS_POPUP, 0, 0, 0, 0, ink, nullptr, hi, nullptr); SetLayeredWindowAttributes(input, 0, 1, LWA_ALPHA);
    bar = CreateWindowExW(ex, L"KlotterBar", L"Klotter", WS_POPUP, barX, barY, 10, 10, input, nullptr, hi, nullptr);
    halo = CreateWindowExW(ex | WS_EX_LAYERED | WS_EX_TRANSPARENT, L"KlotterInk", L"Klotter halo", WS_POPUP, 0, 0, 0, 0, ink, nullptr, hi, nullptr);
    tips = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TRANSPARENT, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0, bar, nullptr, hi, nullptr);
    if (!ink || !input || !bar || !halo) return 1;
    DWM_WINDOW_CORNER_PREFERENCE round = DWMWCP_ROUND; DwmSetWindowAttribute(bar, DWMWA_WINDOW_CORNER_PREFERENCE, &round, sizeof round);
    wmTaskbar = RegisterWindowMessageW(L"TaskbarCreated"); tray = {sizeof tray, bar, 1, NIF_ICON | NIF_MESSAGE | NIF_TIP, WM_TRAY};
    tray.hIcon = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0); wcscpy(tray.szTip, L"Klotter"); Shell_NotifyIconW(NIM_ADD, &tray);
    screenChanged(); applyHotkeys(); ShowWindow(bar, SW_SHOWNOACTIVATE); if (haloOn) setHalo(true);
    int bad = 0; for (bool f : hotFail) bad += f;
    if (bad) {
        tray.uFlags |= NIF_INFO; swprintf(tray.szInfo, 256, tr(L"%d hotkeys are already used by another program (Epic Pen?). Close it and restart Klotter, or change them in the menu.", L"%d kortkommandon används redan av ett annat program (Epic Pen?). Stäng det och starta om Klotter, eller byt dem i menyn."), bad); wcscpy(tray.szInfoTitle, L"Klotter");
        Shell_NotifyIconW(NIM_MODIFY, &tray); tray.uFlags &= ~NIF_INFO;
    }
    for (MSG msg;;) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { if (msg.message == WM_QUIT) return 0; TranslateMessage(&msg); DispatchMessageW(&msg); }
        tick(); bool wait = (visible() && !empty(dirty)) || haloDirty;  // sover helt när inget händer
        MsgWaitForMultipleObjectsEx(0, nullptr, wait ? (DWORD)FRAME : INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    }
}
