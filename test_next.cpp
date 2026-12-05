// Тест раздела «следующее окно» из main.cpp на заглушках Win32. Запуск: bash run_next_tests.sh [main.cpp]
#include <cstdio>
#include <cstring>
#include <cstdint>
typedef uint32_t DWORD; typedef unsigned UINT; typedef int BOOL; typedef unsigned long long ULONGLONG;
typedef void* HWND; typedef void* HANDLE; typedef void* HMENU; typedef intptr_t LPARAM; typedef uintptr_t UINT_PTR;
struct FILETIME { ULONGLONG v; };
#define CALLBACK
#define TRUE 1
#define FALSE 0
#define MAX_CLIENTS 32
#define HK_NEXT 3
#define ID_NEXT 400
#define NEXT_KEYS 4
#define GW_OWNER 4
#define SW_RESTORE 9
#define PROCESS_QUERY_LIMITED_INFORMATION 0x1000
#define PROCESS_TERMINATE 1
#define SYNCHRONIZE 0x100000
#define WAIT_OBJECT_0 0
#define WAIT_TIMEOUT 258
#define ERROR_ACCESS_DENIED 5
#define MOD_ALT 1
#define MOD_CONTROL 2
#define MOD_NOREPEAT 0x4000
#define VK_PAUSE 0x13
#define VK_OEM_3 0xC0
#define MF_STRING 0
#define MF_CHECKED 8
#define MF_POPUP 16
static HWND g_hwnd; static int g_nextKey = 1; static bool g_nextOn; static DWORD g_nextPid;
struct W { DWORD pid; bool vis, own, icon; ULONGLONG born; };
static W w[40]; static int wn, procs; static DWORD pl[40]; static int fg = -1, toasts, restored, opened, closed, logs;
static bool noOpen, fgFail, regFail; static int reg, unreg; static UINT rmod, rvk; static int checkedId, items;
static HWND H(int i) { return (HWND)(intptr_t)(i + 1); } static int I(HWND h) { return (int)(intptr_t)h - 1; }
static int FindTargets(DWORD* o) { if (procs < 0) return procs; int n = procs > 32 ? 32 : procs; for (int i = 0; i < n; ++i) o[i] = pl[i]; return n; }   // как настоящая: не больше MAX_CLIENTS
static BOOL EnumWindows(BOOL (*f)(HWND, LPARAM), LPARAM l) { for (int i = 0; i < wn; ++i) f(H(i), l); return 1; }
static BOOL IsWindowVisible(HWND h) { return w[I(h)].vis; }
static HWND GetWindow(HWND h, int) { return w[I(h)].own ? (HWND)1 : nullptr; }
static DWORD GetWindowThreadProcessId(HWND h, DWORD* p) { if (p) *p = w[I(h)].pid; return w[I(h)].pid + 1; }
static DWORD GetCurrentThreadId() { return 1; }
static int attaches, detaches, sleeps, sfw, failFirst, stealAt, bringTop; static int stealTo = -1;
static BOOL AttachThreadInput(DWORD, DWORD, BOOL on) { if (on) ++attaches; else ++detaches; return 1; }
static BOOL BringWindowToTop(HWND) { ++bringTop; return 1; }
static DWORD lastSleep;
static void Sleep(DWORD ms) { lastSleep = ms; ++sleeps; if (stealAt && sleeps == stealAt) fg = stealTo; }
static void RearmHook() {}
#define KS_CHECKS_MAX 20
#define KS_PAUSE_MIN 5
#define KS_PAUSE_MAX 100
static bool g_kt; static HWND g_ktWnd; static DWORD g_ktPid; static bool g_killSw = true; static int g_killMode, g_killChecks = 6, g_killPauseMs = 25;
// модель процессов для «Убить все процессы игры»: pid < 400
static bool pstuck[400], pdead[400], pdeny[400], pdenyAlways[400], pnoterm[400], pzombie[400], priv, g_dbgTried;
static int terms, privCalls, waitAll; static DWORD lastWaitMs, lastErr, spawnPid;
static DWORD GetLastError() { return lastErr; }
static void EnableDebugPriv() { ++privCalls; g_dbgTried = true; priv = true; }
static void removePid(DWORD p) { for (int i = 0; i < procs; ++i) if (pl[i] == p) { for (int j = i; j < procs - 1; ++j) pl[j] = pl[j + 1]; --procs; return; } }
static HANDLE OpenProcess(int, int, DWORD p) {
    if (noOpen) { lastErr = 2; return nullptr; }
    if (pdenyAlways[p] || (pdeny[p] && !priv)) { lastErr = ERROR_ACCESS_DENIED; return nullptr; }
    ++opened; return (HANDLE)(intptr_t)p;
}
static void CloseHandle(HANDLE) { ++closed; }
static BOOL TerminateProcess(HANDLE h, UINT) {
    DWORD p = (DWORD)(intptr_t)h; ++terms;
    if (pnoterm[p]) return 0;
    if (spawnPid && terms == 1) { pl[procs++] = spawnPid; spawnPid = 0; }     // за время убийства игра запустила ещё одно окно
    if (!pstuck[p]) { pdead[p] = true; if (!pzombie[p]) removePid(p); }
    return 1;
}
static DWORD WaitForSingleObject(HANDLE h, DWORD) { return pdead[(DWORD)(intptr_t)h] ? WAIT_OBJECT_0 : WAIT_TIMEOUT; }
static DWORD WaitForMultipleObjects(DWORD, const HANDLE*, BOOL, DWORD ms) { ++waitAll; lastWaitMs = ms; return 0; }
static BOOL GetProcessTimes(HANDLE h, FILETIME* c, FILETIME*, FILETIME*, FILETIME*) { for (int i = 0; i < wn; ++i) if (w[i].pid == (DWORD)(intptr_t)h) { c->v = w[i].born; return 1; } return 0; }
static ULONGLONG FtU(const FILETIME& f) { return f.v; }
static HWND GetForegroundWindow() { return fg < 0 ? nullptr : H(fg); }
static DWORD TargetPid(HWND h) { return h ? w[I(h)].pid : 0; }
static void ShowToast(const wchar_t*) { ++toasts; }
static BOOL IsIconic(HWND h) { return w[I(h)].icon; }
static void ShowWindowAsync(HWND h, int) { w[I(h)].icon = false; ++restored; }
static BOOL SetForegroundWindow(HWND h) { ++sfw; if (fgFail || (failFirst && sfw == 1)) return 0; fg = I(h); return 1; }
static void LogMsg(const char*) { ++logs; }
static BOOL RegisterHotKey(HWND, int, UINT m, UINT v) { if (regFail) return 0; ++reg; rmod = m; rvk = v; return 1; }
static void UnregisterHotKey(HWND, int) { ++unreg; }
static HMENU CreatePopupMenu() { return (HMENU)1; }
static void DestroyMenu(HMENU) {}
static BOOL AppendMenuW(HMENU, UINT f, UINT_PTR id, const wchar_t*) { if (!(f & MF_POPUP)) { ++items; if (f & MF_CHECKED) checkedId = (int)id; } return 1; }
static void Cat(wchar_t*, int, const wchar_t*) {}
#include "next_extract.inc"
static int fails, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++fails; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static void add(DWORD pid, ULONGLONG born, bool vis = true, bool own = false) { w[wn++] = {pid, vis, own, false, born}; }
static void proc(DWORD p) { pl[procs++] = p; }
static void reset() { wn = procs = 0; fg = -1; g_nextPid = 0; toasts = restored = opened = closed = logs = 0; noOpen = fgFail = false; attaches = detaches = sleeps = sfw = failFirst = stealAt = bringTop = 0; stealTo = -1; g_kt = false; g_killSw = true; g_killMode = 0; g_killChecks = 6; g_killPauseMs = 25; lastSleep = 0;
    memset(pstuck, 0, sizeof pstuck); memset(pdead, 0, sizeof pdead); memset(pdeny, 0, sizeof pdeny); memset(pdenyAlways, 0, sizeof pdenyAlways); memset(pnoterm, 0, sizeof pnoterm); memset(pzombie, 0, sizeof pzombie);
    priv = g_dbgTried = false; terms = privCalls = waitAll = 0; lastWaitMs = lastErr = spawnPid = 0; }
static void kseq(DWORD pid, ULONGLONG born) { KillTargetPrepare(pid, born); if (g_kt) { KillTargetFocus(); KillTargetVerify(); } }
static DWORD go() { SwitchNextWindow(); return fg < 0 ? 0 : w[fg].pid; }
int main() {
    reset(); go(); CHECK(toasts == 1 && fg == -1);
    procs = -1; go(); CHECK(toasts == 2);
    // порядок по времени запуска, а не по PID и не по порядку окон
    reset(); add(10, 300); add(20, 100); add(30, 200); add(99, 1); proc(10); proc(20); proc(30);   // 99 — не игра
    CHECK(go() == 20); CHECK(go() == 30); CHECK(go() == 10); CHECK(go() == 20); CHECK(opened == closed);
    reset(); add(1, 10); add(2, 20); add(3, 30); proc(1); proc(2); proc(3);
    CHECK(go() == 1); CHECK(go() == 2); CHECK(go() == 3);
    reset(); add(10, 300); add(20, 100); add(30, 200); proc(10); proc(20); proc(30); go();
    // из чужого окна — возврат на последнее выбранное; если его уже нет — первое
    add(99, 1); go(); fg = 3; CHECK(go() == 30);
    fg = 3; g_nextPid = 555; CHECK(go() == 20);
    // одинаковое время: по PID
    reset(); add(7, 5); add(3, 5); add(5, 5); proc(7); proc(3); proc(5);
    CHECK(go() == 3); CHECK(go() == 5); CHECK(go() == 7); CHECK(go() == 3);
    // невидимые, дочерние окна и процессы без окна пропускаются; берётся верхнее окно процесса
    reset(); add(1, 10, false); add(1, 10, true, true); add(1, 10); add(1, 10); add(2, 20, false); proc(1); proc(2); proc(3);
    go(); CHECK(fg == 2); go(); CHECK(fg == 2 && toasts == 0);
    // свёрнутое восстанавливается; не свёрнутое — не трогаем
    reset(); add(1, 1); add(2, 2); proc(1); proc(2); w[0].icon = true;
    go(); CHECK(restored == 1); go(); CHECK(restored == 1);
    // нет доступа ко времени: порядок по PID; отказ переключения пишется в журнал
    reset(); noOpen = true; add(9, 1); add(4, 2); proc(9); proc(4); CHECK(go() == 4); CHECK(go() == 9);
    fgFail = true; go(); CHECK(logs == 1);
    // F12 -> следующее окно игры (режим 0): после убитого по порядку запуска, после последнего — первое; цель выбирается до убийства
    reset(); add(10, 300); add(20, 100); add(30, 200); add(99, 1); proc(10); proc(20); proc(30);   // порядок: 20, 30, 10; 99 — не игра
    fg = 3; kseq(30, 200);
    CHECK(fg == 0 && g_nextPid == 10 && toasts == 0 && !g_kt && sleeps == 1);                       // убит 30 (ещё в списке: исключается) -> 10; одна пауза проверки
    kseq(10, 300); CHECK(fg == 1 && g_nextPid == 20);                                                // убит последний -> первый
    kseq(20, 100); CHECK(fg == 2 && g_nextPid == 30);                                                // первый -> второй
    // режим 1: первое по порядку запуска (без убитого); режим 2: последнее
    reset(); add(10, 300); add(20, 100); add(30, 200); proc(10); proc(20); proc(30);
    g_killMode = 1; kseq(30, 200); CHECK(fg == 1 && g_nextPid == 20);
    kseq(20, 100); CHECK(fg == 2 && g_nextPid == 30);                                                // убит первый -> первое из оставшихся
    g_killMode = 2; kseq(30, 200); CHECK(fg == 0 && g_nextPid == 10);
    kseq(10, 300); CHECK(fg == 2 && g_nextPid == 30);                                                // убит последний -> последнее из оставшихся
    g_killMode = 7; kseq(30, 200); CHECK(fg == 0);                                                   // неизвестный режим = следующее после убитого
    // режим «последнее» при единственном окне: переключать не на что
    reset(); add(10, 300); proc(10); g_killMode = 2; fg = -1; kseq(10, 300); CHECK(fg == -1 && !g_kt);
    // настройки проверок: число и пауза. Одна проверка: без паузы, но с повторной установкой фокуса, если выбор уже перебит
    reset(); add(1, 1); add(2, 2); add(99, 0); proc(1); proc(2); g_killChecks = 1; kseq(1, 1); CHECK(fg == 1 && sleeps == 0 && sfw == 1);
    for (int n = 0; n <= 1; ++n) {                                                                   // 0 приводится к 1: проверка есть и перебитый фокус исправляется
        reset(); add(1, 1); add(2, 2); add(99, 0); proc(1); proc(2); g_killChecks = n;
        KillTargetPrepare(1, 1); KillTargetFocus(); fg = 2; KillTargetVerify(); CHECK(fg == 1 && sfw == 2 && sleeps == 0);
    }
    reset(); add(1, 1); add(2, 2); add(99, 0); proc(1); proc(2); g_killChecks = 2; stealAt = 1; stealTo = 2;
    kseq(1, 1); CHECK(fg == 1 && sfw == 2 && sleeps == 1);                                           // две проверки: после последней пауза не делается
    reset(); add(1, 1); add(2, 2); proc(1); proc(2); g_killPauseMs = 40; kseq(1, 1); CHECK(lastSleep == 40 && sleeps == 1);
    reset(); add(1, 1); add(2, 2); proc(1); proc(2); g_killPauseMs = 0; kseq(1, 1); CHECK(lastSleep == KS_PAUSE_MIN);      // пауза вне границ приводится к границе
    reset(); add(1, 1); add(2, 2); proc(1); proc(2); g_killPauseMs = 1000; kseq(1, 1); CHECK(lastSleep == KS_PAUSE_MAX);
    reset(); add(1, 1); add(2, 2); add(99, 0); proc(1); proc(2); g_killChecks = 99; fgFail = true; kseq(1, 1);
    CHECK(sleeps == KS_CHECKS_MAX - 1);                                                              // фокус не берётся: ровно максимум проверок, без паузы после последней
    // переключение выключено: фокус не трогаем, цели нет
    reset(); add(10, 300); add(20, 100); proc(10); proc(20); g_killSw = false; fg = -1; kseq(20, 100); CHECK(fg == -1 && !g_kt && sfw == 0 && sleeps == 0);
    // одно окно: убили его — переключать не на что, уведомлений нет
    reset(); add(10, 300); proc(10); fg = -1; kseq(10, 300); CHECK(fg == -1 && toasts == 0 && !g_kt && sfw == 0);
    // убитого уже нет в списке; окон без видимого окна среди оставшихся пропускаем
    reset(); add(10, 100); add(20, 200, false); add(30, 300); proc(10); proc(20); proc(30);
    kseq(99, 150); CHECK(fg == 2);                                                                   // после 150: 20 без окна -> 30
    // свёрнутое окно восстанавливается
    reset(); add(1, 1); add(2, 2); proc(1); proc(2); w[1].icon = true; kseq(1, 1); CHECK(fg == 1 && restored == 1);
    // система перебила выбор (фокус ушёл на другое окно) — повторная установка
    reset(); add(1, 1); add(2, 2); add(99, 0); proc(1); proc(2); stealAt = 1; stealTo = 2;
    kseq(1, 1); CHECK(fg == 1 && sfw == 2 && sleeps == 3);                                             // после перебивания снова нужны два подряд верных замера
    // без перебивания повтора нет
    reset(); add(1, 1); add(2, 2); proc(1); proc(2); kseq(1, 1); CHECK(sfw == 1 && sleeps == 1);
    // Windows отказала с первого раза: приём с присоединением к потоку активного окна
    reset(); add(1, 1); add(2, 2); add(99, 0); proc(1); proc(2); fg = 2; failFirst = 1; SwitchNextWindow();
    CHECK(fg == 0 || fg == 1); CHECK(attaches == 1 && detaches == 1 && bringTop == 1 && logs == 0);
    reset(); add(1, 1); proc(1); fg = -1; failFirst = 1; SwitchNextWindow(); CHECK(attaches == 0 && fg == 0 && logs == 0);   // нет активного окна: без присоединения
    // одинаковое время создания: порядок по PID
    reset(); add(5, 100); add(7, 100); add(2, 50); proc(5); proc(7); proc(2);
    kseq(6, 100); CHECK(g_nextPid == 7);
    // активное окно из нашего же потока: без присоединения
    reset(); add(1, 1); add(0, 0); proc(1); fg = 1; failFirst = 1; SwitchNextWindow(); CHECK(attaches == 0 && fg == 0);
    // «Убить все процессы игры»: все elementclient.exe в любом состоянии, окна не нужны
    int kf;
    reset(); CHECK(KillAllGamePids(&kf) == 0 && kf == 0 && opened == 0 && waitAll == 0);                 // процессов нет
    reset(); proc(100); proc(101); proc(102);                                                          // нет ни одного окна (грузятся/без окна) — всё равно убиваются
    CHECK(KillAllGamePids(&kf) == 3 && kf == 0 && procs == 0 && terms == 3 && opened == 3 && closed == 3 && waitAll == 1 && lastWaitMs == 1000);
    reset(); proc(100); proc(101); proc(102); pstuck[101] = true;                                      // один процесс не умирает (застрял)
    CHECK(KillAllGamePids(&kf) == 2 && kf == 1 && terms == 3 && opened == closed && procs == 1);        // повторно его не мучаем
    reset(); proc(100); proc(101); proc(102); pdeny[100] = pdeny[102] = true;                           // отказ в доступе: включается SeDebugPrivilege и открытие повторяется
    CHECK(KillAllGamePids(&kf) == 3 && kf == 0 && privCalls == 1 && opened == closed);
    reset(); proc(100); proc(101); proc(102); pdenyAlways[100] = pdenyAlways[102] = true;               // доступа нет и с привилегией: привилегия включается один раз
    CHECK(KillAllGamePids(&kf) == 1 && kf == 2 && privCalls == 1 && terms == 1 && opened == closed);
    reset(); proc(100); proc(101); noOpen = true;                                                      // не открылись по другой причине: привилегию не трогаем
    CHECK(KillAllGamePids(&kf) == 0 && kf == 2 && privCalls == 0);
    reset(); proc(100); proc(101); pnoterm[100] = true;                                                // TerminateProcess отказал: дескриптор закрыт
    CHECK(KillAllGamePids(&kf) == 1 && kf == 1 && opened == closed && terms == 2);
    reset(); for (int i = 0; i < 40; ++i) { pl[procs++] = 100 + i; }                                   // больше 32: нужен второй проход
    CHECK(KillAllGamePids(&kf) == 40 && kf == 0 && procs == 0 && terms == 40 && waitAll == 2 && opened == closed);
    reset(); proc(100); proc(101); proc(102); spawnPid = 150;                                          // пока убивали, появилось новое окно: убивается следующим проходом
    CHECK(KillAllGamePids(&kf) == 4 && kf == 0 && procs == 0 && terms == 4);
    reset(); proc(100); proc(101); pzombie[100] = true;                                                // умерший процесс ещё виден в списке: считается один раз, не убивается повторно
    CHECK(KillAllGamePids(&kf) == 2 && kf == 0 && terms == 2 && procs == 1);
    reset(); procs = -1; CHECK(KillAllGamePids(&kf) == 0 && kf == 0);                                  // список процессов не получен
    // клавиши
    CHECK(SetNextKey(1) && g_nextOn && rmod == (MOD_ALT | MOD_NOREPEAT) && rvk == VK_OEM_3);
    CHECK(SetNextKey(2) && unreg == 1 && rmod == (MOD_CONTROL | MOD_NOREPEAT) && rvk == VK_OEM_3);
    CHECK(SetNextKey(3) && rmod == MOD_NOREPEAT && rvk == VK_PAUSE);
    int r = reg; CHECK(SetNextKey(0) && !g_nextOn && reg == r && unreg == 3);
    CHECK(SetNextKey(4) && !g_nextOn && reg == r); CHECK(SetNextKey(-1) && reg == r);
    regFail = true; CHECK(!SetNextKey(1) && !g_nextOn);
    g_nextKey = 2; items = 0; AddNextMenu(0); CHECK(items == 4 && checkedId == 400);
    g_nextOn = true; AddNextMenu(0); CHECK(checkedId == 402);
    printf("checks=%d fails=%d\n", checks, fails); return fails ? 1 : 0;
}
