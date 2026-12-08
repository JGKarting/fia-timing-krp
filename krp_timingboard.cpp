// KRP Timing Board - in-game TV-style timing tower for Kart Racing Pro.
// Plugin interface: GetModDataVersion 6 / GetInterfaceVersion 9 (Piboso krp_example.c).
// Build 64-bit, rename the output to .dlo, drop into the KRP plugins folder.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <cctype>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include <algorithm>

#define EXPORT extern "C" __declspec(dllexport)

// ---- Settings: all can be changed in krp_timingboard.ini (next to the .dlo) ----
// Font file must exist in the plugins folder. Copy a .fnt font (and its image) that
// ships with KRP or another plugin there, and set font= in the ini if the name differs.
static char  g_font[260]   = "font.fnt";
static float g_x = 24, g_y = 24;      // pixels from top-left at 1080p
static float g_scale = 1.0f;          // overall size
static int   g_maxRows = 16;
static int   g_toggleKey = VK_F9;     // show / hide
static int   g_modeKey   = VK_F10;    // gap-to-leader / interval
static bool  g_visible = true, g_interval = false;

// ---- Piboso structs (copied from krp_example.c, only the ones used) ----
typedef struct { int m_iType; char m_szName[100]; char m_szTrackName[100]; float m_fTrackLength; } SRaceEvent;
typedef struct { int m_iRaceNum; char m_szName[100]; char m_szKartName[100]; char m_szKartShortName[100];
                 char m_szCategory[100]; int m_iUnactive; int m_iNumberOfGears; int m_iMaxRPM; } SRaceAddEntry;
typedef struct { int m_iRaceNum; } SRaceRemoveEntry;
typedef struct { int m_iSession, m_iSessionSeries, m_iGroup1, m_iGroup2, m_iSessionState, m_iSessionLength,
                 m_iSessionNumLaps, m_iNumEntries; int m_aiEntries[50]; int m_aiGrid[50]; int m_iConditions;
                 float m_fAirTemperature, m_fTrackTemperature; } SRaceSession;
typedef struct { int m_iSession, m_iSessionSeries, m_iSessionState, m_iSessionLength; } SRaceSessionState;
typedef struct { int m_iSession, m_iSessionSeries, m_iRaceNum, m_iLapNum, m_iInvalid, m_iLapTime;
                 int m_aiSplit[2]; float m_fSpeed; int m_iBest; } SRaceLap;
typedef struct { int m_iSession, m_iSessionSeries, m_iSessionState, m_iSessionTime, m_iNumEntries; } SRaceClassification;
typedef struct { int m_iRaceNum, m_iState, m_iBestLap; float m_fBestSpeed; int m_iBestLapNum, m_iNumLaps,
                 m_iGap, m_iGapLaps, m_iPenalty, m_iPit; } SRaceClassEntry;
typedef struct { float m_aafPos[4][2]; int m_iSprite; unsigned long m_ulColor; } SPluginQuad_t;
typedef struct { char m_szString[100]; float m_afPos[2]; int m_iFont; float m_fSize; int m_iJustify;
                 unsigned long m_ulColor; } SPluginString_t;

// ---- State ----
struct Driver { std::string name, cat; int lastLap = 0; int lastBest = 0; int startPos = 0; };
struct Row { int num, state, bestLap, laps, gap, gapLaps, pit; };
static std::map<int, Driver> g_drivers;
static std::vector<Row> g_rows;
static std::string g_track, g_sessionName = "Session";
static int g_sessionNum = 0, g_numLaps = 0, g_sessionTime = 0;
static int g_fastestMs = 0, g_fastestNum = 0;
static DWORD g_popupUntil = 0;
static SPluginQuad_t g_quads[400];
static SPluginString_t g_strs[200];
static int g_nq, g_ns;
struct Anim { float y = 0; int prevIdx = -1; int dir = 0; DWORD flashT = 0; };   // smooth slide + overtake flash
static std::map<int, Anim> g_anim;
static DWORD g_lastTick = 0;

static void ClampStr(char *dst, const char *src, size_t n) { strncpy(dst, src, n - 1); dst[n - 1] = 0; }
static std::string FmtTime(int ms) {
    if (ms <= 0) return "--";
    char b[32]; int m = ms / 60000; double s = (ms % 60000) / 1000.0;
    if (m) snprintf(b, sizeof b, "%d:%06.3f", m, s); else snprintf(b, sizeof b, "%.3f", s);
    return b;
}
static const char *SessName(int s) {
    static const char *n[] = {"Testing", "Practice", "Qualify", "Warmup", "Qualify Heat", "Second Chance", "Prefinal", "Final"};
    return (s >= 0 && s <= 7) ? n[s] : "Race";
}
static std::string Upper(std::string s) { for (auto &c : s) c = (char)toupper((unsigned char)c); return s; }

// ---- Colors (ABGR) ----
static unsigned long ABGR(int r, int g, int b, int a = 255) { return ((unsigned long)a << 24) | (b << 16) | (g << 8) | r; }
static const unsigned long C_PANEL = ABGR(16, 20, 29, 235), C_ROW1 = ABGR(23, 29, 42, 235), C_ROW2 = ABGR(29, 36, 51, 235),
    C_POS = ABGR(11, 14, 21, 245), C_SIG = ABGR(255, 212, 0), C_TXT = ABGR(242, 245, 250), C_DIM = ABGR(141, 152, 174),
    C_PURPLE = ABGR(180, 92, 255), C_GREEN = ABGR(47, 209, 107), C_CYAN = ABGR(39, 196, 255), C_RED = ABGR(255, 77, 77),
    C_BLACK = ABGR(17, 17, 17), C_NAVY = ABGR(10, 22, 50, 240), C_BLUE1 = ABGR(27, 80, 152, 230), C_BLUE2 = ABGR(20, 66, 134, 230),
    C_UP = ABGR(47, 158, 68), C_DN = ABGR(214, 48, 49), C_EQ = ABGR(139, 149, 165), C_WHITEBOX = ABGR(238, 242, 248),
    C_GOLD = ABGR(240, 192, 80), C_YELLOW = ABGR(255, 212, 0), C_LIME = ABGR(34, 197, 94), C_INK = ABGR(10, 22, 50);
static unsigned long KartColor(int n) {   // stable colour per race number
    static const unsigned long p[] = {ABGR(255,106,0), ABGR(39,196,255), ABGR(230,50,90), ABGR(47,209,107), ABGR(180,92,255),
        ABGR(255,212,0), ABGR(255,255,255), ABGR(255,158,199), ABGR(0,209,178), ABGR(138,160,255), ABGR(192,255,62), ABGR(255,77,77)};
    return p[(n < 0 ? -n : n) % 12];
}

// ---- Screen geometry: layout in 1080p pixels, converted to 0..1 ----
static float g_ar = 16.0f / 9.0f;
static float NX(float px) { return px / (1080.0f * g_ar); }
static float NY(float py) { return py / 1080.0f; }
static void Rect(float x, float y, float w, float h, unsigned long col) {
    if (g_nq >= 400) return;
    SPluginQuad_t &q = g_quads[g_nq++];
    float x0 = NX(x), y0 = NY(y), x1 = NX(x + w), y1 = NY(y + h);
    q.m_aafPos[0][0] = x0; q.m_aafPos[0][1] = y0;   // top-left, counter-clockwise
    q.m_aafPos[1][0] = x0; q.m_aafPos[1][1] = y1;
    q.m_aafPos[2][0] = x1; q.m_aafPos[2][1] = y1;
    q.m_aafPos[3][0] = x1; q.m_aafPos[3][1] = y0;
    q.m_iSprite = 0; q.m_ulColor = col;
}
static void Tri(float x, float y, float w, float h, bool up, unsigned long col) {
    if (g_nq >= 400) return;
    SPluginQuad_t &q = g_quads[g_nq++];
    float x0 = NX(x), x1 = NX(x + w), xm = NX(x + w / 2), y0 = NY(y), y1 = NY(y + h);
    if (up) { q.m_aafPos[0][0] = xm; q.m_aafPos[0][1] = y0; q.m_aafPos[1][0] = x0; q.m_aafPos[1][1] = y1;
              q.m_aafPos[2][0] = x1; q.m_aafPos[2][1] = y1; q.m_aafPos[3][0] = xm; q.m_aafPos[3][1] = y0; }
    else    { q.m_aafPos[0][0] = x0; q.m_aafPos[0][1] = y0; q.m_aafPos[1][0] = xm; q.m_aafPos[1][1] = y1;
              q.m_aafPos[2][0] = xm; q.m_aafPos[2][1] = y1; q.m_aafPos[3][0] = x1; q.m_aafPos[3][1] = y0; }
    q.m_iSprite = 0; q.m_ulColor = col;
}
static void Text(const std::string &s, float x, float y, float size, int justify, unsigned long col) {
    if (g_ns >= 200) return;
    SPluginString_t &t = g_strs[g_ns++];
    ClampStr(t.m_szString, s.c_str(), sizeof t.m_szString);
    t.m_afPos[0] = NX(x); t.m_afPos[1] = NY(y);
    t.m_iFont = 1; t.m_fSize = NY(size); t.m_iJustify = justify; t.m_ulColor = col;
}

static void LoadIni() {
    char path[MAX_PATH] = {0};
    HMODULE self = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCSTR)&LoadIni, &self);
    GetModuleFileNameA(self, path, MAX_PATH);
    char *dot = strrchr(path, '.'); if (dot) strcpy(dot, ".ini");
    char b[64];
    GetPrivateProfileStringA("board", "font", g_font, g_font, sizeof g_font, path);
    g_x = (float)GetPrivateProfileIntA("board", "x", (int)g_x, path);
    g_y = (float)GetPrivateProfileIntA("board", "y", (int)g_y, path);
    g_maxRows = GetPrivateProfileIntA("board", "rows", g_maxRows, path);
    g_maxRows = std::max(3, std::min(40, g_maxRows));
    GetPrivateProfileStringA("board", "scale", "1.0", b, sizeof b, path); g_scale = (float)atof(b);
    if (g_scale < 0.4f || g_scale > 3.0f) g_scale = 1.0f;
    g_toggleKey = GetPrivateProfileIntA("board", "toggle_key", g_toggleKey, path);
    g_modeKey = GetPrivateProfileIntA("board", "mode_key", g_modeKey, path);
}

static bool GameFocused(RECT *rc) {
    HWND h = GetForegroundWindow(); DWORD pid = 0;
    if (!h) return false;
    GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId()) return false;
    GetClientRect(h, rc);
    return true;
}
static void PollKeys(bool focused) {
    static bool t0 = false, m0 = false;
    bool t = focused && (GetAsyncKeyState(g_toggleKey) & 0x8000), m = focused && (GetAsyncKeyState(g_modeKey) & 0x8000);
    if (t && !t0) g_visible = !g_visible;
    if (m && !m0) g_interval = !g_interval;
    t0 = t; m0 = m;
}

// ================= Exports required by KRP =================
EXPORT char *GetModID() { return (char *)"krp"; }
EXPORT int GetModDataVersion() { return 6; }
EXPORT int GetInterfaceVersion() { return 9; }
EXPORT int Startup(char *) { LoadIni(); return 3; }
EXPORT void Shutdown() {}

// ================= Race data (all karts in the session) =================
EXPORT void RaceEvent(void *d, int) { auto *e = (SRaceEvent *)d; g_track = e->m_szTrackName; g_drivers.clear(); g_rows.clear(); g_anim.clear(); g_fastestMs = 0; g_fastestNum = 0; }
EXPORT void RaceDeinit() { g_drivers.clear(); g_rows.clear(); g_anim.clear(); }
EXPORT void RaceAddEntry(void *d, int) {
    auto *e = (SRaceAddEntry *)d;
    g_drivers[e->m_iRaceNum].name = e->m_szName; g_drivers[e->m_iRaceNum].cat = e->m_szCategory;
}
EXPORT void RaceRemoveEntry(void *d, int) { g_drivers.erase(((SRaceRemoveEntry *)d)->m_iRaceNum); }
EXPORT void RaceSession(void *d, int) {
    auto *s = (SRaceSession *)d;
    g_sessionNum = s->m_iSession; g_sessionName = SessName(s->m_iSession); g_numLaps = s->m_iSessionNumLaps;
    g_fastestMs = 0; g_fastestNum = 0;
    for (auto &kv : g_drivers) kv.second.startPos = 0;   // start positions are re-captured per session
}
EXPORT void RaceSessionState(void *, int) {}
EXPORT void RaceLap(void *d, int) {
    auto *l = (SRaceLap *)d;
    Driver &dr = g_drivers[l->m_iRaceNum];
    dr.lastLap = l->m_iInvalid ? 0 : l->m_iLapTime;
    dr.lastBest = l->m_iInvalid ? 0 : l->m_iBest;
    if (!l->m_iInvalid && l->m_iBest == 2) { g_fastestMs = l->m_iLapTime; g_fastestNum = l->m_iRaceNum; g_popupUntil = GetTickCount() + 5000; }
}
EXPORT void RaceClassification(void *d, int, void *arr, int elemSize) {
    auto *c = (SRaceClassification *)d;
    g_sessionTime = c->m_iSessionTime;
    g_rows.clear();
    if (elemSize < (int)sizeof(SRaceClassEntry)) return;   // struct skew between game versions: show nothing rather than garbage
    int n = c->m_iNumEntries; if (n < 0) n = 0; if (n > 100) n = 100;
    for (int i = 0; i < n; i++) {
        auto *e = (SRaceClassEntry *)((char *)arr + (size_t)i * elemSize);
        g_rows.push_back({e->m_iRaceNum, e->m_iState, e->m_iBestLap, e->m_iNumLaps, e->m_iGap, e->m_iGapLaps, e->m_iPit});
        Driver &dr = g_drivers[e->m_iRaceNum];
        if (dr.startPos == 0) dr.startPos = i + 1;   // first position seen = start position
    }
}

// ================= Drawing =================
EXPORT int DrawInit(int *numSprites, char **spriteName, int *numFonts, char **fontName) {
    static char none[2] = {0, 0};
    *numSprites = 0; *spriteName = none;
    *numFonts = 1; *fontName = g_font;     // single zero-terminated name
    return 0;
}

EXPORT void Draw(int, int *nQuads, void **quads, int *nStrings, void **strings) {
    g_nq = g_ns = 0;
    RECT rc; bool focused = GameFocused(&rc);
    if (focused && rc.bottom > 0) g_ar = (float)rc.right / (float)rc.bottom;
    PollKeys(focused);
    *quads = g_quads; *strings = g_strs;
    if (!g_visible || g_rows.empty()) { *nQuads = 0; *nStrings = 0; return; }

    const float S = g_scale, W = 300 * S, RH = 21 * S, PITCH = 22 * S, X = g_x, Y = g_y;
    int rows = std::min<int>((int)g_rows.size(), g_maxRows);

    // ---- header: class + lap block, DIFF label, green bar ----
    std::string cls = g_sessionName;
    auto lead = g_drivers.find(g_rows[0].num);
    if (lead != g_drivers.end() && !lead->second.cat.empty()) cls = lead->second.cat;
    char lap[40];
    if (g_numLaps > 0) snprintf(lap, sizeof lap, "%d/%d", std::min(g_rows[0].laps + 1, g_numLaps), g_numLaps);
    else snprintf(lap, sizeof lap, "%s", FmtTime(g_sessionTime).c_str());
    float hx = X + 36 * S;
    Rect(hx, Y, 92 * S, 46 * S, C_NAVY);
    Text(cls, hx + 46 * S, Y + 3 * S, 17 * S, 1, C_LIME);
    Text(lap, hx + 46 * S, Y + 22 * S, 19 * S, 1, C_TXT);
    Rect(X + W - 54 * S, Y + 26 * S, 54 * S, 20 * S, C_NAVY);
    Text(g_interval ? "INT" : "DIFF", X + W - 27 * S, Y + 28 * S, 13 * S, 1, C_DIM);
    Rect(hx, Y + 46 * S, W - 36 * S, 4 * S, C_LIME);

    // ---- rows (slide to new place, flash on overtake) ----
    DWORD now = GetTickCount();
    float dt = g_lastTick ? (now - g_lastTick) / 1000.0f : 0.016f;
    if (dt > 0.1f) dt = 0.1f;
    g_lastTick = now;
    const float k = std::min(1.0f, dt * 9.0f), top = Y + 56 * S;
    for (int i = 0; i < rows; i++) {
        const Row &r = g_rows[i];
        Anim &a = g_anim[r.num];
        if (a.prevIdx < 0) { a.y = (float)i; a.prevIdx = i; }
        else if (i != a.prevIdx) { a.dir = i < a.prevIdx ? 1 : -1; a.flashT = now; a.prevIdx = i; }
        a.y += ((float)i - a.y) * k;
        float y = top + a.y * PITCH;

        auto it = g_drivers.find(r.num);
        std::string name = it != g_drivers.end() ? it->second.name : "Kart " + std::to_string(r.num);
        if (name.size() > 20) name.resize(20);
        int start = (it != g_drivers.end() && it->second.startPos > 0) ? it->second.startPos : i + 1;
        int ch = start - (i + 1);   // + = places gained

        Rect(X, y, 34 * S, RH, ch > 0 ? C_UP : ch < 0 ? C_DN : C_EQ);
        if (ch == 0) Text("-", X + 17 * S, y + 2 * S, 14 * S, 1, C_TXT);
        else {
            Text(std::to_string(ch > 0 ? ch : -ch), X + 5 * S, y + 2 * S, 14 * S, 0, C_TXT);
            Tri(X + 23 * S, y + 7 * S, 8 * S, 7 * S, ch > 0, C_TXT);
        }
        Rect(X + 36 * S, y, 24 * S, RH, C_WHITEBOX);
        Text(std::to_string(i + 1), X + 48 * S, y + 2 * S, 14 * S, 1, C_INK);
        Rect(X + 62 * S, y, 42 * S, RH, C_YELLOW);                       // yellow number box, black number
        Text(std::to_string(r.num), X + 83 * S, y + 2 * S, 14 * S, 1, C_BLACK);
        unsigned long bg = (i & 1) ? C_BLUE2 : C_BLUE1;
        Rect(X + 106 * S, y, W - 106 * S, RH, bg);
        Text(name, X + 114 * S, y + 2 * S, 14 * S, 0, r.pit ? C_CYAN : C_TXT);

        std::string g; unsigned long gc = C_TXT;
        if (r.state == 1) { g = "DNS"; gc = C_RED; } else if (r.state == 2) { g = "OUT"; gc = C_RED; } else if (r.state == 3) { g = "DSQ"; gc = C_RED; }
        else if (r.pit) { g = "PIT"; gc = C_CYAN; }
        else if (i == 0) g = std::to_string(r.laps) + " Laps";
        else if (r.gapLaps > 0) g = "+" + std::to_string(r.gapLaps) + (r.gapLaps == 1 ? " Lap" : " Laps");
        else {
            int ms = g_interval ? r.gap - g_rows[i - 1].gap : r.gap;
            char b[24]; snprintf(b, sizeof b, "+%.3f", ms / 1000.0); g = b;
        }
        Text(g, X + W - 8 * S, y + 2 * S, 14 * S, 2, gc);

        // overtake flash: green for the kart that moved up, red for the one that lost the place
        DWORD age = now - a.flashT;
        if (a.dir != 0 && age < 1500) {
            float f = 1.0f - (float)age / 1500.0f;
            if (a.dir > 0) { Rect(X + 36 * S, y, W - 36 * S, RH, ABGR(60, 255, 130, (int)(170 * f))); Rect(X - 5 * S, y, 4 * S, RH, ABGR(60, 255, 130, (int)(255 * f))); }
            else Rect(X + 36 * S, y, W - 36 * S, RH, ABGR(214, 48, 49, (int)(130 * f)));
        }
    }

    // ---- footer: session name and track ----
    float fy = top + rows * PITCH + 2 * S, fx = X + 36 * S, fw = W - 36 * S;
    std::string trk = g_track.size() > 30 ? g_track.substr(0, 30) : g_track;
    Rect(fx, fy, fw, 3 * S, C_LIME);
    Rect(fx, fy + 3 * S, fw, 36 * S, C_NAVY);
    Text(g_sessionName, fx + fw / 2, fy + 6 * S, 15 * S, 1, C_TXT);
    Text(trk, fx + fw / 2, fy + 23 * S, 12 * S, 1, C_DIM);
    *nQuads = g_nq; *nStrings = g_ns;
}
