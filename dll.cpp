// GWFireworks.dll - plays every Guild Wars 1 fireworks effect, visible in your own client only.
//
// Two sources, both original game content:
//  1. Sky fireworks (Engine\Map\Environment\EnvFireworks.cpp), normally started by a Crate of Fireworks.
//     Switched through the handler of server packet 0x1AB (type 0 = palette 1, 1 = palette 2, 2 = off).
//     Single shots use the game's own classes (flash, ring, sphere), created and updated from here.
//  2. Rockets and party items from the effect table, through the handlers of GenericValue (effect on agent)
//     and PlayEffect (effect at a position).
// Nothing is sent. All addresses are found by pattern; if one is missing, nothing is changed.
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <wchar.h>
#include <math.h>

extern "C" { void* g_tickOrig; }
static wchar_t g_ini[MAX_PATH];

static void Log(const char* fmt, ...)
{
    wchar_t p[MAX_PATH]; wcscpy(p, g_ini); wcscpy(wcsrchr(p, L'.'), L".log");
    if (FILE* f = _wfopen(p, L"a")) {
        SYSTEMTIME t; GetLocalTime(&t); fprintf(f, "%02d:%02d:%02d  ", t.wHour, t.wMinute, t.wSecond);
        va_list a; va_start(a, fmt); vfprintf(f, fmt, a); va_end(a); fputc('\n', f); fclose(f);
    }
}

// ReadProcessMemory on our own process: bad pointers yield 0 instead of a crash
static bool Rd(uint32_t a, void* out, size_t n)
{
    SIZE_T got = 0;
    return a > 0xFFFF && ReadProcessMemory(GetCurrentProcess(), (void*)(uintptr_t)a, out, n, &got) && got == n;
}
static uint32_t U(uint32_t a) { uint32_t v = 0; return Rd(a, &v, 4) ? v : 0; }

static uint32_t Rnd()
{
    static uint32_t s;
    if (!s) s = GetTickCount() | 1;
    s ^= s << 13; s ^= s >> 17; s ^= s << 5;
    return s;
}
static float RndF(float a, float b) { return a + (b - a) * (float)(Rnd() & 0xFFFF) / 65535.f; }

// ---------------------------------------------------------------- game functions
struct Shot { void** vt; void* mgr; uint32_t link[2]; float from[3], to[3], age, trail; };   // game object, 0x30 bytes (flash: only the first 0x10)
typedef void* (__cdecl* ShotNew)(void* mgr);
struct ShotKind { float period, jitter; ShotNew make; };
typedef int (__cdecl* Handler)(const void* packet);
typedef void (__fastcall* Frame_t)(uint8_t* mgr, void*, float dt, float* pos, float* view);   // really thiscall

static struct {
    uint8_t* (__cdecl* Context)();
    uint32_t *agents, *agentCount;
    Handler fireworks, value, playAt;
    ShotKind* kinds;            // 0 flash, 1 ring, 2 sphere
    uint32_t* palette;          // 2 x 6 colors
    Frame_t frame;
} gw;

enum { MGR_FLASH = 0x34, MGR_TIMER = 0x28 };   // particle list 0 {pointer, capacity, count}, 3 timers
enum { PARTICLE = 0x44 };

struct Me { uint32_t agent, plane; float x, y; };
static bool GetMe(Me* o)
{
    uint32_t c = (uint32_t)(uintptr_t)gw.Context(), chr = U(c + 0x44), world = U(c + 0x2C);
    if (!chr || !world || !U(c + 0x14)) return false;
    uint32_t nr = U(chr + 0x2B0), players = U(world + 0x80C), count = U(world + 0x814);
    if (!nr || !players || nr >= count) return false;
    o->agent = U(players + nr * 0x50);
    uint32_t list = U((uint32_t)(uintptr_t)gw.agents);
    if (!o->agent || !list || o->agent >= U((uint32_t)(uintptr_t)gw.agentCount)) return false;
    uint32_t a = U(list + o->agent * 4);
    return a && U(a + 0x9C) == 0xDB && Rd(a + 0x74, &o->x, 4) && Rd(a + 0x78, &o->y, 4) && Rd(a + 0x7C, &o->plane, 4);
}
static uint32_t SkyManager(bool* haveEnv)
{
    uint32_t env = U(U((uint32_t)(uintptr_t)gw.Context() + 0x14) + 0xE8);
    if (haveEnv) *haveEnv = env != 0;
    return env ? U(env + 0x5C) : 0;
}

// ---------------------------------------------------------------- tables
struct Fx { uint16_t id; const wchar_t* name; uint16_t ms; };
// Show rockets: exactly the effects using rocket trail texture 0x26B01, plus 1298/1299 from the same series.
// The names describe the particle textures, the game itself has no names for them.
static const Fx FX[] = {
    {1292, L"Bee Swarm", 7000},    {1293, L"Blue Wheels", 7000},        {1294, L"Golden Drops", 7000},
    {1295, L"Blue Star Rings", 7000}, {1296, L"Red Stars", 7000},        {1297, L"Green Stars", 7000},
    {1298, L"Butterflies", 5000},   {1299, L"Green Fountain", 6500},      {1300, L"Blue Streamers", 6000},
    {1301, L"Purple Streamers", 6000},{1302, L"Green Streamers", 6000},     {1303, L"Magenta Streamers", 6000},
    {1673, L"Green-White", 7000},        {1674, L"Red-Gold", 7000},           {1675, L"Orange", 7000},
    {1677, L"Red-Green", 6000},         {1679, L"Holiday Rocket", 8000},     {1680, L"Green-Ice Blue", 6500},
    {1688, L"Bottle Rocket", 4000},   {1689, L"Champagne Popper", 5000}, {1690, L"Sparkler", 14000},
    {1684, L"Spark Show (30 s)", 30000}, {1685, L"Blue Sparks", 3000},     {1686, L"Orange Sparks", 3000},
    {1687, L"Yellow Sparks", 3500},
};
enum { NFX = sizeof FX / sizeof FX[0], NSHOW = 18 };

static const wchar_t* const COLORS[13] = {L"random",
    L"Cyan", L"Blue", L"Sky Blue", L"Orange Red", L"Red", L"Gold",
    L"Fir Green", L"Turquoise", L"Light Green", L"Green", L"Sea Green", L"Dusky Pink"};
static const wchar_t* const SHAPES[4] = {L"random", L"Flash", L"Ring", L"Sphere"};
static const wchar_t* const SKY[3] = {L"off", L"Palette 1", L"Palette 2"};

// ---------------------------------------------------------------- state (game thread only)
static int  g_sky, g_skyOn;             // wanted / started by us (0 off, 1/2 palette)
static bool g_auto = true, g_around;    // game fires on its own / effects nearby instead of on the character
static int  g_shape, g_color;
static int  g_dir = 1;                  // ini: 1 view direction, -1 reversed, 0 as in the original
static wchar_t g_status[96] = L"Ready";
static bool g_dirtyIni;

struct Mine { Shot* s; uint32_t color; int kind; };
static Mine g_shots[12];
static int  g_queue;                    // shots waiting to be fired
static DWORD g_nextShot;
static int  g_tour = -1, g_show;        // play all / finale (remaining)
static DWORD g_tourAt, g_showAt;

static void Say(const wchar_t* s) { wcsncpy(g_status, s, 95); g_status[95] = 0; }

// ---------------------------------------------------------------- sky fireworks
static void DropShots()
{
    for (Mine& m : g_shots) if (m.s) {
        ((void(__fastcall*)(Shot*, void*, int))m.s->vt[0])(m.s, nullptr, 1);
        m.s = nullptr;
    }
}
static void SkyPacket(uint32_t type) { uint32_t p[2] = {0x1AB, type}; gw.fireworks(p); }

// View direction: the original only covers one half of the sky, often off screen
static void Aim(float* p, const float* view)
{
    float r = sqrtf(p[0] * p[0] + p[1] * p[1]);
    if (!g_dir || !view || r < 1.f || (view[0] == 0.f && view[1] == 0.f)) return;
    float yaw = atan2f(view[1] * g_dir, view[0] * g_dir) + RndF(-0.55f, 0.55f);
    p[0] = cosf(yaw) * r; p[1] = sinf(yaw) * r; p[2] = -sinf(RndF(0.25f, 0.6f)) * r;
}
static void NewShot(uint8_t* mgr, const float* view)
{
    for (Mine& m : g_shots) if (!m.s) {
        int k = g_shape ? g_shape - 1 : Rnd() % 10 == 0 ? 0 : 1 + Rnd() % 2;
        Shot* s = (Shot*)gw.kinds[k].make(mgr);
        if (!s) return;
        if (k) Aim(s->to, view), s->from[0] = s->to[0], s->from[1] = s->to[1], s->from[2] = 0;   // rises vertically
        m.s = s; m.kind = k;
        m.color = g_color ? gw.palette[g_color - 1] : gw.palette[(g_skyOn == 2 ? 6 : 0) + Rnd() % 6];
        g_queue--;
        return;
    }
}

// Hooks the only call of the fireworks frame function; runs only while sky fireworks are active.
static void __fastcall OnFrame(uint8_t* mgr, void*, float dt, float* pos, float* view)
{
    float* timer = (float*)(mgr + MGR_TIMER);
    if (g_skyOn) {
        if (!g_auto) for (int i = 0; i < 3; i++) timer[i] = 1e9f;
        else for (int i = 0; i < 3; i++) if (timer[i] > 1e6f) timer[i] = (float)i;
    }
    DWORD now = GetTickCount();
    if (g_queue > 0 && (int)(now - g_nextShot) >= 0) {
        g_nextShot = now + 180 + Rnd() % 200;
        NewShot(mgr, view);
    }
    for (Mine& m : g_shots) if (m.s) {
        // The game picks a random color at the moment of the explosion. For just this call, every entry is our color.
        uint32_t keep[12]; memcpy(keep, gw.palette, sizeof keep);
        for (int i = 0; i < 12; i++) gw.palette[i] = m.color;
        uint8_t** list = (uint8_t**)(mgr + MGR_FLASH); uint32_t* cnt = (uint32_t*)(mgr + MGR_FLASH + 8), before = *cnt;
        int alive = ((int(__fastcall*)(Shot*, void*, float))m.s->vt[1])(m.s, nullptr, dt);
        memcpy(gw.palette, keep, sizeof keep);
        if (m.kind == 0 && *cnt == before + 1) Aim((float*)(*list + before * PARTICLE), view);
        if (!alive) { ((void(__fastcall*)(Shot*, void*, int))m.s->vt[0])(m.s, nullptr, 1); m.s = nullptr; }
    }
    gw.frame(mgr, nullptr, dt, pos, view);
}

static void SkyTick(bool ready)
{
    static DWORD readyAt; static uint32_t seen;
    DWORD now = GetTickCount();
    if (!ready) readyAt = now;
    bool env; uint32_t mgr = SkyManager(&env);
    if (mgr != seen) {                              // map change, or switched by the server
        if (seen) { DropShots(); if (!mgr) g_skyOn = 0; }
        seen = mgr;
    }
    if (g_sky != g_skyOn && g_skyOn && mgr) {
        DropShots(); SkyPacket(2); g_skyOn = 0; seen = 0; Log("sky fireworks off");
        return;
    }
    if (g_sky && !g_skyOn && !mgr && env && ready && now - readyAt > 1500) {
        SkyPacket(g_sky - 1);
        seen = SkyManager(nullptr);
        if (seen) { g_skyOn = g_sky; Log("sky fireworks on, palette %d", g_sky); }
        else { g_sky = g_queue = 0; Say(L"Sky fireworks cannot start here"); Log("start had no effect"); }
    }
}
static void Fire(int n)
{
    if (!g_sky && !SkyManager(nullptr)) { g_sky = 1; g_auto = false; }   // shots need the night sky
    g_queue += n; if (g_queue > 40) g_queue = 40;
}

// ---------------------------------------------------------------- effects from the table
static bool Play(int i, bool around)
{
    Me me;
    if (i < 0 || i >= NFX || !GetMe(&me)) { Say(L"Log in with a character first"); return false; }
    if (around) {
        float a = RndF(0, 6.2831853f), r = RndF(250.f, 600.f);
        struct { uint32_t header; float x, y; uint32_t plane, agent, effect, delay, extra; } p =
            {0xA1, me.x + cosf(a) * r, me.y + sinf(a) * r, 0, me.agent, FX[i].id, 0, 0};
        gw.playAt(&p);
    } else {
        uint32_t p[4] = {0x9F, 21, me.agent, FX[i].id};     // 21 = effect on agent
        gw.value(p);
    }
    wchar_t t[96]; wsprintfW(t, L"%ls (effect %d)", FX[i].name, (int)FX[i].id); Say(t);
    Log("effect %d %s", FX[i].id, around ? "nearby" : "on character");
    return true;
}
static void ShowTick()
{
    DWORD now = GetTickCount();
    if (g_tour >= 0 && (int)(now - g_tourAt) >= 0) {
        if (g_tour >= NFX || !Play(g_tour, g_around)) { if (g_tour >= NFX) Say(L"All effects shown"); g_tour = -1; }
        else { g_tourAt = now + (FX[g_tour].ms > 8000 ? 8000 : FX[g_tour].ms); g_tour++; }
    }
    if (g_show > 0 && (int)(now - g_showAt) >= 0) {
        g_showAt = now + 350 + Rnd() % 500;
        if (!Play(Rnd() % NSHOW, true)) { g_show = 0; return; }
        if (g_show % 2) Fire(1 + Rnd() % 2);
        if (!--g_show) Say(L"Finale finished");
    }
}

// ---------------------------------------------------------------- in-game window (a real frame of the game)
struct Msg { uint32_t frame, id; void** ctx; };
typedef void (__cdecl* Proc)(Msg*, void*, void*);
struct FramePos { uint32_t flags; float l, b, r, t; };
typedef void (__cdecl* FramePos_t)(uint32_t frame, FramePos*);
static struct {
    uint32_t (__cdecl* Create)(uint32_t parent, uint32_t flags, uint32_t child, void* proc, void* param, const wchar_t* label);
    uint32_t (__cdecl* GetChild)(uint32_t parent, uint32_t child);
    void (__cdecl* AddProc)(uint32_t frame, void* proc, uint32_t param);
    void (__cdecl* SetTitle)(uint32_t frame, const wchar_t* enc);
    void (__cdecl* Send)(uint32_t frame, uint32_t msg, uintptr_t w, uintptr_t l);
    void (__cdecl* Place)(uint32_t frame, uint32_t anchor, const float* rect, float* size);
    void (__cdecl* Destroy)(uint32_t frame);
    FramePos_t GetPos, SetPos; Proc Next;
    void *dlg, *text, *button, *slider, *rootProc;
    int (__cdecl* Valid)(uint32_t); int (__cdecl* HasProc)(uint32_t, void*);
} fr;

enum { M_CREATE = 9, M_DESTROY = 0xB, M_NOTIFY = 0x31, M_LAYOUT = 0x37, M_MEASURE = 0x38 };
enum { ID_WINDOW = 0x4657, C_STATUS = 1, C_SKY = 0x10, C_AUTO, C_PLACE, C_SHAPE, C_COLOR, C_FIRE, C_FINALE, C_TOUR, C_STOP, C_FX = 0x40 };
enum { COLS = 3, TOP = 9, ROWS = (TOP + NFX + COLS - 1) / COLS };
static const float RH = 28, WW = 492, WH = ROWS * RH + 44;
static uint32_t g_win; static bool g_open = true; static int g_posX, g_posY;
static wchar_t g_seen[TOP + 1][96];

static const wchar_t* Enc(wchar_t* buf, const wchar_t* s) { buf[0] = 0x108; buf[1] = 0x107; wcscpy(buf + 2, s); wcscat(buf, L"\x1"); return buf; }

static void Label(int id, wchar_t* t)
{
    switch (id) {
    case C_STATUS: wcscpy(t, g_status); break;
    case C_SKY:    wsprintfW(t, L"Sky: %ls", SKY[g_sky]); break;
    case C_AUTO:   wsprintfW(t, L"Auto fire: %ls", g_auto ? L"on" : L"off"); break;
    case C_PLACE:  wsprintfW(t, L"Place: %ls", g_around ? L"nearby" : L"character"); break;
    case C_SHAPE:  wsprintfW(t, L"Shape: %ls", SHAPES[g_shape]); break;
    case C_COLOR:  wsprintfW(t, L"Color: %ls", COLORS[g_color]); break;
    case C_FIRE:   wcscpy(t, L"Fire!"); break;
    case C_FINALE: wcscpy(t, L"Finale"); break;
    case C_TOUR:   wcscpy(t, g_tour >= 0 ? L"Playing all..." : L"Play all"); break;
    case C_STOP:   wcscpy(t, L"Stop"); break;
    }
}
static int Slot(int k) { return k ? C_SKY + k - 1 : C_STATUS; }

static void Click(uint32_t id)
{
    if (id >= C_FX && id < C_FX + NFX) { Play((int)id - C_FX, g_around); return; }
    switch (id) {
    case C_SKY:    g_sky = (g_sky + 1) % 3; g_queue = 0; if (g_sky) g_auto = true; break;
    case C_AUTO:   g_auto = !g_auto; break;
    case C_PLACE:  g_around = !g_around; g_dirtyIni = true; break;
    case C_SHAPE:  g_shape = (g_shape + 1) % 4; break;
    case C_COLOR:  g_color = (g_color + 1) % 13; break;
    case C_FIRE:   Fire(1); break;
    case C_FINALE: g_show = 24; g_showAt = GetTickCount(); g_tour = -1; break;
    case C_TOUR:   g_tour = g_tour >= 0 ? -1 : 0; g_tourAt = GetTickCount(); g_show = 0; break;
    case C_STOP:   g_tour = -1; g_show = g_queue = 0; g_sky = 0; Say(L"Stopped"); break;
    }
}
static void Put(uint32_t win, uint32_t id, uint32_t anchor, float l, float b, float r, float t)
{
    float rect[4] = {l, b, r, t};
    if (r - l < 1 || t - b < 1 || b < 0) return;
    if (uint32_t f = fr.GetChild(win, id)) fr.Place(f, anchor, rect, nullptr);
}
static void __cdecl WindowProc(Msg* m, void* w, void* l)
{
    switch (m->id) {
    case M_CREATE: {
        wchar_t e[100], t[96], n[24]; g_win = m->frame;
        for (int k = 0; k <= TOP; k++) {
            int id = Slot(k); Label(id, t); wcscpy(g_seen[k], t); wsprintfW(n, L"FwK%d", id);
            fr.Create(m->frame, k ? 0x40000 : 0, id, k ? fr.button : fr.text, (void*)Enc(e, t), n);
        }
        for (int i = 0; i < NFX; i++) {
            wsprintfW(n, L"FwE%d", i);
            fr.Create(m->frame, 0x40000, C_FX + i, fr.button, (void*)Enc(e, FX[i].name), n);
        }
        return; }
    case M_DESTROY: g_win = 0; break;
    case M_NOTIFY: { uint32_t* n = (uint32_t*)w; if (n[2] == 7) Click(n[1]); break; }   // {frame, child, code, value}, 7 = pressed
    case M_LAYOUT: {
        float W = ((float*)w)[0], H = ((float*)w)[1];
        if (W < 60 || H < 60) return;
        Put(m->frame, C_STATUS, 0x14, 8, H - 26, W - 8, H - 6);
        float bw = (W - 16 - (COLS - 1) * 6) / COLS;
        for (int i = 0; i < TOP + NFX; i++) {
            float x = 8 + (i % COLS) * (bw + 6), y = H - 32 - (i / COLS) * RH - (i >= TOP ? 8 : 0);
            Put(m->frame, i < TOP ? C_SKY + i : C_FX + i - TOP, 0x21, x, y - RH + 2, x + bw, y);
        }
        return; }
    case M_MEASURE: { float* o = ((float**)w)[2]; if (o) { o[0] = WW; o[1] = WH; } return; }
    }
    fr.Next(m, w, l);
}
static uint32_t FindRoot()
{
    static uint32_t last;
    if (last && fr.Valid(last) && fr.HasProc(last, fr.rootProc)) return last;
    for (uint32_t i = 1; i < 0x2000; i++) if (fr.Valid(i) && fr.HasProc(i, fr.rootProc)) return last = i;
    return 0;
}
static void OpenWindow()
{
    uint32_t root = FindRoot();
    if (!root) return;
    if (uint32_t f = fr.GetChild(root, ID_WINDOW)) { g_win = f; return; }
    uint32_t f = fr.Create(root, 0x20, ID_WINDOW, (void*)WindowProc, nullptr, L"GWFireworks");
    fr.AddProc(f, fr.dlg, 0x41);                            // title bar and close button
    wchar_t e[64]; fr.SetTitle(f, Enc(e, L"Fireworks"));
    float x = (float)(int)GetPrivateProfileIntW(L"UI", L"X", 80, g_ini), y = (float)(int)GetPrivateProfileIntW(L"UI", L"Y", 80, g_ini);
    FramePos p = {0x12, x, y + WH + 46, x + WW + 28, y}; fr.SetPos(f, &p);
    g_posX = (int)x; g_posY = (int)y; g_win = f;
}
static void SaveInt(const wchar_t* key, int v) { wchar_t b[16]; wsprintfW(b, L"%d", v); WritePrivateProfileStringW(L"UI", key, b, g_ini); }

static volatile LONG g_hits[2];
static DWORD WINAPI HotkeyThread(LPVOID)
{
    static const UINT keys[2] = {'F', 'G'};
    bool reg[2] = {}, told = false;
    for (;;) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE))
            if (m.message == WM_HOTKEY && m.wParam >= 1 && m.wParam <= 2) InterlockedIncrement(&g_hits[m.wParam - 1]);
        DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        bool front = pid == GetCurrentProcessId();
        for (int i = 0; i < 2; i++) {
            if (front && !reg[i]) {
                reg[i] = RegisterHotKey(nullptr, i + 1, MOD_CONTROL | MOD_ALT, keys[i]);
                if (!reg[i] && !told) Log("Ctrl+Alt+%c is already in use (%lu)", keys[i], GetLastError());
            }
            if (!front && reg[i]) { UnregisterHotKey(nullptr, i + 1); reg[i] = false; }
        }
        if (front) told = true;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 150, QS_ALLINPUT);
    }
}

// Runs in the game thread once per frame, before UI processing.
extern "C" void __cdecl OnTick()
{
    static DWORD posAt; DWORD now = GetTickCount();
    if (InterlockedExchange(&g_hits[0], 0)) { if (g_win) fr.Destroy(g_win); else g_open = true; }
    if (LONG n = InterlockedExchange(&g_hits[1], 0)) Fire((int)n);
    Me me; SkyTick(GetMe(&me));
    ShowTick();
    if (g_open && !g_win) {
        OpenWindow();
        if (g_win) {
            g_open = false; Log("window open, frame %u", (unsigned)g_win);
            wchar_t n[64]; wsprintfW(n, L"Local\\GWFireworksOpen_%lu", GetCurrentProcessId());
            if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, n)) { SetEvent(ev); CloseHandle(ev); }
        }
    }
    if (!g_win) return;
    for (int k = 0; k <= TOP; k++) {
        wchar_t t[96], e[100]; Label(Slot(k), t);
        if (!wcscmp(t, g_seen[k])) continue;
        wcscpy(g_seen[k], t);
        if (uint32_t f = fr.GetChild(g_win, Slot(k))) fr.Send(f, 0x5C, (uintptr_t)Enc(e, t), 0);
    }
    if (now - posAt > 1000) {
        posAt = now; FramePos p; fr.GetPos(g_win, &p); int x = (int)p.l, y = (int)p.t;
        if ((p.flags & 0x1F) == 0x12 && (x != g_posX || y != g_posY)) { g_posX = x; g_posY = y; SaveInt(L"X", x); SaveInt(L"Y", y); }
        if (g_dirtyIni) { g_dirtyIni = false; SaveInt(L"Nearby", g_around); }
    }
}
extern "C" void TickStub();
asm(".text\n.globl _TickStub\n_TickStub:\n"
    "  pushal\n  pushfl\n  cld\n  subl $108,%esp\n  fnsave (%esp)\n  call _OnTick\n  frstor (%esp)\n  addl $108,%esp\n"
    "  popfl\n  popal\n  jmp *_g_tickOrig\n");

// ---------------------------------------------------------------- pattern search
static uint8_t *g_text, *g_img; static uint32_t g_textLen, g_imgLen;
static uint8_t* Find(const char* pat)                       // must match exactly once
{
    int16_t p[64]; int n = 0;
    for (; *pat && n < 64; ) {
        if (*pat == ' ') { pat++; continue; }
        if (*pat == '?') { p[n++] = -1; pat += 2; continue; }
        int v = 0;
        for (int i = 0; i < 2; i++) { char c = *pat++; v = v * 16 + (c <= '9' ? c - '0' : c - 'A' + 10); }
        p[n++] = (int16_t)v;
    }
    uint8_t* hit = nullptr;
    for (uint32_t i = 0; i + n <= g_textLen; i++) {
        int k = 0;
        while (k < n && (p[k] < 0 || g_text[i + k] == p[k])) k++;
        if (k == n) { if (hit) return nullptr; hit = g_text + i; }
    }
    return hit;
}
static uint8_t* Target(uint8_t* call) { return call + 5 + *(int32_t*)(call + 1); }
static bool InText(void* p) { return (uint8_t*)p >= g_text && (uint8_t*)p < g_text + g_textLen; }
static bool InImage(void* p) { return (uint8_t*)p >= g_img && (uint8_t*)p < g_img + g_imgLen - 64; }
static bool Redirect(uint8_t* call, void* to)
{
    DWORD old;
    if (!VirtualProtect(call, 5, PAGE_EXECUTE_READWRITE, &old)) return false;
    InterlockedExchange((LONG*)(call + 1), (LONG)((uint8_t*)to - (call + 5)));
    VirtualProtect(call, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), call, 5);
    return true;
}

static int FindUi()
{
    uint8_t* o = Find("6A 00 53 E8 ?? ?? ?? ?? 83 C4 08 85 C0 0F 85 ?? ?? ?? ?? 68 ?? ?? ?? ?? 50 68 ?? ?? ?? ?? 50 57 53 E8 ?? ?? ?? ?? 6A 59 8B F0 68 ?? ?? ?? ?? 56 E8");
    if (!o) return 20;
    if (o[53] != 0x68 || o[58] != 0xE8 || o[63] != 0x50 || o[64] != 0x56 || o[65] != 0xE8) return 21;
    *(void**)&fr.GetChild = Target(o + 3); *(void**)&fr.Create = Target(o + 33);
    fr.dlg = *(void**)(o + 43); *(void**)&fr.AddProc = Target(o + 48); *(void**)&fr.SetTitle = Target(o + 65);
    uint8_t* d = o + 19 + *(int32_t*)(o + 15);
    if (d[0] != 0x50 || d[1] != 0xE8) return 22;
    *(void**)&fr.Destroy = Target(d + 1);
    uint8_t* s = Find("50 68 ?? ?? ?? ?? 6A 21 6A 00 FF 77 04 E8 ?? ?? ?? ?? 68 ?? ?? ?? ?? 8D 45 F8 C7 45 F8 00 00 00 00 50 68 ?? ?? ?? ?? 6A 28 6A 00 FF 77 04");
    if (!s) return 23;
    fr.text = *(void**)(s + 2); fr.slider = *(void**)(s + 35);
    uint8_t* b = Find("50 68 ?? ?? ?? ?? 6A 20 68 00 00 01 00 FF 77 04 E8");
    if (!b) return 24;
    fr.button = *(void**)(b + 2);
    uint8_t* v = Find("83 C4 30 8B F0 6A 00 6A 07 E8 ?? ?? ?? ?? 83 C4 04 50 6A 57 56 E8");
    if (!v) return 25;
    *(void**)&fr.Send = Target(v + 21);
    uint8_t* p = Find("68 05 01 00 00 6A 01 56 D9 5D DC E8 ?? ?? ?? ?? 83 C4 08 50 E8");
    if (!p || Target(p + 11) != (uint8_t*)fr.GetChild) return 26;
    *(void**)&fr.Place = Target(p + 20);
    uint8_t* n = (uint8_t*)fr.slider + 0x12B;
    if (n[0] != 0xFF || n[1] != 0x75 || n[2] != 0x10 || n[3] != 0x51 || n[4] != 0x53 || n[5] != 0xE8) return 27;
    fr.Next = (Proc)Target(n + 5);
    uint8_t* g = Find("8D 85 68 FF FF FF 50 FF 36 E8 ?? ?? ?? ?? 83 A5 68 FF FF FF DF 8D 85 68 FF FF FF 50 FF 36 E8");
    if (!g) return 28;
    fr.GetPos = (FramePos_t)Target(g + 9); fr.SetPos = (FramePos_t)Target(g + 30);
    uint8_t* r = Find("6A FF 50 E8 ?? ?? ?? ?? 6A 00 68 ?? ?? ?? ?? 56 E8 ?? ?? ?? ?? 68 ?? ?? ?? ?? 56 E8");
    if (!r || Target(r + 16) != (uint8_t*)fr.AddProc) return 29;
    fr.rootProc = *(void**)(r + 11);
    uint8_t* h = Find("55 8B EC 83 EC 08 56 8B 75 08 68 ?? ?? ?? ?? 56 E8 ?? ?? ?? ?? 83 C4 08 85 C0 74");
    if (!h || *(void**)(h + 11) != fr.dlg) return 30;
    *(void**)&fr.HasProc = Target(h + 16);
    uint8_t* k = Find("55 8B EC 8B 4D 08 3B 0D ?? ?? ?? ?? 73 ?? A1 ?? ?? ?? ?? 83 3C 88 00 74");
    if (!k) return 31;
    *(void**)&fr.Valid = k;
    return 0;
}

static int Install(HMODULE exe, bool patch)
{
    auto nt = (IMAGE_NT_HEADERS*)((uint8_t*)exe + ((IMAGE_DOS_HEADER*)exe)->e_lfanew);
    auto sec = IMAGE_FIRST_SECTION(nt);
    g_img = (uint8_t*)exe; g_imgLen = nt->OptionalHeader.SizeOfImage;
    g_text = g_img + sec->VirtualAddress; g_textLen = sec->Misc.VirtualSize;
    uint8_t* tk = Find("DF E0 F6 C4 41 7B 27 E8 ?? ?? ?? ?? D9 05 ?? ?? ?? ?? 8D 45 F8 D9 5D F8");
    if (!tk) return 1;
    tk += 7;
    uint8_t* c = Find("8B 0D ?? ?? ?? ?? 64 A1 2C 00 00 00 8B 04 88 8B 80 08 00 00 00 C3");
    if (!c) return 2;
    *(void**)&gw.Context = c;
    uint8_t* a = Find("3B 15 ?? ?? ?? ?? 73 ?? A1 ?? ?? ?? ?? 8B 0C 90 85 C9 74 19 81 B9 9C 00 00 00 DB 00 00 00");
    if (!a) return 3;
    gw.agentCount = *(uint32_t**)(a + 2); gw.agents = *(uint32_t**)(a + 9);

    // packet handlers: fireworks (type 0/1/2), effect on agent, effect at position
    uint8_t* f = Find("55 8B EC 8B 45 08 8B 40 04 85 C0 75 2E 50 68 ?? ?? ?? ?? 68 ?? ?? ?? ?? 68 ?? ?? ?? ?? 68 ?? ?? ?? ?? 68 ?? ?? ?? ?? 68 ?? ?? ?? ?? E8");
    if (!f) return 4;
    uint8_t* st = Target(f + 44);                           // MapApi: context +0x14 map, +0xE8 environment
    if (!InText(st) || st[14] != 0x8B || st[15] != 0x40 || st[16] != 0x14 || st[32] != 0xFF || st[33] != 0xB0 || *(uint32_t*)(st + 34) != 0xE8) return 5;
    uint8_t* en = Target(st + 38);                          // EnvApi: environment +0x5C fireworks object
    if (!InText(en) || en[10] != 0x83 || en[11] != 0x7B || en[12] != 0x5C) return 6;
    gw.fireworks = (Handler)f;
    uint8_t* v = Find("55 8B EC 8B 45 08 FF 70 0C 6A 00 FF 70 08 FF 70 04 E8 ?? ?? ?? ?? 83 C4 10 B8 01 00 00 00 5D C3");
    if (!v) return 7;
    gw.value = (Handler)v;
    uint8_t* e = Find("55 8B EC 83 EC 10 8B 55 08 C7 45 FC 00 00 00 00 FF 72 1C 8B 42 04 FF 72 18 8B 4A 08 FF 72 14 89 45 F0 8B 42 0C FF 72 10");
    if (!e) return 8;
    gw.playAt = (Handler)e;

    // fireworks engine
    uint8_t* w = Find("55 8B EC FF 75 14 D9 45 0C FF 75 10 51 8B 4D 08 D9 1C 24 E8 ?? ?? ?? ?? 5D C3");
    if (!w) return 9;
    uint8_t *site = w + 19, *fn = Target(site);
    static const uint8_t head[] = {0x55, 0x8B, 0xEC, 0x81, 0xEC, 0x88, 0x01, 0x00, 0x00};
    if (!InText(fn) || memcmp(fn, head, sizeof head) || fn[21] != 0xBE) return 10;
    gw.frame = (Frame_t)fn;
    gw.kinds = *(ShotKind**)(fn + 22);
    if (!InImage(gw.kinds)) return 11;
    for (int i = 0; i < 3; i++) if (!InText((void*)gw.kinds[i].make) || !(gw.kinds[i].period > 0 && gw.kinds[i].period < 60)) return 12;
    static const uint8_t pick[] = {0x33, 0xD2, 0xB9, 6, 0, 0, 0, 0xF7, 0xF1, 0x8D, 0x34, 0x95};
    uint32_t pal[2] = {}; int hits = 0;
    for (uint8_t* p = fn; p < fn + 0x1400 && hits < 2 && InText(p + 32); p++)
        if (!memcmp(p, pick, sizeof pick)) pal[hits++] = *(uint32_t*)(p + sizeof pick);
    if (hits != 2 || pal[0] != pal[1] + 24 || !InImage((void*)(uintptr_t)pal[1])) return 13;
    gw.palette = (uint32_t*)(uintptr_t)pal[1];
    for (int i = 0; i < 12; i++) if (gw.palette[i] >> 24 != 0xFF) return 14;

    if (int r = FindUi()) return r;
    if (!patch) return 0;
    g_tickOrig = Target(tk);
    return Redirect(site, (void*)OnFrame) && Redirect(tk, (void*)TickStub) ? 0 : 15;
}

#ifdef FW_TEST
extern "C" __declspec(dllexport) int __cdecl FwCheck(HMODULE exe, uint32_t* out)
{
    int r = Install(exe, false);
    void* v[] = {(void*)gw.Context, (void*)gw.fireworks, (void*)gw.value, (void*)gw.playAt, (void*)gw.frame, gw.kinds, gw.palette, (void*)fr.Create, gw.agents};
    for (int i = 0; i < 9; i++) out[i] = (uint32_t)((uint8_t*)v[i] - (uint8_t*)exe);
    out[9] = sizeof(Shot); out[10] = NFX;
    return r;
}
#endif

BOOL WINAPI DllMain(HINSTANCE self, DWORD why, LPVOID)
{
    if (why != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(self);
    GetModuleFileNameW(self, g_ini, MAX_PATH);
    wcscpy(wcsrchr(g_ini, L'\\') + 1, L"GWFireworks.ini");
#ifdef FW_TEST
    return TRUE;
#endif
    g_around = GetPrivateProfileIntW(L"UI", L"Nearby", 0, g_ini) != 0;
    g_dir = (int)GetPrivateProfileIntW(L"UI", L"AimDirection", 1, g_ini);
    int r = Install(GetModuleHandleW(nullptr), true);
    Log("version 1.0 loaded, PID %lu, patterns %s (%d)", GetCurrentProcessId(), r ? "MISSING" : "ok", r);
    if (!r) CloseHandle(CreateThread(nullptr, 0, HotkeyThread, nullptr, 0, nullptr));
    return r == 0;
}
