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
static bool g_timer; static int g_toasts; static wchar_t g_lastToast[120];
static int g_launched[200]; static int g_launchedN; static int g_failIdx = -1;
static DWORD GetTickCount() { return g_now; }
static int FindTargets(DWORD*) { return g_running; }
static BOOL GlobalMemoryStatusEx(MEMORYSTATUSEX* m) { m->ullAvailPhys = (ULONGLONG)(g_modelRam ? (g_freeTotal > (unsigned)g_running * (unsigned)g_clientMb ? g_freeTotal - (unsigned)g_running * (unsigned)g_clientMb : 0) : g_availMb) << 20; return 1; }
static void SetTimer(HWND, UINT, UINT, void*) { g_timer = true; }
static void KillTimer(HWND, UINT) { g_timer = false; }
static void ShowToast(const wchar_t* t) { ++g_toasts; CopyStr(g_lastToast, t, 120); }
static bool LaunchBat(int i) { g_launched[g_launchedN++] = i; if (i == g_failIdx) return false; ++g_running; return true; }
static void RearmHook() {}
#define LQ_BEGIN
#include "queue_extract.inc"

static int fails = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { ++fails; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static void reset() {
    g_accN = 0; memset(g_acc, 0, sizeof g_acc); g_perBatch = 4; g_delay = 5; g_clientMb = 300;
    g_lqOn = false; g_timer = false; g_toasts = 0; g_launchedN = 0; g_running = 0; g_modelRam = false; g_availMb = 4000; g_failIdx = -1; g_lastToast[0] = 0;
    g_lqLimit = false; g_lqBlocked = false; g_lqN = g_lqPos = 0; g_now = 100000;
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

int main() {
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
    CHECK(g_launchedN == 4 && g_running == 3 && !g_lqOn);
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
    printf("checks=%d fails=%d\n", checks, fails);
    return fails ? 1 : 0;
}
