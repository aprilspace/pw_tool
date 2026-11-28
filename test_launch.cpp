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
#define PC(c, r, d) ParCap(c, r, d, DEF_CLIENT_MB, DEF_PAR_MAX)
#define FC(r) FitCount(r, DEF_CLIENT_MB)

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

static void test_plan() {
    // ParCap: ядра (до DEF_PAR_MAX), память, HDD
    CHECK(PC(4, 5400, 1) == 4); CHECK(PC(4, 5400, 0) == 4); CHECK(PC(8, 5400, 1) == 6); CHECK(PC(16, 60000, 1) == 6);
    CHECK(PC(0, 5400, 1) == 1); CHECK(PC(-3, 5400, 1) == 1); CHECK(PC(4, 100, 1) == 1); CHECK(PC(4, 600, 1) == 2);
    CHECK(PC(4, 900, 1) == 3); CHECK(PC(4, 5400, 2) == 2); CHECK(PC(1, 5400, 2) == 1); CHECK(PC(3, 5400, 2) == 2);
    CHECK(PC(2, 5400, 2) == 2); CHECK(PC(6, 5400, 1) == 6); CHECK(PC(7, 5400, 1) == 6);
    // DelayFromT
    CHECK(DelayFromT(45, 4) == 12); CHECK(DelayFromT(45, 2) == 23); CHECK(DelayFromT(45, 1) == 45); CHECK(DelayFromT(45, 0) == 45);
    CHECK(DelayFromT(0, 4) == MIN_DELAY_S); CHECK(DelayFromT(2, 4) == MIN_DELAY_S); CHECK(DelayFromT(600, 1) == 600); CHECK(DelayFromT(9999, 1) == 600);
    CHECK(DelayFromT(45, 6) == 8); CHECK(DelayFromT(12, 4) == 3); CHECK(DelayFromT(13, 4) == 4); CHECK(DelayFromT(-5, 1) == MIN_DELAY_S);
    CHECK(DelayFromT(1200, 4) == 150);
    // FitCount
    CHECK(FC(0) == 1); CHECK(FC(299) == 1); CHECK(FC(300) == 1); CHECK(FC(599) == 1); CHECK(FC(600) == 2);
    CHECK(FC(5400) == 18); CHECK(FC(100000) == MAX_BATCH_N); CHECK(FC(9600) == MAX_BATCH_N); CHECK(FC(9300) == 31); CHECK(FC(9900) == MAX_BATCH_N); CHECK(FC(9599) == 31);
    // BalancedN
    CHECK(BalancedN(10, 17) == 10); CHECK(BalancedN(10, 8) == 5); CHECK(BalancedN(64, 32) == 32); CHECK(BalancedN(33, 32) == 17);
    CHECK(BalancedN(0, 7) == 7); CHECK(BalancedN(5, 0) == 1); CHECK(BalancedN(5, 100) == 5); CHECK(BalancedN(7, 3) == 3);
    CHECK(BalancedN(13, 4) == 4); CHECK(BalancedN(12, 5) == 4); CHECK(BalancedN(100, 40) == 25); CHECK(BalancedN(10, 10) == 10); CHECK(BalancedN(11, 10) == 6);
    // PlanLaunch: по характеристикам загрузка и свободная ОЗУ не влияют
    Plan a, b;
    PlanLaunch(false, 4, 7168, 100, 99, 1, 45, 10, DEF_CLIENT_MB, DEF_RESERVE_MB, DEF_PAR_MAX, &a);
    CHECK(a.ramMb == 7168 - DEF_RESERVE_MB && a.cpus == 4 && a.cap == 4 && a.n == 10 && a.delay == 12);
    PlanLaunch(false, 4, 7168, 5000, 0, 1, 45, 10, DEF_CLIENT_MB, DEF_RESERVE_MB, DEF_PAR_MAX, &b);
    CHECK(b.n == a.n && b.delay == a.delay && b.cap == a.cap && b.ramMb == a.ramMb);
    PlanLaunch(false, 4, 7168, 0, 0, 2, 45, 10, DEF_CLIENT_MB, DEF_RESERVE_MB, DEF_PAR_MAX, &a); CHECK(a.cap == 2 && a.delay == 23 && a.n == 10);
    PlanLaunch(false, 4, 7168, 0, 0, 0, 45, 5, DEF_CLIENT_MB, DEF_RESERVE_MB, DEF_PAR_MAX, &a); CHECK(a.n == 5 && a.delay == 12);       // 5 окон > 4 в параллель
    PlanLaunch(false, 4, 7168, 0, 0, 0, 45, 4, DEF_CLIENT_MB, DEF_RESERVE_MB, DEF_PAR_MAX, &a); CHECK(a.n == 4 && a.cap == 4 && a.delay == MIN_DELAY_S);   // ровно помещаются
    PlanLaunch(false, 8, 60000, 0, 0, 1, 45, 3, DEF_CLIENT_MB, DEF_RESERVE_MB, DEF_PAR_MAX, &a); CHECK(a.n == 3 && a.cap == 6 && a.delay == MIN_DELAY_S);
    PlanLaunch(false, 8, 60000, 0, 0, 1, 45, 20, DEF_CLIENT_MB, DEF_RESERVE_MB, DEF_PAR_MAX, &a); CHECK(a.n == 20 && a.cap == 6 && a.delay == 8);
    PlanLaunch(false, 4, 1000, 0, 0, 1, 45, 10, DEF_CLIENT_MB, DEF_RESERVE_MB, DEF_PAR_MAX, &a); CHECK(a.ramMb == 0 && a.n == 1 && a.cap == 1 && a.delay == MIN_DELAY_S);   // ОЗУ меньше резерва
    PlanLaunch(false, 4, DEF_RESERVE_MB + 300, 0, 0, 1, 45, 10, DEF_CLIENT_MB, DEF_RESERVE_MB, DEF_PAR_MAX, &a); CHECK(a.ramMb == 300 && a.n == 1);
    PlanLaunch(false, 4, 7168, 0, 0, 1, 45, 0, DEF_CLIENT_MB, DEF_RESERVE_MB, DEF_PAR_MAX, &a); CHECK(a.n == FC(7168 - DEF_RESERVE_MB));
    PlanLaunch(false, 2, 3000 + DEF_RESERVE_MB, 0, 0, 1, 60, 10, DEF_CLIENT_MB, DEF_RESERVE_MB, DEF_PAR_MAX, &a); CHECK(a.ramMb == 3000 && a.n == 10 && a.cap == 2 && a.delay == 30);
    PlanLaunch(false, 4, 7168, 0, 0, 1, 20, 10, DEF_CLIENT_MB, DEF_RESERVE_MB, DEF_PAR_MAX, &a); CHECK(a.delay == 5);
    PlanLaunch(false, 4, 7168, 0, 0, 1, 20, 10, DEF_CLIENT_MB, DEF_RESERVE_MB, DEF_PAR_MAX, &b); CHECK(b.delay == a.delay);
    // по текущей нагрузке: свободные ядра и свободная ОЗУ сейчас; характеристики «всего» не важны
    PlanLaunch(true, 4, 99999, 900, 50, 1, 45, 10, DEF_CLIENT_MB, DEF_RESERVE_MB, DEF_PAR_MAX, &a); CHECK(a.cpus == 2 && a.ramMb == 900 && a.n == 3 && a.cap == 2 && a.delay == 23);
    PlanLaunch(true, 3, 99999, 5400, 50, 1, 45, 10, DEF_CLIENT_MB, DEF_RESERVE_MB, DEF_PAR_MAX, &a); CHECK(a.cpus == 2);                 // (3*50+50)/100 = 2: округление, а не отбрасывание
    PlanLaunch(true, 4, 99999, 5400, 100, 1, 45, 10, DEF_CLIENT_MB, DEF_RESERVE_MB, DEF_PAR_MAX, &a); CHECK(a.cpus == 1 && a.cap == 1 && a.delay == 45);
    PlanLaunch(true, 4, 99999, 5400, 150, 1, 45, 10, DEF_CLIENT_MB, DEF_RESERVE_MB, DEF_PAR_MAX, &a); CHECK(a.cpus == 1);
    PlanLaunch(true, 4, 99999, 5400, -50, 1, 45, 10, DEF_CLIENT_MB, DEF_RESERVE_MB, DEF_PAR_MAX, &a); CHECK(a.cpus == 4 && a.cap == 4);
    PlanLaunch(true, 4, 99999, 5400, 0, 1, 45, 10, DEF_CLIENT_MB, DEF_RESERVE_MB, DEF_PAR_MAX, &a); CHECK(a.cpus == 4 && a.n == 10 && a.delay == 12);
    PlanLaunch(true, 4, 0, 0, 0, 1, 45, 10, DEF_CLIENT_MB, DEF_RESERVE_MB, DEF_PAR_MAX, &a); CHECK(a.ramMb == 0 && a.n == 1 && a.cap == 1);
    PlanLaunch(true, 4, 99999, 5400, 0, 2, 45, 10, DEF_CLIENT_MB, DEF_RESERVE_MB, DEF_PAR_MAX, &a); CHECK(a.cap == 2 && a.delay == 23);
    // нагрузка не меняет результат режима «по ПК», но меняет режим «по нагрузке»
    PlanLaunch(true, 4, 7168, 5400, 0, 1, 45, 10, DEF_CLIENT_MB, DEF_RESERVE_MB, DEF_PAR_MAX, &a); PlanLaunch(true, 4, 7168, 5400, 75, 1, 45, 10, DEF_CLIENT_MB, DEF_RESERVE_MB, DEF_PAR_MAX, &b); CHECK(b.delay > a.delay);
    // свойства: границы и согласованность на широком переборе параметров
    for (int by = 0; by < 2; ++by) for (int cpus = 1; cpus <= 24; cpus += 3) for (unsigned tot = 0; tot < 40000; tot += 1700)
        for (int ld = -10; ld <= 110; ld += 20) for (int dk = 0; dk < 3; ++dk) for (int T = 1; T <= 600; T += 97) for (int ac = 0; ac <= 64; ac += 9) {
            Plan p; PlanLaunch(by != 0, cpus, tot, tot / 2, ld, dk, T, ac, DEF_CLIENT_MB, DEF_RESERVE_MB, DEF_PAR_MAX, &p);
            CHECK(p.n >= 1 && p.n <= MAX_BATCH_N); CHECK(p.cap >= 1 && p.cap <= DEF_PAR_MAX && p.cap <= cpus);
            CHECK(p.delay >= MIN_DELAY_S && p.delay <= MAX_DELAY_S); CHECK(p.cpus >= 1 && p.cpus <= cpus);
            if (ac > 0) CHECK(p.n <= ac); CHECK(p.n <= FC(p.ramMb));
            if (dk == 2) CHECK(p.cap <= 2);
            if (p.n > p.cap) CHECK(p.delay >= T / p.cap || p.delay == MAX_DELAY_S);
        }
    // свои параметры ПК: память окна, резерв, потолок параллельной загрузки
    CHECK(ParCap(8, 5400, 1, 300, 3) == 3); CHECK(ParCap(8, 5400, 1, 300, 0) == 1); CHECK(ParCap(2, 5400, 1, 300, 8) == 2);
    CHECK(ParCap(8, 1000, 1, 500, 8) == 2); CHECK(ParCap(8, 1000, 1, 0, 8) == 8); CHECK(ParCap(8, 1000, 1, -5, 8) == 8);
    CHECK(ParCap(8, 5400, 2, 300, 8) == 2);
    CHECK(FitCount(5400, 600) == 9); CHECK(FitCount(5400, 0) == MAX_BATCH_N); CHECK(FitCount(5400, 5400) == 1); CHECK(FitCount(599, 600) == 1);
    PlanLaunch(false, 4, 7168, 0, 0, 1, 45, 10, 300, 3168, 4, &a); CHECK(a.ramMb == 4000 && a.n == 10 && a.cap == 4 && a.delay == 12);
    PlanLaunch(false, 4, 7168, 0, 0, 1, 45, 10, 1000, 1800, 4, &a); CHECK(a.ramMb == 5368 && a.n == 5 && a.cap == 4 && a.delay == 12);   // 5 окон по 1000 МБ: 5+5
    PlanLaunch(false, 4, 7168, 0, 0, 1, 45, 10, 300, 1800, 2, &a); CHECK(a.cap == 2 && a.delay == 23);
    PlanLaunch(false, 4, 7168, 0, 0, 1, 45, 10, 300, 0, 4, &a); CHECK(a.ramMb == 7168);
    PlanLaunch(false, 4, 7168, 0, 0, 1, 45, 10, 300, -5, 4, &a); CHECK(a.ramMb == 7168);
    PlanLaunch(false, 4, 7168, 0, 0, 1, 45, 10, 300, 9000, 4, &a); CHECK(a.ramMb == 0 && a.n == 1);
    PlanLaunch(true, 4, 99999, 1200, 0, 1, 45, 10, 400, 1800, 4, &a); CHECK(a.ramMb == 1200 && a.n == 3 && a.cap == 3);
    PlanLaunch(true, 8, 99999, 9000, 0, 1, 45, 20, 300, 1800, 3, &a); CHECK(a.cap == 3 && a.delay == 15);
    // CalcReserve: занято не игрой + запас
    CHECK(CalcReserve(7000, 2400, 2500) == 2100 + RESERVE_MARGIN_MB); CHECK(CalcReserve(7000, 2400, 0) == 4600 + RESERVE_MARGIN_MB);
    CHECK(CalcReserve(7000, 2400, 9000) == RESERVE_MARGIN_MB); CHECK(CalcReserve(7000, 7000, 0) == RESERVE_MARGIN_MB);
    CHECK(CalcReserve(2000, 3000, 0) == RESERVE_MARGIN_MB); CHECK(CalcReserve(900000, 0, 0) == MAX_RESERVE_MB);
    // ParMaxFromDemand: ядра / нагрузка окна
    CHECK(ParMaxFromDemand(4, 100) == 4); CHECK(ParMaxFromDemand(4, 200) == 2); CHECK(ParMaxFromDemand(4, 400) == 1); CHECK(ParMaxFromDemand(4, 50) == 8);
    CHECK(ParMaxFromDemand(4, 10) == 16); CHECK(ParMaxFromDemand(4, 25) == 16); CHECK(ParMaxFromDemand(1, 100) == 1); CHECK(ParMaxFromDemand(4, 150) == 3);
    CHECK(ParMaxFromDemand(16, 25) == MAX_PAR); CHECK(ParMaxFromDemand(4, 300) == 1); CHECK(ParMaxFromDemand(0, 100) == 1); CHECK(ParMaxFromDemand(4, 6400) == 1);
    CHECK(ParMaxFromDemand(4, 24) == 16); CHECK(ParMaxFromDemand(4, 0) == 16);
    // свойства при разных параметрах ПК
    for (int cm = 50; cm <= 4000; cm += 650) for (int rm = 0; rm <= 5000; rm += 1250) for (int pm = 1; pm <= 32; pm += 5)
        for (int by = 0; by < 2; ++by) for (int ac = 0; ac <= 64; ac += 21) for (int cpus = 1; cpus <= 16; cpus += 5) {
            Plan p; PlanLaunch(by != 0, cpus, 8000, 3000, 30, 1, 45, ac, cm, rm, pm, &p);
            CHECK(p.n >= 1 && p.n <= MAX_BATCH_N); CHECK(p.cap >= 1 && p.cap <= pm && p.cap <= cpus);
            CHECK(p.n <= FitCount(p.ramMb, cm)); CHECK(p.delay >= MIN_DELAY_S && p.delay <= MAX_DELAY_S);
            if (ac > 0) CHECK(p.n <= ac);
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
    // длинные логины не ломают буфер
    reset(); wchar_t lg[32]; for (int i = 0; i < 31; ++i) lg[i] = L'W'; lg[31] = 0;
    for (int i = 0; i < 20; ++i) { wchar_t f[16]; swprintf(f, 16, L"w%d.bat", i); addAcc(lg, f); }
    int idx2[20]; for (int i = 0; i < 20; ++i) idx2[i] = i;
    FitLogins(out, LA_LBL, L"Пачка 12: ", idx2, 20, 100000, meas7);
    CHECK(lstrlenW(out) < LA_LBL);
    wchar_t e[LA_LBL]; e[0] = 0; EscAmp(e, 5, L"a&b&c"); CHECK(lstrlenW(e) <= 4);
}

int main() {
    test_parse(); test_names(); test_batches(); test_edit(); test_scan_merge(); test_ini(); test_three_state(); test_plan(); test_fit();
    printf("checks=%d fails=%d\n", checks, fails);
    return fails ? 1 : 0;
}
