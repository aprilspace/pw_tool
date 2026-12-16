// Тесты чистой логики истории событий (формат записи, форматирование, фильтры, статус, обрезка, DoneRemove, AccByLogin).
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
static void mk(HEv& e, unsigned t, int type, int sub, int batch, int cnt, unsigned fh, const wchar_t* lg) {
    e.t = t; e.type = (unsigned char)type; e.sub = (unsigned char)sub; e.batch = (unsigned char)batch; e.cnt = (unsigned char)cnt; e.fh = fh; CopyStr(e.login, lg, HL_LOGIN);
}

int main() {
    // ---- запись: кодирование и разбор ----
    HEv e, d; unsigned char b[HREC];
    mk(e, 123456789u, HE_WIN, 1, 7, 200, 0xDEADBEEFu, L"Вася_1");
    HistEncode(e, b);
    CHECK(HistDecode(b, &d) && d.t == 123456789u && d.type == HE_WIN && d.sub == 1 && d.batch == 7 && d.cnt == 200 && d.fh == 0xDEADBEEFu && eqw(d.login, L"Вася_1"));
    CHECK(b[0] == (123456789u & 0xFF) && b[3] == (123456789u >> 24) && b[12] == HREC_MARK && b[8] == 0xEF && b[11] == 0xDE);
    wchar_t lg40[41]; for (int i = 0; i < 40; ++i) lg40[i] = L'a' + (i % 26); lg40[40] = 0;          // длинный логин обрезается
    mk(e, 1, HE_KILL, 0, 0, 0, 0, lg40); HistEncode(e, b);
    CHECK(HistDecode(b, &d) && lstrlenW(d.login) == HL_LOGIN - 1 && d.login[0] == L'a' && d.login[22] == L'a' + 22);
    HEv g; g.t = 5; g.type = HE_END; g.sub = 0; g.batch = 0; g.cnt = 0; g.fh = 0;                 // мусор после конца строки не попадает в файл
    for (int i = 0; i < HL_LOGIN; ++i) g.login[i] = L'x';
    g.login[2] = 0; HistEncode(g, b);
    CHECK(b[16] == 'x' && b[18] == 'x' && b[20] == 0 && b[21] == 0 && b[16 + 2 * 10] == 0 && b[16 + 2 * 23] == 0);
    CHECK(HistDecode(b, &d) && eqw(d.login, L"xx"));
    mk(e, 99, HE_WIN, 0, 0, 0, 1, L"u"); HistEncode(e, b);
    b[12] = 0; CHECK(!HistDecode(b, &d) && HistTimeOf(b) == 0);                                   // метка
    HistEncode(e, b); b[4] = 0; CHECK(!HistDecode(b, &d));                                        // тип 0
    HistEncode(e, b); b[4] = HE_MAX + 1; CHECK(!HistDecode(b, &d));
    HistEncode(e, b); b[4] = HE_MAX; CHECK(HistDecode(b, &d)); CHECK(HistTimeOf(b) == 99);
    // ---- хэш имени батника ----
    CHECK(HistHash(L"A.bat") == HistHash(L"a.BAT") && HistHash(L"a.bat") != HistHash(L"b.bat") && HistHash(L"") != 0 && HistHash(L"x") != 0);
    CHECK(HistHash(L"a1.bat") != HistHash(L"a2.bat"));
    // ---- календарь ----
    for (int z = -800000; z < 120000; z += 37) { int y, m, dd; CivilFromDays(z, &y, &m, &dd); CHECK(DaySerial(y, m, dd) == z && m >= 1 && m <= 12 && dd >= 1 && dd <= 31); }
    { int y, m, dd; CivilFromDays(20790, &y, &m, &dd); CHECK(y == 2026 && m == 12 && dd == 3); CivilFromDays(0, &y, &m, &dd); CHECK(y == 1970 && m == 1 && dd == 1);
      CivilFromDays(DaySerial(2024, 2, 29), &y, &m, &dd); CHECK(y == 2024 && m == 2 && dd == 29); }
    const unsigned T0 = LocalSecs(2026, 12, 3, 14, 5, 9);
    CHECK(T0 == 20790u * 86400u + 14 * 3600 + 5 * 60 + 9); CHECK(LocalSecs(1969, 12, 31, 23, 0, 0) == 0);
    wchar_t o[200];
    HistFmtStamp(o, 200, T0, true, true); CHECK(eqw(o, L"03.12 14:05:09"));
    HistFmtStamp(o, 200, T0, false, false); CHECK(eqw(o, L"14:05"));
    HistFmtStamp(o, 200, LocalSecs(2026, 1, 9, 0, 0, 7), true, true); CHECK(eqw(o, L"09.01 00:00:07"));
    // ---- строка события ----
    mk(e, T0, HE_WIN, 0, 2, 0, 1, L"vasya"); HistFmtEvent(o, 200, e); CHECK(eqw(o, L"03.12 14:05:09\tОкно запущено\tvasya\tпачка 2"));
    mk(e, T0, HE_WIN, 1, 0, 0, 1, L"vasya"); HistFmtEvent(o, 200, e); CHECK(eqw(o, L"03.12 14:05:09\tЗапуск не удался\tvasya\t"));
    mk(e, T0, HE_QUEUE, 1, 3, 5, 0, L"a"); HistFmtEvent(o, 200, e); CHECK(eqw(o, L"03.12 14:05:09\tПачка запущена\ta\tокон: 5, пачка 3"));
    mk(e, T0, HE_QUEUE, 2, 0, 12, 0, L""); HistFmtEvent(o, 200, e); CHECK(eqw(o, L"03.12 14:05:09\tУмный запуск\t\tокон: 12"));
    mk(e, T0, HE_QUEUE, 3, 0, 4, 0, L"q"); HistFmtEvent(o, 200, e); CHECK(eqw(o, L"03.12 14:05:09\tЗапуск с аккаунта\tq\tокон: 4"));
    mk(e, T0, HE_QUEUE, 4, 0, 4, 0, L"q"); HistFmtEvent(o, 200, e); CHECK(wcsstr(o, L"Запуск продолжен") != NULL);
    mk(e, T0, HE_CANCEL, 1, 0, 6, 0, L""); HistFmtEvent(o, 200, e); CHECK(eqw(o, L"03.12 14:05:09\tЗапуск остановлен\t\tосталось: 6"));
    mk(e, T0, HE_CANCEL, 2, 0, 4, 0, L""); HistFmtEvent(o, 200, e); CHECK(wcsstr(o, L"\tПауза умного запуска\t") != NULL && wcsstr(o, L"осталось: 4") != NULL);
    mk(e, T0, HE_CANCEL, 3, 0, 0, 0, L""); HistFmtEvent(o, 200, e); CHECK(wcsstr(o, L"Умный запуск отменён") != NULL);
    mk(e, T0, HE_CANCEL, 4, 0, 2, 0, L""); HistFmtEvent(o, 200, e); CHECK(wcsstr(o, L"Запуск прерван") != NULL);
    mk(e, T0, HE_KILL, 0, 1, 0, 1, L"v"); HistFmtEvent(o, 200, e); CHECK(eqw(o, L"03.12 14:05:09\tУбито по F12\tv\tпачка 1"));
    mk(e, T0, HE_KILL, 2, 0, 5, 0, L""); HistFmtEvent(o, 200, e); CHECK(eqw(o, L"03.12 14:05:09\tУбиты все окна игры\t\tокон: 5"));   // «Убить все процессы игры»
    mk(e, T0, HE_KILL, 1, 0, 0, 0, L"notepad.exe"); HistFmtEvent(o, 200, e); CHECK(eqw(o, L"03.12 14:05:09\tF12: другой процесс\tnotepad.exe\t"));
    mk(e, T0, HE_GONE, 0, 2, 0, 1, L"v"); HistFmtEvent(o, 200, e); CHECK(eqw(o, L"03.12 14:05:09\tПропало само\tv\tпачка 2"));
    mk(e, T0, HE_GONE, 1, 0, 0, 1, L"v"); HistFmtEvent(o, 200, e); CHECK(wcsstr(o, L"Окно не появилось") != NULL);
    mk(e, T0, HE_MARK, 0, 0, 0, 1, L"v"); HistFmtEvent(o, 200, e); CHECK(wcsstr(o, L"Отмечено вручную") != NULL);
    mk(e, T0, HE_MARK, 1, 0, 0, 1, L"v"); HistFmtEvent(o, 200, e); CHECK(wcsstr(o, L"Отметка снята") != NULL);
    mk(e, T0, HE_END, 0, 0, 0, 0, L""); HistFmtEvent(o, 200, e); CHECK(eqw(o, L"03.12 14:05:09\tУмный запуск завершён\t\t"));
    mk(e, T0, HE_WIN, 0, 2, 0, 1, L"vasya"); HistFmtEvent(o, 10, e); CHECK(lstrlenW(o) <= 9);       // маленький буфер
    // ---- фильтр ----
    CHECK(HistFilterOk(1, HE_WIN) && !HistFilterOk(1, HE_QUEUE) && HistFilterOk(2, HE_QUEUE) && HistFilterOk(2, HE_END) && !HistFilterOk(2, HE_CANCEL));
    CHECK(HistFilterOk(4, HE_CANCEL) && HistFilterOk(8, HE_KILL) && HistFilterOk(16, HE_GONE) && HistFilterOk(32, HE_MARK));
    CHECK(!HistFilterOk(0, HE_WIN) && !HistFilterOk(63 & ~8u, HE_KILL) && HistFilterOk(HF_ALL, HE_MARK) && !HistFilterOk(HF_ALL, 0) && !HistFilterOk(HF_ALL, 99));
    for (int t = 1; t <= HE_MAX; ++t) CHECK(HistFilterOk(HF_ALL, t));
    // ---- период и «сегодня» ----
    CHECK(HistPeriodFrom(0, T0) == 0 && HistPeriodFrom(1, T0) == 20790u * 86400u && HistPeriodFrom(2, T0) == T0 - 7 * 86400u && HistPeriodFrom(2, 100) == 0 && HistPeriodFrom(9, T0) == 0);
    CHECK(HistTodayFrom(LocalSecs(2026, 12, 3, 0, 0, 30), 1) == 20789u * 86400u + 60);            // до сброса 00:01: граница — вчерашняя
    CHECK(HistTodayFrom(LocalSecs(2026, 12, 3, 0, 1, 0), 1) == 20790u * 86400u + 60);
    CHECK(HistTodayFrom(LocalSecs(2026, 12, 3, 15, 0, 0), 1) == 20790u * 86400u + 60);
    CHECK(HistTodayFrom(LocalSecs(2026, 12, 3, 22, 59, 0), 1380) == 20789u * 86400u + 1380u * 60);
    CHECK(HistTodayFrom(LocalSecs(2026, 12, 3, 23, 0, 0), 1380) == 20790u * 86400u + 1380u * 60);
    CHECK(HistTodayFrom(5, 1) == 0);
    // ---- состояние аккаунта: запуск, закрытие, отметка ----
    const unsigned FA = HistHash(L"a.bat"), FB = HistHash(L"b.bat");
    const unsigned T1 = LocalSecs(2026, 12, 3, 14, 0, 0);
    HStat st; HEv v[8];
    mk(v[0], T1 - 90000, HE_WIN, 0, 1, 0, FA, L"a");          // вчера
    mk(v[1], T1, HE_WIN, 0, 1, 0, FA, L"a");
    mk(v[2], T1 + 60, HE_WIN, 0, 1, 0, FB, L"b");
    mk(v[3], T1 + 120, HE_QUEUE, 1, 1, 3, FA, L"a");
    mk(v[4], T1 + 1200, HE_KILL, 0, 1, 0, FA, L"a");
    mk(v[5], T1 + 1260, HE_CANCEL, 1, 0, 2, FA, L"");
    mk(v[6], T1 + 1800, HE_WIN, 0, 1, 0, FA, L"a");
    mk(v[7], T1 + 2400, HE_KILL, 2, 0, 2, 0, L"");            // «убить все»
    HistStat(v, 6, FA, T1 - 10, &st); CHECK(st.win == 1 && st.close == 4 && st.mark == -1 && st.starts == 1);
    HistStat(v, 6, FA, 0, &st); CHECK(st.win == 1 && st.starts == 2);
    HistStat(v, 7, FA, T1 - 10, &st); CHECK(st.win == 6 && st.close == -1 && st.starts == 2);     // новый запуск сбрасывает прежнее закрытие
    HistStat(v, 8, FA, T1 - 10, &st); CHECK(st.win == 6 && st.close == 7);
    HistStat(v, 8, FB, 0, &st); CHECK(st.win == 2 && st.close == 7 && st.starts == 1);
    HistStat(v, 8, 0, 0, &st); CHECK(st.win == -1 && st.close == -1 && st.mark == -1 && st.starts == 0);
    { HEv z; mk(z, T1, HE_KILL, 1, 0, 0, 0, L"notepad.exe"); HistStat(&z, 1, 0, 0, &st); CHECK(st.close == -1); }   // хэш 0 — «файла нет»
    HistStat(v, 8, FA, T1 + 1000, &st); CHECK(st.win == 6 && st.starts == 1);
    HistStat(v, 5, FA, T1 + 1000, &st); CHECK(st.win == -1 && st.close == 4);                     // убийство без запуска в периоде
    wchar_t o2[200];
    HistStat(v, 6, FA, T1 - 10, &st); HistFmtRow(o2, 200, v, st, true, T1); CHECK(eqw(o2, L"запуск 14:00\tF12 14:20\tпроработан"));
    HistStat(v, 7, FA, T1 - 10, &st); HistFmtRow(o2, 200, v, st, false, T1); CHECK(eqw(o2, L"запуск 14:30 (×2)\t—\tне отмечен"));
    HistStat(v, 8, FB, 0, &st); HistFmtRow(o2, 200, v, st, false, T1); CHECK(eqw(o2, L"запуск 14:01\tубиты все 14:40\tне отмечен"));
    HistStat(v, 8, HistHash(L"zz.bat"), 0, &st); HistFmtRow(o2, 200, v, st, false, T1); CHECK(eqw(o2, L"—\t—\tне отмечен"));
    HistFmtRow(o2, 8, v, st, false, T1); CHECK(lstrlenW(o2) <= 7);
    { HEv w[6];
      mk(w[0], T1 - 90000, HE_WIN, 0, 1, 0, FA, L"a"); mk(w[1], T1 + 60, HE_GONE, 0, 1, 0, FA, L"a");
      HistStat(w, 2, FA, 0, &st); HistFmtRow(o2, 200, w, st, false, T1); CHECK(eqw(o2, L"запуск 02.12 13:00\tпропало 14:01\tне отмечен"));
      mk(w[2], T1 + 120, HE_KILL, 2, 0, 1, 0, L"");                                             // уже закрыт: «убить все» не затирает
      HistStat(w, 3, FA, 0, &st); CHECK(st.close == 1);
      mk(w[0], T1, HE_WIN, 1, 0, 0, FA, L"a"); mk(w[1], T1 + 60, HE_KILL, 2, 0, 1, 0, L"");       // неудачный запуск «убить все» не закрывает
      HistStat(w, 2, FA, 0, &st); HistFmtRow(o2, 200, w, st, false, T1); CHECK(st.starts == 0 && eqw(o2, L"не удался 14:00\t—\tне отмечен"));
      mk(w[0], T1, HE_WIN, 0, 0, 0, FA, L"a"); mk(w[1], T1 + 60, HE_WIN, 1, 0, 0, FA, L"a"); mk(w[2], T1 + 90, HE_WIN, 0, 0, 0, FA, L"a"); mk(w[3], T1 + 120, HE_WIN, 1, 0, 0, FA, L"a");
      HistStat(w, 4, FA, 0, &st); HistFmtRow(o2, 200, w, st, false, T1); CHECK(st.starts == 2 && eqw(o2, L"не удался 14:02\t—\tне отмечен"));
      mk(w[0], T1, HE_GONE, 1, 0, 0, FA, L"a"); mk(w[1], T1 + 3600, HE_MARK, 0, 0, 0, FA, L"a");
      HistStat(w, 2, FA, 0, &st); CHECK(st.mark == 1);
      HistFmtRow(o2, 200, w, st, true, T1); CHECK(eqw(o2, L"—\tне появилось 14:00\tпроработан, вручную 15:00"));
      HistFmtRow(o2, 200, w, st, false, T1); CHECK(eqw(o2, L"—\tне появилось 14:00\tне отмечен"));
      mk(w[1], T1 + 3600, HE_MARK, 1, 0, 0, FA, L"a"); HistStat(w, 2, FA, 0, &st);
      HistFmtRow(o2, 200, w, st, false, T1); CHECK(eqw(o2, L"—\tне появилось 14:00\tснята 15:00"));
      HistFmtRow(o2, 200, w, st, true, T1); CHECK(eqw(o2, L"—\tне появилось 14:00\tпроработан")); }
    // ---- закрыто без отметки (F10) ----
    { HEv w[3];
      mk(w[0], T1, HE_WIN, 0, 1, 0, FA, L"a"); mk(w[1], T1 + 60, HE_KILL, 3, 1, 0, FA, L"a");
      HistStat(w, 2, FA, 0, &st); CHECK(st.win == 0 && st.close == 1 && st.mark == -1);
      HistFmtRow(o2, 200, w, st, false, T1); CHECK(eqw(o2, L"запуск 14:00\tF10 14:01\tне отмечен"));
      HistFmtEvent(o, 200, w[1]); CHECK(eqw(o, L"03.12 14:01:00\tЗакрыто без отметки\ta\tпачка 1"));
      HSum z = { 0, 0, 0, 0, 0, 0, 0 }; HistSumAdd(&z, w, st);
      CHECK(z.run == 1 && z.nomark == 1 && z.f12 == 0 && z.all == 0);
      HistFmtSum(o2, 200, z); CHECK(eqw(o2, L"Запущено: 1, убито по F12: 0, пропало: 0, без отметки: 1"));
      mk(w[2], T1 + 120, HE_WIN, 0, 1, 0, FA, L"a"); HistStat(w, 3, FA, 0, &st); CHECK(st.close == -1 && st.starts == 2); }   // новый запуск сбрасывает закрытие
    // ---- итог по аккаунтам ----
    { HSum u = { 0, 0, 0, 0, 0, 0, 0 }; HEv w[6];
      mk(w[0], T1, HE_WIN, 0, 0, 0, FA, L"a"); mk(w[1], T1, HE_WIN, 1, 0, 0, FA, L"a"); mk(w[2], T1, HE_KILL, 0, 0, 0, FA, L"a");
      mk(w[3], T1, HE_KILL, 2, 0, 1, 0, L""); mk(w[4], T1, HE_GONE, 0, 0, 0, FA, L"a"); mk(w[5], T1, HE_GONE, 1, 0, 0, FA, L"a");
      HStat a = { 0, 2, -1, 1 }; HistSumAdd(&u, w, a);
      HistFmtSum(o2, 200, u); CHECK(eqw(o2, L"Запущено: 1, убито по F12: 1, пропало: 0"));
      a.win = 1; a.close = -1; HistSumAdd(&u, w, a);
      a.win = -1; a.close = 3; HistSumAdd(&u, w, a);
      a.close = 4; HistSumAdd(&u, w, a); HistSumAdd(&u, w, a);
      a.close = 5; HistSumAdd(&u, w, a);
      CHECK(u.run == 1 && u.fail == 1 && u.f12 == 1 && u.all == 1 && u.gone == 2 && u.noshow == 1);
      HistFmtSum(o2, 200, u); CHECK(eqw(o2, L"Запущено: 1, убито по F12: 1, пропало: 2, убиты все: 1, не появилось: 1, не удалось: 1")); }
    { HEv full; full.t = 7; full.type = HE_WIN; full.sub = 0; full.batch = 0; full.cnt = 0; full.fh = 1;
      for (int i = 0; i < HL_LOGIN; ++i) full.login[i] = L'x';                                  // без конца строки: в файл уходит 23 символа
      HistEncode(full, b); CHECK(b[16 + 2 * 23] == 0 && b[17 + 2 * 23] == 0 && HistDecode(b, &d) && lstrlenW(d.login) == 23);
      HistEncode(full, b); for (int i = 0; i < HL_LOGIN; ++i) { b[16 + 2 * i] = 'y'; b[17 + 2 * i] = 0; }   // повреждённый файл: нет нулевого символа
      CHECK(HistDecode(b, &d) && lstrlenW(d.login) == HL_LOGIN - 1); }

    // ---- обрезка по размеру и сроку ----
    CHECK(HistTargetRecs(512) == 6144 && HistTargetRecs(32) == 384 && HistTargetRecs(1) == 16 && HistTargetRecs(8192) == 98304);
    CHECK(!HistOverSize(524288ULL, 512) && HistOverSize(524289ULL, 512) && !HistOverSize(0, 32) && HistOverSize(32 * 1024ULL + 1, 32));
    CHECK(HistAgeCutoff(1000000u, 60) == 0 && HistAgeCutoff(6000000u, 60) == 6000000u - 5184000u && HistAgeCutoff(100000u, 1) == 13600u && HistAgeCutoff(86400u, 1) == 0 && HistAgeCutoff(86401u, 1) == 1u && HistAgeCutoff(9000000u, 0) == 9000000u - 86400u);
    const unsigned N = 400u * 86400u;
    CHECK(!HistNeedAge(N - 60u * 86400u, N, 60) && !HistNeedAge(N - 67u * 86400u, N, 60) && HistNeedAge(N - 67u * 86400u - 1, N, 60) && HistNeedAge(0, N, 60));
    CHECK(HistNeedAge(N - 5u * 86400u - 1, N, 4) && !HistNeedAge(N - 5u * 86400u, N, 4) && !HistNeedAge(1, 86400u, 1));     // срок 4: запас 1 сутки; рано — не считаем
    CHECK(HistKeepStart(100, 75, 0) == 25 && HistKeepStart(100, 75, 40) == 40 && HistKeepStart(100, 75, 10) == 25 && HistKeepStart(100, 200, 0) == 0);
    CHECK(HistKeepStart(100, 75, 100) == 100 && HistKeepStart(10, 5, 50) == 10 && HistKeepStart(0, 5, 0) == 0 && HistKeepStart(75, 75, 0) == 0 && HistKeepStart(76, 75, 0) == 1);
    // ---- список «проработано» и поиск по логину ----
    g_doneN = 0; g_accN = 0;
    CHECK(DoneAdd(L"a.bat") && DoneAdd(L"b.bat") && DoneAdd(L"c.bat"));
    CHECK(DoneRemove(L"B.BAT") && g_doneN == 2 && eqw(g_done[0], L"a.bat") && eqw(g_done[1], L"c.bat") && DoneFind(L"b.bat") < 0);
    CHECK(!DoneRemove(L"b.bat") && !DoneRemove(L"") && g_doneN == 2);
    CHECK(DoneRemove(L"c.bat") && DoneRemove(L"a.bat") && g_doneN == 0 && !DoneRemove(L"a.bat"));
    memset(g_acc, 0, sizeof g_acc);
    CopyStr(g_acc[0].login, L"Alpha", LA_LOGIN_LEN); CopyStr(g_acc[1].login, L"beta", LA_LOGIN_LEN); CopyStr(g_acc[2].login, L"beta", LA_LOGIN_LEN); g_accN = 3;
    CopyStr(g_acc[3].login, L"", LA_LOGIN_LEN); g_accN = 4; CHECK(AccByLogin(L"") == -1); g_accN = 3;
    CHECK(AccByLogin(L"alpha") == 0 && AccByLogin(L"BETA") == 1 && AccByLogin(L"gamma") == -1 && AccByLogin(L"") == -1);
    printf("checks=%d fails=%d\n", checks, fails);
    return fails ? 1 : 0;
}
