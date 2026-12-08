// Тесты чистой логики плашки окна (CmdArg, CpuPctOf, форматы, кольцо замеров, текст о расходе). Запуск: bash run_info_tests.sh
#include <cstdio>
#include <cstring>
#include <cwchar>
typedef unsigned long long ULONGLONG;
static wchar_t LowerW(wchar_t c) { return (c >= L'A' && c <= L'Z') ? (wchar_t)(c + 32) : c; }
static void CopyStr(wchar_t* dst, const wchar_t* src, int cap) { int i = 0; for (; src[i] && i < cap - 1; ++i) dst[i] = src[i]; dst[i] = 0; }
static int lstrlenW(const wchar_t* s) { int n = 0; while (s[n]) ++n; return n; }
static bool Cat(wchar_t* dst, int cap, const wchar_t* s) {
    int n = lstrlenW(dst);
    for (; *s; ++s) { if (n >= cap - 1) { dst[n] = 0; return false; } dst[n++] = *s; }
    dst[n] = 0; return true;
}
#include "logic_extract.inc"
static int fails = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { ++fails; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static bool eqw(const wchar_t* a, const wchar_t* b) { return wcscmp(a, b) == 0; }

int main() {
    wchar_t v[64];
    // ---- CmdArg ----
    const wchar_t* c1 = L"\"C:\\Games\\element\\ElementClient.exe\" startbypatcher user:vasya pwd:Secret1 role:Nick";
    CHECK(CmdArg(c1, L"user:", v, 32) && eqw(v, L"vasya"));
    CHECK(CmdArg(c1, L"pwd:", v, 32) && eqw(v, L"Secret1"));
    CHECK(CmdArg(c1, L"role:", v, 32) && eqw(v, L"Nick"));
    CHECK(!CmdArg(c1, L"zzz:", v, 32) && v[0] == 0);
    CHECK(CmdArg(L"user:abc", L"user:", v, 32) && eqw(v, L"abc"));                       // в самом начале строки
    CHECK(CmdArg(L"x USER:Abc\tpwd:q", L"user:", v, 32) && eqw(v, L"Abc"));              // регистр, табуляция
    CHECK(CmdArg(L"a\tpwd:q", L"pwd:", v, 32) && eqw(v, L"q"));                          // ключ после табуляции
    CHECK(!CmdArg(L"xuser:abc pwd:q", L"user:", v, 32));                                  // ключ внутри другого слова
    CHECK(!CmdArg(L"xpwd:a user:b", L"pwd:", v, 32));
    CHECK(CmdArg(L"a \"role:Ник Нейм\" b", L"role:", v, 32) && eqw(v, L"Ник"));           // кавычка перед ключом: значение до пробела
    CHECK(CmdArg(L"a role:\"Ник Нейм\" b", L"role:", v, 32) && eqw(v, L"Ник Нейм"));      // значение в кавычках целиком
    CHECK(CmdArg(L"a role:\"Ник", L"role:", v, 32) && eqw(v, L"Ник"));                    // незакрытая кавычка
    CHECK(CmdArg(L"a user: pwd:b", L"user:", v, 32) && v[0] == 0);                        // пустое значение
    CHECK(CmdArg(L"a user:", L"user:", v, 32) && v[0] == 0);                              // конец строки сразу после ключа
    CHECK(CmdArg(L"a user:\"x\"y", L"user:", v, 32) && eqw(v, L"x"));
    CHECK(CmdArg(L"a user:0123456789", L"user:", v, 5) && eqw(v, L"0123"));              // обрезка по cap
    CHECK(!CmdArg(L"", L"user:", v, 32)); CHECK(!CmdArg(L"user", L"user:", v, 32));
    CHECK(CmdArg(L"a pwd:p\"q", L"pwd:", v, 32) && eqw(v, L"p"));                         // кавычка обрывает значение
    CHECK(CmdArg(L"a role:Ёж", L"role:", v, 32) && eqw(v, L"Ёж"));
    // ---- CpuPctOf ----
    const unsigned long long S = 10000000ULL;
    CHECK(CpuPctOf(S, 4 * S, 1) == 25); CHECK(CpuPctOf(S, S, 4) == 25); CHECK(CpuPctOf(0, S, 4) == 0); CHECK(CpuPctOf(8 * S, S, 4) == 100);
    CHECK(CpuPctOf(S, S / 2 - 1, 4) == -1); CHECK(CpuPctOf(S, S / 2, 4) == 50); CHECK(CpuPctOf(S, S, 0) == 100); CHECK(CpuPctOf(S, 3 * S, 1) == 33); CHECK(CpuPctOf(2 * S, 3 * S, 1) == 67);
    CHECK(SysCpuPct(3 * S, 4 * S) == 25); CHECK(SysCpuPct(0, S) == 100); CHECK(SysCpuPct(S, S) == 0); CHECK(SysCpuPct(1, 0) == -1); CHECK(SysCpuPct(2 * S, S) == -1); CHECK(SysCpuPct(S, 3 * S) == 67);
    FmtMb(v, 64, 512, 0); CHECK(eqw(v, L"512 МБ")); FmtMb(v, 64, 512, 7120); CHECK(eqw(v, L"512 / 7120 МБ"));
    CHECK(OsdView(0, true, false, 0) == OSD_LIVE); CHECK(OsdView(1, true, true, 0) == OSD_LIVE); CHECK(OsdView(2, true, false, 0) == OSD_LIVE);
    CHECK(OsdView(0, false, true, 3) == OSD_HIDE); CHECK(OsdView(7, false, true, 3) == OSD_HIDE);
    CHECK(OsdView(1, false, true, 0) == OSD_LAST); CHECK(OsdView(1, false, false, 0) == OSD_SYS);
    CHECK(OsdView(2, false, true, 0) == OSD_HIDE); CHECK(OsdView(2, false, true, 1) == OSD_LAST); CHECK(OsdView(2, false, false, 2) == OSD_SYS);
    CHECK(InfoDyn(INFO_CPUSYS)); CHECK(InfoDyn(INFO_RAMUSE)); CHECK(!InfoDyn(INFO_RAMTOT | INFO_MEMPT | INFO_MEMWT));
    CHECK(InfoEstUs(INFO_CPUSYS) == 100); CHECK(InfoEstUs(INFO_RAMUSE) == 100);
    // ---- форматы ----
    FmtDur(v, 64, 0); CHECK(eqw(v, L"0:00:00")); FmtDur(v, 64, 59); CHECK(eqw(v, L"0:00:59")); FmtDur(v, 64, 60); CHECK(eqw(v, L"0:01:00"));
    FmtDur(v, 64, 3599); CHECK(eqw(v, L"0:59:59")); FmtDur(v, 64, 3600); CHECK(eqw(v, L"1:00:00")); FmtDur(v, 64, 3725); CHECK(eqw(v, L"1:02:05"));
    FmtDur(v, 64, 90000); CHECK(eqw(v, L"25:00:00")); FmtDur(v, 64, 99999ULL * 3600ULL + 61); CHECK(eqw(v, L"99999:01:01"));
    FmtDur(v, 64, 1000000ULL * 3600ULL); CHECK(eqw(v, L"99999:00:00"));
    FmtDur(v, 4, 3725); CHECK(lstrlenW(v) <= 3);
    FmtClock(v, 64, 0, 0, 0); CHECK(eqw(v, L"00:00:00")); FmtClock(v, 64, 9, 5, 7); CHECK(eqw(v, L"09:05:07")); FmtClock(v, 64, 23, 59, 59); CHECK(eqw(v, L"23:59:59"));
    FmtClock(v, 64, 130, 5, 5); CHECK(eqw(v, L"30:05:05"));
    FmtClock(v, 64, 10, 10, 10); CHECK(eqw(v, L"10:10:10"));
    FmtFixed(v, 64, 15, 3); CHECK(eqw(v, L"0,015")); FmtFixed(v, 64, 0, 3); CHECK(eqw(v, L"0,000")); FmtFixed(v, 64, 1234, 3); CHECK(eqw(v, L"1,234"));
    FmtFixed(v, 64, 100, 3); CHECK(eqw(v, L"0,100")); FmtFixed(v, 64, 7, 0); CHECK(eqw(v, L"7")); FmtFixed(v, 64, 120005, 2); CHECK(eqw(v, L"1200,05"));
    // ---- маски полей ----
    CHECK(InfoMask(0) == 0); CHECK(InfoMask(8191) == INFO_ALL); CHECK(InfoMask(8192) == INFO_DEF); CHECK(InfoMask(-1) == INFO_DEF); CHECK(InfoMask(27) == 27);
    CHECK(INFO_DEF == 27 && (INFO_DEF & INFO_PWD) == 0);                                  // пароль по умолчанию выключен
    CHECK(!InfoDyn(0)); CHECK(!InfoDyn(INFO_LOGIN | INFO_ROLE | INFO_PWD | INFO_START));
    CHECK(InfoDyn(INFO_UPTIME)); CHECK(InfoDyn(INFO_MEMP)); CHECK(InfoDyn(INFO_MEMW)); CHECK(InfoDyn(INFO_CPU)); CHECK(InfoDyn(INFO_ALL));
    CHECK(InfoCmd(INFO_LOGIN)); CHECK(InfoCmd(INFO_ROLE)); CHECK(InfoCmd(INFO_PWD)); CHECK(!InfoCmd(INFO_START | INFO_UPTIME | INFO_MEMP | INFO_MEMW | INFO_CPU)); CHECK(!InfoCmd(0));
    // ---- кольцо замеров ----
    CostRing r; CostReset(&r, 5); CHECK(r.n == 0 && r.mask == 5 && CostAvg(&r) == 0);
    CostAdd(&r, 100); CHECK(r.n == 1 && CostAvg(&r) == 100); CostAdd(&r, 200); CHECK(r.n == 2 && CostAvg(&r) == 150);
    for (int i = 0; i < COST_N; ++i) CostAdd(&r, 10);                                    // полное переполнение: старое вытеснено
    CHECK(r.n == COST_N && CostAvg(&r) == 10);
    for (int i = 0; i < 1000; ++i) CostAdd(&r, (unsigned)i);
    CHECK(r.n == COST_N && r.pos >= 0 && r.pos < COST_N);
    unsigned long long sum = 0; for (int i = 940; i < 1000; ++i) sum += (unsigned)i; CHECK(CostAvg(&r) == (unsigned)(sum / COST_N));   // ровно последние 60
    CostReset(&r, 1); CHECK(r.n == 0 && CostAvg(&r) == 0);
    CostAdd(&r, 4000000000u); CostAdd(&r, 4000000000u); CHECK(CostAvg(&r) == 4000000000u);   // без переполнения суммы
    // ---- оценка ----
    CHECK(InfoEstUs(0) == 0); CHECK(InfoEstUs(INFO_LOGIN | INFO_PWD | INFO_START) == 0);
    CHECK(InfoEstUs(INFO_UPTIME) == 100); CHECK(InfoEstUs(INFO_MEMP) == 120); CHECK(InfoEstUs(INFO_MEMW) == 120); CHECK(InfoEstUs(INFO_MEMP | INFO_MEMW) == 120);
    CHECK(InfoEstUs(INFO_CPU) == 110); CHECK(InfoEstUs(INFO_ALL) == 210); CHECK(InfoEstUs(INFO_UPTIME | INFO_LOGIN) == 100);
    // ---- текст о расходе ----
    wchar_t t[400]; CostRing q; CostReset(&q, 0);
    InfoCostText(t, 400, false, INFO_ALL, &q, 0, false); CHECK(wcsstr(t, L"Выключено") != NULL && wcsstr(t, L"ЦП") == NULL);
    InfoCostText(t, 400, true, INFO_LOGIN | INFO_ROLE, &q, 0, false);
    CHECK(wcsstr(t, L"поля не меняются") != NULL && wcsstr(t, L"не замерялась") != NULL && wcsstr(t, L"≈ +300 КБ (предварительная") != NULL && wcsstr(t, L"Выключено") == NULL);
    InfoCostText(t, 400, true, INFO_UPTIME, &q, 0, false);                               // замеров нет: оценка, 100 мкс -> 0,010
    CHECK(wcsstr(t, L"≈ 0,010% ядра") != NULL && wcsstr(t, L"предварительная оценка, замеров") != NULL && wcsstr(t, L"поля не меняются") == NULL);
    CostReset(&q, INFO_UPTIME); InfoCostText(t, 400, true, INFO_UPTIME, &q, 0, false); CHECK(wcsstr(t, L"замеров ещё нет") != NULL);   // пустое кольцо — не замер
    CostAdd(&q, 150); CostAdd(&q, 250);                      // замер при тех же полях: среднее 200 мкс -> 0,020
    InfoCostText(t, 400, true, INFO_UPTIME, &q, 0, false);
    CHECK(wcsstr(t, L"≈ 0,020% ядра по замеру за последние 2 с (200 мкс") != NULL && wcsstr(t, L"замеров ещё нет") == NULL);
    InfoCostText(t, 400, true, INFO_UPTIME | INFO_CPU, &q, 0, false);                    // поля другие: замер не годится, снова оценка
    CHECK(wcsstr(t, L"предварительная оценка, замеров") != NULL && wcsstr(t, L"по замеру") == NULL && wcsstr(t, L"≈ 0,013%") != NULL);
    InfoCostText(t, 400, true, INFO_UPTIME, &q, 412, true); CHECK(wcsstr(t, L"+412 КБ (замер).") != NULL && wcsstr(t, L"300") == NULL);
    InfoCostText(t, 400, true, INFO_LOGIN, &q, 412, true); CHECK(wcsstr(t, L"поля не меняются") != NULL && wcsstr(t, L"+412 КБ (замер).") != NULL);
    InfoCostText(t, 10, true, INFO_ALL, &q, 0, false); CHECK(lstrlenW(t) <= 9);          // маленький буфер не ломается
    printf("checks=%d fails=%d\n", checks, fails);
    return fails ? 1 : 0;
}
