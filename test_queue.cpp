// Тест настоящего кода очереди запуска (LaunchStart/LaunchStep/LaunchStop из main.cpp) на заглушках Win32:
// поддельные часы, список процессов, свободная ОЗУ и запуск батника. Логика между маркерами вырезается скриптом.
#include <cstdio>
#include <cstring>
#include <cwchar>
typedef unsigned long DWORD; typedef unsigned long long ULONGLONG; typedef void* HWND; typedef int BOOL; typedef unsigned UINT;
#define MAX_CLIENTS 32
#define TIMER_LAUNCH 5
struct MEMORYSTATUSEX { DWORD dwLength; ULONGLONG ullAvailPhys; };
static wchar_t LowerW(wchar_t c) { return (c >= L'A' && c <= L'Z') ? (wchar_t)(c + 32) : c; }
static void CopyStr(wchar_t* dst, const wchar_t* src, int cap) { int i = 0; for (; src[i] && i < cap - 1; ++i) dst[i] = src[i]; dst[i] = 0; }
static int lstrlenW(const wchar_t* s) { int n = 0; while (s[n]) ++n; return n; }
static bool Cat(wchar_t* dst, int cap, const wchar_t* s) {
    int n = lstrlenW(dst);
    for (; *s; ++s) { if (n >= cap - 1) { dst[n] = 0; return false; } dst[n++] = *s; }
    dst[n] = 0; return true;
}
#include "logic_extract.inc"
// ---- заглушки ----
static HWND g_hwnd = (HWND)1;
static DWORD g_now = 100000;                 // поддельные часы, мс
static int g_running;                        // сколько клиентов «открыто»
static unsigned g_availMb = 4000;            // свободная ОЗУ «сейчас» (модель: freeTotal - running*clientMb)
static bool g_modelRam;                      // true: свободная ОЗУ считается от числа окон
static unsigned g_freeTotal;
static bool g_timer; static int g_toasts; static wchar_t g_lastToast[700];
static int g_launched[200]; static int g_launchedN; static int g_failIdx = -1;
static DWORD GetTickCount() { return g_now; }
static int FindTargets(DWORD*) { return g_running; }
static BOOL GlobalMemoryStatusEx(MEMORYSTATUSEX* m) { m->ullAvailPhys = (ULONGLONG)(g_modelRam ? (g_freeTotal > (unsigned)g_running * (unsigned)g_clientMb ? g_freeTotal - (unsigned)g_running * (unsigned)g_clientMb : 0) : g_availMb) << 20; return 1; }
static void SetTimer(HWND, UINT, UINT, void*) { g_timer = true; }
static void KillTimer(HWND, UINT) { g_timer = false; }
static UINT g_lastMs; static void ShowToast(const wchar_t* t, UINT ms = 2500) { ++g_toasts; g_lastMs = ms; CopyStr(g_lastToast, t, 700); }
static bool LaunchBat(int i) { g_launched[g_launchedN++] = i; if (i == g_failIdx) return false; ++g_running; return true; }
static void RearmHook() {}
static int g_gfxCalls; static bool g_gfxFail;
static bool SetMinGraphics() { ++g_gfxCalls; return !g_gfxFail; }
static int g_trkCalls; static void TrkLaunched(int) { ++g_trkCalls; }
static bool g_dupAt[MAX_ACC]; static int g_dupReads, g_pendCalls;
static bool DupSkip(int i) { ++g_dupReads; return i >= 0 && i < MAX_ACC && g_dupAt[i]; }
static void DupLaunched(int) { ++g_pendCalls; }
// история: заглушка записывает события (тип, подтип, пачка, число, логин)
static int g_hlN, g_hlType[300], g_hlSub[300], g_hlBatch[300], g_hlCnt[300]; static wchar_t g_hlLogin[300][32];
static void HistLog(int type, int sub, int batch, int cnt, const wchar_t* login, const wchar_t*) {
    if (g_hlN >= 300) return;
    g_hlType[g_hlN] = type; g_hlSub[g_hlN] = sub; g_hlBatch[g_hlN] = batch; g_hlCnt[g_hlN] = cnt; CopyStr(g_hlLogin[g_hlN], login ? login : L"", 32); ++g_hlN;
}
#include "key2_extract.inc"
static int g_sess; static void SessSave();
static int g_saves;
#define LQ_BEGIN
#include "queue_extract.inc"

static void SessSave() { ++g_saves; }
static int fails = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { ++fails; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static void reset() {
    g_accN = 0; memset(g_acc, 0, sizeof g_acc); g_perBatch = 4; g_delay = 5; g_clientMb = 300;
    g_lqOn = false; g_timer = false; g_toasts = 0; g_launchedN = 0; g_running = 0; g_modelRam = false; g_availMb = 4000; g_failIdx = -1; g_lastToast[0] = 0;
    g_lqLimit = false; g_lqBlocked = false; g_lqN = g_lqPos = 0; g_rsN = 0; g_rsLimit = false; g_now = 100000; g_minGfx = false; g_gfxCalls = 0; g_gfxFail = false; g_trkCalls = 0; g_hlN = 0; g_hcSub = 0; g_launchMode = 0; g_maxOpen = 0; g_lqHold = false; g_lqHaveLast = false; g_sess = 0; g_rsN = 0; g_requeueFront = false; g_saves = 0; memset(g_dupAt, 0, sizeof g_dupAt); g_dupReads = g_pendCalls = 0; g_noDup = true; g_nameMode = 0; memset(g_lqTag, 0, sizeof g_lqTag);
    for (int i = 0; i < 40; ++i) { wchar_t f[16]; swprintf(f, 16, L"a%02d.bat", i); CopyStr(g_acc[g_accN].login, L"u", LA_LOGIN_LEN); CopyStr(g_acc[g_accN].file, f, LA_FILE_LEN); ++g_accN; }
}
// прогон: каждую секунду таймер вызывает LaunchStep; окно закрывается через hold с после запуска; возвращает макс. число открытых
static int run(int holdS, int maxSec, int* closedAt) {
    int maxRun = 0; int lastSeen = 0;
    for (int sec = 0; sec < maxSec; ++sec) {
        for (int i = 0; i < g_launchedN; ++i) if (closedAt[i] == 0 && i < lastSeen && 0) {}
        // закрываем окна, у которых вышло время
        for (int i = 0; i < g_launchedN; ++i) if (closedAt[i] > 0 && closedAt[i] == sec && g_acc[0].single != 99) { --g_running; closedAt[i] = -1; }
        int before = g_launchedN;
        if (g_timer) LaunchStep();
        for (int i = before; i < g_launchedN; ++i) closedAt[i] = sec + holdS;
        lastSeen = g_launchedN;
        if (g_running > maxRun) maxRun = g_running;
        g_now += 1000;
        if (!g_lqOn && g_running == 0) break;
    }
    return maxRun;
}

// ---- определение и переключение графики: настоящий код из main.cpp на поддельной файловой системе ----
#include "ini_extract.inc"
namespace gfx {
typedef void* HANDLE; typedef void* HMODULE; typedef unsigned long DWORD;
#define MAX_PATH 260
#define FALSE 0
#define INVALID_HANDLE_VALUE ((HANDLE)-1)
#define INVALID_FILE_ATTRIBUTES 0xFFFFFFFFul
#define FILE_ATTRIBUTE_DIRECTORY 0x10
#define FILE_ATTRIBUTE_READONLY 1
#define FILE_ATTRIBUTE_NORMAL 0x80
#define GENERIC_READ 1
#define GENERIC_WRITE 2
#define FILE_SHARE_READ 1
#define FILE_SHARE_WRITE 2
#define FILE_SHARE_DELETE 4
#define CREATE_NEW 1
#define CREATE_ALWAYS 2
#define OPEN_EXISTING 3
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_PATH_NOT_FOUND 3
#define ERROR_ACCESS_DENIED 5
#define ERROR_FILE_EXISTS 80
#define NIM_MODIFY 1
#define MOVEFILE_REPLACE_EXISTING 1
#define F_CUR L"cur"
#define F_MIN L"min"
#define F_USUAL L"usual"
#define TPL(card, v, o, c, snd) "[Info]\r\ncard = " card "\r\n\r\n[Video]\r\nSight = " v "\r\nSoundQuality = " snd "\r\n\r\n" \
    "[Optimize]\r\nH = " o "\r\n\r\n[Comeback]\r\nC = " c "\r\nUIScale = " snd "\r\n\r\n[Audio]\r\nSoundVol = " snd "\r\n\r\n[UI]\r\nTheme = " snd "\r\n"
static const char INI_MIN[] = TPL("A", "0", "1", "1", "0"); static const char INI_USUAL[] = TPL("A", "4", "0", "1", "0");
struct F { bool have, locked; char d[9000]; int n; } fs[6];       // 0 cur, 1 min, 2 usual, 3-5 временные
static DWORD attr[6]; static bool moveFail, writeFail;
static int pos[6], openN, notes; static DWORD err; static bool readFail;
static wchar_t g_dir[MAX_PATH];
static int id(const wchar_t* p) { int i = p[0] == L'c' ? 0 : p[0] == L'm' ? 1 : 2; return wcsstr(p, L".tmp") ? i + 3 : i; }
static bool MakePath(wchar_t* o, const wchar_t*, const wchar_t* n) { CopyStr(o, n, MAX_PATH); return true; }
static HANDLE CreateFileW(const wchar_t* p, int, int, void*, int mode, int, void*) {
    int i = id(p);
    if (mode == CREATE_NEW) { if (fs[i].have) { err = ERROR_FILE_EXISTS; return INVALID_HANDLE_VALUE; } fs[i].have = true; fs[i].n = 0; }
    else if (mode == CREATE_ALWAYS) { fs[i].have = true; fs[i].n = 0; }
    else if (!fs[i].have || fs[i].locked) { err = fs[i].have ? 32 : ERROR_FILE_NOT_FOUND; return INVALID_HANDLE_VALUE; }
    pos[i] = 0; ++openN; return (HANDLE)(long long)(i + 1);
}
static int hi(HANDLE h) { return (int)(long long)h - 1; }
static int ReadFile(HANDLE h, void* b, DWORD cap, DWORD* got, void*) { int i = hi(h); if (readFail) return 0; int n = fs[i].n - pos[i]; if (n > (int)cap) n = (int)cap; if (n > 700) n = 700; memcpy(b, fs[i].d + pos[i], n); pos[i] += n; *got = n; return 1; }
static int WriteFile(HANDLE h, const void* b, DWORD len, DWORD* w, void*) { int i = hi(h); if (writeFail) return 0; memcpy(fs[i].d, b, len); fs[i].n = len; *w = len; return 1; }
static void CloseHandle(HANDLE) { --openN; }
static void DeleteFileW(const wchar_t* p) { fs[id(p)].have = false; }
static DWORD GetLastError() { return err; }
static DWORD GetFileAttributesW(const wchar_t* p) { int i = id(p); if (fs[i].have) return FILE_ATTRIBUTE_NORMAL | attr[i]; err = ERROR_FILE_NOT_FOUND; return INVALID_FILE_ATTRIBUTES; }
static void SetFileAttributesW(const wchar_t* p, DWORD a) { attr[id(p)] = a & FILE_ATTRIBUTE_READONLY; }
static int MoveFileExW(const wchar_t* a, const wchar_t* b, int) { int x = id(a), y = id(b); if (moveFail || attr[y] || !fs[x].have) return 0; fs[y] = fs[x]; fs[x].have = false; return 1; }
static struct { wchar_t szTip[128]; } g_nid;
typedef int (*ShellNotifyIconWFn)(DWORD, void*);
static int fakeNotify(DWORD, void*) { ++notes; return 1; }
static HMODULE LoadLibraryW(const wchar_t*) { return (HMODULE)1; }
static void FreeLibrary(HMODULE) {}
static void* Proc(HMODULE, const char*) { return (void*)&fakeNotify; }
#include "gfx_extract.inc"
static void put(int i, const char* s) { fs[i].have = true; fs[i].n = (int)strlen(s); memcpy(fs[i].d, s, fs[i].n); }
static bool is(int i, const char* s) { return fs[i].have && fs[i].n == (int)strlen(s) && !memcmp(fs[i].d, s, fs[i].n); }
static void test() {
    // шаблонов нет: создаются из встроенных
    put(0, INI_MIN); CHECK(ReadGfx() == 1 && is(1, INI_MIN) && is(2, INI_USUAL));
    put(0, INI_USUAL); CHECK(ReadGfx() == 2);
    // видеокарта, звук и интерфейс не учитываются
    put(0, TPL("B", "0", "1", "1", "2")); CHECK(ReadGfx() == 1);
    put(0, TPL("B", "4", "0", "1", "2")); CHECK(ReadGfx() == 2);
    // отличие в любом из трёх разделов графики
    put(0, TPL("A", "1", "1", "1", "0")); CHECK(ReadGfx() == 3);
    put(0, TPL("A", "0", "0", "1", "0")); CHECK(ReadGfx() == 3);
    put(0, TPL("A", "0", "1", "0", "0")); CHECK(ReadGfx() == 3);
    // изменённый пользователем шаблон не перезаписывается и считается эталоном
    put(1, TPL("Z", "7", "1", "1", "0")); put(0, TPL("A", "7", "1", "1", "1")); CHECK(ReadGfx() == 1 && is(1, TPL("Z", "7", "1", "1", "0")));
    // сбои чтения: последнее достоверное состояние
    put(1, INI_MIN); put(0, INI_USUAL); SyncTip(); CHECK(g_gfxShown == 2 && notes == 1 && wcsstr(g_nid.szTip, L"обычная"));
    SyncTip(); CHECK(notes == 1);
    fs[0].locked = true; CHECK(ReadGfx() == -1 && DetectGfx() == 2); fs[0].locked = false;
    readFail = true; CHECK(ReadGfx() == -1 && DetectGfx() == 2); readFail = false;
    fs[1].locked = true; CHECK(ReadGfx() == 2);
    put(0, TPL("A", "1", "1", "1", "0")); CHECK(ReadGfx() == -1); fs[1].locked = false; CHECK(ReadGfx() == 3);
    fs[2].locked = true; CHECK(ReadGfx() == -1); put(0, INI_MIN); CHECK(ReadGfx() == 1); fs[2].locked = false;
    // слишком большой файл не читается целиком
    put(0, INI_MIN); memset(fs[0].d + fs[0].n, '\n', INI_CAP - fs[0].n); fs[0].n = INI_CAP; CHECK(ReadGfx() == -1);
    fs[0].n = INI_CAP - 1; CHECK(ReadGfx() == 1);
    fs[0].have = false; CHECK(ReadGfx() == 0 && DetectGfx() == 0); SyncTip(); CHECK(wcsstr(g_nid.szTip, L"не читается"));
    // переключение: меняется только графика
    put(0, TPL("MINE", "0", "1", "1", "2")); CHECK(ApplyGfx(false) && is(0, TPL("MINE", "4", "0", "1", "2")) && ReadGfx() == 2);
    attr[0] = FILE_ATTRIBUTE_READONLY; CHECK(ApplyGfx(true) && is(0, TPL("MINE", "0", "1", "1", "2")) && attr[0] == FILE_ATTRIBUTE_READONLY); attr[0] = 0;
    moveFail = true; CHECK(!ApplyGfx(false) && is(0, TPL("MINE", "0", "1", "1", "2")) && !fs[3].have); moveFail = false;
    writeFail = true; CHECK(!ApplyGfx(false) && is(0, TPL("MINE", "0", "1", "1", "2")) && !fs[3].have); writeFail = false;
    fs[0].locked = true; CHECK(!ApplyGfx(false)); fs[0].locked = false;
    fs[2].locked = true; CHECK(!ApplyGfx(false) && is(0, TPL("MINE", "0", "1", "1", "2"))); fs[2].locked = false;
    put(2, "[Audio]\r\nSoundVol = 5\r\n"); CHECK(!ApplyGfx(false) && is(0, TPL("MINE", "0", "1", "1", "2")));   // в шаблоне нет графики
    put(2, ""); CHECK(!ApplyGfx(false)); put(2, INI_USUAL);
    fs[0].have = false; CHECK(ApplyGfx(false) && is(0, INI_USUAL));                                           // файла игры нет: весь шаблон
    // состояние шаблона, сброс, «взять из игры»
    put(1, TPL("B", "0", "1", "1", "2")); CHECK(TemplateState(g_dir, true) == 1);               // только звук и карта: стандартный
    put(1, TPL("A", "3", "1", "1", "0")); CHECK(TemplateState(g_dir, true) == 0);
    put(1, INI_MIN); IniSet(fs[1].d, &fs[1].n, 9000, "Video", "Extra", "1", 1); CHECK(TemplateState(g_dir, true) == 0);   // лишний ключ — изменён
    put(1, "[Video]\r\nSight = 0\r\n"); CHECK(TemplateState(g_dir, true) == 0);                        // ключей не хватает — изменён
    put(1, ""); fs[0].have = false; CHECK(!ApplyGfx(true) && !fs[0].have); put(0, INI_MIN);       // пустой шаблон не становится файлом игры
    readFail = true; CHECK(TemplateState(g_dir, true) == -1); readFail = false;
    attr[1] = FILE_ATTRIBUTE_READONLY; CHECK(ResetTemplate(g_dir, true) && is(1, INI_MIN) && attr[1] == FILE_ATTRIBUTE_READONLY); attr[1] = 0;
    CHECK(ResetTemplate(g_dir, false) && is(2, INI_USUAL));
    put(0, TPL("MINE", "9", "1", "0", "2")); CHECK(TemplateFromGame(g_dir, true) && is(1, TPL("MINE", "9", "1", "0", "2")) && is(2, INI_USUAL) && ReadGfx() == 1);
    CHECK(TemplateFromGame(g_dir, false) && is(2, TPL("MINE", "9", "1", "0", "2")));
    put(1, INI_MIN); fs[0].have = false; CHECK(!TemplateFromGame(g_dir, true) && is(1, INI_MIN));
    put(0, ""); CHECK(!TemplateFromGame(g_dir, true) && is(1, INI_MIN));
    CHECK(openN == 0);
}
}

// ---- разбор ini и таблица параметров редактора (настоящие шаблоны из main.cpp) ----
namespace ed {
#include "tpl_extract.inc"
static char b[INI_CAP]; static int n;
static void set(const char* s) { n = (int)strlen(s); memcpy(b, s, n); }
static bool is(const char* s) { return n == (int)strlen(s) && !memcmp(b, s, n); }
static bool eqv(const char* a, const char* c) { return IniValEq(a, (int)strlen(a), c, (int)strlen(c)); }
static bool same(const char* g, const char* t) { return IniSameGfx(g, (int)strlen(g), t, (int)strlen(t)); }
static void test() {
    int at, len;
    // разбор
    set("\xEF\xBB\xBF[Video]\r\n ; Sight = 9\r\n  Sight=3  \r\n\r\n[Audio]\nSight = 1");
    CHECK(IniFind(b, n, "video", "SIGHT", &at, &len) && len == 1 && b[at] == '3');
    CHECK(IniFind(b, n, "Audio", "Sight", &at, &len) && b[at] == '1');
    CHECK(!IniFind(b, n, "Video", "Sigh", &at, &len) && !IniFind(b, n, "Video", "Sights", &at, &len) && !IniFind(b, n, "UI", "Sight", &at, &len));
    set("[Video]\r\nEmpty =\r\n"); CHECK(IniFind(b, n, "Video", "Empty", &at, &len) && len == 0);
    // запись
    set("[Video]\r\nA = 1\r\nB = 2\r\n\r\n[UI]\r\nT = 0\r\n");
    CHECK(IniSet(b, &n, INI_CAP, "Video", "A", "100", 3) && is("[Video]\r\nA = 100\r\nB = 2\r\n\r\n[UI]\r\nT = 0\r\n"));
    CHECK(IniSet(b, &n, INI_CAP, "Video", "A", "7", 1) && is("[Video]\r\nA = 7\r\nB = 2\r\n\r\n[UI]\r\nT = 0\r\n"));
    CHECK(IniSet(b, &n, INI_CAP, "Video", "C", "3", 1) && is("[Video]\r\nA = 7\r\nB = 2\r\nC = 3\r\n\r\n[UI]\r\nT = 0\r\n"));
    CHECK(IniSet(b, &n, INI_CAP, "New", "K", "5", 1) && is("[Video]\r\nA = 7\r\nB = 2\r\nC = 3\r\n\r\n[UI]\r\nT = 0\r\n[New]\r\nK = 5\r\n"));
    set("[Video]"); CHECK(IniSet(b, &n, INI_CAP, "Video", "A", "1", 1) && is("[Video]\r\nA = 1\r\n"));
    set("[UI]\nT = 0"); CHECK(IniSet(b, &n, INI_CAP, "Video", "A", "1", 1) && is("[UI]\nT = 0\r\n[Video]\r\nA = 1\r\n"));
    set(""); CHECK(IniSet(b, &n, INI_CAP, "Video", "A", "1", 1) && is("[Video]\r\nA = 1\r\n"));
    set("[Video]\r\nA = 1\r\n"); CHECK(!IniSet(b, &n, n + 1, "Video", "A", "12", 2) && is("[Video]\r\nA = 1\r\n"));
    CHECK(IniSet(b, &n, n + 2, "Video", "A", "12", 2) && is("[Video]\r\nA = 12\r\n"));
    CHECK(!IniSet(b, &n, n + 3, "Video", "Zz", "1", 1) && is("[Video]\r\nA = 12\r\n"));
    // что переключается
    auto sw = [](const char* s, const char* k) { return IniSwitched(s, (int)strlen(s), k, (int)strlen(k)); };
    CHECK(sw("Video", "Sight") && sw("Optimize", "x") && sw("Comeback", "HideCats") && !sw("Video", "SoundQuality") && !sw("Comeback", "UIScale"));
    CHECK(!sw("Info", "card") && !sw("Audio", "SoundVol") && !sw("UI", "Theme") && !sw("VoiceChat", "BroadcastMode"));
    // сравнение значений
    CHECK(eqv("75.000000", "75") && eqv("1.50", "1.5") && eqv("-2.0", "-2") && eqv("abc", "ABC") && eqv("", ""));
    CHECK(!eqv("10", "1") && !eqv("1.5", "1") && !eqv("0", "") && !eqv("100", "1") && !eqv("1.2.0", "1.2") && !eqv(".0", ""));
    CHECK(same("[Video]\nB=2\nA=1.000\n", "[Video]\nA = 1\nB = 2\n"));                           // порядок и формат не важны
    CHECK(same("[Video]\nA=1\nB=2\n[Optimize]\nC=1\n", "[Video]\nA=1\n"));                        // лишнее в игре не мешает
    CHECK(!same("[Video]\nA=1\n", "[Video]\nA=1\nB=2\n") && !same("[Optimize]\nA=1\n", "[Video]\nA=1\n"));
    CHECK(!same("[Video]\nA=1\n", "[Audio]\nA=1\n") && !same("[Video]\nA=1\n", ""));
    CHECK(!eqv("1", "10") && same("[Video]\nA=1\n", "[Video]\n; B=2\nA=1\n"));          // комментарий — не настройка
    // перенос
    set(INI_MIN);
    char t[INI_CAP]; int tn = (int)sizeof(INI_USUAL) - 1; memcpy(t, INI_USUAL, tn);
    CHECK(!same(INI_MIN, INI_USUAL) && !same(INI_USUAL, INI_MIN));
    CHECK(IniMergeGfx(b, &n, INI_CAP, t, tn) && IniSameGfx(b, n, t, tn));
    CHECK(IniFind(b, n, "Audio", "SoundVol", &at, &len) && len == 1 && b[at] == '0');          // звук остался от минимальной
    CHECK(IniFind(b, n, "Video", "SoundQuality", &at, &len) && b[at] == '2');
    CHECK(IniFind(b, n, "Video", "RenderWid", &at, &len) && len == 4 && !memcmp(b + at, "1600", 4));
    set(INI_MIN); CHECK(IniMergeGfx(b, &n, INI_CAP, INI_MIN, (int)sizeof(INI_MIN) - 1) && is(INI_MIN));   // нечего менять — байт в байт
    set("[Video]\r\nSight = 0\r\n"); CHECK(IniMergeGfx(b, &n, INI_CAP, t, tn) && IniSameGfx(b, n, t, tn));   // дописывает недостающее
    set("[Video]\r\nSight = 0\r\n"); CHECK(!IniMergeGfx(b, &n, 200, t, tn) && n < 200);
    set(INI_MIN); CHECK(!IniMergeGfx(b, &n, INI_CAP, "[UI]\nTheme=1\n", 13));
    // таблица: ровно все настройки обоих шаблонов, кроме видеокарты
    CHECK(GP_COUNT == 76);
    for (int k = 0; k < 2; ++k) {
        const char* src = k ? INI_USUAL : INI_MIN; const int sn = IniLen(src);
        IniLine l; l.sec = 0; l.secN = 0; int keys = 0;
        for (int p = 0; IniNext(src, sn, p, &l); p = l.next) {
            if (!l.keyN || IniEqA(src + l.sec, l.secN, "Info")) continue;
            ++keys;
            int hits = 0; char sec[32], key[64]; IniNames(src, l, sec, key);
            for (int i = 0; i < GP_COUNT; ++i) {
                const GParam& g = GPARAMS[i];
                if (!strcmp(g.sec, sec) && !strcmp(g.key, key)) ++hits;
                if (g.kind == K_RES && !strcmp(sec, "Video") && !strcmp(key, "RenderHei")) ++hits;
            }
            CHECK(hits == 1);
        }
        CHECK(keys == GP_COUNT + 1);                                          // размер — два ключа в одной строке
        for (int i = 0; i < GP_COUNT; ++i) {
            const GParam& g = GPARAMS[i];
            int at2, len2, v;
            CHECK(IniFind(src, sn, g.sec, g.key, &at2, &len2));
            if (g.kind == K_RO) continue;
            CHECK(GpGet(g, g.key, src, sn, &v));
            if (g.kind == K_SW) CHECK(v == 0 || v == 1);
            if (g.kind == K_SL || g.kind == K_SLI) CHECK(v >= g.mn && v <= g.mx && (v - g.mn) % g.step == 0 && (g.mx - g.mn) % g.step == 0);
            if (g.kind == K_CH) { wchar_t o[64]; CHECK(GpOpt(g.opts, v, o, 64) && GpOpt(g.opts, g.mx, o, 64) && !GpOpt(g.opts, g.mx + 1, o, 64)); }
            // запись того же значения не меняет смысл
            char c[INI_CAP]; int cn = sn; memcpy(c, src, sn);
            CHECK(GpPut(g, g.key, c, &cn, INI_CAP, v));
            int a3, l3; CHECK(IniFind(c, cn, g.sec, g.key, &a3, &l3) && IniValEq(c + a3, l3, src + at2, len2));
        }
    }
    int rows[GP_COUNT], sum = 0;
    for (int pg = 0; pg < GP_PAGES; ++pg) sum += GpPage(pg, rows);
    CHECK(sum == GP_COUNT && GpPage(GP_VIDEO, rows) == 20 && GpPage(GP_OPT, rows) == 22 && GpPage(GP_FUNC, rows) == 22);
    for (int i = 0; i < GP_COUNT; ++i)                                        // шаблон правит только то, что переключается
        CHECK(IniSwitched(GPARAMS[i].sec, IniLen(GPARAMS[i].sec), GPARAMS[i].key, IniLen(GPARAMS[i].key)) == (GPARAMS[i].page <= GP_FUNC));
    // числа
    int v;
    CHECK(GpParse("12", 2, F_INT, &v) && v == 12 && GpParse("-1", 2, F_INT, &v) && v == -1 && GpParse("75.000000", 9, F_FLT, &v) && v == 75);
    CHECK(GpParse("1.250000", 8, F_PCT, &v) && v == 125 && GpParse("1", 1, F_PCT, &v) && v == 100 && GpParse("0.5", 3, F_PCT, &v) && v == 50);
    CHECK(!GpParse("", 0, F_INT, &v) && !GpParse("-", 1, F_INT, &v) && !GpParse("a", 1, F_INT, &v) && !GpParse("1a", 2, F_INT, &v) && !GpParse("1.x", 3, F_INT, &v));
    CHECK(GpParse("2147483647", 10, F_INT, &v) && v == 2147483647 && !GpParse("2147483648", 10, F_INT, &v) && !GpParse("99999999999999999999", 20, F_INT, &v) && !GpParse("30000000", 8, F_PCT, &v));
    char o[24];
    auto fm = [&](int f, int x, const char* e) { int l = GpFormat(o, f, x); return l == (int)strlen(e) && !memcmp(o, e, l); };
    CHECK(fm(F_INT, 0, "0") && fm(F_INT, -12, "-12") && fm(F_INT, 2147483647, "2147483647") && fm(F_FLT, 75, "75.000000"));
    CHECK(fm(F_PCT, 100, "1.000000") && fm(F_PCT, 125, "1.250000") && fm(F_PCT, 0, "0.000000") && fm(F_PCT, 5, "0.050000") && fm(F_PCT, -3, "0.000000"));
    // ползунки
    GParam s = GPARAMS[0]; s.kind = K_SL; s.mn = 0; s.mx = 100; s.step = 5;
    CHECK(GpSlide(s, -10, 200) == 0 && GpSlide(s, 0, 200) == 0 && GpSlide(s, 200, 200) == 100 && GpSlide(s, 999, 200) == 100 && GpSlide(s, 100, 200) == 50 && GpSlide(s, 4, 200) == 0 && GpSlide(s, 6, 200) == 5);
    CHECK(GpKnob(s, 0, 200) == 0 && GpKnob(s, 50, 200) == 100 && GpKnob(s, 100, 200) == 200 && GpKnob(s, -5, 200) == 0 && GpKnob(s, 500, 200) == 200);
    s.kind = K_SLI; s.mx = 2; s.step = 1;
    CHECK(GpSlide(s, 0, 100) == 2 && GpSlide(s, 100, 100) == 0 && GpSlide(s, 50, 100) == 1 && GpKnob(s, 0, 100) == 100 && GpKnob(s, 2, 100) == 0);
    s.kind = K_SL; s.mn = 3; s.mx = 3; s.step = 0; CHECK(GpSlide(s, 5, 0) == 3 && GpKnob(s, 3, 100) == 0);
    wchar_t w[64];
    CHECK(GpOpt(L"a|bb|c", 1, w, 64) && !wcscmp(w, L"bb") && GpOpt(L"a|bb|c", 2, w, 64) && !wcscmp(w, L"c") && !GpOpt(L"a|bb|c", 3, w, 64) && !GpOpt(L"a", -1, w, 64) && !GpOpt(L"", 0, w, 64));
    CHECK(GpOpt(L"abcdef", 0, w, 4) && !wcscmp(w, L"abc"));
    CHECK(GpResIndex(1024, 768) == 1 && GpResIndex(1600, 900) == 8 && GpResIndex(1024, 769) == -1 && GpResIndex(1, 1) == -1);
}
}

// ---- защита от повторного запуска: настоящий код DUP + SEEN из main.cpp на поддельных батниках и процессах ----
namespace dupt {
typedef void* HANDLE;
#define CP_ACP 0
#define CP_OEMCP 1
#define STILL_ACTIVE 259
#define PROCESS_QUERY_LIMITED_INFORMATION 0x1000
#define TIMER_TRK 7
static const unsigned LA_BUF = 8192;
static char g_sbuf[8192];
static wchar_t g_dir[MAX_PATH];
static const char* bats[8];                       // содержимое батника записи i ("aNN.bat"); NULL — файла нет
struct Pr { const wchar_t* login; DWORD exit; bool noOpen; };
static Pr pr[8]; static int prN; static int openH, cur, logins;
static DWORD now = 1000;
static DWORD GetTickCount() { return now; }
static bool EqNoCase(const wchar_t* a, const wchar_t* b) { return CmpNoCase(a, b) == 0; }
static bool MakePath(wchar_t* o, const wchar_t*, const wchar_t* n) { CopyStr(o, n, MAX_PATH); return true; }
static HANDLE CreateFileW(const wchar_t* p, int, int, void*, int, int, void*) {
    const int i = (p[1] - L'0') * 10 + (p[2] - L'0');
    if (i < 0 || i >= 8 || !bats[i]) return INVALID_HANDLE_VALUE;
    cur = i; ++openH; return (HANDLE)1;
}
static int ReadFile(HANDLE, void* b, unsigned cap, DWORD* got, void*) { unsigned n = (unsigned)strlen(bats[cur]); if (n > cap) n = cap; memcpy(b, bats[cur], n); *got = n; return 1; }
static void CloseHandle(HANDLE) { --openH; }
static int MultiByteToWideChar(int cp, int, const char* s, int, wchar_t* out, int cap) {
    int i = 0;
    for (; s[i] && i < cap - 1; ++i) out[i] = cp == CP_OEMCP ? Cp866ToW((unsigned char)s[i]) : Cp1251ToW((unsigned char)s[i]);
    out[i] = 0; return i + 1;
}
static int FindTargets(DWORD* o) { for (int i = 0; i < prN; ++i) o[i] = (DWORD)i + 1; return prN; }
static HANDLE OpenProcess(int, int, DWORD pid) { if (pr[pid - 1].noOpen) return NULL; ++openH; return (HANDLE)(long long)pid; }
static int GetExitCodeProcess(HANDLE h, DWORD* c) { *c = pr[(int)(long long)h - 1].exit; return 1; }
static void TrkLogin(DWORD pid, wchar_t* out) { ++logins; CopyStr(out, pr[pid - 1].login, LA_LOGIN_LEN); }
struct Trk { wchar_t file[LA_FILE_LEN]; wchar_t login[LA_LOGIN_LEN]; DWORD t; unsigned char st; };
static Trk g_trk[MAX_ACC]; static int g_trkN; static DWORD g_refT; static bool g_refOk, g_refFresh;
#include "seen_extract.inc"
#include "dup_extract.inc"
#define BAT(u) "@echo off\nstart ElementClient.exe startbypatcher user:" u " pwd:p role:Nick\n"
static void rs() {
    g_accN = 0; memset(g_acc, 0, sizeof g_acc); memset(bats, 0, sizeof bats); memset(pr, 0, sizeof pr); prN = 0; g_trkN = 0; g_noDup = true; PendClear(); now = 1000; logins = 0;
    for (int i = 0; i < 4; ++i) { wchar_t f[16]; swprintf(f, 16, L"a%02d.bat", i); CopyStr(g_acc[i].login, L"old", LA_LOGIN_LEN); CopyStr(g_acc[i].file, f, LA_FILE_LEN); CopyStr(g_acc[i].nick, L"Nick", LA_NICK_LEN); ++g_accN; }
    bats[0] = BAT("anna"); bats[1] = BAT("boris"); bats[2] = BAT("Anna"); bats[3] = "start ElementClient.exe startbypatcher user: pwd:p\n";
}
static void proc(const wchar_t* login, DWORD exit = STILL_ACTIVE, bool noOpen = false) { pr[prN].login = login; pr[prN].exit = exit; pr[prN].noOpen = noOpen; ++prN; }
static void test() {
    wchar_t seen[LA_LOGIN_LEN];
    rs(); CHECK(!DupCheck(0, seen) && !seen[0]);                                         // никого нет
    proc(L"ANNA"); CHECK(DupCheck(0, seen) && EqNoCase(seen, L"anna"));                  // регистр не важен
    CHECK(!DupCheck(1, seen) && !seen[0]);                                               // другой логин при том же нике — не дубль
    CHECK(DupCheck(2, seen));                                                            // вторая запись того же аккаунта
    CHECK(g_sbuf[0] == 0 && g_sbuf[60] == 0);                                            // батник с паролем стёрт из памяти
    rs(); proc(L"old"); CHECK(!DupCheck(0, seen));                                       // сверяется батник, а не сохранённый логин
    rs(); proc(L"anna", 0); CHECK(!DupCheck(0, seen));                                   // завершённый процесс не в счёт
    rs(); proc(L"anna", STILL_ACTIVE, true); CHECK(!DupCheck(0, seen));                  // не открылся — не блокируем
    rs(); proc(L""); CHECK(!DupCheck(0, seen));                                          // логин процесса не читается — не блокируем
    rs(); proc(L""); proc(L"zz"); proc(L"anna"); CHECK(DupCheck(0, seen));
    rs(); proc(L""); CHECK(!DupCheck(3, seen) && logins == 0);                           // пустой user: в батнике — не проверяется
    rs(); proc(L"anna"); bats[0] = NULL; CHECK(!DupCheck(0, seen)); CHECK(!DupCheck(-1, seen) && !DupCheck(99, seen));
    rs(); proc(L"anna"); g_noDup = false; CHECK(!DupCheck(0, seen) && logins == 0); DupLaunched(0); g_noDup = true; prN = 0; CHECK(!DupCheck(0, seen));
    // русский логин: батник cp866 читается cmd по OEM
    rs(); bats[0] = BAT("\xA0\xAD\xAD\xA0"); proc(L"анна"); CHECK(DupCheck(0, seen));
    rs(); bats[0] = BAT("\xE0\xED\xED\xE0"); proc(L"анна"); CHECK(DupCheck(0, seen));   // и cp1251 как есть
    // только что запущен: процесса ещё нет
    rs(); DupLaunched(0); CHECK(DupCheck(0, seen) && !seen[0]); CHECK(DupCheck(2, seen) && !DupCheck(1, seen));
    now += DUP_PEND_MS - 1; CHECK(DupCheck(0, seen)); now += 1; CHECK(!DupCheck(0, seen));
    rs(); DupLaunched(0); proc(L"anna"); CHECK(DupCheck(0, seen)); prN = 0; CHECK(!DupCheck(0, seen));   // процесс был виден и пропал: можно сразу
    CHECK(openH == 0);
    // пропуск берёт окно под слежение
    rs(); proc(L"Anna"); CHECK(DupSkip(0) && g_trkN == 1 && g_trk[0].st == 2 && EqNoCase(g_trk[0].login, L"anna") && CmpNoCase(g_trk[0].file, L"a00.bat") == 0 && g_refOk && g_refFresh);
    CHECK(DupSkip(0) && g_trkN == 1); CHECK(DupSkip(2) && g_trkN == 1);                  // тот же логин дважды не берётся
    CHECK(!DupSkip(1) && g_trkN == 1);
    rs(); DupLaunched(0); CHECK(DupSkip(0) && g_trkN == 0);                              // окна ещё нет — следить не за чем
    rs(); TrkSeen(0, L"first"); TrkSeen(0, L"anna"); CHECK(g_trkN == 1);                    // запись уже под слежением
    rs(); g_trkN = MAX_ACC; TrkSeen(0, L"anna"); CHECK(g_trkN == MAX_ACC); g_trkN = 0; TrkSeen(-1, L"a"); TrkSeen(99, L"a"); CHECK(g_trkN == 0);
}
}

// чистая логика защиты: «только что запущенные», одинаковые ники, тексты всплывашек
static void test_dup_logic() {
    auto set = [](int i, const wchar_t* login, const wchar_t* nick) { CopyStr(g_acc[i].login, login, LA_LOGIN_LEN); CopyStr(g_acc[i].nick, nick, LA_NICK_LEN); };
    g_accN = 4; memset(g_acc, 0, sizeof g_acc); g_nameMode = 0; PendClear();
    PendAdd(L"anna", 1000); CHECK(PendHas(L"ANNA", 1000) && !PendHas(L"bob", 1000));
    CHECK(PendHas(L"anna", 1000 + DUP_PEND_MS - 1) && !PendHas(L"anna", 1000 + DUP_PEND_MS));
    PendAdd(L"Anna", 50000); CHECK(PendHas(L"anna", 50000 + DUP_PEND_MS - 1)); PendDrop(L"ANNA"); CHECK(!PendHas(L"anna", 50000));
    PendDrop(L"nobody"); PendAdd(L"", 5); CHECK(!PendHas(L"", 5) && !g_pend[0].on);
    PendAdd(L"a", 0xFFFFFF00u); CHECK(PendHas(L"a", 100)); PendClear(); CHECK(!PendHas(L"a", 100));
    for (int i = 0; i < MAX_ACC + 3; ++i) { wchar_t l[16]; swprintf(l, 16, L"p%d", i); PendAdd(l, 1000); CHECK(PendHas(l, 1000)); }
    PendClear(); PendAdd(L"x", 1000); PendAdd(L"y", 1000); PendDrop(L"x"); PendAdd(L"z", 1000); CHECK(PendHas(L"y", 1000) && PendHas(L"z", 1000));
    PendClear(); PendAdd(L"q", 1000); PendAdd(L"w", 1000); PendAdd(L"q", 2000); PendDrop(L"q"); CHECK(!PendHas(L"q", 2000));   // одна запись на логин
    set(0, L"a1", L"Вася"); set(1, L"a2", L"Вася"); set(2, L"a3", L"Петя"); set(3, L"a1", L"Петя");
    CHECK(NickShared(0) && NickShared(1) && NickShared(2) && !NickShared(-1) && !NickShared(99));
    set(3, L"a1", L"Вася"); CHECK(!NickShared(2));
    set(1, L"a2", L"Коля"); CHECK(!NickShared(0));                       // тот же ник у записи того же аккаунта — не другой аккаунт
    set(1, L"a2", L"Вася");
    wchar_t t[300]; int ix[3] = { 0, 1, 2 };
    DupText(t, 300, ix, 1); CHECK(wcscmp(t, L"Уже запущен, пропущен: Вася (a1)") == 0);
    DupText(t, 300, ix, 3); CHECK(wcscmp(t, L"Уже запущены, пропущены: Вася (a1), Вася (a2), Петя") == 0);
    g_nameMode = 1; DupText(t, 300, ix, 2); CHECK(wcscmp(t, L"Уже запущены, пропущены: a1, a2") == 0); g_nameMode = 0;
    ToastNames(t, 300, ix, 1, 56, 2); CHECK(wcscmp(t, L"Вася") == 0);       // обычные всплывашки без изменений
    set(0, L"a1", L""); CHECK(!NickShared(0)); DupText(t, 300, ix, 1); CHECK(wcscmp(t, L"Уже запущен, пропущен: a1") == 0);
    DupText(t, 20, ix, 3); CHECK(lstrlenW(t) < 20);
    PendClear();
}

// ---- окна, пропавшие без F12: настоящий TrkReturn/TrkTick из main.cpp ----
struct Trk { wchar_t file[LA_FILE_LEN]; wchar_t login[LA_LOGIN_LEN]; DWORD t; unsigned char st; };
static Trk g_trk[MAX_ACC]; static int g_trkN;
struct RunC { DWORD pid; wchar_t login[LA_LOGIN_LEN]; };
static RunC g_rc[MAX_CLIENTS]; static int g_rcN;
static DWORD g_refT; static bool g_refOk, g_refFresh, g_marksOn = true, g_snapOk = true;
static int g_gone[2], g_plates, g_kills;
#define TIMER_TRK 7
#define HE_END_T 0
static bool TrkRefreshRunning() { return g_snapOk; }
static bool TrkRunning(const wchar_t* l) { for (int i = 0; i < g_rcN; ++i) if (CmpNoCase(g_rc[i].login, l) == 0) return true; return false; }
static void TrkRemove(int t) { for (int j = t; j < g_trkN - 1; ++j) g_trk[j] = g_trk[j + 1]; --g_trkN; }
static void HistGone(int sub, const wchar_t*, const wchar_t*) { ++g_gone[sub]; }
static void LogMsg(const char*) {}
static void SessPlateRefresh() { ++g_plates; }
#include "gone_extract.inc"
static void gone_reset() {
    reset(); PendClear(); DoneClear(); g_trkN = g_rcN = 0; g_marksOn = true; g_snapOk = true; g_gone[0] = g_gone[1] = g_plates = 0;
    for (int i = 0; i < 40; ++i) { wchar_t l[16]; swprintf(l, 16, L"u%02d", i); CopyStr(g_acc[i].login, l, LA_LOGIN_LEN); }
    g_availMb = 9000; g_delay = 1; g_sess = 1;
}
static void track(int i, int st) { CopyStr(g_trk[g_trkN].file, g_acc[i].file, LA_FILE_LEN); CopyStr(g_trk[g_trkN].login, g_acc[i].login, LA_LOGIN_LEN); g_trk[g_trkN].t = g_now; g_trk[g_trkN].st = (unsigned char)st; ++g_trkN; }
static void test_gone() {
    // вылет после конца очереди: очередь поднимается, сессия не завершается, защита 20 с снята
    gone_reset(); track(0, 2); PendAdd(L"u00", g_now);
    TrkTick();
    CHECK(g_sess == 1 && g_lqOn && g_lqN == 1 && g_lq[0] == 0 && g_trkN == 0 && g_gone[0] == 1 && !PendHas(L"u00", g_now));
    CHECK(g_plates == 1 && wcsstr(g_lastToast, L"Окно пропало: u00\nВозвращено в конец очереди"));
    // без лимита: пять раз подряд
    for (int k = 0; k < 5; ++k) { LaunchStop(false); track(0, 2); TrkTick(); CHECK(g_lqOn && g_lq[0] == 0); }
    // живое окно не трогаем
    gone_reset(); track(0, 2); CopyStr(g_rc[0].login, L"u00", LA_LOGIN_LEN); g_rcN = 1; TrkTick(); CHECK(g_trkN == 1 && !g_lqOn && g_gone[0] == 0);
    // список процессов не получен: ничего не делаем
    gone_reset(); track(0, 2); g_snapOk = false; TrkTick(); CHECK(g_trkN == 1 && !g_lqOn);
    // несколько сразу: порядок запуска сохраняется, в конец и в начало
    for (int front = 0; front < 2; ++front) {
        gone_reset(); g_requeueFront = front != 0; g_lqOn = true; g_lqN = 1; g_lqPos = 0; g_lq[0] = 9; g_lqTag[0] = 0;
        track(1, 2); track(2, 2); TrkTick();
        CHECK(g_lqN == 3 && g_lq[front ? 0 : 1] == 1 && g_lq[front ? 1 : 2] == 2 && g_lq[front ? 2 : 0] == 9);
        CHECK(wcsstr(g_lastToast, front ? L"в начало" : L"в конец"));
    }
    // отмеченный и отдельный не возвращаются; без отметок — отмеченный возвращается
    gone_reset(); DoneAdd(g_acc[1].file); g_acc[2].single = 1; track(1, 2); track(2, 2); TrkTick(); CHECK(!g_lqOn && g_sess == 0 && wcsstr(g_lastToast, L"завершён"));
    gone_reset(); DoneAdd(g_acc[1].file); g_marksOn = false; track(1, 2); TrkTick(); CHECK(g_lqOn && g_lq[0] == 1);
    // записи уже нет в списке
    gone_reset(); track(0, 2); CopyStr(g_trk[0].file, L"zz.bat", LA_FILE_LEN); TrkTick(); CHECK(!g_lqOn && g_trkN == 0);
    // без умного запуска очередь не появляется
    gone_reset(); g_sess = 0; track(0, 2); TrkTick(); CHECK(!g_lqOn && g_plates == 0 && g_gone[0] == 1);
    // пауза: в запомненный остаток
    gone_reset(); g_sess = 2; g_rsN = 1; g_rs[0] = 5; track(0, 2); TrkTick(); CHECK(!g_lqOn && g_rsN == 2 && g_rs[1] == 0);
    // не появилось: до 2 минут ждём, потом возвращаем
    gone_reset(); track(0, 1); g_now += 120000; TrkTick(); CHECK(g_trkN == 1 && !g_lqOn);
    g_now += 1; TrkTick(); CHECK(g_trkN == 0 && g_gone[1] == 1 && g_lqOn && g_lq[0] == 0);
    // есть клиент с нечитаемым логином: не запускаем повторно
    gone_reset(); track(0, 1); g_rc[0].login[0] = 0; g_rcN = 1; g_now += 120001; TrkTick(); CHECK(g_trkN == 0 && g_gone[1] == 1 && !g_lqOn);
    g_marksOn = true;
}

int main() {
    test_gone();
    test_dup_logic();
    gfx::test();
    ed::test();
    dupt::test();
    memset(g_acc, 0, sizeof g_acc); g_accN = 0; g_noDup = true;
    int closed[200];
    // 1. «все пачки»: 10 аккаунтов, одновременно не больше 4, окно закрывается через 40 с после запуска
    reset(); memset(closed, 0, sizeof closed);
    g_modelRam = true; g_freeTotal = 3200;
    int idx[10]; for (int i = 0; i < 10; ++i) idx[i] = i;
    LaunchStart(idx, 10, true);
    CHECK(g_lqOn && g_timer && g_launchedN == 1 && g_launched[0] == 0);           // первое окно сразу
    int mr = run(40, 2000, closed);
    CHECK(g_launchedN == 10); CHECK(!g_lqOn); CHECK(!g_timer); CHECK(mr == 4);
    for (int i = 0; i < 10; ++i) CHECK(g_launched[i] == i);                          // порядок сохранён
    CHECK(g_toasts >= 2);                                                            // «Запуск» + «ждёт: закройте готовые окна»
    // 2. «все пачки», окна НЕ закрываются: очередь ждёт, ничего лишнего не запускает, останавливается кнопкой
    reset(); memset(closed, 0, sizeof closed);
    g_modelRam = true; g_freeTotal = 3200;
    LaunchStart(idx, 10, true);
    for (int s = 0; s < 300; ++s) { LaunchStep(); g_now += 1000; }
    CHECK(g_launchedN == 4 && g_running == 4 && g_lqOn && g_lqBlocked);              // ровно 4 и ждёт
    CHECK(wcsstr(g_lastToast, L"закройте") != NULL);
    int t1 = g_toasts; for (int s = 0; s < 100; ++s) { LaunchStep(); g_now += 1000; } CHECK(g_toasts == t1);   // не спамит уведомлениями
    --g_running; LaunchStep(); g_now += 1000; for (int s = 0; s < 10; ++s) { LaunchStep(); g_now += 1000; }   // F12: одно окно закрыто
    CHECK(g_launchedN == 5 && g_running == 4);                                       // запущено ровно одно следующее
    LaunchStop(true); CHECK(!g_lqOn && !g_timer && !g_lqBlocked && g_lqN == 0);
    // 3. одна пачка (без лимита числа окон): память ограничивает, пока не освободится
    reset(); memset(closed, 0, sizeof closed);
    g_modelRam = true; g_freeTotal = 1500;                                          // влезает: нужно avail >= 300+256 => при running=3 avail=600 ok, running=4 avail=300 нельзя
    LaunchStart(idx, 8, false);
    for (int s = 0; s < 200; ++s) { LaunchStep(); g_now += 1000; }
    CHECK(g_running == 4 && g_launchedN == 4 && g_lqBlocked);                        // 5-е окно ждёт ОЗУ
    CHECK(wcsstr(g_lastToast, L"ОЗУ") != NULL);
    for (int s = 0; s < 50; ++s) { if (s == 5) --g_running; LaunchStep(); g_now += 1000; }
    CHECK(g_launchedN == 5);
    LaunchStop(false);
    // 4. память забита, но открытых окон нет: первое окно всё равно запускается (иначе зависли бы навсегда)
    reset(); g_availMb = 10;
    LaunchStart(idx, 3, false);
    CHECK(g_launchedN == 1);
    LaunchStop(false);
    // 5. интервал соблюдается: между запусками >= delay секунд
    reset(); g_delay = 7; g_availMb = 9000;
    LaunchStart(idx, 4, false);
    DWORD t0 = g_now; int starts[4]; int ns = 1; starts[0] = 0; int prev = g_launchedN;
    for (int s = 1; s < 60 && g_lqOn; ++s) { g_now += 1000; LaunchStep(); if (g_launchedN > prev) { starts[ns++] = s; prev = g_launchedN; } }
    CHECK(ns == 4 && starts[1] == 7 && starts[2] == 14 && starts[3] == 21); (void)t0;
    CHECK(!g_lqOn && !g_timer);
    // 6. отказ запуска одного батника не прерывает очередь
    reset(); g_availMb = 9000; g_failIdx = 1; g_delay = 1;
    LaunchStart(idx, 4, false);
    for (int s = 0; s < 20 && g_lqOn; ++s) { g_now += 1000; LaunchStep(); }
    CHECK(g_launchedN == 4 && g_running == 3 && !g_lqOn); CHECK(g_trkCalls == 3);        // слежение только за запущенными успешно
    // 7. повторный запуск во время очереди отклоняется; пустая очередь и один аккаунт
    reset(); g_availMb = 9000;
    LaunchStart(idx, 3, false); int n0 = g_launchedN; LaunchStart(idx, 3, false); CHECK(g_launchedN == n0 && wcsstr(g_lastToast, L"уже идёт") != NULL);
    LaunchStop(false); LaunchStart(idx, 0, false); CHECK(!g_lqOn);
    reset(); g_availMb = 9000; LaunchOne(2); CHECK(g_launchedN == 1 && g_launched[0] == 2 && !g_lqOn && !g_timer);
    LaunchOne(-1); LaunchOne(99); CHECK(g_launchedN == 1);
    // 8. только что запущенное окно считается открытым в течение 3 с (процесс может не успеть появиться в списке):
    //    при интервале 1 с и лимите 2 очередь с ограничением ждёт, а не запускает лишнее окно
    reset(); g_availMb = 9000; g_delay = 1; g_perBatch = 2;
    LaunchStart(idx, 5, true); CHECK(g_launchedN == 1);
    g_now += 1000; LaunchStep(); CHECK(g_launchedN == 1 && g_lqBlocked);              // 1 с: открыто 1 + «ещё не видно» 1 = лимит
    g_now += 2000; LaunchStep(); CHECK(g_launchedN == 2);                             // через 3 с запускается второе
    g_now += 5000; LaunchStep(); CHECK(g_launchedN == 2);                             // 2 открыто = лимит: ждём
    // 9. флаг ожидания снимается при запуске; LaunchBatch не ограничивает число открытых окон, LaunchAll ограничивает
    reset(); g_modelRam = true; g_freeTotal = 3200; g_delay = 5;
    LaunchStart(idx, 10, true);
    for (int s = 0; s < 100; ++s) { LaunchStep(); g_now += 1000; }
    CHECK(g_lqBlocked && g_launchedN == 4);
    g_now += 1000; --g_running; LaunchStep(); CHECK(g_launchedN == 5 && !g_lqBlocked);
    LaunchStop(false);
    reset(); g_availMb = 9000; g_perBatch = 3; g_running = 5;                         // уже открыто 5 окон
    LaunchBatch(0); CHECK(g_launchedN == 1);                                          // пачка запускается несмотря на 5 открытых
    for (int s = 0; s < 40; ++s) { g_now += 1000; LaunchStep(); } CHECK(g_launchedN == 3);
    reset(); g_availMb = 9000; g_perBatch = 3; g_running = 5;
    LaunchAll(); CHECK(g_launchedN == 0 && g_lqBlocked && g_lqOn);                    // «все пачки»: сначала дождаться закрытия окон
    g_running = 2; g_now += 1000; LaunchStep(); CHECK(g_launchedN == 1);
    LaunchStop(false);
    // 10. очередь длиннее MAX_ACC обрезается
    reset(); g_availMb = 9000; int big[100]; for (int i = 0; i < 100; ++i) big[i] = i % 40;
    LaunchStart(big, 100, false); CHECK(g_lqN == MAX_ACC); LaunchStop(false);
    // 11. «Минимум графики перед запуском»: один раз до первого окна, только если включено; обратно не возвращает
    reset(); g_availMb = 9000; LaunchStart(idx, 3, false); CHECK(g_gfxCalls == 0); LaunchStop(false);       // выключено: не трогаем
    reset(); g_availMb = 9000; g_minGfx = true; g_delay = 1;
    LaunchStart(idx, 4, false); CHECK(g_gfxCalls == 1 && g_launchedN == 1 && wcsstr(g_lastToast, L"графику") == NULL);
    for (int s = 0; s < 20 && g_lqOn; ++s) { g_now += 1000; LaunchStep(); }
    CHECK(g_launchedN == 4 && g_gfxCalls == 1);                                       // на каждом окне не повторяется
    reset(); g_availMb = 9000; g_minGfx = true; LaunchStart(idx, 3, false); LaunchStart(idx, 3, false); CHECK(g_gfxCalls == 1);   // отклонённый повторный запуск графику не трогает
    LaunchStop(false); LaunchStart(idx, 0, false); CHECK(g_gfxCalls == 1);           // пустая очередь тоже
    reset(); g_availMb = 9000; g_minGfx = true; g_gfxFail = true; LaunchStart(idx, 2, false);
    CHECK(g_gfxCalls == 1 && g_launchedN == 1 && g_lqOn && wcsstr(g_lastToast, L"графику поставить не удалось") != NULL);   // отказ не мешает запуску
    LaunchStop(false);
    reset(); g_availMb = 9000; g_minGfx = true; LaunchOne(2); CHECK(g_gfxCalls == 1 && g_launchedN == 1);       // отдельный аккаунт
    reset(); g_availMb = 9000; g_minGfx = true; g_perBatch = 3; LaunchBatch(0); CHECK(g_gfxCalls == 1);        // пачка
    reset(); g_modelRam = true; g_freeTotal = 3200; g_minGfx = true; LaunchAll(); CHECK(g_gfxCalls == 1); LaunchStop(false);   // все пачки
    // 12. продолжение: остановили из меню — остаток запомнен; «Продолжить» идёт с первого не запущенного, режим сохраняется
    reset(); g_modelRam = true; g_freeTotal = 3200; g_delay = 5;
    LaunchStart(idx, 10, true);
    for (int s = 0; s < 100; ++s) { LaunchStep(); g_now += 1000; }
    CHECK(g_launchedN == 4 && g_lqBlocked);
    LaunchStop(true);
    CHECK(!g_lqOn && !g_timer && g_rsN == 6 && g_rs[0] == 4 && g_rs[5] == 9 && g_rsLimit);
    LaunchResume(); CHECK(g_lqOn && g_lqLimit && g_rsN == 0 && g_lqN == 6 && g_lqPos == 0);   // окон открыто 4 = лимит: первое ждёт
    CHECK(g_launchedN == 4 && g_lqBlocked);
    --g_running; g_now += 1000; LaunchStep(); CHECK(g_launchedN == 5 && g_launched[4] == 4);   // продолжили именно с 5-го аккаунта
    for (int s = 0; s < 100; ++s) { if (s % 20 == 0) --g_running; LaunchStep(); g_now += 1000; }
    CHECK(g_launchedN == 10 && g_launched[9] == 9 && !g_lqOn && g_rsN == 0);                  // дошла до конца, остатка нет
    // остановка без «say» (список меняется) остаток не оставляет; без остатка «Продолжить» ничего не делает
    reset(); g_availMb = 9000; LaunchStart(idx, 5, false); LaunchStop(false); CHECK(g_rsN == 0); LaunchResume(); CHECK(!g_lqOn && g_launchedN == 1);
    LaunchStop(true); CHECK(g_rsN == 0);                                                      // очереди нет: нечего запоминать
    reset(); g_availMb = 9000; g_delay = 1; LaunchStart(idx, 3, false); LaunchStop(true); CHECK(g_rsN == 2 && !g_rsLimit && g_rs[0] == 1);
    LaunchStart(idx, 2, false); CHECK(g_rsN == 0);                                            // новая очередь заменяет остаток
    LaunchStop(false);
    reset(); g_availMb = 9000; LaunchStart(idx, 3, false); LaunchStop(true); CHECK(g_rsN == 2); LaunchStop(false); CHECK(g_rsN == 0);   // «Стоп» без say (список меняется) стирает остаток
    reset(); g_availMb = 9000; LaunchStart(idx, 3, false); LaunchStop(true); LaunchResume();
    int n1 = g_launchedN; LaunchResume(); CHECK(g_launchedN == n1);                           // во время запуска «Продолжить» не дублирует
    LaunchStop(false);
    // 13. «Запустить начиная с аккаунта»: список «все пачки» с позиции pos, с ограничением открытых окон
    reset(); g_modelRam = true; g_freeTotal = 3200; g_perBatch = 4; g_delay = 5; g_acc[1].single = 1; g_acc[5].single = 1;   // 1 и 5 вне пачек
    LaunchFrom(3); CHECK(g_lqOn && g_lqLimit && g_lqN == AccInBatches() - 3 && g_launched[0] == 4 && g_launchedN == 1);   // позиция 3 = запись 4 (1 пропущена)
    LaunchStop(false);
    reset(); g_availMb = 9000; g_acc[1].single = 1; LaunchFrom(0); CHECK(g_launchedN == 1 && g_launched[0] == 0 && g_lqN == AccInBatches()); LaunchStop(false);
    reset(); g_availMb = 9000; LaunchFrom(-1); LaunchFrom(AccInBatches()); LaunchFrom(1000); CHECK(!g_lqOn && g_launchedN == 0);
    reset(); g_availMb = 9000; LaunchFrom(AccInBatches() - 1); CHECK(g_lqN == 1 && g_launched[0] == AccInBatches() - 1); LaunchStop(false);
    reset(); g_availMb = 9000; LaunchStart(idx, 3, false); LaunchFrom(2); CHECK(g_lqN == 3);                      // уже идёт: отклонено
    LaunchStop(false);
    // 14. история: начало запуска, остановки, продолжение, «начиная с»
    reset(); g_availMb = 9000; g_perBatch = 3; CopyStr(g_acc[3].login, L"x3", LA_LOGIN_LEN); CopyStr(g_acc[5].login, L"x5", LA_LOGIN_LEN); LaunchBatch(1);
    CHECK(g_hlN == 1 && g_hlType[0] == HE_QUEUE && g_hlSub[0] == 1 && g_hlBatch[0] == 2 && g_hlCnt[0] == 3 && wcscmp(g_hlLogin[0], L"x3") == 0);   // пачка 2 (с номера 1): 3 окна
    LaunchStop(true); CHECK(g_hlN == 2 && g_hlType[1] == HE_CANCEL && g_hlSub[1] == 1 && g_hlCnt[1] == 2);                                    // остановка из меню: осталось 2
    LaunchResume(); CHECK(g_hlN == 3 && g_hlType[2] == HE_QUEUE && g_hlSub[2] == 4 && g_hlBatch[2] == 0 && g_hlCnt[2] == 2);
    LaunchStop(false); CHECK(g_hlN == 4 && g_hlType[3] == HE_CANCEL && g_hlSub[3] == 4 && g_hlCnt[3] == 1);                                    // прервано правкой списка
    reset(); g_availMb = 9000; LaunchOne(2); CHECK(g_hlN == 0);                                                                                // один аккаунт: события очереди нет (окно пишет LaunchBat)
    reset(); g_modelRam = true; g_freeTotal = 3200; LaunchAll();
    CHECK(g_hlN == 1 && g_hlSub[0] == 2 && g_hlBatch[0] == 0 && g_hlCnt[0] == 40);
    g_hcSub = 2; LaunchStop(true); CHECK(g_hlN == 2 && g_hlType[1] == HE_CANCEL && g_hlSub[1] == 2 && g_hlCnt[1] == 39 && g_hcSub == 0);        // пауза
    LaunchResume(); LaunchStop(true); CHECK(g_hlSub[g_hlN - 1] == 1 && g_hcSub == 0);                                                         // причина не «залипает»
    LaunchStop(false); CHECK(g_hlN == 4);                                                                                                      // очереди нет: событий нет
    reset(); g_availMb = 9000; g_hcSub = 3; LaunchStop(false); CHECK(g_hlN == 0 && g_hcSub == 0);                                              // очереди не было: причина сброшена, события нет
    reset(); g_availMb = 9000; g_perBatch = 4; LaunchFrom(2); CHECK(g_hlN == 1 && g_hlSub[0] == 3 && g_hlCnt[0] == AccInBatches() - 2); LaunchStop(false);
    reset(); g_availMb = 9000; LaunchStart(idx, 3, false, 1, 1); int hn = g_hlN; LaunchStart(idx, 3, false, 1, 1); CHECK(g_hlN == hn); LaunchStop(false);   // отклонённый повторный запуск не пишется
    reset(); g_availMb = 9000; LaunchStart(idx, 0, false, 1, 1); CHECK(g_hlN == 0);                                                              // пустая очередь
    reset(); g_availMb = 9000; LaunchStart(idx, 2, false); CHECK(g_hlN == 0); LaunchStop(false);                                                  // без вида запуска события нет
    // 15. всплывашки с именами
    auto eq = [](const wchar_t* x) { return wcscmp(g_lastToast, x) == 0; };
    auto names = [&](int cnt) { for (int i = 0; i < cnt; ++i) { wchar_t l[16]; swprintf(l, 16, L"log%02d", i); CopyStr(g_acc[i].login, l, LA_LOGIN_LEN); } CopyStr(g_acc[0].nick, L"A&B", LA_NICK_LEN); CopyStr(g_acc[1].nick, L"Петя", LA_NICK_LEN); g_nameMode = 0; };
    reset(); names(40); g_availMb = 9000; g_perBatch = 3; g_delay = 5; LaunchBatch(0);
    CHECK(g_toasts == 1 && g_lastMs == 5000 && eq(L"Пачка 1 — окон: 3\nA&B, Петя, log02\nИнтервал 5 с\nСейчас: A&B"));
    g_now += 5000; LaunchStep(); CHECK(g_toasts == 2 && g_lastMs == 2500 && eq(L"Запущено 2 из 3: Петя"));
    g_failIdx = 2; g_now += 5000; LaunchStep(); CHECK(eq(L"Не удалось запустить 3 из 3: log02 (см. pw_tool.log)"));
    reset(); names(40); g_availMb = 9000; CopyStr(g_bname[0], L"Основа", LA_NAME_LEN); g_failIdx = 0; g_perBatch = 2; LaunchBatch(0);
    CHECK(wcsstr(g_lastToast, L"Основа — окон: 2\n") && wcsstr(g_lastToast, L"\nНе удалось запустить: A&B (см. pw_tool.log)")); g_bname[0][0] = 0; LaunchStop(false);
    reset(); names(40); g_availMb = 9000; g_perBatch = 4; g_running = 5; LaunchAll();
    CHECK(g_toasts == 1 && wcsstr(g_lastToast, L"Умный запуск — окон: 40\n") && wcsstr(g_lastToast, L"…и ещё ") && wcsstr(g_lastToast, L"открыто не больше 4\nЖдёт запуска: A&B — закройте"));
    { int lines = 0; for (const wchar_t* p = g_lastToast; *p; ++p) if (*p == L'\n') ++lines; CHECK(lines == 6); }
    LaunchStop(false);
    reset(); names(40); g_availMb = 9000; LaunchOne(1); CHECK(eq(L"Запуск: Петя"));
    reset(); names(40); g_availMb = 9000; g_failIdx = 1; LaunchOne(1); CHECK(eq(L"Не удалось запустить: Петя (см. pw_tool.log)"));
    reset(); names(40); g_availMb = 10; g_running = 1; LaunchOne(1); CHECK(eq(L"Ждёт запуска: Петя — не хватает свободной ОЗУ")); LaunchStop(false);
    reset(); names(40); g_availMb = 9000; LaunchFrom(1); CHECK(wcsstr(g_lastToast, L"Запуск с аккаунта — окон: 39")); LaunchStop(true); LaunchResume(); CHECK(wcsstr(g_lastToast, L"Продолжение запуска — окон: 38")); LaunchStop(false);
    { names(40); wchar_t o[600]; int ix[10] = { 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 }; g_nameMode = 1;
      ToastNames(o, 600, ix, 2, 12, 4); CHECK(wcscmp(o, L"log02, log03") == 0);
      ToastNames(o, 600, ix, 3, 12, 4); CHECK(wcscmp(o, L"log02, log03,\nlog04") == 0);
      ToastNames(o, 600, ix, 10, 24, 2); CHECK(wcscmp(o, L"log02, log03, log04,\nlog05, log06, …и ещё 5") == 0);
      ToastNames(o, 600, ix, 4, 12, 2); CHECK(wcscmp(o, L"log02, log03,\nlog04, …и ещё 1") == 0 || wcscmp(o, L"log02, log03,\nlog04, log05") == 0);
      int bad[3] = { -1, 99, 2 }; ToastNames(o, 600, bad, 3, 40, 4); CHECK(wcscmp(o, L"log02") == 0);
      g_nameMode = 0; }

    // 16. режимы запуска, лимит окон, очередь (правка, пауза, интервал)
    // MaxOpen: 0 — как размер пачки; задан — свой, в границах
    reset(); g_perBatch = 6; CHECK(MaxOpen() == 6); g_maxOpen = 3; CHECK(MaxOpen() == 3); g_maxOpen = 99; CHECK(MaxOpen() == MAX_BATCH_N); g_perBatch = 0; g_maxOpen = 0; CHECK(MaxOpen() == 1);
    // лимит умного запуска теперь свой: пачка 5, лимит 2
    reset(); g_modelRam = true; g_freeTotal = 3200; g_perBatch = 5; g_maxOpen = 2; g_delay = 1;
    LaunchStart(idx, 6, true, 2);
    for (int sx = 0; sx < 60; ++sx) { LaunchStep(); g_now += 1000; }
    CHECK(g_launchedN == 2 && g_running == 2 && g_lqBlocked); LaunchStop(false);
    // ручной режим: отдельный запуск и пачка стартуют сразу, без ограничения окон; повторный запуск во время очереди отклоняется
    reset(); g_availMb = 9000; g_maxOpen = 1; g_perBatch = 3; g_running = 4;
    LaunchOne(2); CHECK(g_launchedN == 1 && !g_lqLimit);
    reset(); g_availMb = 9000; g_perBatch = 3; LaunchBatch(0); LaunchOne(7); CHECK(g_lqN == 3 && wcsstr(g_lastToast, L"уже идёт") != NULL); LaunchStop(false);
    // очередь: одиночный запуск соблюдает лимит; следующий встаёт в конец
    reset(); g_launchMode = 1; g_availMb = 9000; g_maxOpen = 2; g_delay = 1;
    LaunchOne(5); CHECK(g_lqLimit && g_launchedN == 1 && g_lq[0] == 5);
    LaunchOne(6); CHECK(g_launchedN == 1 && g_lqN - g_lqPos == 0 + (g_lqOn ? g_lqN - g_lqPos : 0));
    reset(); g_launchMode = 1; g_availMb = 9000; g_maxOpen = 2; g_delay = 1; g_running = 2;    // уже 2 открыто = лимит
    LaunchOne(5); CHECK(g_lqOn && g_lqBlocked && g_launchedN == 0 && g_lqLimit);
    LaunchOne(6); CHECK(g_lqN == 2 && g_lq[1] == 6 && wcsstr(g_lastToast, L"Впереди в очереди окон: 1") != NULL);
    LaunchOne(6); CHECK(g_lqN == 2 && wcsstr(g_lastToast, L"уже стоит") != NULL);          // дубль не добавляется
    int pk[3] = { 7, 8, 9 }; LaunchStart(pk, 3, false, 1, 3);
    CHECK(g_lqN == 5 && g_lqTag[2] == 3 && g_lqTag[4] == 3 && g_lqTag[0] == 0 && wcsstr(g_lastToast, L"Пачка 3 (окон: 3)") != NULL);
    LaunchStart(pk, 3, false, 1, 3); CHECK(g_lqN == 5 && wcsstr(g_lastToast, L"уже стоят") != NULL);
    int st[MAX_ACC], ln[MAX_ACC];
    CHECK(QRuns(st, ln) == 3 && ln[0] == 1 && ln[1] == 1 && ln[2] == 3 && st[2] == 2);       // пачка — одна запись
    // порядок запуска: освободилось место — стартует первый из очереди
    g_running = 1; g_now += 1000; LaunchStep(); CHECK(g_launchedN == 1 && g_launched[0] == 5 && !g_lqBlocked);
    g_now += 1000; LaunchStep(); CHECK(g_launchedN == 1);                                 // открыто 2 = лимит: ждёт
    g_running = 0; g_now += 1000; LaunchStep(); CHECK(g_launchedN == 2 && g_launched[1] == 6);
    LaunchStop(false); CHECK(!g_lqOn && !g_lqHold);
    // правка: переставить, разделить, убрать
    reset(); g_launchMode = 1; g_availMb = 9000; g_maxOpen = 1; g_running = 1;
    LaunchOne(1); LaunchOne(2); int pq[2] = { 10, 11 }; LaunchStart(pq, 2, false, 1, 2); LaunchOne(3);   // [1][2][П2:10,11][3]
    CHECK(QRuns(st, ln) == 4);
    CHECK(QMoveRun(2, -1) && g_lq[1] == 10 && g_lq[2] == 11 && g_lq[3] == 2 && g_lqTag[1] == 2 && g_lqTag[3] == 0);   // пачка вверх целиком
    CHECK(QMoveRun(1, 1) && g_lq[1] == 2 && g_lq[2] == 10 && g_lq[3] == 11);                   // и назад
    CHECK(!QMoveRun(0, -1) && !QMoveRun(3, 1) && !QMoveRun(9, 1) && !QMoveRun(1, 2) && !QMoveRun(-1, 1));
    CHECK(!QSplitRun(0) && QSplitRun(2) && QRuns(st, ln) == 5 && g_lqTag[2] == 0 && g_lqTag[3] == 0);   // пачка разделена: окна по одному
    CHECK(QMoveRun(3, -1) && g_lq[2] == 11 && g_lq[3] == 10);
    CHECK(QDelRun(2) == 1 && g_lqN == 4 && g_lq[2] == 10 && g_lq[3] == 3 && QDelRun(9) == 0 && QDelRun(-1) == 0);
    int pr[2] = { 20, 21 }; LaunchStart(pr, 2, false, 1, 2); CHECK(QRuns(st, ln) == 5 && QDelRun(4) == 2 && g_lqN == 4);   // убрана пачка целиком (2 окна)
    LaunchStop(false);
    // пауза: таймера нет, окна не стартуют; добавление во время паузы работает; продолжение
    reset(); g_launchMode = 1; g_availMb = 9000; g_maxOpen = 5; g_delay = 1; g_running = 0;
    LaunchOne(1); LaunchOne(2); LaunchOne(3);
    CHECK(g_launchedN == 1);
    LaunchHold(true); CHECK(g_lqHold && !g_timer && g_lqOn);
    for (int sx = 0; sx < 10; ++sx) { g_now += 1000; LaunchStep(); } CHECK(g_launchedN == 1);
    LaunchOne(4); CHECK(g_lqN == 3 && g_lq[2] == 4 && wcsstr(g_lastToast, L"на паузе") != NULL);
    LaunchHold(true); CHECK(g_lqHold);
    LaunchHold(false); CHECK(!g_lqHold && g_timer && g_launchedN == 2);
    LaunchHold(false); CHECK(g_launchedN == 2);
    LaunchStop(true); CHECK(!g_lqHold && !g_timer);
    LaunchHold(true); CHECK(!g_lqHold);                                                     // очереди нет — паузить нечего
    // интервал соблюдается и между очередями: после прошлого запуска < delay секунд — ждём остаток
    reset(); g_launchMode = 1; g_availMb = 9000; g_delay = 10; g_maxOpen = 5;
    LaunchOne(1); CHECK(g_launchedN == 1 && !g_lqOn);
    g_now += 3000; LaunchOne(2); CHECK(g_lqOn && g_launchedN == 1);                         // прошло 3 с из 10
    g_now += 6000; LaunchStep(); CHECK(g_launchedN == 1);
    g_now += 1000; LaunchStep(); CHECK(g_launchedN == 2 && !g_lqOn);
    g_now += 20000; LaunchOne(3); CHECK(g_launchedN == 3);                                  // прошло больше интервала: сразу
    LaunchStop(false);
    // ручной режим интервал между отдельными запусками не навязывает
    reset(); g_availMb = 9000; g_delay = 10; LaunchOne(1); g_now += 1000; LaunchOne(2); CHECK(g_launchedN == 2);
    // место в массиве: уже запущенные вытесняются при добавлении, очередь не переполняется
    reset(); g_launchMode = 1; g_availMb = 9000; g_maxOpen = 32; g_delay = 1; g_running = 0;
    for (int i = 40; i < 64; ++i) { wchar_t f[16]; swprintf(f, 16, L"a%02d.bat", i); CopyStr(g_acc[i].login, L"u", LA_LOGIN_LEN); CopyStr(g_acc[i].file, f, LA_FILE_LEN); }
    g_accN = 64;
    int all64[64]; for (int i = 0; i < 64; ++i) all64[i] = i;
    LaunchStart(all64, 64, false, 2); for (int sx = 0; sx < 5; ++sx) { g_now += 1000; LaunchStep(); }
    CHECK(g_lqPos == 6 && g_lqN == 64);
    int again[3] = { 0, 1, 2 }; LaunchStart(again, 3, false);                                   // они уже запущены и в очереди не стоят
    CHECK(g_lqPos == 0 && g_lqN == 61 && g_lq[0] == 6 && g_lq[57] == 63 && g_lq[58] == 0 && g_lq[60] == 2);
    LaunchStart(again, 3, false); CHECK(g_lqN == 61); LaunchStop(false);
    // повторный запуск уже идущего: пустой список и неверные номера
    reset(); g_launchMode = 1; g_availMb = 9000; g_running = 3; g_maxOpen = 1; LaunchOne(1); int bad[2] = { -1, 99 }; LaunchStart(bad, 2, false); CHECK(g_lqN == 1 && wcsstr(g_lastToast, L"уже стоят") != NULL); LaunchStop(false);

    // добавки: границы и свойства правки очереди
    reset(); g_launchMode = 1; g_availMb = 9000; g_maxOpen = 5; g_delay = 1; g_running = 0;       // впереди считаются только не запущенные
    int tri[3] = { 1, 2, 3 }; LaunchStart(tri, 3, false); CHECK(g_launchedN == 1 && g_lqPos == 1);
    LaunchOne(9); CHECK(wcsstr(g_lastToast, L"Впереди в очереди окон: 2") != NULL);
    CHECK(QRuns(st, ln) == 3 && st[0] == 1);                                                  // записи считаются с первого не запущенного
    g_hlN = 0; int pk2[2] = { 12, 13 }; LaunchStart(pk2, 2, false, 1, 4);
    CHECK(g_hlN == 1 && g_hlType[0] == HE_QUEUE && g_hlBatch[0] == 4 && g_hlCnt[0] == 2 && g_lqTag[g_lqN - 1] == 4);   // добавление пачки пишется в историю
    int mix[2] = { 12, 14 }; LaunchStart(mix, 2, false, 1, 5); CHECK(wcsstr(g_lastToast, L"часть") != NULL && g_lqN == 7);     // 12 уже стоит
    CHECK(!QMoveRun(QRuns(st, ln), -1));                                                      // записи за концом списка нет
    CHECK(QDelRun(0) == 1 && g_lq[g_lqPos] == 3 && QRuns(st, ln) == 4 && g_lqTag[g_lqN - 1] == 5 && g_lqTag[g_lqN - 2] == 4);
    LaunchHold(true); LaunchStop(false); CHECK(!g_lqHold && !g_lqOn);                           // остановка снимает паузу
    reset(); g_launchMode = 1; g_availMb = 9000; g_maxOpen = 5; g_running = 6; g_delay = 1;    // пачка в очереди сохраняет метку, пустая очередь останавливается
    g_perBatch = 3; LaunchBatch(1); CHECK(g_lqOn && g_lqTag[0] == 2 && g_lqTag[2] == 2 && QRuns(st, ln) == 1);
    CHECK(QDelRun(0) == 3 && g_lqOn); g_now += 1000; LaunchStep(); CHECK(!g_lqOn && !g_timer);
    reset(); g_availMb = 9000; g_running = 6; g_maxOpen = 2; g_delay = 1;                       // очередь, начатая вручную, получает лимит при добавлении в режиме «очередь»
    LaunchStart(idx, 3, false); CHECK(g_lqOn && !g_lqLimit);                                    // ручной режим, лимита нет
    g_launchMode = 1; LaunchOne(20); CHECK(g_lqLimit);
    LaunchStop(false);
    // сдвиг очереди при нехватке места сохраняет метки пачек
    reset(); g_launchMode = 1; g_availMb = 9000; g_maxOpen = 32; g_delay = 1; g_running = 0; g_perBatch = 64;
    for (int i = 40; i < 64; ++i) { wchar_t f[16]; swprintf(f, 16, L"a%02d.bat", i); CopyStr(g_acc[i].login, L"u", LA_LOGIN_LEN); CopyStr(g_acc[i].file, f, LA_FILE_LEN); }
    g_accN = 64; LaunchBatch(0); CHECK(g_lqN == 64 && g_lqTag[63] == 1);
    for (int sx = 0; sx < 4; ++sx) { g_now += 1000; LaunchStep(); }
    g_lqTag[30] = 7; const int pos0 = g_lqPos;
    int again2[2] = { 0, 1 }; LaunchStart(again2, 2, false);
    CHECK(g_lqPos == 0 && g_lqN == 61 && g_lqTag[30 - pos0] == 7 && g_lqTag[0] == 1 && g_lqTag[58] == 1 && g_lqTag[59] == 0 && g_lq[59] == 0 && g_lq[60] == 1); LaunchStop(false);
    // удаление записи сдвигает метки следующих
    reset(); g_launchMode = 1; g_availMb = 9000; g_maxOpen = 1; g_running = 1;
    LaunchOne(1); LaunchStart(pq, 2, false, 1, 2); CHECK(g_lqN == 3 && QDelRun(0) == 1 && g_lq[0] == 10 && g_lqTag[0] == 2 && g_lqTag[1] == 2); LaunchStop(false);
    // 17. уже запущенные аккаунты пропускаются, остальные идут
    auto lg = [&]() { for (int i = 0; i < 40; ++i) { wchar_t l[16]; swprintf(l, 16, L"u%02d", i); CopyStr(g_acc[i].login, l, LA_LOGIN_LEN); } };
    reset(); lg(); g_availMb = 9000; g_minGfx = true; g_dupAt[2] = true; LaunchOne(2);                    // один и уже запущен
    CHECK(g_launchedN == 0 && !g_lqOn && !g_timer && g_gfxCalls == 0 && g_hlN == 0 && g_toasts == 1 && g_lastMs == 4000 && wcscmp(g_lastToast, L"Уже запущен, пропущен: u02") == 0);
    reset(); lg(); g_availMb = 9000; g_delay = 5; g_dupAt[1] = true; LaunchStart(idx, 3, false, 1, 1);     // дубль в середине
    CHECK(g_launchedN == 1 && g_launched[0] == 0);
    g_now += 5000; LaunchStep(); CHECK(g_launchedN == 2 && g_launched[1] == 2 && !g_lqOn && wcsstr(g_lastToast, L"Запущено 3 из 3: u02\nУже запущен, пропущен: u01"));
    CHECK(g_pendCalls == 2 && g_trkCalls == 2);
    reset(); lg(); g_availMb = 9000; g_dupAt[0] = g_dupAt[1] = true; LaunchStart(idx, 3, false, 1, 1);     // первые два — дубли: третий сразу
    CHECK(g_launchedN == 1 && g_launched[0] == 2 && !g_lqOn && wcsstr(g_lastToast, L"Сейчас: u02\nУже запущены, пропущены: u00, u01"));
    reset(); lg(); g_availMb = 9000; g_delay = 5; g_dupAt[1] = g_dupAt[2] = true; LaunchStart(idx, 3, false);   // остаток из одних дублей
    g_hlN = 0; g_now += 5000; LaunchStep(); CHECK(!g_lqOn && !g_timer && g_launchedN == 1 && g_hlN == 0 && wcscmp(g_lastToast, L"Уже запущены, пропущены: u01, u02") == 0);
    reset(); lg(); g_availMb = 9000; g_dupAt[0] = g_dupAt[1] = g_dupAt[2] = true; g_rsN = 3; g_rs[0] = 0; g_rs[1] = 1; g_rs[2] = 2; LaunchResume();
    CHECK(!g_lqOn && g_rsN == 0 && g_launchedN == 0);
    reset(); lg(); g_availMb = 9000; g_dupAt[0] = true; g_rsN = 2; LaunchStart(idx, 1, false); CHECK(g_rsN == 2);   // чужой остаток не стирается
    // лимит окон: дубль в голове не «ждёт», а пропускается; пока очередь ждёт, повторных проверок нет
    reset(); lg(); g_availMb = 9000; g_delay = 1; g_maxOpen = 1; g_running = 1; g_dupAt[0] = true; LaunchStart(idx, 3, true, 2);
    CHECK(g_launchedN == 0 && g_lqBlocked && wcsstr(g_lastToast, L"Ждёт запуска: u01") && wcsstr(g_lastToast, L"пропущен: u00"));
    int rd = g_dupReads; for (int sx = 0; sx < 5; ++sx) { g_now += 1000; LaunchStep(); } CHECK(g_dupReads == rd);
    g_dupAt[1] = true; g_running = 0; g_now += 1000; LaunchStep();                                        // пока ждали, u01 запустили вручную
    CHECK(g_launchedN == 1 && g_launched[0] == 2 && wcsstr(g_lastToast, L"пропущен: u01"));
    reset(); lg(); g_availMb = 9000; g_delay = 1; g_maxOpen = 1; g_running = 1; LaunchStart(idx, 1, true, 2); g_dupAt[0] = true; g_running = 0; g_now += 1000; LaunchStep();
    CHECK(!g_lqOn && g_launchedN == 0 && wcsstr(g_lastToast, L"пропущен: u00"));
    reset(); lg(); g_availMb = 9000; g_delay = 1; g_maxOpen = 1; g_running = 1; LaunchStart(idx, 2, true, 2); g_dupAt[0] = true; g_now += 1000; LaunchStep();   // лимит занят, дубль замечен позже
    CHECK(g_lqPos == 0 && g_lqOn); LaunchStop(false);
    // режим «очередь»: уже запущенное не добавляется; ручной режим с идущей очередью отвечает как раньше
    reset(); lg(); g_launchMode = 1; g_availMb = 9000; g_maxOpen = 1; g_running = 1; LaunchOne(1); g_dupAt[5] = true; LaunchOne(5);
    CHECK(g_lqN == 1 && wcscmp(g_lastToast, L"Уже запущен, пропущен: u05") == 0); LaunchStop(false);
    reset(); lg(); g_availMb = 9000; LaunchStart(idx, 3, false); g_dupAt[5] = true; LaunchOne(5); CHECK(wcsstr(g_lastToast, L"уже идёт") != NULL); LaunchStop(false);
    reset(); lg(); g_availMb = 9000; g_failIdx = 0; LaunchOne(0); CHECK(g_pendCalls == 0);                  // неудачный запуск не помечается
    // 18. закрытие без отметки (F10): возврат аккаунта в очередь умного запуска
    reset(); CHECK(SessRequeue(3) == 0 && !g_lqOn);                                         // умного запуска нет
    reset(); g_availMb = 9000; g_sess = 1; g_delay = 1; LaunchStart(idx, 3, true, 2);       // идёт: одно окно запущено, 1 и 2 ждут
    CHECK(g_lqPos == 1 && g_lqN == 3);
    CHECK(SessRequeue(7) == 1 && g_lqN == 4 && g_lq[3] == 7 && g_lqTag[3] == 0);            // в конец
    CHECK(SessRequeue(7) == 2 && SessRequeue(2) == 2 && g_lqN == 4);                        // уже стоит
    g_requeueFront = true; CHECK(SessRequeue(9) == 1 && g_lqN == 5 && g_lq[1] == 9 && g_lq[2] == 1 && g_lq[4] == 7);   // в начало
    CHECK(SessRequeue(0) == 1 && g_lq[1] == 0);                                              // уже запущенный может вернуться
    CHECK(SessRequeue(-1) == 2 && SessRequeue(99) == 2); LaunchStop(false);
    reset(); g_availMb = 9000; g_sess = 1; g_delay = 1; LaunchStart(idx, 1, true, 2);       // всё запущено, очередь кончилась
    CHECK(!g_lqOn && g_launchedN == 1);
    g_now += 5000; CHECK(SessRequeue(0) == 1 && g_lqOn && g_timer && g_lqN == 1 && g_lqPos == 0 && g_lqLimit && !g_lqBlocked && !g_lqHold);
    g_now += 1000; LaunchStep(); CHECK(g_launchedN == 2 && g_launched[1] == 0 && !g_lqOn);
    reset(); g_availMb = 9000; g_sess = 1; g_delay = 10; g_minGfx = true; LaunchStart(idx, 1, true, 2); int gc = g_gfxCalls;
    g_now += 2000; SessRequeue(0); CHECK(g_gfxCalls == gc + 1 && (int)(g_lqNextAt - g_now) == 8000);           // интервал от последнего запуска соблюдается
    LaunchStop(false); g_minGfx = false;
    reset(); g_sess = 2; g_rsN = 2; g_rs[0] = 4; g_rs[1] = 5; g_saves = 0;                  // пауза: возврат в запомненный остаток
    CHECK(SessRequeue(8) == 1 && g_rsN == 3 && g_rs[2] == 8 && g_saves == 1);
    g_requeueFront = true; CHECK(SessRequeue(9) == 1 && g_rsN == 4 && g_rs[0] == 9 && g_rs[1] == 4 && g_rs[3] == 8 && g_saves == 2);
    CHECK(SessRequeue(4) == 2 && g_rsN == 4 && g_saves == 2);
    g_rsN = 0; CHECK(SessRequeue(1) == 0);                                                   // пауза без остатка — сессии уже нет
    reset(); g_sess = 2; g_rsN = MAX_ACC; CHECK(SessRequeue(1) == 2 && g_rsN == MAX_ACC);    // нет места
    { int l2[MAX_ACC], n2 = 0; CHECK(ListReturn(l2, &n2, 3, false) && ListReturn(l2, &n2, 5, true) && n2 == 2 && l2[0] == 5 && l2[1] == 3);
      CHECK(!ListReturn(l2, &n2, 3, true) && !ListReturn(l2, &n2, -1, true) && !ListReturn(l2, &n2, 99, false) && n2 == 2); }
    reset(); g_lqOn = true; g_lqN = MAX_ACC; g_lqPos = 30;                                    // очередь заполнена запущенными: сжимается
    for (int i = 0; i < MAX_ACC; ++i) { g_lq[i] = i % 40; g_lqTag[i] = (unsigned char)(i % 3); }
    CHECK(QReturn(25, false) && g_lqPos == 0 && g_lqN == 35 && g_lq[0] == 30 && g_lq[34] == 25 && g_lqTag[0] == 0 && g_lqTag[1] == 1);
    g_lqOn = false;
    reset(); g_lqN = 3; g_lqPos = 0; g_lq[0] = 1; g_lq[1] = 2; g_lq[2] = 3; g_lqTag[0] = 5; g_lqTag[1] = 5; g_lqTag[2] = 6;   // метки пачек едут вместе с окнами
    CHECK(QReturn(9, true) && g_lqN == 4 && g_lq[0] == 9 && g_lq[1] == 1 && g_lq[3] == 3 && g_lqTag[0] == 0 && g_lqTag[1] == 5 && g_lqTag[2] == 5 && g_lqTag[3] == 6);
    // клавиша F10: новое нажатие, автоповтор, отпускание
    { Key2 k; k.down = false; k.ours = false; k.last = 0;
      CHECK(Key2Down(k, 1000)); k.ours = true; CHECK(!Key2Down(k, 1100) && !Key2Down(k, 2000));
      CHECK(Key2Up(k) && !k.down && !k.ours && Key2Down(k, 2100));
      CHECK(!Key2Up(k) && Key2Down(k, 5000) && Key2Down(k, 6500) && !Key2Down(k, 7000)); }       // потерянное отпускание: через 1,5 с — новое нажатие
    printf("checks=%d fails=%d\n", checks, fails);
    return fails ? 1 : 0;
}
