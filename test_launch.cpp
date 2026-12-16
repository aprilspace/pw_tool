// Тесты чистой логики запуска аккаунтов. Блок между "// >>> LOGIC" и "// <<< LOGIC" вырезается из main.cpp
// скриптом run_tests.sh в logic_extract.inc и подключается сюда; Win32 не нужен.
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
#define FC(r) FitCount(r, DEF_CLIENT_MB)
#define TR 1800                      // резерв ОЗУ в этих тестах (числа ожиданий посчитаны под него)

static int fails = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { ++fails; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static void reset() {
    g_accN = 0; g_scanN = 0; g_perBatch = 5; g_delay = 20;
    memset(g_acc, 0, sizeof g_acc); memset(g_scan, 0, sizeof g_scan);
    memset(g_bname, 0, sizeof g_bname); memset(g_bhide, 0, sizeof g_bhide);
}
static void addAcc(const wchar_t* login, const wchar_t* file, int single = 0) {
    CopyStr(g_acc[g_accN].login, login, LA_LOGIN_LEN); CopyStr(g_acc[g_accN].file, file, LA_FILE_LEN);
    g_acc[g_accN].single = (unsigned char)single; ++g_accN;
}
static bool eqw(const wchar_t* a, const wchar_t* b) { return wcscmp(a, b) == 0; }
static int meas7(const wchar_t* s) { return lstrlenW(s) * 7; }

static void test_parse() {
    char lg[32];
    const char* ok1 = "@echo off\r\nstart ElementClient.exe startbypatcher user:vasya pwd:secret role:x\r\n";
    CHECK(ParseBat(ok1, (int)strlen(ok1), lg, 32) && !strcmp(lg, "vasya"));
    const char* ok2 = "  START elementclient.EXE STARTBYPATCHER pwd:1 user:Petya_1 \"x\"";
    CHECK(ParseBat(ok2, (int)strlen(ok2), lg, 32) && !strcmp(lg, "Petya_1"));
    const char* ok3 = "\xEF\xBB\xBFstart ElementClient.exe startbypatcher user:bom pwd:p\n";
    CHECK(ParseBat(ok3, (int)strlen(ok3), lg, 32) && !strcmp(lg, "bom"));
    const char* ok4 = "cd /d x\nrem y\n@start ElementClient.exe startbypatcher user:\"q1\" pwd:z";
    CHECK(ParseBat(ok4, (int)strlen(ok4), lg, 32));           // кавычка сразу после user: -> пустой логин
    CHECK(lg[0] == 0);
    const char* ok5 = "start ElementClient.exe startbypatcher user:abc\tpwd:z\r\n";
    CHECK(ParseBat(ok5, (int)strlen(ok5), lg, 32) && !strcmp(lg, "abc"));
    const char* no1 = "start ElementClient.exe startbypatcher user:a\r\n";            // нет pwd:
    CHECK(!ParseBat(no1, (int)strlen(no1), lg, 32));
    const char* no2 = "start ElementClient.exe startbypatcher pwd:a\r\n";             // нет user:
    CHECK(!ParseBat(no2, (int)strlen(no2), lg, 32));
    const char* no3 = "echo start ElementClient.exe startbypatcher user:a pwd:b\r\n";  // не в начале строки
    CHECK(!ParseBat(no3, (int)strlen(no3), lg, 32));
    const char* no4 = "start ElementClient.exe user:a pwd:b\r\n";                       // нет startbypatcher
    CHECK(!ParseBat(no4, (int)strlen(no4), lg, 32));
    const char* no5 = "start ElementClient.exe startbypatcher\r\nuser:a pwd:b\r\n";     // user/pwd в другой строке
    const char* no6 = "estart ElementClient.exe startbypatcher user:a pwd:b\r\n";       // посторонний символ перед start
    CHECK(!ParseBat(no6, (int)strlen(no6), lg, 32));
    CHECK(!ParseBat(no5, (int)strlen(no5), lg, 32));
    CHECK(!ParseBat("", 0, lg, 32));
    const char* lng = "start ElementClient.exe startbypatcher user:0123456789012345678901234567890123456789 pwd:z";
    CHECK(ParseBat(lng, (int)strlen(lng), lg, 32) && strlen(lg) == 31);                // обрезка по cap
    const char* cut = "start ElementClient.exe startbypatcher user:ab";                // конец данных без pwd, нет перевода строки
    CHECK(!ParseBat(cut, (int)strlen(cut), lg, 32));
    const char* cut2 = "start ElementClient.exe startbypatcher pwd:q user:ab";         // логин в самом конце буфера
    CHECK(ParseBat(cut2, (int)strlen(cut2), lg, 32) && !strcmp(lg, "ab"));
    const char* part = "start ElementClient.exe startbypatcher user:ab pwd:q";
    CHECK(!ParseBat(part, 20, lg, 32));                                                 // обрезанный буфер
}

static void test_names() {
    CHECK(IsBatName(L"a.bat")); CHECK(IsBatName(L"Acc 1.BAT")); CHECK(IsBatName(L"абв.bat"));
    CHECK(!IsBatName(L".bat")); CHECK(!IsBatName(L"a.batx")); CHECK(!IsBatName(L"a.cmd"));
    CHECK(!IsBatName(L"..\\a.bat")); CHECK(!IsBatName(L"x/a.bat")); CHECK(!IsBatName(L"C:a.bat"));
    CHECK(!IsBatName(L"a|b.bat")); CHECK(!IsBatName(L""));
    wchar_t big[100]; for (int i = 0; i < 99; ++i) big[i] = L'a'; big[99] = 0; wcscpy(big + 90, L"12345.bat");
    CHECK(!IsBatName(big));
    wchar_t ok63[64]; for (int i = 0; i < 59; ++i) ok63[i] = L'a'; wcscpy(ok63 + 59, L".bat");
    CHECK(IsBatName(ok63)); wchar_t b64[65]; for (int i = 0; i < 60; ++i) b64[i] = L'a'; wcscpy(b64 + 60, L".bat");
    CHECK(!IsBatName(b64));
    CHECK(CmpNoCase(L"abc", L"ABC") == 0); CHECK(CmpNoCase(L"a", L"b") < 0); CHECK(CmpNoCase(L"b", L"A") > 0);
    CHECK(CmpNoCase(L"a", L"ab") < 0);
}

static void test_batches() {
    reset();
    CHECK(BatchTotal() == 0); CHECK(BatchOfIdx(0) == -1);
    wchar_t l[8], f[16];
    for (int i = 0; i < 12; ++i) { swprintf(l, 8, L"u%d", i); swprintf(f, 16, L"a%02d.bat", i); addAcc(l, f); }
    g_perBatch = 5;
    CHECK(BatchTotal() == 3);
    CHECK(BatchOfIdx(0) == 0 && BatchOfIdx(4) == 0 && BatchOfIdx(5) == 1 && BatchOfIdx(9) == 1 && BatchOfIdx(10) == 2 && BatchOfIdx(11) == 2);
    CHECK(BatchOfIdx(12) == -1 && BatchOfIdx(-1) == -1);
    int m[MAX_ACC];
    CHECK(BatchMembers(0, m) == 5 && m[0] == 0 && m[4] == 4);
    CHECK(BatchMembers(2, m) == 2 && m[0] == 10 && m[1] == 11);
    CHECK(BatchMembers(3, m) == 0);
    g_acc[2].single = 1;                                     // отдельный: пачки сдвигаются, он сам вне пачек
    CHECK(BatchOfIdx(2) == -1); CHECK(BatchTotal() == 3);    // 11 обычных -> 3 пачки
    CHECK(BatchMembers(0, m) == 5 && m[0] == 0 && m[1] == 1 && m[2] == 3 && m[4] == 5);
    CHECK(BatchMembers(2, m) == 1 && m[0] == 11);
    CHECK(AllBatchIdx(m) == 11 && m[2] == 3);
    g_perBatch = 1; CHECK(BatchTotal() == 11); CHECK(BatchOfIdx(11) == 10);
    g_perBatch = 32; CHECK(BatchTotal() == 1);
    g_perBatch = 0; CHECK(BatchTotal() == 11);               // защита от нуля
    g_perBatch = -5; CHECK(BatchOfIdx(0) == 0);
    reset(); g_perBatch = 5;
    for (int i = 0; i < 64; ++i) { swprintf(f, 16, L"b%02d.bat", i); addAcc(L"x", f); }
    CHECK(BatchTotal() == 13); CHECK(BatchMembers(12, m) == 4);
    g_perBatch = 1; CHECK(BatchTotal() == 64); CHECK(BatchMembers(63, m) == 1 && m[0] == 63);
    reset(); addAcc(L"a", L"a.bat", 1); addAcc(L"b", L"b.bat", 1);
    CHECK(BatchTotal() == 0); CHECK(AllBatchIdx(m) == 0);
}

static void test_edit() {
    reset();
    addAcc(L"a", L"a.bat"); addAcc(L"b", L"b.bat"); addAcc(L"c", L"c.bat", 1);
    CHECK(AccMove(1, -1)); CHECK(eqw(g_acc[0].login, L"b") && eqw(g_acc[1].login, L"a") && eqw(g_acc[1].file, L"a.bat"));
    CHECK(!AccMove(3, -1)); CHECK(!AccMove(0, -1)); CHECK(!AccMove(2, 1)); CHECK(!AccMove(5, 1)); CHECK(!AccMove(-1, 1));
    CHECK(AccMove(1, 1)); CHECK(eqw(g_acc[2].login, L"a") && g_acc[1].single == 1 && g_acc[2].single == 0);
    AccDel(1); CHECK(g_accN == 2 && eqw(g_acc[1].login, L"a"));
    AccDel(7); AccDel(-1); CHECK(g_accN == 2);
    AccDel(0); AccDel(0); CHECK(g_accN == 0); AccDel(0); CHECK(g_accN == 0);
}

static void test_scan_merge() {
    reset();
    ScanAdd(L"c.bat", L"cc"); ScanAdd(L"A.bat", L"aa"); ScanAdd(L"b.bat", L"b|b"); ScanAdd(L"bad.txt", L"x"); ScanAdd(L"..\\z.bat", L"z");
    CHECK(g_scanN == 3);
    CHECK(eqw(g_scan[0].file, L"A.bat") && eqw(g_scan[1].file, L"b.bat") && eqw(g_scan[2].file, L"c.bat"));
    CHECK(eqw(g_scan[1].login, L"b_b"));                      // '|' в логине заменён
    CHECK(MergeScan(false) == 3 && g_accN == 3 && eqw(g_acc[0].file, L"A.bat") && g_acc[0].single == 0);
    // повторное слияние: ничего нового, логин обновляется, порядок и флаги не трогаются
    g_acc[1].single = 1; AccMove(2, -1);                      // порядок: A, c, b(single)? проверяем сохранение
    CopyStr(g_scan[0].login, L"NEW", LA_LOGIN_LEN);
    CHECK(MergeScan(false) == 0 && g_accN == 3 && eqw(g_acc[0].login, L"NEW"));
    CHECK(eqw(g_acc[1].file, L"c.bat") && eqw(g_acc[2].file, L"b.bat") && g_acc[2].single == 1);
    // новый батник дописывается в конец
    ScanAdd(L"d.bat", L"dd");
    CHECK(MergeScan(false) == 1 && g_accN == 4 && eqw(g_acc[3].file, L"d.bat"));
    // prune: оставляем только найденные
    g_scanN = 0; ScanAdd(L"c.bat", L"c2"); ScanAdd(L"x.bat", L"xx");
    CHECK(MergeScan(true) == 1);
    CHECK(g_accN == 2 && eqw(g_acc[0].file, L"c.bat") && eqw(g_acc[1].file, L"x.bat") && eqw(g_acc[0].login, L"c2"));
    // prune при пустом результате очищает список; без prune — нет
    g_scanN = 0; CHECK(MergeScan(false) == 0 && g_accN == 2); CHECK(MergeScan(true) == 0 && g_accN == 0);
    // переполнение
    reset(); wchar_t f[16];
    for (int i = 0; i < 100; ++i) { swprintf(f, 16, L"f%03d.bat", i); ScanAdd(f, L"u"); }
    CHECK(g_scanN == MAX_ACC); CHECK(MergeScan(false) == MAX_ACC && g_accN == MAX_ACC);
    ScanAdd(L"zzz.bat", L"u");   // g_scanN полон, не добавится
    CHECK(MergeScan(false) == 0 && g_accN == MAX_ACC);
    // полный список: новый батник не добавляется и ничего не портит
    reset(); for (int i = 0; i < MAX_ACC; ++i) { wchar_t f[16]; swprintf(f, 16, L"e%02d.bat", i); addAcc(L"u", f); }
    ScanAdd(L"new.bat", L"nn"); CHECK(MergeScan(false) == 0 && g_accN == MAX_ACC && eqw(g_acc[MAX_ACC - 1].file, L"e63.bat"));
    // регистр
    reset(); addAcc(L"a", L"Acc.BAT"); g_scanN = 0; ScanAdd(L"acc.bat", L"q");
    CHECK(MergeScan(false) == 0 && g_accN == 1 && eqw(g_acc[0].login, L"q"));
}

static void test_ini() {
    Acc a; wchar_t v[LA_LBL];
    reset(); addAcc(L"vasya", L"acc 1.bat", 1);
    CHECK(AccToValue(g_acc[0], v, LA_LBL) && eqw(v, L"1|vasya|acc 1.bat"));
    CHECK(ParseAccValue(v, a) && a.single == 1 && eqw(a.login, L"vasya") && eqw(a.file, L"acc 1.bat"));
    CHECK(ParseAccValue(L"0||x.bat", a) && a.login[0] == 0 && a.single == 0);
    CHECK(!ParseAccValue(L"3|a|x.bat", a)); CHECK(!ParseAccValue(L"/|a|x.bat", a)); CHECK(!ParseAccValue(L"0a|x.bat", a));
    CHECK(ParseAccValue(L"2|zz|y.bat", a) && a.single == 2 && eqw(a.login, L"zz") && eqw(a.file, L"y.bat"));
    CHECK(ParseAccValue(L"1|zz|y.bat", a) && a.single == 1); CHECK(ParseAccValue(L"0|zz|y.bat", a) && a.single == 0);
    reset(); addAcc(L"x", L"a.bat", 2); CHECK(AccToValue(g_acc[0], v, LA_LBL) && eqw(v, L"2|x|a.bat"));
    g_acc[0].single = 3; CHECK(AccToValue(g_acc[0], v, LA_LBL) && eqw(v, L"0|x|a.bat"));
    g_acc[0].single = 7; CHECK(AccToValue(g_acc[0], v, LA_LBL) && eqw(v, L"0|x|a.bat"));
    g_acc[0].single = 0; CHECK(AccToValue(g_acc[0], v, LA_LBL) && eqw(v, L"0|x|a.bat")); CHECK(!ParseAccValue(L"", a));
    CHECK(!ParseAccValue(L"0|a", a)); CHECK(!ParseAccValue(L"0|a|", a));
    CHECK(!ParseAccValue(L"0|a|..\\evil.bat", a)); CHECK(!ParseAccValue(L"0|a|C:\\evil.exe", a));
    CHECK(!ParseAccValue(L"0|a|evil.exe", a)); CHECK(!ParseAccValue(L"0|a|x/y.bat", a));
    CHECK(!ParseAccValue(L"0|0123456789012345678901234567890123456789|x.bat", a));   // логин длиннее записи
    // батч
    reset(); g_bhide[3] = 1; CopyStr(g_bname[3], L"Основа", LA_NAME_LEN);
    CHECK(BatchToValue(3, v, LA_LBL) && eqw(v, L"1|Основа"));
    g_bhide[3] = 0; g_bname[3][0] = 0;
    CHECK(ParseBatchValue(v, 3) && g_bhide[3] == 1 && eqw(g_bname[3], L"Основа"));
    CHECK(ParseBatchValue(L"0|", 4) && g_bhide[4] == 0 && g_bname[4][0] == 0);
    CHECK(!ParseBatchValue(L"x|a", 5)); CHECK(!ParseBatchValue(L"0|a", 64)); CHECK(!ParseBatchValue(L"0|a", -1));
    CHECK(ParseBatchValue(L"0|0123456789012345678901234567890123", 6) && lstrlenW(g_bname[6]) == LA_NAME_LEN - 1);
    wchar_t k[12]; KeyNum(k, L'a', 12); CHECK(eqw(k, L"a12")); KeyNum(k, L'b', 1); CHECK(eqw(k, L"b1"));
    wchar_t n[12]; CHECK(UtoW(n, 0) == 1 && eqw(n, L"0")); CHECK(UtoW(n, 4294967295u) == 10 && eqw(n, L"4294967295"));
}

static void test_three_state() {
    reset(); g_perBatch = 2;
    for (int i = 0; i < 6; ++i) { wchar_t f[16]; swprintf(f, 16, L"t%d.bat", i); addAcc(L"u", f); }
    g_acc[1].single = 1; g_acc[3].single = 2;                // 1 — вне пачек, 3 — отдельно, но и в пачке
    CHECK(AccInBatches() == 5); CHECK(BatchTotal() == 3);
    CHECK(BatchOfIdx(1) == -1); CHECK(BatchOfIdx(3) == 1); CHECK(BatchOfIdx(0) == 0 && BatchOfIdx(2) == 0 && BatchOfIdx(4) == 1 && BatchOfIdx(5) == 2);
    int m[MAX_ACC];
    CHECK(BatchMembers(1, m) == 2 && m[0] == 3 && m[1] == 4);
    CHECK(BatchMembers(0, m) == 2 && m[0] == 0 && m[1] == 2);
    CHECK(AllBatchIdx(m) == 5 && m[0] == 0 && m[1] == 2 && m[2] == 3 && m[3] == 4 && m[4] == 5);
    CHECK(InBatch(g_acc[0]) && !InBatch(g_acc[1]) && InBatch(g_acc[3]));
    // слияние не трогает режим записи
    ScanAdd(L"t3.bat", L"nn"); MergeScan(false); CHECK(g_acc[3].single == 2 && g_acc[1].single == 1);
    reset(); CHECK(AccInBatches() == 0);
}

#define PL(by, cpus, tot, av, ld, dk, T, ac, cm, rm, dm, pp) PlanLaunch(by, cpus, tot, av, ld, dk, T, ac, cm, rm, dm, pp)

static void test_plan() {
    // CpuCap: (процессор - 50) / нагрузка окна, не меньше 1, HDD не больше 2
    CHECK(CpuCap(400, 100, 1) == 3); CHECK(CpuCap(400, 100, 0) == 3); CHECK(CpuCap(400, 60, 1) == 5); CHECK(CpuCap(400, 50, 1) == 7);
    CHECK(CpuCap(400, 40, 1) == 8); CHECK(CpuCap(400, 10, 1) == 8);                    // нагрузка ниже 40% считается как 40%
    CHECK(CpuCap(100, 100, 1) == 1); CHECK(CpuCap(0, 100, 1) == 1); CHECK(CpuCap(-300, 100, 1) == 1); CHECK(CpuCap(50, 100, 1) == 1);
    CHECK(CpuCap(150, 100, 1) == 1); CHECK(CpuCap(250, 100, 1) == 2); CHECK(CpuCap(800, 100, 1) == 7);
    CHECK(CpuCap(400, 100, 2) == 2); CHECK(CpuCap(100, 100, 2) == 1); CHECK(CpuCap(1600, 100, 2) == 2);
    CHECK(CpuCap(400, 800, 1) == 1); CHECK(CpuCap(400, 5000, 1) == 1);                  // нагрузка выше 800% срезается
    CHECK(CpuCap(16000, 5000, 1) == 19); CHECK(CpuCap(16000, 800, 1) == 19);              // верхняя граница нагрузки
    CHECK(CpuCap(1000000, 40, 1) == MAX_PAR); CHECK(CpuCap(400, 0, 1) == 8); CHECK(CpuCap(400, -5, 1) == 8);
    CHECK(CpuCap(4 * 100, DEF_DEMAND_PCT, 1) == 3);                                     // 4 ядра при нагрузке по умолчанию: 3, а не 4
    // DelayFromT
    CHECK(DelayFromT(45, 4) == 12); CHECK(DelayFromT(45, 2) == 23); CHECK(DelayFromT(45, 1) == 45); CHECK(DelayFromT(45, 0) == 45);
    CHECK(DelayFromT(0, 4) == MIN_DELAY_S); CHECK(DelayFromT(2, 4) == MIN_DELAY_S); CHECK(DelayFromT(600, 1) == 600); CHECK(DelayFromT(9999, 1) == 600);
    CHECK(DelayFromT(45, 6) == 8); CHECK(DelayFromT(12, 4) == 3); CHECK(DelayFromT(13, 4) == 4); CHECK(DelayFromT(-5, 1) == MIN_DELAY_S);
    CHECK(DelayFromT(1200, 4) == 150); CHECK(DelayFromT(45, 3) == 15);
    // FitCount
    CHECK(FitCount(0, 300) == 1); CHECK(FitCount(299, 300) == 1); CHECK(FitCount(300, 300) == 1); CHECK(FitCount(599, 300) == 1); CHECK(FitCount(600, 300) == 2);
    CHECK(FitCount(5400, 300) == 18); CHECK(FitCount(100000, 300) == MAX_BATCH_N); CHECK(FitCount(9600, 300) == MAX_BATCH_N); CHECK(FitCount(9300, 300) == 31);
    CHECK(FitCount(9900, 300) == MAX_BATCH_N); CHECK(FitCount(9899, 300) == 32);
    CHECK(FitCount(5400, 600) == 9); CHECK(FitCount(5400, 0) == MAX_BATCH_N); CHECK(FitCount(5400, 5400) == 1); CHECK(FitCount(599, 600) == 1);
    // BalancedN
    CHECK(BalancedN(10, 17) == 10); CHECK(BalancedN(10, 8) == 5); CHECK(BalancedN(64, 32) == 32); CHECK(BalancedN(33, 32) == 17);
    CHECK(BalancedN(0, 7) == 7); CHECK(BalancedN(5, 0) == 1); CHECK(BalancedN(5, 100) == 5); CHECK(BalancedN(7, 3) == 3);
    CHECK(BalancedN(13, 4) == 4); CHECK(BalancedN(12, 5) == 4); CHECK(BalancedN(100, 40) == 25); CHECK(BalancedN(10, 10) == 10); CHECK(BalancedN(11, 10) == 6);
    CHECK(BalancedN(30, 4) == 4); CHECK(BalancedN(30, 5) == 5); CHECK(BalancedN(30, 15) == 15);
    // PlanLaunch, «по ПК»: ноутбук владельца (4 ядра, ~7 ГБ, 30 аккаунтов, T = 45 с). Пачка = грузящиеся + 1, а не «всё, что влезло в ОЗУ»
    Plan a, b;
    PL(false, 4, 7168, 100, 99, 1, 45, 30, DEF_CLIENT_MB, TR, DEF_DEMAND_PCT, &a);
    CHECK(a.cap == 3 && a.fit == 17 && a.n == 4 && a.delay == 15 && a.ramMb == 7168 - TR && a.cpuPct == 400);
    PL(false, 4, 7168, 5000, 0, 1, 45, 30, DEF_CLIENT_MB, TR, DEF_DEMAND_PCT, &b);    // свободная ОЗУ и загрузка «по ПК» не влияют
    CHECK(b.n == a.n && b.delay == a.delay && b.cap == a.cap && b.ramMb == a.ramMb);
    PL(false, 4, 7168, 0, 0, 1, 45, 30, DEF_CLIENT_MB, TR, 60, &a); CHECK(a.cap == 5 && a.n == 6 && a.delay == 9);        // замерено 60% ядра: грузятся 5 + ваше
    PL(false, 4, 7168, 0, 0, 1, 45, 10, DEF_CLIENT_MB, TR, DEF_DEMAND_PCT, &a); CHECK(a.n == 4 && a.delay == 15);       // 10 аккаунтов: 4+4+2
    PL(false, 4, 7168, 0, 0, 1, 45, 3, DEF_CLIENT_MB, TR, DEF_DEMAND_PCT, &a); CHECK(a.n == 3 && a.cap == 3 && a.delay == MIN_DELAY_S);   // не больше cap: все сразу
    PL(false, 4, 7168, 0, 0, 1, 45, 0, DEF_CLIENT_MB, TR, DEF_DEMAND_PCT, &a); CHECK(a.n == 4);                          // аккаунтов нет: размер по модели
    PL(false, 4, 7168, 0, 0, 2, 45, 30, DEF_CLIENT_MB, TR, DEF_DEMAND_PCT, &a); CHECK(a.cap == 2 && a.n == 3 && a.delay == 23);        // HDD
    PL(false, 4, 1000, 0, 0, 1, 45, 30, DEF_CLIENT_MB, TR, DEF_DEMAND_PCT, &a); CHECK(a.ramMb == 0 && a.fit == 1 && a.n == 1 && a.delay == MIN_DELAY_S);   // ОЗУ меньше резерва: одно окно, ждать нечего
    PL(false, 4, 7168, 0, 0, 1, 45, 30, 1000, 1800, DEF_DEMAND_PCT, &a); CHECK(a.fit == 5 && a.n == 4);                              // 5 окон по 1000 МБ: ограничивает процессор
    PL(false, 4, 3000, 0, 0, 1, 45, 30, DEF_CLIENT_MB, 1000, DEF_DEMAND_PCT, &a); CHECK(a.fit == 6 && a.n == 4);
    PL(false, 4, 2000, 0, 0, 1, 45, 30, DEF_CLIENT_MB, 1000, DEF_DEMAND_PCT, &a); CHECK(a.fit == 3 && a.cap == 3 && a.n == 3 && a.delay == MIN_DELAY_S);   // память ограничивает: n = fit
    PL(false, 4, 7168, 0, 0, 1, 45, 30, 300, 0, DEF_DEMAND_PCT, &a); CHECK(a.ramMb == 7168);
    PL(false, 4, 7168, 0, 0, 1, 45, 30, 300, -5, DEF_DEMAND_PCT, &a); CHECK(a.ramMb == 7168);
    PL(false, 4, 7168, 0, 0, 1, 45, 30, 300, 9000, DEF_DEMAND_PCT, &a); CHECK(a.ramMb == 0 && a.n == 1);
    PL(false, 0, 7168, 0, 0, 1, 45, 30, 300, 1800, DEF_DEMAND_PCT, &a); CHECK(a.cpuPct == 100 && a.cap == 1 && a.n == 2 && a.delay == 45);   // 0 ядер -> 1
    // «по нагрузке»: свободная доля ЦП и свободная ОЗУ сейчас; «всего» не важно
    PL(true, 4, 99999, 900, 50, 1, 45, 30, DEF_CLIENT_MB, TR, DEF_DEMAND_PCT, &a); CHECK(a.cpuPct == 200 && a.cap == 1 && a.ramMb == 900 && a.fit == 3 && a.n == 2 && a.delay == 45);
    PL(true, 4, 99999, 5400, 100, 1, 45, 30, DEF_CLIENT_MB, TR, DEF_DEMAND_PCT, &a); CHECK(a.cpuPct == 0 && a.cap == 1 && a.n == 2);
    PL(true, 4, 99999, 5400, 150, 1, 45, 30, DEF_CLIENT_MB, TR, DEF_DEMAND_PCT, &a); CHECK(a.cpuPct == 0);
    PL(true, 4, 99999, 5400, -50, 1, 45, 30, DEF_CLIENT_MB, TR, DEF_DEMAND_PCT, &a); CHECK(a.cpuPct == 400 && a.cap == 3);
    PL(true, 4, 0, 0, 0, 1, 45, 30, DEF_CLIENT_MB, TR, DEF_DEMAND_PCT, &a); CHECK(a.ramMb == 0 && a.fit == 1 && a.n == 1);
    // главное: на простаивающем ПК оба режима дают одну пачку и один интервал, даже когда ОЗУ «сейчас» и «по характеристикам» различаются
    PL(false, 4, 7168, 3000, 0, 1, 45, 30, DEF_CLIENT_MB, TR, DEF_DEMAND_PCT, &a);
    PL(true, 4, 7168, 3000, 0, 1, 45, 30, DEF_CLIENT_MB, TR, DEF_DEMAND_PCT, &b);
    CHECK(a.n == b.n && a.delay == b.delay && a.cap == b.cap && a.n == 4);
    PL(true, 4, 7168, 5400, 75, 1, 45, 30, DEF_CLIENT_MB, TR, DEF_DEMAND_PCT, &b); CHECK(b.n < a.n && b.cap < a.cap);       // под нагрузкой пачка меньше
    // свойства на широком переборе
    for (int by = 0; by < 2; ++by) for (int cpus = 0; cpus <= 24; cpus += 3) for (unsigned tot = 0; tot < 40000; tot += 1700)
        for (int ld = -10; ld <= 110; ld += 20) for (int dk = 0; dk < 3; ++dk) for (int T = 1; T <= 600; T += 97) for (int ac = 0; ac <= 64; ac += 9)
        for (int dm = 20; dm <= 900; dm += 220) {
            Plan p; PL(by != 0, cpus, tot, tot / 2, ld, dk, T, ac, DEF_CLIENT_MB, TR, dm, &p);
            CHECK(p.n >= 1 && p.n <= MAX_BATCH_N); CHECK(p.cap >= 1 && p.cap <= MAX_PAR);
            CHECK(p.delay >= MIN_DELAY_S && p.delay <= MAX_DELAY_S);
            if (ac > 0) CHECK(p.n <= ac);
            CHECK(p.n <= FitCount(p.ramMb, DEF_CLIENT_MB)); CHECK(p.n <= p.cap + 1);      // пачка не больше «грузящиеся + 1» и помещается в ОЗУ
            if (dk == 2) CHECK(p.cap <= 2);
            if (p.n > p.cap) CHECK(p.delay >= T / p.cap || p.delay == MAX_DELAY_S); else CHECK(p.delay == MIN_DELAY_S);
        }
    // ReserveForBuild: резерв ОЗУ по умолчанию — значения владельца: Windows 10 = 2,8 ГБ, Windows 11 = 4,4 ГБ
    CHECK(RESERVE_W10_MB == 2867 && RESERVE_W11_MB == 4506);                           // 2,8*1024 и 4,4*1024
    CHECK(ReserveForBuild(19045) == 2867); CHECK(ReserveForBuild(10240) == 2867); CHECK(ReserveForBuild(0) == 2867);
    CHECK(ReserveForBuild(21999) == 2867); CHECK(ReserveForBuild(22000) == 4506); CHECK(ReserveForBuild(22631) == 4506);
    CHECK(ReserveForBuild(26100) == 4506); CHECK(ReserveForBuild(4294967295u) == 4506);
    // «По ПК» не зависит от текущей нагрузки, «По нагрузке» при нулевой нагрузке даёт то же самое
    for (int cpus = 1; cpus <= 16; cpus += 3) for (unsigned tot = 2000; tot <= 33000; tot += 2300) for (int rs = 0; rs <= 6000; rs += 1500)
        for (int dk = 0; dk < 3; ++dk) for (int T = 5; T <= 300; T += 59) for (int ac = 0; ac <= 40; ac += 13) for (int dm = 40; dm <= 400; dm += 120)
        for (int cm = 150; cm <= 900; cm += 250) {
            Plan x, y, z;
            PL(false, cpus, tot, 123, 77, dk, T, ac, cm, rs, dm, &x);                       // «чужая» нагрузка и свободная ОЗУ — любые
            PL(false, cpus, tot, 9999, 0, dk, T, ac, cm, rs, dm, &y);
            CHECK(x.n == y.n && x.delay == y.delay && x.cap == y.cap && x.fit == y.fit && x.ramMb == y.ramMb && x.cpuPct == y.cpuPct);
            unsigned avail = tot > (unsigned)rs ? tot - (unsigned)rs : 0;                    // свободно ровно «всё минус резерв», ЦП свободен
            PL(true, cpus, 1, avail, 0, dk, T, ac, cm, 0, dm, &z);
            CHECK(x.n == z.n && x.delay == z.delay && x.cap == z.cap && x.fit == z.fit);
        }
    // ReserveFromMeasure: занято минус окна игры плюс запас
    CHECK(ReserveFromMeasure(7168, 4000, 300) == 3168); CHECK(ReserveFromMeasure(7168, 4000, 3168) == 300); CHECK(ReserveFromMeasure(7168, 4000, 3167) == 301);
    CHECK(ReserveFromMeasure(7168, 7168, 0) == 300); CHECK(ReserveFromMeasure(4000, 5000, 0) == 300); CHECK(ReserveFromMeasure(7168, 4000, 5000) == 300);
    CHECK(ReserveFromMeasure(0, 0, 0) == 300); CHECK(ReserveFromMeasure(40000, 0, 0) == MAX_RESERVE_MB);
    // DemandPct: нагрузка клиента за время загрузки; расхождение с секундомером — замер недостоверен
    const unsigned long long S = 10000000ULL;                                                  // 1 с в единицах по 100 нс
    CHECK(DemandPct(45 * S, 45 * S, 45 * S) == 100); CHECK(DemandPct(27 * S, 45 * S, 45 * S) == 60); CHECK(DemandPct(90 * S, 45 * S, 45 * S) == 200);
    CHECK(DemandPct(1 * S, 45 * S, 45 * S) == MIN_DEMAND_PCT); CHECK(DemandPct(0, 45 * S, 45 * S) == MIN_DEMAND_PCT);
    CHECK(DemandPct(900 * S, 45 * S, 45 * S) == MAX_DEMAND_PCT);
    CHECK(DemandPct(45 * S, 43 * S, 45 * S) == 104);                                          // процесс создан чуть позже кнопки: допустимо
    CHECK(DemandPct(45 * S, 48 * S, 45 * S) != -1);
    CHECK(DemandPct(45 * S, 200 * S, 45 * S) == -1);                                          // окно жило гораздо дольше секундомера (было открыто раньше)
    CHECK(DemandPct(45 * S, 10 * S, 45 * S) == -1);
    CHECK(DemandPct(10 * S, 7 * S, 5 * S) != -1); CHECK(DemandPct(10 * S, 9 * S, 5 * S) == -1);   // короткий замер: допуск не меньше 3 с
    CHECK(DemandPct(S, 2 * S, S / 2) == -1); CHECK(DemandPct(S / 4, S / 2, 2 * S) == -1); CHECK(DemandPct(20 * S, 13 * S, 10 * S) != -1);   // границы проверок
    CHECK(DemandPct(45 * S, 0, 45 * S) == -1); CHECK(DemandPct(45 * S, 45 * S, 0) == -1); CHECK(DemandPct(S / 2, S / 2, S / 2) == -1);   // короче 1 с
    CHECK(DemandPct(100 * S, 240 * S, 240 * S) == 41);                                         // допуск 25%: 240 против 300 с — ещё можно
    CHECK(DemandPct(100 * S, 240 * S, 300 * S) != -1); CHECK(DemandPct(100 * S, 240 * S, 330 * S) == -1);
    CHECK(DemandPct(20 * S, 10 * S, 12 * S) == 200); CHECK(DemandPct(20 * S, 10 * S, 13 * S) == 200); CHECK(DemandPct(20 * S, 10 * S, 14 * S) == -1);   // допуск: четверть времени, не меньше 3 с
    // LaunchGate: фактическое состояние решает, можно ли запускать следующее окно
    CHECK(LaunchGate(true, 3, 4, 5000, 300) == GATE_OK); CHECK(LaunchGate(true, 4, 4, 5000, 300) == GATE_FULL); CHECK(LaunchGate(true, 9, 4, 5000, 300) == GATE_FULL);
    CHECK(LaunchGate(false, 9, 4, 5000, 300) == GATE_OK);                                      // одна пачка / один аккаунт: число открытых не ограничено
    CHECK(LaunchGate(false, 3, 4, 555, 300) == GATE_RAM); CHECK(LaunchGate(false, 3, 4, 556, 300) == GATE_OK);   // нужно «память окна + запас»
    CHECK(LaunchGate(true, 3, 4, 100, 300) == GATE_RAM); CHECK(LaunchGate(true, 4, 4, 100, 300) == GATE_FULL);   // «все закрыть» важнее памяти
    CHECK(LaunchGate(false, 0, 4, 0, 300) == GATE_OK); CHECK(LaunchGate(true, 0, 4, 10, 300) == GATE_OK);       // открытых нет: ждать нечего, не зависаем
    CHECK(LaunchGate(true, 0, 0, 5000, 300) == GATE_OK); CHECK(LaunchGate(true, 1, 0, 5000, 300) == GATE_FULL); // лимит < 1 считается как 1
    CHECK(LaunchGate(false, 2, 4, 400, 0) == GATE_OK); CHECK(LaunchGate(false, 2, 4, 256, 0) == GATE_RAM);
    // сценарий очереди «все пачки»: 30 аккаунтов, одновременно не больше 4; пользователь закрывает окно через 70 с после запуска (F12).
    // Моделируем секунду за секундой тот же алгоритм, что в LaunchStep: интервал + LaunchGate по фактическому числу окон и свободной ОЗУ.
    for (int lim = 1; lim <= 8; lim += 1) for (int delayS = 1; delayS <= 20; delayS += 7) for (int hold = 20; hold <= 120; hold += 50) {
        const int N = 30; const unsigned freeTotal = 3200; const int cm = 300;
        int started = 0, running = 0, maxRun = 0, lastStart = -1000, closeAt[64]; int t = 0; bool ramViolation = false;
        for (t = 0; t < 20000 && (started < N || running > 0); ++t) {
            for (int i = 0; i < started; ++i) if (closeAt[i] == t) --running;                // закрытие окна
            if (started < N && t - lastStart >= delayS) {
                int rn = running + ((started > 0 && t - lastStart < 3) ? 1 : 0);          // как в LaunchStep: недавно запущенное окно считаем
                unsigned avail = freeTotal > (unsigned)(running * cm) ? freeTotal - (unsigned)(running * cm) : 0;
                if (LaunchGate(true, rn, lim, avail, cm) == GATE_OK) {
                    if (running > 0 && avail < (unsigned)cm + LOW_MARGIN_MB) ramViolation = true;
                    closeAt[started++] = t + hold; ++running; lastStart = t;
                    if (running > maxRun) maxRun = running;
                }
            }
        }
        CHECK(started == N); CHECK(running == 0); CHECK(maxRun <= lim); CHECK(!ramViolation);
        if (hold >= lim * delayS + 5) CHECK(maxRun == lim);                                  // место используется полностью, очередь не простаивает
        CHECK(maxRun * cm <= (int)freeTotal);                                               // физически поместилось
    }
    // секундомер
    wchar_t t[24];
    FmtTime(t, 24, 0); CHECK(eqw(t, L"0:00.0")); FmtTime(t, 24, 59999); CHECK(eqw(t, L"0:59.9")); FmtTime(t, 24, 60000); CHECK(eqw(t, L"1:00.0"));
    FmtTime(t, 24, 125400); CHECK(eqw(t, L"2:05.4")); FmtTime(t, 24, 3600000); CHECK(eqw(t, L"60:00.0")); FmtTime(t, 24, 9100); CHECK(eqw(t, L"0:09.1"));
    FmtTime(t, 4, 125400); CHECK(lstrlenW(t) <= 3);
    CHECK(SecFromMs(0) == 1); CHECK(SecFromMs(499) == 1); CHECK(SecFromMs(1499) == 1); CHECK(SecFromMs(1500) == 2); CHECK(SecFromMs(44600) == 45);
    CHECK(SecFromMs(700000) == MAX_LOAD_S); CHECK(SecFromMs(4000000000u) == MAX_LOAD_S); CHECK(SecFromMs(600000) == 600); CHECK(SecFromMs(3600001u) == MAX_LOAD_S); CHECK(SecFromMs(4294967295u) == MAX_LOAD_S);
    // подпись пачки: название сохраняет и список логинов
    reset(); wchar_t pre[64];
    BatchPrefix(0, pre, 64); CHECK(eqw(pre, L"Пачка 1: "));
    CopyStr(g_bname[2], L"A&B", LA_NAME_LEN); BatchPrefix(2, pre, 64); CHECK(eqw(pre, L"A&&B: "));
    BatchPrefix(3, pre, 64); CHECK(eqw(pre, L"Пачка 4: ")); BatchPrefix(-1, pre, 64); CHECK(eqw(pre, L"Пачка 0: ")); BatchPrefix(MAX_ACC, pre, 64); CHECK(eqw(pre, L"Пачка 65: "));
    BatchPrefix(2, pre, 4); CHECK(lstrlenW(pre) <= 3);
    wchar_t lg[32], out[LA_LBL]; (void)lg;
    addAcc(L"alpha", L"x0.bat"); addAcc(L"beta", L"x1.bat"); addAcc(L"gamma", L"x2.bat");
    int idx[3] = { 0, 1, 2 }; CopyStr(g_bname[0], L"Основа", LA_NAME_LEN);
    BatchPrefix(0, pre, 64); FitLogins(out, LA_LBL, pre, idx, 3, 10000, meas7); CHECK(eqw(out, L"Основа: alpha, beta, gamma"));
    FitLogins(out, LA_LBL, pre, idx, 3, 1, meas7); CHECK(eqw(out, L"Основа: alpha, …"));
}

static void test_fit() {
    reset();
    const wchar_t* names[] = { L"alpha", L"beta", L"gamma&x", L"delta", L"eps" };
    for (int i = 0; i < 5; ++i) { wchar_t f[16]; swprintf(f, 16, L"n%d.bat", i); addAcc(names[i], f); }
    int idx[5] = { 0, 1, 2, 3, 4 }; wchar_t out[LA_LBL];
    FitLogins(out, LA_LBL, L"Пачка 1: ", idx, 5, 10000, meas7);
    CHECK(eqw(out, L"Пачка 1: alpha, beta, gamma&&x, delta, eps"));
    FitLogins(out, LA_LBL, L"P: ", idx, 5, 7 * 20, meas7);
    CHECK(wcsstr(out, L"…") != NULL && wcsstr(out, L"alpha") != NULL);
    CHECK(meas7(out) <= 7 * 20 + 7 * 3);                       // итоговая подпись не намного шире лимита
    FitLogins(out, LA_LBL, L"P: ", idx, 5, 1, meas7);          // ничего не влезает: первый логин всё равно есть
    CHECK(eqw(out, L"P: alpha, …"));
    FitLogins(out, LA_LBL, L"P: ", idx, 1, 1, meas7);
    CHECK(eqw(out, L"P: alpha"));
    FitLogins(out, LA_LBL, L"P: ", idx, 2, 7 * 17, meas7);     // "P: alpha, beta" = 14 симв.
    CHECK(eqw(out, L"P: alpha, beta"));
    FitLogins(out, LA_LBL, L"P: ", idx, 2, 1, meas7);          // последний не влез: многоточие обязательно
    CHECK(eqw(out, L"P: alpha, …"));
    FitLogins(out, LA_LBL, L"P: ", idx, 5, 7 * 14, meas7);     // «P: alpha, beta» влезает, но с «, …» уже нет
    CHECK(eqw(out, L"P: alpha, …"));
    // монотонность: больше ширина -> не меньше логинов
    int prev = 0;
    for (int w = 10; w < 400; w += 10) { FitLogins(out, LA_LBL, L"P: ", idx, 5, w, meas7); int cnt = 0; for (wchar_t* p = out; *p; ++p) if (*p == L',') ++cnt;
        CHECK(cnt >= prev - 0); prev = cnt; }
    // «в игре» в подписи пачки
    reset(); for (int i = 0; i < 5; ++i) { wchar_t f[16]; swprintf(f, 16, L"n%d.bat", i); addAcc(names[i], f); }
    memset(g_inGame, 0, sizeof g_inGame); MarkInGame(L""); CHECK(!g_inGame[0] && !g_inGame[1]);
    MarkInGame(L"BETA"); CHECK(!g_inGame[0] && g_inGame[1] && !g_inGame[2]); MarkInGame(L"nobody"); CHECK(!g_inGame[2]);
    FitLogins(out, LA_LBL, L"P: ", idx, 5, 10000, meas7); CHECK(eqw(out, L"P: alpha, beta (в игре), gamma&&x, delta, eps"));
    addAcc(L"BETA", L"n9.bat"); MarkInGame(L"beta"); CHECK(g_inGame[5]);                  // два аккаунта с одним логином
    memset(g_inGame, 0, sizeof g_inGame);
    FitLogins(out, LA_LBL, L"P: ", idx, 5, 10000, meas7); CHECK(eqw(out, L"P: alpha, beta, gamma&&x, delta, eps"));
    // длинные логины не ломают буфер
    reset(); wchar_t lg[32]; for (int i = 0; i < 31; ++i) lg[i] = L'W'; lg[31] = 0;
    for (int i = 0; i < 20; ++i) { wchar_t f[16]; swprintf(f, 16, L"w%d.bat", i); addAcc(lg, f); }
    int idx2[20]; for (int i = 0; i < 20; ++i) idx2[i] = i;
    FitLogins(out, LA_LBL, L"Пачка 12: ", idx2, 20, 100000, meas7);
    CHECK(lstrlenW(out) < LA_LBL);
    wchar_t e[LA_LBL]; e[0] = 0; EscAmp(e, 5, L"a&b&c"); CHECK(lstrlenW(e) <= 4);
}


static void test_marks() {
    // DaySerial
    CHECK(DaySerial(1970, 1, 1) == 0); CHECK(DaySerial(2000, 3, 1) == 11017); CHECK(DaySerial(2026, 12, 3) == 20790);
    CHECK(DaySerial(2024, 3, 1) - DaySerial(2024, 2, 28) == 2); CHECK(DaySerial(2025, 3, 1) - DaySerial(2025, 2, 28) == 1);
    CHECK(DaySerial(2027, 1, 1) - DaySerial(2026, 12, 31) == 1); CHECK(DaySerial(1969, 12, 31) == -1); CHECK(DaySerial(0, 1, 1) == -719528); CHECK(DaySerial(0, 3, 1) == -719528 + 60);
    // сброс по расписанию 00:01 (минута 1)
    int d = 20790;
    CHECK(ResetSched(d, 0, 1) == d - 1); CHECK(ResetSched(d, 1, 1) == d); CHECK(ResetSched(d, 1439, 1) == d);
    CHECK(!ResetDue(d, 0, 1, d - 1)); CHECK(ResetDue(d, 1, 1, d - 1)); CHECK(!ResetDue(d, 1, 1, d)); CHECK(!ResetDue(d, 700, 1, d));
    CHECK(!ResetDue(d, 700, 1, d + 5));                        // часы переведены назад: не сбрасываем
    CHECK(ResetDue(d, 700, 1, d - 2));                         // пропущенный: программа не работала несколько суток
    CHECK(ResetDue(d + 3, 5, 1, d)); CHECK(!ResetDue(d, 1380, 1380 + 0, d)); CHECK(ResetDue(d, 1380, 1380, d - 1));
    CHECK(!ResetDue(d, 1379, 1380, d - 1));                    // 22:59 при сбросе в 23:00: вчерашний уже был
    // ParseHM / FmtHM
    CHECK(ParseHM(L"00:01") == 1); CHECK(ParseHM(L"0:01") == 1); CHECK(ParseHM(L"23:59") == 1439); CHECK(ParseHM(L"7.05") == 425);
    CHECK(ParseHM(L"24:00") == -1); CHECK(ParseHM(L"12:60") == -1); CHECK(ParseHM(L"12:5") == -1); CHECK(ParseHM(L"") == -1);
    CHECK(ParseHM(L"1230") == -1); CHECK(ParseHM(L"12:30x") == -1); CHECK(ParseHM(L"ab:cd") == -1); CHECK(ParseHM(L"123:00") == -1);
    wchar_t hm[8]; FmtHM(hm, 8, 1); CHECK(eqw(hm, L"00:01")); FmtHM(hm, 8, 1439); CHECK(eqw(hm, L"23:59")); FmtHM(hm, 8, 725); CHECK(eqw(hm, L"12:05"));
    FmtHM(hm, 8, -3); CHECK(eqw(hm, L"00:00")); FmtHM(hm, 8, 5000); CHECK(eqw(hm, L"00:00"));
    // отметки аккаунтов и пачек
    reset(); g_doneN = 0;
    for (int i = 0; i < 6; ++i) { wchar_t f[16]; swprintf(f, 16, L"m%d.bat", i); addAcc(L"u", f); }
    g_perBatch = 3;
    CHECK(!BatchDone(0)); CHECK(DoneAdd(L"m0.bat")); CHECK(!DoneAdd(L"M0.BAT")); CHECK(AccDone(0) && !AccDone(1));
    CHECK(DoneAdd(L"m1.bat")); CHECK(!BatchDone(0)); CHECK(DoneAdd(L"m2.bat")); CHECK(BatchDone(0) && !BatchDone(1));
    CHECK(!BatchDone(7)); CHECK(!AccDone(-1) && !AccDone(99)); CHECK(!DoneAdd(L""));
    g_acc[1].single = 1;                                        // вне пачек: пачка 0 теперь из m0, m2, m3
    CHECK(!BatchDone(0)); CHECK(AccDone(1));
    g_acc[1].single = 0; DoneClear(); CHECK(g_doneN == 0 && !AccDone(0) && !BatchDone(0));
    CHECK(AccByFile(L"M3.bat") == 3 && AccByFile(L"zz.bat") == -1);
    // переполнение: устаревшие отметки вычищаются
    DoneClear(); for (int i = 0; i < MAX_ACC; ++i) { wchar_t f[16]; swprintf(f, 16, L"old%02d.bat", i); CHECK(DoneAdd(f)); }
    CHECK(g_doneN == MAX_ACC); CHECK(DoneAdd(L"m4.bat") && g_doneN == 1 && AccDone(4));
    // статистика
    Hist h; h.n = 0; h.pos = 0; for (int i = 0; i < HIST_N; ++i) h.v[i] = 0;
    CHECK(HistAvg(&h) == 0); CHECK(!HistAdd(&h, 2)); CHECK(!HistAdd(&h, MAX_SAMPLE_S + 1)); CHECK(h.n == 0);
    CHECK(HistAdd(&h, 100)); CHECK(HistAdd(&h, 200)); CHECK(h.n == 2 && HistAvg(&h) == 150);
    CHECK(HistAdd(&h, MIN_SAMPLE_S)); CHECK(HistAdd(&h, MAX_SAMPLE_S));
    for (int i = 0; i < 100; ++i) HistAdd(&h, 60);
    CHECK(h.n == HIST_N && HistAvg(&h) == 60 && h.pos >= 0 && h.pos < HIST_N);
    // прогноз
    Fc f;
    FcCalc(0, 0, 0, 3, 10, &f); CHECK(f.few && f.win == DEF_WIN_S && f.batch == 3 * DEF_WIN_S && f.sess == 10 * DEF_WIN_S);   // замеров нет: оценка
    FcCalc(120, 10, 0, 3, 10, &f); CHECK(!f.few && f.win == 120 && f.batch == 360 && f.sess == 1200);
    FcCalc(120, HIST_MIN_N, 30, 1, 1, &f); CHECK(!f.few && f.win == 90 && f.batch == 90 && f.sess == 90);
    FcCalc(120, HIST_MIN_N - 1, 30, 1, 1, &f); CHECK(f.few);
    FcCalc(120, 9, 500, 2, 5, &f); CHECK(f.win == 0 && f.batch == 120 && f.sess == 480);    // окно сидит дольше обычного
    FcCalc(120, 9, 0, 0, 0, &f); CHECK(f.win == 0 && f.batch == 0 && f.sess == 0);          // осталось 0
    FcCalc(120, 9, 10, 9, 4, &f); CHECK(f.batch == f.sess);                                 // в пачке не больше, чем в сессии
    FcCalc(120, 9, 10, 0, 4, &f); CHECK(f.batch == 0 && f.sess == 110 + 360);
}

// ---- ники: перекодировка, разбор role:, подписи, ini ----
static int encBytes(const wchar_t* s, int enc, unsigned char* by) {   // enc: 0 cp1251, 1 UTF-8, 2 cp866
    int n = 0;
    for (; *s; ++s) {
        unsigned c = (unsigned)*s;
        if (enc == 1) {
            if (c < 0x80) by[n++] = (unsigned char)c;
            else if (c < 0x800) { by[n++] = (unsigned char)(0xC0 | (c >> 6)); by[n++] = (unsigned char)(0x80 | (c & 0x3F)); }
            else { by[n++] = (unsigned char)(0xE0 | (c >> 12)); by[n++] = (unsigned char)(0x80 | ((c >> 6) & 0x3F)); by[n++] = (unsigned char)(0x80 | (c & 0x3F)); }
        } else {
            by[n++] = (unsigned char)WToByte((wchar_t)c, enc == 2);
        }
    }
    return n;
}
// как строка попадает в командную строку игры: батник в кодировке enc читает cmd.exe по кодовой странице консоли (cp866 или cp1251)
static void viaCmd(const wchar_t* nick, int enc, bool oem866, wchar_t* out) {
    unsigned char by[64];
    int n = encBytes(nick, enc, by);
    for (int i = 0; i < n; ++i) out[i] = oem866 ? Cp866ToW(by[i]) : Cp1251ToW(by[i]);
    out[n] = 0;
}

static void test_nick() {
    // таблицы и UTF-8
    CHECK(Cp866ToW(0x80) == 0x0410 && Cp866ToW(0xAF) == 0x043F && Cp866ToW(0xE0) == 0x0440 && Cp866ToW(0xEF) == 0x044F && Cp866ToW(0xF0) == 0x0401 && Cp866ToW(0xF1) == 0x0451);
    CHECK(Cp866ToW(0xCD) == 0x2550 && Cp866ToW(0xB0) == 0x2591 && Cp866ToW(0xDF) == 0x2580 && Cp866ToW(0xFF) == 0x00A0 && Cp866ToW(0x41) == L'A');
    CHECK(Cp1251ToW(0xC0) == 0x0410 && Cp1251ToW(0xFF) == 0x044F && Cp1251ToW(0xA8) == 0x0401 && Cp1251ToW(0xB8) == 0x0451 && Cp1251ToW(0x9D) == 0x045C && Cp1251ToW(0x98) == 0xFFFD && Cp1251ToW(0xB9) == 0x2116);
    CHECK(WToByte(L'Я', false) == 0xDF && WToByte(L'я', true) == 0xEF && WToByte(L'Ё', true) == 0xF0 && WToByte(L'a', true) == 'a' && WToByte(0x4E2D, false) == -1 && WToByte(0xFFFD, false) == -1);
    for (int b = 0x80; b < 0x100; ++b) {                                         // таблицы обратимы
        CHECK(WToByte(Cp866ToW((unsigned char)b), true) == b);
        if (b != 0x98) CHECK(WToByte(Cp1251ToW((unsigned char)b), false) == b);
    }
    wchar_t w[32];
    const unsigned char u1[] = { 0xD0, 0x9D, 0xD0, 0xB8, 0xD0, 0xBA };
    CHECK(Utf8ToW(u1, 6, w, 32) == 3 && eqw(w, L"Ник"));
    const unsigned char u2[] = { 'a', 0xE2, 0x82, 0xAC };
    CHECK(Utf8ToW(u2, 4, w, 32) == 2 && w[1] == 0x20AC);
    const unsigned char bad1[] = { 0xD0 }, bad2[] = { 0xC0, 0x80 }, bad3[] = { 0xED, 0xA0, 0x80 }, bad4[] = { 0xE0, 0x80, 0x80 }, bad5[] = { 0xF0, 0x9F, 0x98, 0x80 }, bad6[] = { 0xCD, 0xE8, 0xEA }, bad7[] = { 0xD0, 0x41 };
    CHECK(Utf8ToW(bad1, 1, w, 32) == -1 && Utf8ToW(bad2, 2, w, 32) == -1 && Utf8ToW(bad3, 3, w, 32) == -1 && Utf8ToW(bad4, 3, w, 32) == -1 && Utf8ToW(bad5, 4, w, 32) == -1 && Utf8ToW(bad6, 3, w, 32) == -1 && Utf8ToW(bad7, 2, w, 32) == -1);
    CHECK(Utf8ToW(u1, 6, w, 3) == -1 && Utf8ToW(u1, 6, w, 4) == 3);              // буфер мал
    // мусор / плохие символы
    CHECK(NickBad(L"Ник_1 x") == 0 && NickBad(L"═Ник") == 1 && NickBad(L"Ђ") == 1 && NickBad(L"ґіїє") == 0 && NickBad(L"\u00A0") == 1 && NickBad(L"a\u2116") == 1);
    CHECK(Cp866ToW(0xC0) == 0x2514 && Cp866ToW(0xC1) == 0x2534 && Cp866ToW(0xD9) == 0x2518 && Cp866ToW(0xFC) == 0x2116 && Cp866ToW(0xFE) == 0x25A0);
    CHECK(Cp1251ToW(0x80) == 0x0402 && Cp1251ToW(0x81) == 0x0403 && Cp1251ToW(0xA5) == 0x0490 && Cp1251ToW(0xB4) == 0x0491 && Cp1251ToW(0xAF) == 0x0407 && Cp1251ToW(0xB2) == 0x0406);
    CHECK(NickBad(L"\x01") == 1 && NickBad(L"\x7F") == 1 && NickBad(L"ёЁ") == 0 && NickBad(L"Ґґ") == 0);
    CHECK(NickPenalty(L"ник") == 0 && NickPenalty(L"эшъ") == 3 && NickPenalty(L"Ъ") == 1 && NickPenalty(L"ґ") == 3);

    // восстановление: батник в cp1251 / UTF-8 / cp866, cmd читал по cp866 (обычный случай) и по cp1251
    static const wchar_t* const nicks[] = { L"Ник", L"ник", L"Вася", L"никнейм", L"Ёжик", L"Мастер_1", L"Шухер", L"Крот", L"Игорь", L"Lord_Вася",
                                            L"Анюта", L"олег", L"тест", L"Маг", L"мама", L"Dark", L"Я", L"Эльф", L"воин", L"Щука", L"Ёё" };
    for (int e = 0; e < 3; ++e) for (int oem = 0; oem < 2; ++oem) for (unsigned k = 0; k < sizeof nicks / sizeof nicks[0]; ++k) {
        wchar_t s[64], o[64];
        viaCmd(nicks[k], e, oem == 0, s);
        RecoverNick(s, nicks[k], o, 40);                                          // ник из батника известен: всегда верно
        CHECK(eqw(o, nicks[k]));
        RecoverNick(s, L"", o, 40);                                               // без батника: должно получиться само
        if (oem == 0) CHECK(eqw(o, nicks[k]));                                    // консоль cp866 (обычный случай); при консоли cp1251 без батника часть ников неоднозначна
    }
    // без батника: ожидаемые случаи, которые обязаны восстанавливаться
    {
        static const wchar_t* const must[] = { L"Ник", L"ник", L"Вася", L"никнейм", L"Мастер_1", L"Игорь", L"Lord_Вася", L"Анюта", L"олег", L"Крот" };
        for (int e = 0; e < 2; ++e) for (unsigned k = 0; k < sizeof must / sizeof must[0]; ++k) {      // cp1251 и UTF-8 при cp866 консоли
            wchar_t s[64], o[64];
            viaCmd(must[k], e, true, s);
            RecoverNick(s, L"", o, 40);
            CHECK(eqw(o, must[k]));
        }
        for (unsigned k = 0; k < sizeof must / sizeof must[0]; ++k) {                                  // уже верная строка (cp866 в батнике): не портим
            wchar_t o[64];
            RecoverNick(must[k], L"", o, 40);
            CHECK(eqw(o, must[k]));
        }
    }
    wchar_t o[64];
    RecoverNick(L"рст", L"", o, 40); CHECK(eqw(o, L"рст"));                          // два правдоподобных варианта поровну: остаётся строка как есть
    RecoverNick(L"░═шъ", L"", o, 40); CHECK(eqw(o, L"°Ник"));                      // чистого варианта нет: берётся с наименьшим мусором
    RecoverNick(L"эшъ\u4E2D", L"", o, 40); CHECK(eqw(o, L"эшъ\u4E2D"));            // символ вне кодовых страниц: вариантов нет
    RecoverNick(L"Vasya_1", L"Другой", o, 40); CHECK(eqw(o, L"Vasya_1"));          // ASCII не трогаем (даже если ник батника другой)
    RecoverNick(L"", L"Ник", o, 40); CHECK(o[0] == 0);
    RecoverNick(L"░▒", L"Вася", o, 40); CHECK(eqw(o, L"Вася"));                    // мусор не восстановился: ник из батника
    RecoverNick(L"░▒", L"", o, 40); CHECK(eqw(o, L"░▒"));                          // и батника нет: остаётся как есть
    RecoverNick(L"═\u4E2D", L"", o, 40); CHECK(o[0] != 0);                          // символ вне кодовых страниц не ломает
    { wchar_t s[64], t[64]; viaCmd(L"никнейм", 0, true, s);
      RecoverNick(s, L"ник", o, 40); CHECK(eqw(o, L"никнейм")); }                   // батник изменили после запуска: верен ник окна, а не батника
    { wchar_t s[64]; viaCmd(L"Ник", 0, true, s); RecoverNick(s, L"", o, 4); CHECK(lstrlenW(o) <= 3); }   // маленький выход
    { wchar_t s[64]; for (int i = 0; i < 60; ++i) s[i] = 0x2550; s[60] = 0; RecoverNick(s, L"", o, 40); CHECK(lstrlenW(o) <= 39); }   // длинная строка без мусора буфера

    // ник из байтов батника
    char r[64];
    strcpy(r, "Vasya"); DecodeBatText(r, w, 24); CHECK(eqw(w, L"Vasya"));
    r[0] = 0; DecodeBatText(r, w, 24); CHECK(w[0] == 0);
    for (unsigned k = 0; k < sizeof nicks / sizeof nicks[0]; ++k) {
        unsigned char by[64];
        int n = encBytes(nicks[k], 1, by); by[n] = 0; DecodeBatText((const char*)by, w, 24); CHECK(eqw(w, nicks[k]));       // UTF-8
        n = encBytes(nicks[k], 0, by); by[n] = 0; DecodeBatText((const char*)by, w, 24);
        CHECK(eqw(w, nicks[k]));
        n = encBytes(nicks[k], 2, by); by[n] = 0; DecodeBatText((const char*)by, w, 24);
        if (!eqw(nicks[k], L"Ёё")) CHECK(eqw(w, nicks[k]));                        // «Ёё» в cp866 и «рс» в cp1251 одинаково правдоподобны
    }
    { unsigned char by[64]; int n = encBytes(L"Вася_1", 0, by); by[n] = 0; DecodeBatText((const char*)by, w, 24); CHECK(eqw(w, L"Вася_1")); }
    { unsigned char by[64]; int n = encBytes(L"Вася_1", 2, by); by[n] = 0; DecodeBatText((const char*)by, w, 24); CHECK(eqw(w, L"Вася_1")); }
    { unsigned char by[64]; int n = encBytes(L"никнейм", 0, by); by[n] = 0; DecodeBatText((const char*)by, w, 24); CHECK(eqw(w, L"никнейм")); }
    { unsigned char by[64]; int n = encBytes(L"никнейм", 2, by); by[n] = 0; DecodeBatText((const char*)by, w, 24); CHECK(eqw(w, L"никнейм")); }
    { unsigned char by[64]; int n = encBytes(L"Вася_Вася_Вася_Вася_Вася_Вася", 1, by); by[n] = 0; DecodeBatText((const char*)by, w, 8); CHECK(lstrlenW(w) <= 7); }

    // разбор role: в батнике
    char lg[32], rl[32];
    const char* b1 = "start ElementClient.exe startbypatcher user:a pwd:b role:Vasya\r\n";
    CHECK(ParseBat(b1, (int)strlen(b1), lg, 32, rl, 32) && !strcmp(lg, "a") && !strcmp(rl, "Vasya"));
    const char* b2 = "start ElementClient.exe startbypatcher role:\xCD\xE8\xEA user:a pwd:b";               // сырые байты cp1251, роль первой, без конца строки
    CHECK(ParseBat(b2, (int)strlen(b2), lg, 32, rl, 32) && !strcmp(rl, "\xCD\xE8\xEA") && !strcmp(lg, "a"));
    const char* b3 = "start ElementClient.exe startbypatcher user:a pwd:b role:\"Two Words\" x\r\n";
    CHECK(ParseBat(b3, (int)strlen(b3), lg, 32, rl, 32) && !strcmp(rl, "Two Words"));
    const char* b4 = "start ElementClient.exe startbypatcher user:a pwd:b\r\n";
    CHECK(ParseBat(b4, (int)strlen(b4), lg, 32, rl, 32) && rl[0] == 0);
    const char* b5 = "start ElementClient.exe startbypatcher user:a pwd:b xrole:Nope\r\n";               // ключ внутри слова
    CHECK(ParseBat(b5, (int)strlen(b5), lg, 32, rl, 32) && rl[0] == 0);
    const char* b6 = "start ElementClient.exe startbypatcher user:a pwd:b role:\"Unclosed\r\nnext line role:No";   // незакрытая кавычка: до конца строки
    CHECK(ParseBat(b6, (int)strlen(b6), lg, 32, rl, 32) && !strcmp(rl, "Unclosed"));
    const char* b7 = "start ElementClient.exe startbypatcher user:a pwd:b role:0123456789012345678901234567890123456789";
    CHECK(ParseBat(b7, (int)strlen(b7), lg, 32, rl, 8) && strlen(rl) == 7);                                // обрезка по cap
    const char* b8 = "start ElementClient.exe startbypatcher user:a pwd:b role:\r\nrem role:Zzz";           // пустое значение
    CHECK(ParseBat(b8, (int)strlen(b8), lg, 32, rl, 32) && rl[0] == 0);
    const char* b9 = "start ElementClient.exe startbypatcher user:a pwd:b \"role:Q\"";                    // ключ после кавычки
    CHECK(ParseBat(b9, (int)strlen(b9), lg, 32, rl, 32) && !strcmp(rl, "Q"));
    CHECK(ParseBat(b1, (int)strlen(b1), lg, 32) && !strcmp(lg, "a"));                                      // прежний вызов без ника работает
    CHECK(!ParseBat("echo hi\r\n", 9, lg, 32, rl, 32));
    CHECK(FindKeyA("a role:x", 8, "role:") == 2 && FindKeyA("arole:x", 7, "role:") == -1 && FindKeyA("role:x", 6, "role:") == 0 && FindKeyA("a\trole:", 7, "role:") == 2);

    // список: ник и подписи
    reset(); g_nameMode = 0;
    addAcc(L"vasya", L"a.bat"); addAcc(L"petya", L"b.bat"); addAcc(L"same", L"c.bat");
    CopyStr(g_acc[0].nick, L"Вася", LA_NICK_LEN); CopyStr(g_acc[2].nick, L"same", LA_NICK_LEN);
    wchar_t lb[80];
    AccLabelM(g_acc[0], 0, lb, 80); CHECK(eqw(lb, L"Вася")); AccLabelM(g_acc[1], 0, lb, 80); CHECK(eqw(lb, L"petya"));
    AccLabelM(g_acc[0], 1, lb, 80); CHECK(eqw(lb, L"vasya")); AccLabelM(g_acc[0], 2, lb, 80); CHECK(eqw(lb, L"Вася (vasya)"));
    AccLabelM(g_acc[1], 2, lb, 80); CHECK(eqw(lb, L"petya")); AccLabelM(g_acc[2], 2, lb, 80); CHECK(eqw(lb, L"same"));
    AccLabelM(g_acc[0], 7, lb, 80); CHECK(eqw(lb, L"Вася"));                       // неизвестный режим = как 0
    AccLabelM(g_acc[0], 2, lb, 8); CHECK(lstrlenW(lb) <= 7);
    wchar_t em[80]; em[0] = 0; EscAcc(em, 80, g_acc[0]); CHECK(eqw(em, L"Вася"));
    CopyStr(g_acc[1].nick, L"A&B", LA_NICK_LEN); em[0] = 0; EscAcc(em, 80, g_acc[1]); CHECK(eqw(em, L"A&&B"));
    g_nameMode = 1; em[0] = 0; EscAcc(em, 80, g_acc[0]); CHECK(eqw(em, L"vasya"));
    g_nameMode = 2; em[0] = 0; EscAcc(em, 80, g_acc[0]); CHECK(eqw(em, L"Вася (vasya)"));
    // подпись пачки: ник вместо логина
    reset(); g_nameMode = 0; g_perBatch = 3;
    addAcc(L"vasya", L"a.bat"); addAcc(L"petya", L"b.bat"); addAcc(L"x", L"c.bat");
    CopyStr(g_acc[0].nick, L"Вася", LA_NICK_LEN);
    { int idx[3] = { 0, 1, 2 }; wchar_t out[LA_LBL];
      FitLogins(out, LA_LBL, L"P: ", idx, 3, 10000, meas7); CHECK(eqw(out, L"P: Вася, petya, x"));
      g_nameMode = 1; FitLogins(out, LA_LBL, L"P: ", idx, 3, 10000, meas7); CHECK(eqw(out, L"P: vasya, petya, x"));
      g_nameMode = 2; FitLogins(out, LA_LBL, L"P: ", idx, 3, 10000, meas7); CHECK(eqw(out, L"P: Вася (vasya), petya, x"));
      g_nameMode = 0; }
    // ini: ник — необязательное четвёртое поле
    { Acc a; wchar_t v[LA_LBL];
      reset(); addAcc(L"vasya", L"acc 1.bat", 1); CopyStr(g_acc[0].nick, L"Вася", LA_NICK_LEN);
      CHECK(AccToValue(g_acc[0], v, LA_LBL) && eqw(v, L"1|vasya|acc 1.bat|Вася"));
      CHECK(ParseAccValue(v, a) && a.single == 1 && eqw(a.login, L"vasya") && eqw(a.file, L"acc 1.bat") && eqw(a.nick, L"Вася"));
      CHECK(ParseAccValue(L"0|a|x.bat", a) && a.nick[0] == 0);                    // старый формат; ник от прежней записи не «залипает»
      CHECK(ParseAccValue(L"0|a|x.bat|", a) && a.nick[0] == 0);
      CHECK(ParseAccValue(L"0|a|x.bat|0123456789012345678901234567890123456789", a) && lstrlenW(a.nick) == LA_NICK_LEN - 1);
      CHECK(!ParseAccValue(L"0|a|..\\x.bat|Ник", a)); CHECK(!ParseAccValue(L"0|a||Ник", a)); CHECK(!ParseAccValue(L"0|a|x.exe|Ник", a));
      CHECK(!ParseAccValue(L"0|a|0123456789012345678901234567890123456789012345678901234567890123.bat|Ник", a));   // имя файла длиннее записи
      CHECK(!AccToValue(g_acc[0], v, 12));                                         // не поместилось
      g_acc[0].nick[0] = 0; CHECK(AccToValue(g_acc[0], v, LA_LBL) && eqw(v, L"1|vasya|acc 1.bat")); }
    // просмотр и слияние
    reset();
    ScanAdd(L"b.bat", L"bb", L"Борис"); ScanAdd(L"a.bat", L"aa", L"A|B"); ScanAdd(L"c.bat", L"cc");
    CHECK(g_scanN == 3 && eqw(g_scan[0].nick, L"A_B") && eqw(g_scan[1].nick, L"Борис") && g_scan[2].nick[0] == 0);   // ник едет вместе с записью при сортировке
    CHECK(MergeScan(false) == 3 && eqw(g_acc[0].nick, L"A_B") && eqw(g_acc[1].nick, L"Борис") && g_acc[2].nick[0] == 0);
    g_scanN = 0; ScanAdd(L"b.bat", L"bb", L"Новый"); ScanAdd(L"a.bat", L"aa");
    CHECK(MergeScan(false) == 0 && eqw(g_acc[1].nick, L"Новый") && g_acc[0].nick[0] == 0);                    // ник обновляется, в том числе на пустой
    AccMove(1, -1); CHECK(eqw(g_acc[0].nick, L"Новый") && g_acc[1].nick[0] == 0);                              // перестановка переносит ник
    AccDel(0); CHECK(g_accN == 2 && g_acc[0].nick[0] == 0 && g_acc[1].nick[0] == 0);
}

static void test_locks() {
    // маска и имена
    CHECK(LockMask(0) == 0 && LockMask(63) == 63 && LockMask(21) == 21 && LockMask(64) == 0 && LockMask(-1) == 0);
    wchar_t nm[200];
    LockNames(nm, 200, 0); CHECK(nm[0] == 0);
    LockNames(nm, 200, LK_N); CHECK(eqw(nm, L"Аккаунтов в пачке"));
    LockNames(nm, 200, LK_DELAY | LK_RESERVE); CHECK(eqw(nm, L"Интервал, Резерв ОЗУ"));
    LockNames(nm, 200, LK_ALL); CHECK(eqw(nm, L"Аккаунтов в пачке, Интервал, Время загрузки, Нагрузка окна, Память окна, Резерв ОЗУ"));
    LockNames(nm, 8, LK_ALL); CHECK(lstrlenW(nm) <= 7);
    CHECK(eqw(LockName(2), L"Время загрузки") && eqw(LockName(5), L"Резерв ОЗУ") && eqw(LockName(6), L"") && eqw(LockName(-1), L""));
    // авторасчёт с замками
    Plan p; p.n = 4; p.cap = 3; p.delay = 15; p.fit = 17; p.cpuPct = 400; p.ramMb = 5000;
    int n, d;
    PlanApplyLocks(p, 0, 9, 99, 45, &n, &d); CHECK(n == 4 && d == 15);
    PlanApplyLocks(p, LK_N, 9, 99, 45, &n, &d); CHECK(n == 9 && d == 15);                 // пачка 9 > cap 3: интервал = T / cap
    PlanApplyLocks(p, LK_N, 2, 99, 45, &n, &d); CHECK(n == 2 && d == MIN_DELAY_S);        // пачка не больше cap: интервал минимальный
    PlanApplyLocks(p, LK_N, 3, 99, 45, &n, &d); CHECK(n == 3 && d == MIN_DELAY_S);
    PlanApplyLocks(p, LK_N, 4, 99, 45, &n, &d); CHECK(n == 4 && d == 15);
    PlanApplyLocks(p, LK_DELAY, 9, 99, 45, &n, &d); CHECK(n == 4 && d == 99);
    PlanApplyLocks(p, LK_N | LK_DELAY, 9, 99, 45, &n, &d); CHECK(n == 9 && d == 99);
    PlanApplyLocks(p, LK_LOAD | LK_DEMAND | LK_MEM | LK_RESERVE, 9, 99, 45, &n, &d); CHECK(n == 4 && d == 15);   // замки замера расчёт не трогают
    for (unsigned lk = 0; lk <= LK_ALL; ++lk) for (int cn = 1; cn <= 12; cn += 3) for (int T = 1; T <= 600; T += 149) {
        PlanApplyLocks(p, lk, cn, 77, T, &n, &d);
        if (lk & LK_N) CHECK(n == cn); else CHECK(n == p.n);
        if (lk & LK_DELAY) CHECK(d == 77); else CHECK(d >= MIN_DELAY_S && d <= MAX_DELAY_S);
    }
    // запись замера
    CHECK(MeasWriteMask(0, 45, 100, 300, 4506) == (LK_LOAD | LK_DEMAND | LK_MEM | LK_RESERVE));
    CHECK(MeasWriteMask(LK_LOAD, 45, 100, 300, 4506) == (LK_DEMAND | LK_MEM | LK_RESERVE));
    CHECK(MeasWriteMask(LK_DEMAND | LK_MEM, 45, 100, 300, 4506) == (LK_LOAD | LK_RESERVE));
    CHECK(MeasWriteMask(LK_RESERVE, 45, 100, 300, 4506) == (LK_LOAD | LK_DEMAND | LK_MEM));
    CHECK(MeasWriteMask(LK_ALL, 45, 100, 300, 4506) == 0);
    CHECK(MeasWriteMask(0, 0, -1, 0, -1) == 0);                                            // ничего не замерено — ничего не пишем
    CHECK(MeasWriteMask(0, 45, 0, 300, 0) == (LK_LOAD | LK_DEMAND | LK_MEM | LK_RESERVE)); // 0% нагрузки и 0 резерва — допустимые значения
    CHECK(MeasWriteMask(0, 1, -1, 1, -1) == (LK_LOAD | LK_MEM));
    CHECK(MeasWriteMask(LK_N | LK_DELAY, 45, 100, 300, 100) == (LK_LOAD | LK_DEMAND | LK_MEM | LK_RESERVE));   // замки пачки и интервала замер не касаются
    // замок аккаунта: ini и поиск батников
    reset();
    addAcc(L"vasya", L"a.bat"); addAcc(L"petya", L"b.bat"); addAcc(L"kolya", L"c.bat");
    CopyStr(g_acc[0].nick, L"Вася", LA_NICK_LEN); CopyStr(g_acc[1].nick, L"Петя", LA_NICK_LEN);
    g_acc[0].lock = 1;
    wchar_t v[LA_LBL]; Acc a;
    CHECK(AccToValue(g_acc[0], v, LA_LBL) && eqw(v, L"0|vasya|a.bat|Вася|1"));
    CHECK(ParseAccValue(v, a) && a.lock == 1 && eqw(a.login, L"vasya") && eqw(a.file, L"a.bat") && eqw(a.nick, L"Вася"));
    CHECK(AccToValue(g_acc[1], v, LA_LBL) && eqw(v, L"0|petya|b.bat|Петя") && ParseAccValue(v, a) && a.lock == 0);
    g_acc[2].lock = 1; CHECK(AccToValue(g_acc[2], v, LA_LBL) && eqw(v, L"0|kolya|c.bat||1"));     // замок без ника
    CHECK(ParseAccValue(v, a) && a.lock == 1 && a.nick[0] == 0 && eqw(a.login, L"kolya"));
    CHECK(ParseAccValue(L"1|a|x.bat|Ник|0", a) && a.lock == 0 && eqw(a.nick, L"Ник"));
    CHECK(ParseAccValue(L"1|a|x.bat|Ник|2", a) && a.lock == 0);
    CHECK(ParseAccValue(L"1|a|x.bat|Ник|", a) && a.lock == 0);
    CHECK(ParseAccValue(L"0|a|x.bat|0123456789012345678901234567890123456789|1", a) && a.lock == 1 && lstrlenW(a.nick) == LA_NICK_LEN - 1);   // длинный ник: замок всё равно читается
    CHECK(ParseAccValue(L"0|a|x.bat", a) && a.lock == 0);                                  // старый формат; замок прежней записи не «залипает»
    a.lock = 1; CHECK(ParseAccValue(L"0|a|x.bat|Ник", a) && a.lock == 0);
    g_acc[0].lock = 1; CHECK(!AccToValue(g_acc[0], v, 20));                               // не поместилось
    g_acc[2].lock = 0;
    // поиск батников: у закрытого замком логин и ник не меняются, у остальных меняются
    g_scanN = 0; ScanAdd(L"a.bat", L"NEWV", L"НовыйВ"); ScanAdd(L"b.bat", L"NEWP", L"НовыйП"); ScanAdd(L"c.bat", L"NEWK", L"");
    CHECK(MergeScan(false) == 0);
    CHECK(eqw(g_acc[0].login, L"vasya") && eqw(g_acc[0].nick, L"Вася") && g_acc[0].lock == 1);
    CHECK(eqw(g_acc[1].login, L"NEWP") && eqw(g_acc[1].nick, L"НовыйП"));
    CHECK(eqw(g_acc[2].login, L"NEWK") && g_acc[2].nick[0] == 0);
    g_scanN = 0; ScanAdd(L"z.bat", L"zz", L"З"); CHECK(MergeScan(false) == 1 && g_acc[3].lock == 0);   // новый аккаунт без замка
    // замок едет вместе с аккаунтом
    CHECK(AccMove(0, 1) && g_acc[1].lock == 1 && eqw(g_acc[1].login, L"vasya") && g_acc[0].lock == 0);
    AccDel(0); CHECK(g_acc[0].lock == 1 && eqw(g_acc[0].login, L"vasya"));
    // удаление из папки (prune) убирает и закрытый замком аккаунт
    g_scanN = 0; ScanAdd(L"c.bat", L"q"); CHECK(MergeScan(true) == 0 && g_accN == 1 && eqw(g_acc[0].file, L"c.bat"));
}

int main() {
    test_parse(); test_names(); test_nick(); test_batches(); test_edit(); test_scan_merge(); test_ini(); test_three_state(); test_plan(); test_fit(); test_marks(); test_locks();
    printf("checks=%d fails=%d\n", checks, fails);
    return fails ? 1 : 0;
}
