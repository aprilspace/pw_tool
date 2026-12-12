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
// история: заглушка записывает события (тип, подтип, пачка, число, логин)
static int g_hlN, g_hlType[300], g_hlSub[300], g_hlBatch[300], g_hlCnt[300]; static wchar_t g_hlLogin[300][32];
static void HistLog(int type, int sub, int batch, int cnt, const wchar_t* login, const wchar_t*) {
    if (g_hlN >= 300) return;
    g_hlType[g_hlN] = type; g_hlSub[g_hlN] = sub; g_hlBatch[g_hlN] = batch; g_hlCnt[g_hlN] = cnt; CopyStr(g_hlLogin[g_hlN], login ? login : L"", 32); ++g_hlN;
}
#define LQ_BEGIN
#include "queue_extract.inc"

static int fails = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { ++fails; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static void reset() {
    g_accN = 0; memset(g_acc, 0, sizeof g_acc); g_perBatch = 4; g_delay = 5; g_clientMb = 300;
    g_lqOn = false; g_timer = false; g_toasts = 0; g_launchedN = 0; g_running = 0; g_modelRam = false; g_availMb = 4000; g_failIdx = -1; g_lastToast[0] = 0;
    g_lqLimit = false; g_lqBlocked = false; g_lqN = g_lqPos = 0; g_rsN = 0; g_rsLimit = false; g_now = 100000; g_minGfx = false; g_gfxCalls = 0; g_gfxFail = false; g_trkCalls = 0; g_hlN = 0; g_hcSub = 0; g_launchMode = 0; g_maxOpen = 0; g_lqHold = false; g_lqHaveLast = false; memset(g_lqTag, 0, sizeof g_lqTag);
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

// ---- определение графики: настоящий код из main.cpp на поддельной файловой системе ----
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
static const char INI_MIN[] = "DEFMIN"; static const char INI_USUAL[] = "DEFUSUAL";
struct F { bool have, locked; char d[2000]; int n; } fs[5];       // 0 cur, 1 min, 2 usual, 3-4 временные
static DWORD attr[5]; static bool moveFail, writeFail;
static int pos[5], openN, notes; static DWORD err; static bool readFail;
static wchar_t g_dir[MAX_PATH];
static int id(const wchar_t* p) { int i = p[0] == L'c' ? 0 : p[0] == L'm' ? 1 : 2; return wcsstr(p, L".tmp") ? i + 2 : i; }
static bool MakePath(wchar_t* o, const wchar_t*, const wchar_t* n) { CopyStr(o, n, MAX_PATH); return true; }
static HANDLE CreateFileW(const wchar_t* p, int, int, void*, int mode, int, void*) {
    int i = id(p);
    if (mode == CREATE_NEW) { if (fs[i].have) { err = ERROR_FILE_EXISTS; return INVALID_HANDLE_VALUE; } fs[i].have = true; fs[i].n = 0; }
    else if (!fs[i].have || fs[i].locked) { err = fs[i].have ? 32 : ERROR_FILE_NOT_FOUND; return INVALID_HANDLE_VALUE; }
    pos[i] = 0; ++openN; return (HANDLE)(long long)(i + 1);
}
static int hi(HANDLE h) { return (int)(long long)h - 1; }
static int ReadFile(HANDLE h, void* b, DWORD cap, DWORD* got, void*) { int i = hi(h); if (readFail) return 0; int n = fs[i].n - pos[i]; if (n > (int)cap) n = (int)cap; memcpy(b, fs[i].d + pos[i], n); pos[i] += n; *got = n; return 1; }
static int WriteFile(HANDLE h, const void* b, DWORD len, DWORD* w, void*) { int i = hi(h); if (writeFail) return 0; memcpy(fs[i].d, b, len); fs[i].n = len; *w = len; return 1; }
static void CloseHandle(HANDLE) { --openN; }
static void DeleteFileW(const wchar_t* p) { fs[id(p)].have = false; }
static DWORD GetLastError() { return err; }
static DWORD GetFileAttributesW(const wchar_t* p) { int i = id(p); if (fs[i].have) return FILE_ATTRIBUTE_NORMAL | attr[i]; err = ERROR_FILE_NOT_FOUND; return INVALID_FILE_ATTRIBUTES; }
static void SetFileAttributesW(const wchar_t* p, DWORD a) { attr[id(p)] = a & FILE_ATTRIBUTE_READONLY; }
static int MoveFileExW(const wchar_t* a, const wchar_t* b, int) { int x = id(a), y = id(b); if (moveFail || attr[y] || !fs[x].have) return 0; fs[y] = fs[x]; fs[x].have = false; return 1; }
static int CopyFileW(const wchar_t*, const wchar_t*, int) { return 1; }
static struct { wchar_t szTip[128]; } g_nid;
typedef int (*ShellNotifyIconWFn)(DWORD, void*);
static int fakeNotify(DWORD, void*) { ++notes; return 1; }
static HMODULE LoadLibraryW(const wchar_t*) { return (HMODULE)1; }
static void FreeLibrary(HMODULE) {}
static void* Proc(HMODULE, const char*) { return (void*)&fakeNotify; }
#include "gfx_extract.inc"
static void put(int i, const char* s) { fs[i].have = true; fs[i].n = (int)strlen(s); memcpy(fs[i].d, s, fs[i].n); }
static void test() {
    // шаблонов нет: создаются из встроенных
    put(0, "DEFMIN"); CHECK(ReadGfx() == 1 && fs[1].have && fs[2].have);
    put(0, "DEFUSUAL"); CHECK(ReadGfx() == 2);
    put(0, "other"); CHECK(ReadGfx() == 3);
    // изменённый пользователем шаблон не перезаписывается и считается эталоном
    put(1, "MYMIN"); put(0, "MYMIN"); CHECK(ReadGfx() == 1 && fs[1].n == 5);
    put(0, "DEFMIN"); CHECK(ReadGfx() == 3);
    put(0, "MYM"); CHECK(ReadGfx() == 3); put(0, "MYMIx"); CHECK(ReadGfx() == 3); put(0, "MYMINx"); CHECK(ReadGfx() == 3);
    // длинные файлы с отличием во втором куске
    char big[1500]; memset(big, 'a', sizeof big - 1); big[1499] = 0; put(1, big); put(0, big); CHECK(ReadGfx() == 1);
    big[1000] = 'b'; put(0, big); CHECK(ReadGfx() == 3);
    // подсказка и меню: изменение файла замечается, значок обновляется только при изменении
    put(0, "DEFUSUAL"); SyncTip(); CHECK(g_gfxShown == 2 && notes == 1 && wcsstr(g_nid.szTip, L"обычная"));
    SyncTip(); CHECK(notes == 1);
    put(0, "zzz"); SyncTip(); CHECK(g_gfxShown == 3 && notes == 2 && wcsstr(g_nid.szTip, L"пользовательская"));
    put(0, big); put(1, big); SyncTip(); CHECK(g_gfxShown == 1 && wcsstr(g_nid.szTip, L"минимальная"));
    // занятый файл / сбой чтения: последнее достоверное состояние, а не «пользовательская»
    fs[0].locked = true; CHECK(ReadGfx() == -1 && DetectGfx() == 1); fs[0].locked = false;
    readFail = true; CHECK(ReadGfx() == -1 && DetectGfx() == 1); readFail = false;
    fs[2].locked = true; put(0, "zzz"); CHECK(ReadGfx() == -1 && DetectGfx() == 1);
    put(0, big); CHECK(ReadGfx() == 1);                          // совпал с читаемым шаблоном — этого достаточно
    fs[2].locked = false; fs[1].locked = true; put(0, "DEFUSUAL"); CHECK(ReadGfx() == 2);
    put(0, "zzz"); CHECK(ReadGfx() == -1); fs[1].locked = false;
    // рабочего файла нет — старое состояние не показываем
    fs[0].have = false; CHECK(ReadGfx() == 0 && DetectGfx() == 0);
    SyncTip(); CHECK(wcsstr(g_nid.szTip, L"не читается"));
    // сброс шаблонов: по отдельности, файл игры не трогается
    put(0, "game"); put(1, "A"); put(2, "B");
    CHECK(TemplateState(g_dir, true) == 0 && TemplateState(g_dir, false) == 0);
    CHECK(ResetTemplate(g_dir, true) && TemplateState(g_dir, true) == 1 && fs[2].n == 1 && fs[0].n == 4 && !fs[3].have);
    CHECK(ResetTemplate(g_dir, false) && TemplateState(g_dir, false) == 1 && !fs[4].have);
    put(1, "DEFMINx"); CHECK(TemplateState(g_dir, true) == 0); put(1, "DEF"); CHECK(TemplateState(g_dir, true) == 0);
    put(1, "DEFMIx"); CHECK(TemplateState(g_dir, true) == 0);
    readFail = true; CHECK(TemplateState(g_dir, true) == -1); readFail = false;
    attr[1] = FILE_ATTRIBUTE_READONLY; CHECK(ResetTemplate(g_dir, true) && attr[1] == FILE_ATTRIBUTE_READONLY); attr[1] = 0;
    put(1, "A"); moveFail = true; CHECK(!ResetTemplate(g_dir, true) && fs[1].n == 1 && !fs[3].have); moveFail = false;
    writeFail = true; CHECK(!ResetTemplate(g_dir, true) && fs[1].n == 1); writeFail = false;
    put(3, "junk"); CHECK(ResetTemplate(g_dir, true) && TemplateState(g_dir, true) == 1);
    CHECK(openN == 0);
}
}

int main() {
    gfx::test();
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
    printf("checks=%d fails=%d\n", checks, fails);
    return fails ? 1 : 0;
}
