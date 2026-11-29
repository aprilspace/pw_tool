// main.cpp — трей-программа для elementclient.exe
//   * F12 — завершает процесс активного окна (освобождает ОЗУ сразу)
//   * F11 — переключает графику: userdata\SystemSettings.ini подменяется шаблоном
//           SystemSettings_minimal.ini или SystemSettings_usual.ini (лежат рядом)
//   * раскидывает процессы elementclient.exe по ядрам
//   * иконка в трее; меню: «Раскидывание по ядрам» (по умолчанию выкл),
//     «Убийство по F12» (вкл), «Переключение графики по F11» (вкл),
//     «Настройки...» (папка с игрой), «Закрыть программу»
//   * настройки хранятся в ini рядом с exe (pw_tool.exe -> pw_tool.ini)
//
// Максимально лёгкий вариант: без CRT и libstdc++, без кучи, один поток.
// Хук клавиатуры ставится только когда включено убийство по F12; F11 — системная
// горячая клавиша (RegisterHotKey): пока не нажата, программа ничего не делает.
// Память: рабочее множество обрезается после каждого действия, через 5 с после старта
// и далее раз в 30 с; службы текстового ввода Windows для процесса отключаются.
// Уведомление о смене графики: своё всплывающее окно (9 положений на выбор), звук через звуковую
// подсистему Windows (учитывает громкость). Автозапуск — задача планировщика (кнопка в настройках).
// Запуск аккаунтов: батники (start ElementClient.exe startbypatcher ... user: ... pwd: ...) из папки игры,
// пачками по N окон с задержкой, из меню в трее (отдельные батники и «все пачки» тоже).
// Выбор папки игры — своё окно (можно вставить путь). Тема: «Как в системе / Тёмная / Светлая» (меню в трее, окно настроек, сообщения). Тёмные окна и меню
// существуют только пока открыты; в простое тема ничего не занимает.
// Надёжность: при сбое — запись в pw_tool.log и автоперезапуск; чужие WM_CLOSE/WM_QUIT
// игнорируются (выход только из меню); хук F12 переустанавливается раз в 30 с (Windows
// молча снимает его, если процесс не успел ответить); подвисшее окно (Ghost) убивается
// как настоящее. Журнал pw_tool.log лежит рядом с exe.
// Переключатели сборки для поиска причин (добавлять к команде): -DNO_TSF_DISABLE — не отключать
// службы текстового ввода; -DKEEP_SHELL32 — не выгружать shell32 после регистрации значка.
//
// СБОРКА (одна команда; icon.o лежит рядом с main.cpp и содержит иконку программы):
//   C:\Apps\w64devkit\bin\g++.exe -Os -s -D_UNICODE -DUNICODE main.cpp icon.o -o pw_tool.exe -mwindows -nostartfiles -Wl,-e,tiny_entry,--gc-sections -ffunction-sections -fdata-sections -fno-exceptions -fno-rtti -fno-stack-protector -fno-ident -fno-tree-loop-distribute-patterns

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#ifndef WINVER
#define WINVER 0x0601
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <shellapi.h>

// ===================== Настройки =====================
static const wchar_t* const TARGET_EXE = L"elementclient.exe";
static const unsigned char  CORES[]    = { 0, 1, 2, 3 };   // ядра для клиентов
static const UINT           AFFINITY_MS = 12000;           // как часто искать новые окна, мс
static const DWORD          KILL_VK     = VK_F12;          // клавиша убийства активного окна
static const UINT           GFX_VK      = VK_F11;          // клавиша переключения графики
#define MAX_CLIENTS 32
#define NUM_CORES   ((int)sizeof(CORES))

// Папка с игрой по умолчанию (меняется в «Настройках»). В ней должна лежать папка userdata.
static const wchar_t* const DEFAULT_GAME_DIR = L"C:\\Program Files\\Comeback146.pw\\element";
#define F_CUR    L"userdata\\SystemSettings.ini"           // файл, который читает игра
#define F_MIN    L"userdata\\SystemSettings_minimal.ini"   // шаблон «минимум»
#define F_USUAL  L"userdata\\SystemSettings_usual.ini"     // шаблон «обычная графика»

// Эти процессы не трогаем, даже если они в фокусе
// (клик по рабочему столу/панели задач = фокус у explorer.exe)
static const wchar_t* const PROTECTED_EXE[] = {
    L"explorer.exe", L"dwm.exe", L"winlogon.exe", L"csrss.exe",
    L"wininit.exe",  L"services.exe", L"lsass.exe", L"smss.exe"
};
// =====================================================

#define WM_KILL      (WM_APP + 0)      // хук -> окно: убить PID из wParam
#define WM_TRAY      (WM_APP + 1)      // сообщения от значка в трее
#define ID_AFFINITY  1
#define ID_KILL      2
#define ID_EXIT      3
#define ID_GFX       4
#define ID_SETTINGS  5
#define TIMER_AFF    1
#define TIMER_TRIM   2
#define TIMER_TOAST  3        // таймер на окне уведомления
#define TIMER_SND    4        // конец звука / выгрузка winmm
#define TIMER_FP     50       // таймер окна выбора папки (переход по вставленному пути)
#define TIMER_SW     51       // таймер секундомера (только пока открыто его окно)
#define HK_GFX       1
#define HK_KILL      2        // запасной путь F12: системная горячая клавиша (хук Windows может молча сняться)
#define IDC_PATH     100
#define IDC_BROWSE   101
#define IDC_TH_SYS   110      // переключатель темы: 110 + номер (0 система, 1 тёмная, 2 светлая)
#define IDC_TH_DARK  111
#define IDC_TH_LIGHT 112
#define IDC_MSGICON  120
#define IDC_MSGTEXT  121
#define TPL_WORDS    560      // размер буфера шаблона окна настроек (слов)
#define IDC_AUTOSTART 130     // кнопка «Добавить в автозапуск» / «Убрать из автозапуска»
#define IDC_POS      131      // схема расположения уведомлений
#define IDC_FP_EDIT  140      // окно выбора папки: путь, быстрые кнопки, список
#define IDC_FP_LIST  141
#define IDC_FP_PC    142
#define IDC_FP_DESK  143
#define IDC_FP_SYS   144
#define ID_INFO      6        // строка «Графика: ...» в меню (не нажимается)
#define ID_STOP      7        // «Остановить запуск»
#define ID_ALLB      8        // «Запустить все пачки»
#define ID_BATCH     200      // 200 + номер пачки (0..63)
#define ID_ONE       300      // 300 + номер записи (0..63): один батник
#define TIMER_LAUNCH 5        // следующий запуск из очереди
#define IDC_LAUNCH   132      // кнопка «Запуск аккаунтов...» в настройках
#define IDC_LA_LIST  150      // окно «Запуск аккаунтов»
#define IDC_LA_UP    151
#define IDC_LA_DOWN  152
#define IDC_LA_DEL   153
#define IDC_LA_SCAN  154
#define IDC_LA_SINGLE 155
#define IDC_LA_NAME  156
#define IDC_LA_HIDE  157
#define IDC_LA_N     158
#define IDC_LA_DELAY 159
#define IDC_LA_CALC  160      // «Авто: по ПК»
#define IDC_LA_CALC2 161      // «Авто: по нагрузке»
#define IDC_LA_LOAD  162      // время загрузки одного окна, с
#define IDC_LA_MEAS  163      // «Замерить...» (секундомер)
#define IDC_LA_MEMMB 164      // память окна, МБ
#define IDC_LA_RESMB 165      // резерв ОЗУ, МБ
#define IDC_LA_DEMAND 166     // нагрузка окна при загрузке, % ядра
#define IDC_LA_MEASMEM 167    // «Замер по окнам»
#define IDC_LA_SEC1  180      // заголовки блоков окна «Запуск аккаунтов» (рисуются сами)
#define IDC_LA_SEC2  181
#define IDC_LA_SEC3  182
#define IDC_LA_SEC4  183
#define IDC_LA_H1    190      // серые пояснения
#define IDC_LA_H2    191
#define IDC_LA_H3    192
#define IDC_LA_H4    193
#define IDC_LA_H5    194
#define IDC_LA_INFO  195      // итог «по ПК» под ресурсами
#define IDC_SW_HINT  170      // окно секундомера
#define IDC_SW_TIME  171
#define IDC_SW_GO    172
#define IDC_MM_HINT  175      // окно замера памяти окон
#define IDC_MM_N     176
#define IDC_MM_RUN   177
#define IDC_MM_STAT  178
#define IDC_MM_RES   179
#define IDC_MM_GO    185
#define IDC_LA_H6    196
#define IDC_LA_ORDER 197      // строка «Порядок» внизу окна «Запуск аккаунтов» (обычным цветом, не серым)
#define TIMER_MM     52       // таймер окна замера памяти (только пока оно открыто)
// Периодическая обрезка рабочего множества. Сразу после старта Windows ещё доинициализирует
// службы текстового ввода уже ПОСЛЕ первой обрезки, поэтому первый раз чистим через
// несколько секунд, дальше раз в полминуты.
#define TRIM_FIRST_MS  5000
#define TRIM_EVERY_MS  30000
#define LOG_MAX            131072   // pw_tool.log: при превышении журнал начинается заново
#define BEAT_EVERY         20       // строка «alive» в журнал раз в 20 тиков таймера (~10 минут)
#define RESTART_MIN_UPTIME 20000    // после сбоя перезапускаемся, только если проработали дольше 20 с

static HINSTANCE g_hInst;
static HWND      g_hwnd;
static HICON     g_hIcon;
static HHOOK     g_hook;
static UINT      g_msgTaskbar;
static bool      g_affOn   = false;    // раскидывание: по умолчанию выкл
static bool      g_killOn  = true;     // убийство по F12: по умолчанию вкл
static bool      g_gfxOn   = true;     // переключение графики по F11: по умолчанию вкл
static bool      g_keyDown;
static bool      g_trimLong;           // таймер обрезки уже переведён на редкий интервал
static bool      g_dlgOpen;            // окно настроек уже открыто
static int       g_theme;              // 0 — как в системе (по умолчанию), 1 — тёмная, 2 — светлая
static int       g_toastPos = 8;       // положение уведомлений 0..8 (8 — справа внизу, по умолчанию)
static DWORD     g_lastEvent;
static DWORD     g_pid[MAX_CLIENTS];   // PID -> индекс ядра (раздача не «плывёт»)
static unsigned char g_core[MAX_CLIENTS];
static int       g_n;
static WNDCLASSW        g_wc;          // глобальные: нулевая инициализация без memset
static NOTIFYICONDATAW  g_nid;
static wchar_t   g_ini[MAX_PATH + 8];
static wchar_t   g_dir[MAX_PATH];      // папка с игрой
static wchar_t   g_log[MAX_PATH + 8];  // журнал pw_tool.log рядом с exe
static HANDLE    g_mutex;
static DWORD     g_startTick;
static bool      g_exiting;            // выход выбран пользователем в меню
static int       g_beat, g_quitIgnored;
typedef HWND (WINAPI *HungFromGhostFn)(HWND);
static HungFromGhostFn g_hungFromGhost; // HungWindowFromGhostWindow из user32 (может отсутствовать)

// Шаблоны настроек графики (точные копии файлов; создаются, только если их нет на диске)
static const char INI_MIN[] =
    "[Info]\r\n"
    "card = AMD Radeon R7 Graphics\r\n"
    "driver = aticfx32.dll\r\n"
    "version = 27.20.20913.2000\r\n"
    "vendor = 00001002\r\n"
    "deviceid = 00009874\r\n"
    "subsysid = 8333103c\r\n"
    "guid = {D7B71EE2-DB34-11CF-5C74-82F273C2D635}\r\n"
    "\r\n"
    "[Video]\r\n"
    "Level = 0\r\n"
    "Sight = 0\r\n"
    "WaterEffect = 0\r\n"
    "SimpleTerrain = 1\r\n"
    "TreeDetail = 0\r\n"
    "GrassDetail = 0\r\n"
    "CloudDetail = 0\r\n"
    "Shadow = 0\r\n"
    "MipMapBias = 0\r\n"
    "FullGlow = 0\r\n"
    "SpaceWarp = 0\r\n"
    "SunFlare = 0\r\n"
    "AdvancedWaterUD = 0\r\n"
    "RenderWid = 1024\r\n"
    "RenderHei = 768\r\n"
    "TexDetail = 0\r\n"
    "SoundQuality = 2\r\n"
    "FullScreen = 0\r\n"
    "WideScreen = 0\r\n"
    "ScaleUI = 0\r\n"
    "VerticalSync = 0\r\n"
    "Gamma = 0\r\n"
    "\r\n"
    "[Audio]\r\n"
    "SoundVol = 0\r\n"
    "MusicVol = 0\r\n"
    "\r\n"
    "[UI]\r\n"
    "Theme = 0\r\n"
    "SkipSelectTransmitMap = 0\r\n"
    "\r\n"
    "[Optimize]\r\n"
    "ExcludeHost = 0\r\n"
    "HidePlayerCast = 1\r\n"
    "HideNPCCast = 1\r\n"
    "HidePlayerAttack = 1\r\n"
    "HideNPCAttack = 1\r\n"
    "HidePlayerFly = 1\r\n"
    "HideNPCFly = 1\r\n"
    "HidePlayerHit = 1\r\n"
    "HideNPCHit = 1\r\n"
    "HidePlayerState = 1\r\n"
    "HideNPCState = 1\r\n"
    "HideWeaponStone = 1\r\n"
    "HideArmorStone = 1\r\n"
    "HideSuite = 1\r\n"
    "AutoModelSimplify = 0\r\n"
    "SimplifyMode = 3\r\n"
    "HideFace = 0\r\n"
    "HideEquipment = 0\r\n"
    "HideCustomize = 0\r\n"
    "UseSimpleModel = 0\r\n"
    "ImportantMode = 0\r\n"
    "ImportantFlags = 2147483647\r\n"
    "\r\n"
    "[Comeback]\r\n"
    "RenderNoFocus = 0\r\n"
    "AutoAttackAfterSkillCast = 0\r\n"
    "EnableNoZoom = 1\r\n"
    "ShowPlayerTargetHP = 1\r\n"
    "ShowPlayerTargetOfTargetHP = 1\r\n"
    "HideElfOrSpriteRender = 1\r\n"
    "HidePetRender = 1\r\n"
    "HideTreeRender = 1\r\n"
    "HideGrassRender = 1\r\n"
    "HideQuestLightRender = 1\r\n"
    "HideFashionWeaponRender = 1\r\n"
    "HideSelfFashionWeapon = 0\r\n"
    "HideSelfWings = 1\r\n"
    "HideOtherWings = 1\r\n"
    "SaveAutoHPMP = 1\r\n"
    "SaveFlyHeight = 1\r\n"
    "HideCats = 1\r\n"
    "EnableDarkProfImgWhenTeamMemberExceedDist = 0\r\n"
    "MaxTeamMemberDistLightProfImg = 75.000000\r\n"
    "NameRenderDist = 0.000000\r\n"
    "UIScale = 0\r\n"
    "TeammainLockDragDrop = 0\r\n"
    "ItemIconMode = 0\r\n"
    "\r\n"
    "[VoiceChat]\r\n"
    "BroadcastMode = 0\r\n"
    "RecorderDevice = default\r\n"
    "PlaybackDevice = default\r\n"
    "RecorderVolume = 1.000000\r\n"
    "PlaybackVolume = 1.000000\r\n"
    "VoiceAutoConnect = 0\r\n"
    "\r\n";
static const char INI_USUAL[] =
    "[Info]\r\n"
    "card = AMD Radeon R7 Graphics\r\n"
    "driver = aticfx32.dll\r\n"
    "version = 27.20.20913.2000\r\n"
    "vendor = 00001002\r\n"
    "deviceid = 00009874\r\n"
    "subsysid = 8333103c\r\n"
    "guid = {D7B71EE2-DB34-11CF-5C74-82F273C2D635}\r\n"
    "\r\n"
    "[Video]\r\n"
    "Level = 0\r\n"
    "Sight = 0\r\n"
    "WaterEffect = 1\r\n"
    "SimpleTerrain = 0\r\n"
    "TreeDetail = 0\r\n"
    "GrassDetail = 0\r\n"
    "CloudDetail = 0\r\n"
    "Shadow = 0\r\n"
    "MipMapBias = 0\r\n"
    "FullGlow = 1\r\n"
    "SpaceWarp = 0\r\n"
    "SunFlare = 0\r\n"
    "AdvancedWaterUD = 0\r\n"
    "RenderWid = 1600\r\n"
    "RenderHei = 900\r\n"
    "TexDetail = 0\r\n"
    "SoundQuality = 0\r\n"
    "FullScreen = 0\r\n"
    "WideScreen = 0\r\n"
    "ScaleUI = 1\r\n"
    "VerticalSync = 0\r\n"
    "Gamma = 0\r\n"
    "\r\n"
    "[Audio]\r\n"
    "SoundVol = 100\r\n"
    "MusicVol = 0\r\n"
    "\r\n"
    "[UI]\r\n"
    "Theme = 0\r\n"
    "SkipSelectTransmitMap = 0\r\n"
    "\r\n"
    "[Optimize]\r\n"
    "ExcludeHost = 1\r\n"
    "HidePlayerCast = 1\r\n"
    "HideNPCCast = 1\r\n"
    "HidePlayerAttack = 1\r\n"
    "HideNPCAttack = 1\r\n"
    "HidePlayerFly = 1\r\n"
    "HideNPCFly = 1\r\n"
    "HidePlayerHit = 1\r\n"
    "HideNPCHit = 1\r\n"
    "HidePlayerState = 1\r\n"
    "HideNPCState = 1\r\n"
    "HideWeaponStone = 1\r\n"
    "HideArmorStone = 1\r\n"
    "HideSuite = 1\r\n"
    "AutoModelSimplify = 0\r\n"
    "SimplifyMode = 3\r\n"
    "HideFace = 0\r\n"
    "HideEquipment = 0\r\n"
    "HideCustomize = 0\r\n"
    "UseSimpleModel = 0\r\n"
    "ImportantMode = 0\r\n"
    "ImportantFlags = 2147483647\r\n"
    "\r\n"
    "[Comeback]\r\n"
    "RenderNoFocus = 0\r\n"
    "AutoAttackAfterSkillCast = 0\r\n"
    "EnableNoZoom = 1\r\n"
    "ShowPlayerTargetHP = 1\r\n"
    "ShowPlayerTargetOfTargetHP = 1\r\n"
    "HideElfOrSpriteRender = 1\r\n"
    "HidePetRender = 1\r\n"
    "HideTreeRender = 1\r\n"
    "HideGrassRender = 1\r\n"
    "HideQuestLightRender = 1\r\n"
    "HideFashionWeaponRender = 1\r\n"
    "HideSelfFashionWeapon = 0\r\n"
    "HideSelfWings = 0\r\n"
    "HideOtherWings = 1\r\n"
    "SaveAutoHPMP = 1\r\n"
    "SaveFlyHeight = 1\r\n"
    "HideCats = 1\r\n"
    "EnableDarkProfImgWhenTeamMemberExceedDist = 0\r\n"
    "MaxTeamMemberDistLightProfImg = 75.000000\r\n"
    "NameRenderDist = 0.000000\r\n"
    "UIScale = 0\r\n"
    "TeammainLockDragDrop = 0\r\n"
    "ItemIconMode = 0\r\n"
    "\r\n"
    "[VoiceChat]\r\n"
    "BroadcastMode = 0\r\n"
    "RecorderDevice = default\r\n"
    "PlaybackDevice = default\r\n"
    "RecorderVolume = 1.000000\r\n"
    "PlaybackVolume = 1.000000\r\n"
    "VoiceAutoConnect = 0\r\n"
    "\r\n";

// ---------- мелкие помощники вместо CRT ----------
static wchar_t LowerW(wchar_t c) {
    return (c >= L'A' && c <= L'Z') ? (wchar_t)(c + 32) : c;
}

static bool EqNoCase(const wchar_t* a, const wchar_t* b) {
    while (*a && LowerW(*a) == LowerW(*b)) { ++a; ++b; }
    return LowerW(*a) == LowerW(*b);
}

static void CopyStr(wchar_t* dst, const wchar_t* src, int cap) {
    int i = 0;
    for (; src[i] && i < cap - 1; ++i) dst[i] = src[i];
    dst[i] = 0;
}

// dir + "\" + name в out (размер MAX_PATH); false, если не помещается или dir пуст
static bool MakePath(wchar_t* out, const wchar_t* dir, const wchar_t* name) {
    int i = 0;
    for (const wchar_t* p = dir; *p; ++p) {
        if (i >= MAX_PATH - 2) return false;
        out[i++] = *p;
    }
    while (i > 0 && out[i - 1] == L'\\') --i;
    if (i == 0) return false;
    out[i++] = L'\\';
    for (const wchar_t* p = name; *p; ++p) {
        if (i >= MAX_PATH - 1) return false;
        out[i++] = *p;
    }
    out[i] = 0;
    return true;
}

static void Trim() {
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
}

static void* Proc(HMODULE m, const char* name) {
    return (void*)GetProcAddress(m, name);
}

// ---------- права администратора ----------
// Нужны, если игра запущена от админа: иначе хук не получает F12 из её окна,
// а TerminateProcess получает отказ. shell32/advapi32 грузим на момент проверки,
// а не линкуем статически: в обычной работе они в памяти процесса не висят.
typedef BOOL      (WINAPI *OpenProcessTokenFn)(HANDLE, DWORD, PHANDLE);
typedef BOOL      (WINAPI *GetTokenInformationFn)(HANDLE, TOKEN_INFORMATION_CLASS, LPVOID, DWORD, PDWORD);
typedef HINSTANCE (WINAPI *ShellExecuteWFn)(HWND, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, INT);
typedef BOOL      (WINAPI *ShellNotifyIconWFn)(DWORD, PNOTIFYICONDATAW);

static bool IsElevated() {
    bool res = true;   // не смогли определить: считаем, что всё ок (чтобы не зациклить перезапуск)
    HMODULE adv = LoadLibraryW(L"advapi32.dll");
    if (adv) {
        OpenProcessTokenFn    op = reinterpret_cast<OpenProcessTokenFn>(Proc(adv, "OpenProcessToken"));
        GetTokenInformationFn gt = reinterpret_cast<GetTokenInformationFn>(Proc(adv, "GetTokenInformation"));
        HANDLE tok = NULL;
        if (op && gt && op(GetCurrentProcess(), TOKEN_QUERY, &tok)) {
            TOKEN_ELEVATION e;
            DWORD sz = 0;
            e.TokenIsElevated = 0;
            if (gt(tok, TokenElevation, &e, sizeof(e), &sz)) res = (e.TokenIsElevated != 0);
            CloseHandle(tok);
        }
        FreeLibrary(adv);
    }
    return res;
}

static void RelaunchElevated() {
    wchar_t path[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return;
    HMODULE sh = LoadLibraryW(L"shell32.dll");
    if (!sh) return;
    ShellExecuteWFn fn = reinterpret_cast<ShellExecuteWFn>(Proc(sh, "ShellExecuteW"));
    if (fn) {
        HINSTANCE r = fn(NULL, L"runas", path, NULL, NULL, SW_HIDE);
        if ((INT_PTR)r > 32) ExitProcess(0);   // админский экземпляр запущен, этот закрываем
    }
    FreeLibrary(sh);                           // отказ в UAC: работаем без админа
}

// ---------- ini ----------
// pw_tool.exe -> pw_tool.ini / pw_tool.log (рядом с exe, имя как у программы)
static void MakeSibling(wchar_t* out, const wchar_t* ext) {
    DWORD n = GetModuleFileNameW(NULL, out, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) { out[0] = 0; return; }
    wchar_t* dot = NULL;
    for (wchar_t* p = out; *p; ++p) {
        if (*p == L'\\') dot = NULL;
        else if (*p == L'.') dot = p;
    }
    if (!dot) dot = out + n;
    int i = 0;
    for (; ext[i]; ++i) dot[i] = ext[i];
    dot[i] = 0;
}

static void InitPaths() {
    MakeSibling(g_ini, L".ini");
    MakeSibling(g_log, L".log");
}

static void LoadIni() {
    if (!g_ini[0]) { CopyStr(g_dir, DEFAULT_GAME_DIR, MAX_PATH); return; }
    g_affOn  = GetPrivateProfileIntW(L"main", L"affinity", 0, g_ini) != 0;
    g_killOn = GetPrivateProfileIntW(L"main", L"kill",     1, g_ini) != 0;
    g_gfxOn  = GetPrivateProfileIntW(L"main", L"gfx",      1, g_ini) != 0;
    g_theme  = (int)GetPrivateProfileIntW(L"main", L"theme", 0, g_ini);
    if (g_theme < 0 || g_theme > 2) g_theme = 0;
    g_toastPos = (int)GetPrivateProfileIntW(L"main", L"toastpos", 8, g_ini);
    if (g_toastPos < 0 || g_toastPos > 8) g_toastPos = 8;
    GetPrivateProfileStringW(L"main", L"gamedir", DEFAULT_GAME_DIR, g_dir, MAX_PATH, g_ini);
}

static void SaveIni() {
    if (!g_ini[0]) return;
    WritePrivateProfileStringW(L"main", L"affinity", g_affOn  ? L"1" : L"0", g_ini);
    WritePrivateProfileStringW(L"main", L"kill",     g_killOn ? L"1" : L"0", g_ini);
    WritePrivateProfileStringW(L"main", L"gfx",      g_gfxOn  ? L"1" : L"0", g_ini);
    WritePrivateProfileStringW(L"main", L"theme",    g_theme == 1 ? L"1" : (g_theme == 2 ? L"2" : L"0"), g_ini);
    wchar_t tp[2] = { (wchar_t)(L'0' + ((g_toastPos < 0 || g_toastPos > 8) ? 8 : g_toastPos)), 0 };
    WritePrivateProfileStringW(L"main", L"toastpos", tp, g_ini);
}

static void SaveGameDir() {
    if (!g_ini[0]) return;
    WritePrivateProfileStringW(L"main", L"gamedir", g_dir, g_ini);
}

// ---------- журнал pw_tool.log ----------
// Пишется только по событиям (старт, сбой, отказ убить, чужой WM_CLOSE, раз в ~10 минут «alive»):
// в обычной работе ни ОЗУ, ни процессор не тратятся. Нужен, чтобы понять, почему программа пропала.
struct LogBuf { char b[200]; int n; };

static void LbAdd(LogBuf& l, const char* s) {
    while (*s && l.n < (int)sizeof(l.b) - 1) l.b[l.n++] = *s++;
}

static void LbAddW(LogBuf& l, const wchar_t* s) {
    for (; *s && l.n < (int)sizeof(l.b) - 1; ++s)
        l.b[l.n++] = (*s >= 32 && *s < 127) ? (char)*s : '?';
}

static void LbAddNum(LogBuf& l, ULONG_PTR v, bool hex) {
    char t[20];
    int k = 0;
    const unsigned base = hex ? 16 : 10;
    do {
        unsigned d = (unsigned)(v % base);
        t[k++] = (char)(d < 10 ? '0' + d : 'a' + (d - 10));
        v /= base;
    } while (v && k < 20);
    while (k && l.n < (int)sizeof(l.b) - 1) l.b[l.n++] = t[--k];
}

static int Dig(char* p, unsigned v, int w) {
    for (int i = w - 1; i >= 0; --i) { p[i] = (char)('0' + v % 10); v /= 10; }
    return w;
}

static HANDLE OpenLog() {
    return CreateFileW(g_log, FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
}

static void LogOut(const LogBuf& l) {
    if (!g_log[0]) return;
    HANDLE h = OpenLog();
    if (h != INVALID_HANDLE_VALUE) {
        DWORD sz = GetFileSize(h, NULL);
        if (sz != INVALID_FILE_SIZE && sz > LOG_MAX) {     // журнал разросся: начинаем заново
            CloseHandle(h);
            DeleteFileW(g_log);
            h = OpenLog();
        }
    }
    if (h == INVALID_HANDLE_VALUE) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    char line[240];
    int n = 0;
    n += Dig(line + n, st.wYear, 4);   line[n++] = '-';
    n += Dig(line + n, st.wMonth, 2);  line[n++] = '-';
    n += Dig(line + n, st.wDay, 2);    line[n++] = ' ';
    n += Dig(line + n, st.wHour, 2);   line[n++] = ':';
    n += Dig(line + n, st.wMinute, 2); line[n++] = ':';
    n += Dig(line + n, st.wSecond, 2); line[n++] = ' ';
    for (int i = 0; i < l.n; ++i) line[n++] = l.b[i];
    line[n++] = '\r';
    line[n++] = '\n';
    DWORD w = 0;
    WriteFile(h, line, (DWORD)n, &w, NULL);
    CloseHandle(h);
}

static void LogMsg(const char* s) {
    LogBuf l;
    l.n = 0;
    LbAdd(l, s);
    LogOut(l);
}

// ---------- убийство ----------
// Когда окно зависло или грузится, Windows подменяет его «призраком» (класс Ghost). Призрак принадлежит
// не игре, а системе (dwm/explorer), поэтому F12 попадал в защищённый процесс и «не работал».
// Для призрака находим настоящее окно: сначала системной функцией HungWindowFromGhostWindow, а если
// её нет или она ничего не вернула — по заголовку среди зависших окон.
struct GhostSearch { HWND ghost; wchar_t title[96]; HWND found; };

static BOOL CALLBACK FindHungProc(HWND h, LPARAM lp) {
    GhostSearch* s = reinterpret_cast<GhostSearch*>(lp);
    if (h == s->ghost || !IsHungAppWindow(h)) return TRUE;
    wchar_t t[96];
    int n = GetWindowTextW(h, t, 96);
    if (n <= 0) return TRUE;
    for (int i = 0; i < n; ++i)
        if (s->title[i] != t[i]) return TRUE;   // заголовок призрака начинается с заголовка настоящего окна
    if (s->title[n] != L' ' || s->title[n + 1] != L'(') return TRUE;   // и продолжается « (Не отвечает)»: так «PW» не путается с «PW Test»
    s->found = h;
    return FALSE;
}

static HWND FindHungByTitle(HWND ghost) {
    GhostSearch s;
    s.ghost = ghost;
    s.found = NULL;
    s.title[0] = 0;
    if (GetWindowTextW(ghost, s.title, 96) <= 0) return NULL;
    EnumWindows(FindHungProc, reinterpret_cast<LPARAM>(&s));
    return s.found;
}

// PID процесса, которому принадлежит окно (для призрака — процесса настоящего зависшего окна)
static DWORD TargetPid(HWND w) {
    if (!w) return 0;
    wchar_t cls[8];
    if (GetClassNameW(w, cls, 8) && EqNoCase(cls, L"Ghost")) {
        HWND real = g_hungFromGhost ? g_hungFromGhost(w) : NULL;
        if (!real) real = FindHungByTitle(w);
        if (real) w = real;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    return pid;
}

static bool ExeName(HANDLE h, wchar_t* out) {
    wchar_t path[MAX_PATH];
    DWORD sz = MAX_PATH;
    if (!QueryFullProcessImageNameW(h, 0, path, &sz)) return false;
    const wchar_t* name = path;
    for (const wchar_t* p = path; *p; ++p)
        if (*p == L'\\') name = p + 1;
    CopyStr(out, name, MAX_PATH);
    return true;
}

static bool IsProtectedName(const wchar_t* name) {
    for (int i = 0; i < (int)(sizeof(PROTECTED_EXE) / sizeof(PROTECTED_EXE[0])); ++i)
        if (EqNoCase(name, PROTECTED_EXE[i])) return true;
    return false;
}

static void LogKill(const char* why, HWND w, DWORD pid, const wchar_t* exe, DWORD err) {
    LogBuf l;
    l.n = 0;
    LbAdd(l, "F12: not killed, ");
    LbAdd(l, why);
    LbAdd(l, " pid=");
    LbAddNum(l, pid, false);
    if (exe && exe[0]) { LbAdd(l, " exe="); LbAddW(l, exe); }
    wchar_t cls[64];
    cls[0] = 0;
    if (w) GetClassNameW(w, cls, 64);
    LbAdd(l, " class=");
    LbAddW(l, cls);
    if (err) { LbAdd(l, " err="); LbAddNum(l, err, false); }
    LogOut(l);
}

static void RearmHook();

// Зависшие окна игры (для случая, когда призрак не удалось сопоставить с настоящим окном штатно)
struct HungGames { RECT ref; bool hasRef; int n; DWORD pid[8]; RECT rc[8]; };

static BOOL CALLBACK FindHungGameProc(HWND h, LPARAM lp) {
    HungGames* g = reinterpret_cast<HungGames*>(lp);
    if (g->n >= 8 || !IsHungAppWindow(h)) return TRUE;
    wchar_t cls[8];
    if (GetClassNameW(h, cls, 8) && EqNoCase(cls, L"Ghost")) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (!pid) return TRUE;
    for (int i = 0; i < g->n; ++i) if (g->pid[i] == pid) return TRUE;
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return TRUE;
    wchar_t name[MAX_PATH];
    bool game = ExeName(p, name) && EqNoCase(name, TARGET_EXE);
    CloseHandle(p);
    if (!game) return TRUE;
    g->pid[g->n] = pid;
    GetWindowRect(h, &g->rc[g->n]);
    ++g->n;
    return TRUE;
}

// PID зависшего клиента игры: по совпадению рамки с призраком, иначе единственный зависший; 0 — не найден/неоднозначно
static DWORD HungGamePid(HWND ghost) {
    HungGames g;
    g.n = 0;
    g.hasRef = ghost && GetWindowRect(ghost, &g.ref);
    EnumWindows(FindHungGameProc, reinterpret_cast<LPARAM>(&g));
    if (g.n == 0) return 0;
    if (g.hasRef)
        for (int i = 0; i < g.n; ++i)
            if (g.rc[i].left == g.ref.left && g.rc[i].top == g.ref.top &&
                g.rc[i].right == g.ref.right && g.rc[i].bottom == g.ref.bottom) return g.pid[i];
    return g.n == 1 ? g.pid[0] : 0;
}

typedef BOOL (WINAPI *LookupPrivFn)(LPCWSTR, LPCWSTR, PLUID);
typedef BOOL (WINAPI *AdjustPrivFn)(HANDLE, BOOL, PTOKEN_PRIVILEGES, DWORD, PTOKEN_PRIVILEGES, PDWORD);

// Включает в токене SeDebugPrivilege (у админа он есть, но выключен): позволяет открыть процесс игры, даже если
// его права доступа ограничены (запущен другим пользователем, через планировщик и т.п.). Вызывается один раз и только
// после отказа в доступе; advapi32 грузится на время вызова.
static bool g_dbgTried;
static void EnableDebugPriv() {
    if (g_dbgTried) return;
    g_dbgTried = true;
    HMODULE adv = LoadLibraryW(L"advapi32.dll");
    if (!adv) return;
    OpenProcessTokenFn op = reinterpret_cast<OpenProcessTokenFn>(Proc(adv, "OpenProcessToken"));
    LookupPrivFn lk = reinterpret_cast<LookupPrivFn>(Proc(adv, "LookupPrivilegeValueW"));
    AdjustPrivFn ad = reinterpret_cast<AdjustPrivFn>(Proc(adv, "AdjustTokenPrivileges"));
    HANDLE tok = NULL;
    if (op && lk && ad && op(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok)) {
        TOKEN_PRIVILEGES tp;
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        if (lk(NULL, L"SeDebugPrivilege", &tp.Privileges[0].Luid)) ad(tok, FALSE, &tp, 0, NULL, NULL);
        CloseHandle(tok);
    }
    FreeLibrary(adv);
}

static bool g_lastProtected;   // последний KillPid отказал, потому что процесс системный

// Завершает процесс; true — TerminateProcess принят. После вызова ждёт до 0,5 с и пишет в журнал результат.
static bool KillPid(HWND w, DWORD pid) {
    g_lastProtected = false;
    const DWORD acc = PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE;
    HANDLE h = OpenProcess(acc, FALSE, pid);
    if (!h && GetLastError() == ERROR_ACCESS_DENIED && !g_dbgTried) {
        EnableDebugPriv();
        h = OpenProcess(acc, FALSE, pid);
    }
    if (!h) { LogKill("cannot open process", w, pid, NULL, GetLastError()); return false; }
    wchar_t name[MAX_PATH];
    bool ok = false;
    if (!ExeName(h, name)) {
        LogKill("unknown process", w, pid, NULL, GetLastError());   // не опознали: не трогаем
    } else if (IsProtectedName(name)) {
        g_lastProtected = true;
        LogKill("protected process", w, pid, name, 0);
    } else if (!TerminateProcess(h, 1)) {
        LogKill("TerminateProcess failed", w, pid, name, GetLastError());
    } else {
        ok = true;
        LogBuf l;
        l.n = 0;
        if (WaitForSingleObject(h, 500) == WAIT_OBJECT_0) {
            LbAdd(l, "F12: killed pid=");
        } else {
            LbAdd(l, "F12: TerminateProcess accepted but process still alive after 0.5s (stuck in kernel/IO?) pid=");
        }
        LbAddNum(l, pid, false);
        LbAdd(l, " exe=");
        LbAddW(l, name);
        LogOut(l);
        RearmHook();                              // ожидание могло задержать ответ хуку
    }
    CloseHandle(h);
    return ok;
}

// Завершает процесс окна, которое было в фокусе в момент нажатия F12. Если окно — призрак или фокуса нет
// и штатно процесс не определился/не завершился, ищем зависшее окно игры сами.
static void KillWindow(HWND w) {
    wchar_t cls[8];
    cls[0] = 0;
    bool ghost = w && GetClassNameW(w, cls, 8) && EqNoCase(cls, L"Ghost");
    DWORD self = GetCurrentProcessId();
    DWORD pid = TargetPid(w);
    if (pid == self) return;
    if (pid && KillPid(w, pid)) return;
    if (w && !ghost && pid && !g_lastProtected) return;   // обычное окно игры/другой программы: запасной поиск не нужен
    DWORD fb = HungGamePid(ghost ? w : NULL);
    if (fb && fb != pid && fb != self) {
        KillPid(w, fb);
    } else if (!fb) {
        LogKill(ghost ? "ghost: real hung game window not found" : "no foreground window, no hung game window", w, pid, NULL, 0);
    }
}

// ---------- раскидывание по ядрам ----------
// Возвращает число найденных клиентов или -1, если не удалось получить список процессов.
static int FindTargets(DWORD* out) {
    int m = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return -1;
    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (m < MAX_CLIENTS && EqNoCase(pe.szExeFile, TARGET_EXE))
                out[m++] = pe.th32ProcessID;
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return m;
}

static void UpdateAffinity() {
    DWORD cur[MAX_CLIENTS];
    int m = FindTargets(cur);
    if (m < 0) return;

    // Забываем закрытые процессы
    int k = 0;
    for (int i = 0; i < g_n; ++i) {
        bool alive = false;
        for (int j = 0; j < m; ++j)
            if (cur[j] == g_pid[i]) { alive = true; break; }
        if (alive) { g_pid[k] = g_pid[i]; g_core[k] = g_core[i]; ++k; }
    }
    g_n = k;

    for (int j = 0; j < m; ++j) {
        int idx = -1;
        for (int i = 0; i < g_n; ++i)
            if (g_pid[i] == cur[j]) { idx = g_core[i]; break; }

        if (idx < 0) {   // новый клиент: на самое свободное ядро, уже расставленных не двигаем
            int load[NUM_CORES];
            for (int c = 0; c < NUM_CORES; ++c) load[c] = 0;
            for (int i = 0; i < g_n; ++i) load[g_core[i]]++;
            idx = 0;
            for (int c = 1; c < NUM_CORES; ++c)
                if (load[c] < load[idx]) idx = c;
            if (g_n < MAX_CLIENTS) {
                g_pid[g_n]  = cur[j];
                g_core[g_n] = (unsigned char)idx;
                ++g_n;
            }
        }

        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_SET_INFORMATION,
                               FALSE, cur[j]);
        if (h) {
            DWORD_PTR a = 0, s = 0;
            DWORD_PTR mask = (DWORD_PTR)1 << CORES[idx];
            if (GetProcessAffinityMask(h, &a, &s) && (s & mask) && a != mask)
                SetProcessAffinityMask(h, mask);
            CloseHandle(h);
        }
    }
}

// Снимает привязку: клиенты снова могут работать на любых ядрах.
static void ReleaseAffinity() {
    DWORD cur[MAX_CLIENTS];
    int m = FindTargets(cur);
    for (int j = 0; j < m; ++j) {
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_SET_INFORMATION,
                               FALSE, cur[j]);
        if (h) {
            DWORD_PTR a = 0, s = 0;
            if (GetProcessAffinityMask(h, &a, &s) && a != s)
                SetProcessAffinityMask(h, s);
            CloseHandle(h);
        }
    }
    g_n = 0;
}

static void SetAffinityOn(bool on) {
    if (on) {
        g_affOn = true;
        UpdateAffinity();
        SetTimer(g_hwnd, TIMER_AFF, AFFINITY_MS, NULL);
    } else {
        KillTimer(g_hwnd, TIMER_AFF);
        ReleaseAffinity();
        g_affOn = false;
    }
}

// ---------- хук клавиатуры (F12) ----------
// Только запоминает активное окно и отправляет сообщение своему окну: возвращается
// мгновенно, поэтому Windows не отключает хук по таймауту. Убийство идёт уже в WndProc.
static LRESULT CALLBACK KeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION) {
        const KBDLLHOOKSTRUCT* k = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
        if (k->vkCode == KILL_VK && !(k->flags & LLKHF_INJECTED)) {
            if (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) {
                DWORD now = GetTickCount();
                // Автоповтор при удержании не считаем новым нажатием (иначе после смерти
                // одного окна убьётся следующее). Таймаут — на случай потерянного keyup.
                bool repeat = g_keyDown && (DWORD)(now - g_lastEvent) < 1500;
                g_lastEvent = now;
                g_keyDown   = true;
                if (!repeat) {
                    HWND w = GetForegroundWindow();   // окно запоминаем в момент нажатия: фокус потом уезжает
                    PostMessageW(g_hwnd, WM_KILL, (WPARAM)w, 0);   // даже если фокуса нет (NULL): ищем зависшее окно игры
                }
            } else {
                g_keyDown = false;
            }
            return 1;   // F12 дальше в систему/игру не пускаем
        }
    }
    return CallNextHookEx(NULL, nCode, wParam, lParam);
}

// Хук ставится только при включённом убийстве: пока выключено, нажатия клавиш
// вообще не проходят через эту программу.
static void SetKillOn(bool on) {
    if (on) {
        if (!g_hook)
            g_hook = SetWindowsHookExW(WH_KEYBOARD_LL, KeyboardProc, GetModuleHandleW(NULL), 0);
        // Запасной путь: пока хук жив, он поглощает F12 раньше системы и горячая клавиша не срабатывает;
        // если Windows сняла хук (не успели ответить при нехватке ОЗУ), F12 всё равно дойдёт до окна через неё.
        bool hk = RegisterHotKey(g_hwnd, HK_KILL, MOD_NOREPEAT, KILL_VK) != 0;
        if (!hk) LogMsg("F12: RegisterHotKey fallback not available (hook only)");
        g_killOn = (g_hook != NULL) || hk;
    } else {
        if (g_hook) { UnhookWindowsHookEx(g_hook); g_hook = NULL; }
        UnregisterHotKey(g_hwnd, HK_KILL);
        g_keyDown = false;
        g_killOn  = false;
    }
}

// Windows молча снимает низкоуровневый хук, если процесс не успел ответить за ~300 мс (например,
// страницы программы выгружены в подкачку при нехватке ОЗУ), и приложению об этом не сообщает.
// Поэтому раз в 30 с ставим новый хук и только потом снимаем старый: пропусков нажатий нет.
static void RearmHook() {
    if (!g_hook) return;
    HHOOK nh = SetWindowsHookExW(WH_KEYBOARD_LL, KeyboardProc, GetModuleHandleW(NULL), 0);
    if (!nh) return;                                   // не вышло: оставляем прежний
    UnhookWindowsHookEx(g_hook);
    g_hook = nh;
}

// ---------- переключение графики (F11) ----------
// Читаем файлы кусками по 512 байт на стеке: ни кучи, ни больших буферов.
static bool FilesEqual(const wchar_t* a, const wchar_t* b) {
    HANDLE ha = CreateFileW(a, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (ha == INVALID_HANDLE_VALUE) return false;
    HANDLE hb = CreateFileW(b, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hb == INVALID_HANDLE_VALUE) { CloseHandle(ha); return false; }
    bool eq = true;
    char x[512], y[512];
    for (;;) {
        DWORD nx = 0, ny = 0;
        if (!ReadFile(ha, x, sizeof(x), &nx, NULL) || !ReadFile(hb, y, sizeof(y), &ny, NULL) || nx != ny) {
            eq = false;
            break;
        }
        if (nx == 0) break;                       // оба файла закончились одновременно
        for (DWORD i = 0; i < nx; ++i)
            if (x[i] != y[i]) { eq = false; break; }
        if (!eq) break;
    }
    CloseHandle(ha);
    CloseHandle(hb);
    return eq;
}

static bool IsDir(const wchar_t* p) {
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

// Создаёт файл, только если его нет (существующие шаблоны пользователя не трогаем).
static bool WriteIfMissing(const wchar_t* path, const char* data, DWORD len) {
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_EXISTS;
    DWORD w = 0;
    BOOL ok = WriteFile(h, data, len, &w, NULL) && w == len;
    CloseHandle(h);
    if (!ok) DeleteFileW(path);                   // не оставляем обрезанный файл
    return ok != 0;
}

// Создаёт недостающие шаблоны рядом с SystemSettings.ini. true — оба шаблона на месте.
static bool EnsureTemplates(const wchar_t* dir) {
    wchar_t p[MAX_PATH];
    if (!MakePath(p, dir, F_MIN)) return false;
    bool ok = WriteIfMissing(p, INI_MIN, sizeof(INI_MIN) - 1);
    if (!MakePath(p, dir, F_USUAL)) return false;
    ok = WriteIfMissing(p, INI_USUAL, sizeof(INI_USUAL) - 1) && ok;
    return ok;
}

// Копирует шаблон поверх рабочего файла; если файл «только для чтения» — снимает флаг
// на время копирования и возвращает обратно.
static bool CopyOver(const wchar_t* src, const wchar_t* dst) {
    DWORD at = GetFileAttributesW(dst);
    bool ro = (at != INVALID_FILE_ATTRIBUTES) && (at & FILE_ATTRIBUTE_READONLY);
    if (ro) SetFileAttributesW(dst, at & ~(DWORD)FILE_ATTRIBUTE_READONLY);
    BOOL ok = CopyFileW(src, dst, FALSE);
    if (ro) SetFileAttributesW(dst, at);
    return ok != 0;
}

// Какие настройки сейчас лежат в SystemSettings.ini: 1 — минимум, 2 — обычные, 0 — неизвестно
static int DetectGfx() {
    wchar_t cur[MAX_PATH], t[MAX_PATH];
    if (!MakePath(cur, g_dir, F_CUR)) return 0;
    if (MakePath(t, g_dir, F_MIN)   && FilesEqual(cur, t)) return 1;
    if (MakePath(t, g_dir, F_USUAL) && FilesEqual(cur, t)) return 2;
    return 0;
}

// ---------- значок в трее ----------
// shell32 грузим только на время вызова Shell_NotifyIconW и сразу выгружаем:
// значок регистрируется в Проводнике, сообщения от него приходят в наше окно сами.
static void TrayNotify(DWORD cmd) {
    HMODULE sh = LoadLibraryW(L"shell32.dll");
    if (!sh) return;
    ShellNotifyIconWFn fn = reinterpret_cast<ShellNotifyIconWFn>(Proc(sh, "Shell_NotifyIconW"));
    if (fn) fn(cmd, &g_nid);
#ifndef KEEP_SHELL32
    FreeLibrary(sh);
#endif
}

// Подсказка над значком показывает, какая графика включена сейчас
static void RefreshTip() {
    int s = DetectGfx();
    const wchar_t* t = (s == 1) ? L"pw_tool: графика — минимум"
                     : (s == 2) ? L"pw_tool: графика — обычная"
                                : L"pw_tool";
    CopyStr(g_nid.szTip, t, (int)(sizeof(g_nid.szTip) / sizeof(g_nid.szTip[0])));
}

// ---------- звук ----------
// Короткий тон через звуковую подсистему Windows (waveOut): громкость и отключение звука в Windows на
// него действуют (прежний Beep шёл мимо регулятора громкости). winmm подгружается только на время тона
// и выгружается через 3 с, пока звука нет, в памяти её нет.
#define PW_RATE     11025
#define PW_SAMPLES  2400

#pragma pack(push, 1)
struct PwWaveFmt { WORD wFormatTag, nChannels; DWORD nSamplesPerSec, nAvgBytesPerSec; WORD nBlockAlign, wBitsPerSample, cbSize; };
#pragma pack(pop)
struct PwWaveHdr { LPSTR lpData; DWORD dwBufferLength, dwBytesRecorded; DWORD_PTR dwUser; DWORD dwFlags, dwLoops; PwWaveHdr* lpNext; DWORD_PTR reserved; };

typedef UINT (WINAPI *WaveOpenFn)(void**, UINT, const PwWaveFmt*, DWORD_PTR, DWORD_PTR, DWORD);
typedef UINT (WINAPI *WaveHdrFn)(void*, PwWaveHdr*, UINT);
typedef UINT (WINAPI *WaveHandleFn)(void*);

static short        g_pcm[PW_SAMPLES];
static PwWaveFmt    g_wf;
static PwWaveHdr    g_wh;
static HMODULE      g_winmm;
static void*        g_wave;
static int          g_sndState;            // 0 — тихо, 1 — тон идёт
static WaveOpenFn   g_wOpen;
static WaveHdrFn    g_wPrep, g_wUnprep, g_wWrite;
static WaveHandleFn g_wClose, g_wReset;

// Синус без математической библиотеки (параболическое приближение), с плавным началом и концом
static int MakeTone(int freq, int ms) {
    int n = PW_RATE * ms / 1000;
    if (n > PW_SAMPLES) n = PW_SAMPLES;
    if (n < 1) n = 1;
    int ramp = PW_RATE / 200;                              // 5 мс
    unsigned ph = 0, inc = (unsigned)(((unsigned long long)freq * 65536ull) / PW_RATE);
    for (int i = 0; i < n; ++i) {
        int x = (int)(ph & 0xFFFF) - 32768;
        int ax = x < 0 ? -x : x;
        int y = (4 * x * (32768 - ax)) >> 15;
        if (y > 32767) y = 32767;
        if (y < -32767) y = -32767;
        int e = i < ramp ? i : (n - 1 - i < ramp ? n - 1 - i : ramp);
        y = y * e / ramp;                                  // без щелчков в начале и конце
        g_pcm[i] = (short)(y * 3 / 10);                    // 30% от максимума: громкость задаёт Windows
        ph += inc;
    }
    return n;
}

static void SndArmUnload() { SetTimer(g_hwnd, TIMER_SND, 3000, NULL); }

static void SndFinish() {                                  // тон закончился (или «закончил» не пришло вовремя)
    if (g_wave) {
        g_wReset(g_wave);
        g_wUnprep(g_wave, &g_wh, sizeof(g_wh));
        g_wClose(g_wave);
        g_wave = NULL;
    }
    g_sndState = 0;
    SndArmUnload();
}

static void SndUnload() {
    KillTimer(g_hwnd, TIMER_SND);
    if (g_sndState == 0 && g_winmm) {
        FreeLibrary(g_winmm);
        g_winmm = NULL;
        g_wOpen = NULL; g_wPrep = g_wUnprep = g_wWrite = NULL; g_wClose = g_wReset = NULL;
    }
}

static void PlayTone(int freq, int ms) {
    if (g_sndState) return;                                // предыдущий тон ещё звучит
    if (!g_winmm) {
        g_winmm = LoadLibraryW(L"winmm.dll");
        if (!g_winmm) return;
        g_wOpen   = reinterpret_cast<WaveOpenFn>(Proc(g_winmm, "waveOutOpen"));
        g_wPrep   = reinterpret_cast<WaveHdrFn>(Proc(g_winmm, "waveOutPrepareHeader"));
        g_wUnprep = reinterpret_cast<WaveHdrFn>(Proc(g_winmm, "waveOutUnprepareHeader"));
        g_wWrite  = reinterpret_cast<WaveHdrFn>(Proc(g_winmm, "waveOutWrite"));
        g_wClose  = reinterpret_cast<WaveHandleFn>(Proc(g_winmm, "waveOutClose"));
        g_wReset  = reinterpret_cast<WaveHandleFn>(Proc(g_winmm, "waveOutReset"));
    }
    if (!g_wOpen || !g_wPrep || !g_wUnprep || !g_wWrite || !g_wClose || !g_wReset) { SndArmUnload(); return; }
    int n = MakeTone(freq, ms);
    g_wf.wFormatTag = 1;                                   // WAVE_FORMAT_PCM
    g_wf.nChannels = 1;
    g_wf.nSamplesPerSec = PW_RATE;
    g_wf.nAvgBytesPerSec = PW_RATE * 2;
    g_wf.nBlockAlign = 2;
    g_wf.wBitsPerSample = 16;
    g_wf.cbSize = 0;
    // CALLBACK_WINDOW: о конце звука сообщает сообщение окну программы (MM_WOM_DONE)
    if (g_wOpen(&g_wave, (UINT)-1 /* WAVE_MAPPER */, &g_wf, (DWORD_PTR)g_hwnd, 0, 0x10000 /* CALLBACK_WINDOW */) != 0) {
        g_wave = NULL;
        SndArmUnload();
        return;
    }
    g_wh.lpData = (LPSTR)g_pcm;
    g_wh.dwBufferLength = (DWORD)n * 2;
    g_wh.dwBytesRecorded = 0;
    g_wh.dwUser = 0;
    g_wh.dwFlags = 0;
    g_wh.dwLoops = 0;
    g_wh.lpNext = NULL;
    g_wh.reserved = 0;
    if (g_wPrep(g_wave, &g_wh, sizeof(g_wh)) != 0) { g_wClose(g_wave); g_wave = NULL; SndArmUnload(); return; }
    if (g_wWrite(g_wave, &g_wh, sizeof(g_wh)) != 0) {
        g_wUnprep(g_wave, &g_wh, sizeof(g_wh));
        g_wClose(g_wave);
        g_wave = NULL;
        SndArmUnload();
        return;
    }
    g_sndState = 1;
    SetTimer(g_hwnd, TIMER_SND, (UINT)ms + 700, NULL);     // страховка, если «закончил» не придёт
}

static bool IsDarkNow();
static void ShowToast(const wchar_t* text);

static void ToggleGraphics() {
    wchar_t cur[MAX_PATH], src[MAX_PATH];
    int to = 1;
    bool ok = false;
    EnsureTemplates(g_dir);                       // если шаблонов нет — создаём
    if (MakePath(cur, g_dir, F_CUR)) {
        to = (DetectGfx() == 1) ? 2 : 1;          // сейчас «минимум» -> обычная, иначе -> минимум
        ok = MakePath(src, g_dir, (to == 1) ? F_MIN : F_USUAL) && CopyOver(src, cur);
    }
    if (ok) {
        RefreshTip();
        TrayNotify(NIM_MODIFY);
        ShowToast(to == 1 ? L"Графика Perfect World: Минимальная" : L"Графика Perfect World: Обычная");
        PlayTone((to == 1) ? 600 : 1200, 60);     // короткий тон: низкий — минимум, высокий — обычная
    } else {
        ShowToast(L"Графика Perfect World: не удалось переключить");
        PlayTone(200, 200);                       // ошибка: нет папки/файла или нет доступа
    }
}

static void SetGfxOn(bool on) {
    if (on) {
        if (!g_gfxOn) g_gfxOn = (RegisterHotKey(g_hwnd, HK_GFX, MOD_NOREPEAT, GFX_VK) != 0);
    } else {
        UnregisterHotKey(g_hwnd, HK_GFX);
        g_gfxOn = false;
    }
}

// ---------- тема оформления ----------
// Тёмная тема включается только на время показа меню или окна и ничего не держит в памяти:
// кисти и библиотеки создаются при открытии и освобождаются при закрытии; фоновых потоков, таймеров,
// хуков и подписок на смену темы нет. Тема «как в системе» читается из реестра при каждом показе.
// При включённой высокой контрастности своя раскраска не применяется (остаются системные цвета).
#define PW_HKCU      ((HKEY)(ULONG_PTR)0x80000001)
#define CL_BG        RGB(32, 32, 32)
#define CL_EDIT      RGB(45, 45, 45)
#define CL_TEXT      RGB(255, 255, 255)
#define CL_BTN       RGB(56, 56, 56)
#define CL_BTN_DOWN  RGB(40, 40, 40)
#define CL_EDGE      RGB(96, 96, 96)
#define CL_EDGE_HOT  RGB(160, 160, 160)
#define CL_ACCENT    RGB(0, 120, 212)

typedef LONG    (WINAPI *RegGetValueWFn)(HKEY, LPCWSTR, LPCWSTR, DWORD, LPDWORD, PVOID, LPDWORD);
typedef LONG    (WINAPI *RtlGetVersionFn)(OSVERSIONINFOW*);
typedef int     (WINAPI *PreferredAppModeFn)(int);   // uxtheme №135: SetPreferredAppMode (Win10 1903+, Win11) / AllowDarkModeForApp (1809)
typedef void    (WINAPI *FlushMenuThemesFn)(void);   // uxtheme №136
typedef HRESULT (WINAPI *DwmSetWindowAttributeFn)(HWND, DWORD, LPCVOID, DWORD);
typedef HRESULT (WINAPI *SetWindowThemeFn)(HWND, LPCWSTR, LPCWSTR);

// В Windows включена тёмная тема приложений (параметр AppsUseLightTheme = 0)?
static bool SystemUsesDark() {
    bool dark = false;
    HMODULE adv = LoadLibraryW(L"advapi32.dll");
    if (adv) {
        RegGetValueWFn fn = reinterpret_cast<RegGetValueWFn>(Proc(adv, "RegGetValueW"));
        DWORD v = 1, sz = sizeof(v);
        if (fn && fn(PW_HKCU, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", 0x10 /* RRF_RT_REG_DWORD */, NULL, &v, &sz) == 0)
            dark = (v == 0);
        FreeLibrary(adv);
    }
    return dark;
}

static bool IsDarkNow() {
    HIGHCONTRASTW hc;
    hc.cbSize = sizeof(hc);
    hc.dwFlags = 0;
    hc.lpszDefaultScheme = NULL;
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON))
        return false;                                  // высокая контрастность: системные цвета, без своей раскраски
    if (g_theme == 1) return true;
    if (g_theme == 2) return false;
    return SystemUsesDark();
}

// Тёмные всплывающие меню. Публичного способа нет, используются две функции uxtheme по номерам
// (их же применяют Проводник и другие программы): работают в Windows 10 1809+ и в Windows 11.
// В более старых сборках, или если функций нет, меню остаётся светлым. Включаем на время показа меню
// и сразу возвращаем: пока меню нет на экране, ничего не включено.
static void SetMenuDark(bool on) {
    HMODULE ux = GetModuleHandleW(L"uxtheme.dll");     // загружена в любом процессе с окнами
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    if (!ux || !nt) return;
    RtlGetVersionFn rv = reinterpret_cast<RtlGetVersionFn>(Proc(nt, "RtlGetVersion"));
    if (!rv) return;
    OSVERSIONINFOW vi;
    vi.dwOSVersionInfoSize = sizeof(vi);
    vi.dwBuildNumber = 0;
    if (rv(&vi) != 0 || vi.dwBuildNumber < 17763) return;      // раньше Windows 10 1809 тёмных меню нет
    PreferredAppModeFn mode  = reinterpret_cast<PreferredAppModeFn>((void*)GetProcAddress(ux, MAKEINTRESOURCEA(135)));
    FlushMenuThemesFn  flush = reinterpret_cast<FlushMenuThemesFn>((void*)GetProcAddress(ux, MAKEINTRESOURCEA(136)));
    if (!mode || !flush) return;
    mode(vi.dwBuildNumber >= 18362 ? (on ? 2 : 0)      // SetPreferredAppMode: ForceDark / Default
                                   : (on ? 1 : 0));    // AllowDarkModeForApp (1809): TRUE / FALSE
    flush();
}

// Цвета для самодельных элементов (схема расположения уведомлений) в светлой и тёмной теме
struct Pal { COLORREF bg, field, border, grid; };
static Pal PaletteFor(bool dark) {
    Pal p;
    if (dark) {
        p.bg = CL_BG; p.field = RGB(24, 24, 24); p.border = CL_EDGE_HOT; p.grid = RGB(64, 64, 64);
    } else {
        p.bg = GetSysColor(COLOR_BTNFACE); p.field = GetSysColor(COLOR_WINDOW);
        p.border = GetSysColor(COLOR_GRAYTEXT); p.grid = RGB(220, 220, 220);
    }
    return p;
}

// Состояние одного открытого окна; лежит на стеке вызывающего, поэтому вложенные окна не мешают друг другу
struct DarkCtx {
    bool dark;
    HBRUSH bg, edit;
    int sel;                 // выбранная тема в окне настроек
    int pos;                 // выбранное положение уведомлений в окне настроек
    const wchar_t* text;     // текст сообщения
    UINT icon;               // MB_ICONERROR / MB_ICONWARNING / MB_ICONQUESTION
    int ask;                 // 1 — окно с вопросом «Да / Нет»
};

static DarkCtx* CtxOf(HWND d) {
    return reinterpret_cast<DarkCtx*>(GetWindowLongPtrW(d, GWLP_USERDATA));
}

// Тёмный заголовок окна (DWM). 20 — Windows 10 2004+ и Windows 11, 19 — ранние сборки Windows 10.
static void TitleDark(HWND d) {
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (!dwm) return;
    DwmSetWindowAttributeFn f = reinterpret_cast<DwmSetWindowAttributeFn>(Proc(dwm, "DwmSetWindowAttribute"));
    if (f) {
        BOOL on = TRUE;
        if (FAILED(f(d, 20, &on, sizeof(on)))) f(d, 19, &on, sizeof(on));
    }
    FreeLibrary(dwm);
}

static void DarkInit(HWND d, DarkCtx* c) {
    c->bg   = CreateSolidBrush(CL_BG);
    c->edit = CreateSolidBrush(CL_EDIT);
    TitleDark(d);
}

static void DarkFree(DarkCtx* c) {
    if (c->bg)   DeleteObject(c->bg);
    if (c->edit) DeleteObject(c->edit);
    c->bg = c->edit = NULL;
}

// Цвета окна, надписей, поля ввода и списка
static bool DarkColors(HWND d, UINT m, WPARAM w, INT_PTR* res) {
    DarkCtx* c = CtxOf(d);
    if (!c || !c->dark) return false;
    HDC dc = reinterpret_cast<HDC>(w);
    switch (m) {
    case WM_CTLCOLORDLG:
        *res = (INT_PTR)c->bg;
        return true;
    case WM_CTLCOLORSTATIC:
        SetTextColor(dc, CL_TEXT);
        SetBkColor(dc, CL_BG);
        *res = (INT_PTR)c->bg;
        return true;
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        SetTextColor(dc, CL_TEXT);
        SetBkColor(dc, CL_EDIT);
        *res = (INT_PTR)c->edit;
        return true;
    }
    return false;
}

// ---------- положение уведомления: 9 позиций (0..8: ряд*3 + столбец; 0 — слева вверху, 8 — справа внизу) ----------
static void ToastPos(int pos, int w, int h, const RECT* wa, int margin, int* x, int* y) {
    if (pos < 0 || pos > 8) pos = 8;
    int col = pos % 3, row = pos / 3;
    *x = (col == 0) ? wa->left + margin : (col == 1) ? wa->left + (wa->right - wa->left - w) / 2 : wa->right - w - margin;
    *y = (row == 0) ? wa->top + margin  : (row == 1) ? wa->top + (wa->bottom - wa->top - h) / 2  : wa->bottom - h - margin;
}

// Какая из девяти зон схемы экрана размером w×h под точкой (px, py); отступ схемы — 2 px, как при рисовании
static int PosAt(int w, int h, int px, int py) {
    int sw = w - 4, sh = h - 4;
    if (sw < 3) sw = 3;
    if (sh < 3) sh = 3;
    int col = (px - 2) * 3 / sw, row = (py - 2) * 3 / sh;
    if (px < 2 || col < 0) col = 0;
    if (py < 2 || row < 0) row = 0;
    if (col > 2) col = 2;
    if (row > 2) row = 2;
    return row * 3 + col;
}

// Рисование кнопок и переключателей (стандартные кнопки без визуальных стилей тёмными не бывают)
static void DrawDarkItem(const DRAWITEMSTRUCT* di, const DarkCtx* c) {
    HDC dc = di->hDC;
    RECT rc = di->rcItem;
    wchar_t t[64];
    int n = GetWindowTextW(di->hwndItem, t, 64);
    if (n < 0) n = 0;
    HGDIOBJ oldFont = NULL;
    HFONT f = reinterpret_cast<HFONT>(SendMessageW(di->hwndItem, WM_GETFONT, 0, 0));
    if (f) oldFont = SelectObject(dc, f);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, CL_TEXT);

    if (di->CtlID >= IDC_TH_SYS && di->CtlID <= IDC_TH_LIGHT) {          // переключатель: скруглённый квадрат
        HBRUSH b = CreateSolidBrush(CL_BG);
        FillRect(dc, &rc, b);
        DeleteObject(b);
        const int S = 14;
        int bx = rc.left + 2;
        int by = (rc.top + rc.bottom - S) / 2 + 1;                         // по центру строки текста (+1: буквы визуально чуть ниже)
        bool on = (int)(di->CtlID - IDC_TH_SYS) == c->sel;
        HBRUSH fb = CreateSolidBrush(on ? CL_ACCENT : CL_EDIT);
        HPEN pen = CreatePen(PS_SOLID, 1, on ? CL_ACCENT : CL_EDGE_HOT);
        HGDIOBJ ob = SelectObject(dc, fb);
        HGDIOBJ op = SelectObject(dc, pen);
        RoundRect(dc, bx, by, bx + S, by + S, 5, 5);
        SelectObject(dc, op);
        SelectObject(dc, ob);
        DeleteObject(pen);
        DeleteObject(fb);
        if (on) {                                                         // белая галочка
            HPEN cp = CreatePen(PS_SOLID, 2, CL_TEXT);
            HGDIOBJ oc = SelectObject(dc, cp);
            MoveToEx(dc, bx + 3, by + 7, NULL);
            LineTo(dc, bx + 6, by + 10);
            LineTo(dc, bx + 11, by + 4);
            SelectObject(dc, oc);
            DeleteObject(cp);
        }
        RECT tr = rc;
        tr.left = bx + S + 8;
        DrawTextW(dc, t, n, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        if (di->itemState & ODS_FOCUS) DrawFocusRect(dc, &tr);
    } else {                                                              // обычная кнопка
        bool down = (di->itemState & ODS_SELECTED) != 0;
        HBRUSH fill = CreateSolidBrush(down ? CL_BTN_DOWN : CL_BTN);
        FillRect(dc, &rc, fill);
        DeleteObject(fill);
        HBRUSH edge = CreateSolidBrush((di->CtlID == IDOK || di->CtlID == IDYES) ? CL_EDGE_HOT : CL_EDGE);   // главная кнопка — светлее рамка
        FrameRect(dc, &rc, edge);
        DeleteObject(edge);
        if (di->itemState & ODS_DISABLED) SetTextColor(dc, RGB(128, 128, 128));   // недоступная кнопка
        DrawTextW(dc, t, n, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (di->itemState & ODS_FOCUS) {
            RECT fr = rc;
            InflateRect(&fr, -3, -3);
            DrawFocusRect(dc, &fr);
        }
    }
    if (oldFont) SelectObject(dc, oldFont);
}

// Схема экрана 16:9 с прямоугольником уведомления на выбранной позиции (клик выбирает позицию)
static void DrawPosPicker(const DRAWITEMSTRUCT* di, const DarkCtx* c) {
    HDC dc = di->hDC;
    RECT rc = di->rcItem;
    Pal pl = PaletteFor(c->dark);
    HBRUSH b = CreateSolidBrush(pl.bg);
    FillRect(dc, &rc, b);
    DeleteObject(b);
    RECT sc = rc;
    InflateRect(&sc, -2, -2);                                              // «экран»
    b = CreateSolidBrush(pl.field);
    FillRect(dc, &sc, b);
    DeleteObject(b);
    b = CreateSolidBrush(pl.border);
    FrameRect(dc, &sc, b);
    DeleteObject(b);
    int sw = sc.right - sc.left, sh = sc.bottom - sc.top;
    HPEN gp = CreatePen(PS_SOLID, 1, pl.grid);                             // сетка 3×3: девять зон
    HGDIOBJ og = SelectObject(dc, gp);
    for (int i = 1; i < 3; ++i) {
        int gx = sc.left + sw * i / 3, gy = sc.top + sh * i / 3;
        MoveToEx(dc, gx, sc.top + 1, NULL);
        LineTo(dc, gx, sc.bottom - 1);
        MoveToEx(dc, sc.left + 1, gy, NULL);
        LineTo(dc, sc.right - 1, gy);
    }
    SelectObject(dc, og);
    DeleteObject(gp);
    int nw = sw * 36 / 100, nh = sh * 18 / 100, x, y;                      // уведомление
    RECT in = sc;
    InflateRect(&in, -1, -1);
    ToastPos(c->pos, nw, nh, &in, 5, &x, &y);
    HBRUSH nb = CreateSolidBrush(CL_ACCENT);
    HPEN np = CreatePen(PS_SOLID, 1, CL_ACCENT);
    HGDIOBJ ob = SelectObject(dc, nb);
    HGDIOBJ op = SelectObject(dc, np);
    RoundRect(dc, x, y, x + nw, y + nh, 4, 4);
    SelectObject(dc, op);
    SelectObject(dc, ob);
    DeleteObject(np);
    DeleteObject(nb);
}

// ---------- своё всплывающее уведомление ----------
// Окно создаётся при показе и уничтожается через 2,5 с (или по клику), вместе с ним уходят шрифт и
// область скругления: пока уведомления нет на экране, оно ничего не занимает. Не забирает фокус,
// берёт тему из настроек программы и появляется на мониторе, где находится активное (игровое) окно.
#define TOAST_MS      2500
#define TOAST_MARGIN  12
static const wchar_t TOAST_CLASS[] = L"pw_tool_toast";
static HWND     g_toast;
static HFONT    g_toastFont;
static bool     g_toastDark, g_toastReg;
static wchar_t  g_toastText[96];
static WNDCLASSW g_twc;

static void ToastLayout() {
    HDC dc = GetDC(g_toast);
    HGDIOBJ of = SelectObject(dc, g_toastFont);
    SIZE sz;
    sz.cx = 0;
    sz.cy = 0;
    GetTextExtentPoint32W(dc, g_toastText, lstrlenW(g_toastText), &sz);
    SelectObject(dc, of);
    ReleaseDC(g_toast, dc);
    int w = 14 + 16 + 10 + (int)sz.cx + 16;
    int h = ((int)sz.cy > 16 ? (int)sz.cy : 16) + 24;
    RECT wa;
    wa.left = 0;
    wa.top = 0;
    wa.right = GetSystemMetrics(SM_CXSCREEN);
    wa.bottom = GetSystemMetrics(SM_CYSCREEN);
    MONITORINFO mi;
    mi.cbSize = sizeof(mi);
    HMONITOR hm = MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY);
    if (hm && GetMonitorInfoW(hm, &mi)) wa = mi.rcWork;
    else SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int x, y;
    ToastPos(g_toastPos, w, h, &wa, TOAST_MARGIN, &x, &y);
    SetWindowPos(g_toast, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetWindowRgn(g_toast, CreateRoundRectRgn(0, 0, w + 1, h + 1, 12, 12), TRUE);   // скруглённые углы; регион переходит окну
    InvalidateRect(g_toast, NULL, TRUE);
}

static LRESULT CALLBACK ToastProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        COLORREF bg = g_toastDark ? RGB(43, 43, 43)    : RGB(249, 249, 249);
        COLORREF fg = g_toastDark ? RGB(255, 255, 255) : RGB(32, 32, 32);
        COLORREF bd = g_toastDark ? RGB(84, 84, 84)    : RGB(205, 205, 205);
        HBRUSH bb = CreateSolidBrush(bg);
        HPEN bp = CreatePen(PS_SOLID, 1, bd);
        HGDIOBJ ob = SelectObject(dc, bb);
        HGDIOBJ op = SelectObject(dc, bp);
        RoundRect(dc, 0, 0, rc.right, rc.bottom, 12, 12);
        SelectObject(dc, op);
        SelectObject(dc, ob);
        DeleteObject(bp);
        DeleteObject(bb);
        if (g_hIcon) DrawIconEx(dc, 14, (rc.bottom - 16) / 2, g_hIcon, 16, 16, 0, NULL, DI_NORMAL);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, fg);
        HGDIOBJ of = SelectObject(dc, g_toastFont);
        RECT tr = rc;
        tr.left = 40;
        tr.right -= 12;
        DrawTextW(dc, g_toastText, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, of);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEACTIVATE:                          // клик по уведомлению не забирает фокус у игры
        return MA_NOACTIVATE;
    case WM_LBUTTONDOWN:
        DestroyWindow(h);
        return 0;
    case WM_TIMER:
        if (w == TIMER_TOAST) DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        KillTimer(h, TIMER_TOAST);
        if (g_toastFont) { DeleteObject(g_toastFont); g_toastFont = NULL; }
        g_toast = NULL;
        Trim();
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static void ShowToast(const wchar_t* text) {
    CopyStr(g_toastText, text, (int)(sizeof(g_toastText) / sizeof(g_toastText[0])));
    g_toastDark = IsDarkNow();
    if (!g_toast) {
        if (!g_toastReg) {
            g_twc.lpfnWndProc   = ToastProc;
            g_twc.hInstance     = g_hInst;
            g_twc.lpszClassName = TOAST_CLASS;
            if (!RegisterClassW(&g_twc)) return;
            g_toastReg = true;
        }
        g_toast = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, TOAST_CLASS, L"", WS_POPUP,
                                  0, 0, 10, 10, NULL, NULL, g_hInst, NULL);
        if (!g_toast) return;
        g_toastFont = CreateFontW(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    }
    ToastLayout();
    SetTimer(g_toast, TIMER_TOAST, TOAST_MS, NULL);   // повторный показ только обновляет текст и продлевает время
}

// ---------- диалоги из шаблонов в памяти ----------
// Собираются на стеке (без ресурсов и без кучи) и существуют только пока открыты.
static void PutW(WORD*& p, WORD v) { *p++ = v; }
static void PutD(WORD*& p, DWORD v) { *p++ = (WORD)v; *p++ = (WORD)(v >> 16); }
static void PutS(WORD*& p, const wchar_t* s) { do { *p++ = (WORD)*s; } while (*s++); }

static void PutItem(WORD*& p, const WORD* base, DWORD style, int x, int y, int cx, int cy,
                    WORD id, WORD atom, const wchar_t* text) {
    if ((p - base) & 1) *p++ = 0;                 // каждый элемент — с границы DWORD
    PutD(p, style);
    PutD(p, 0);
    PutW(p, (WORD)x); PutW(p, (WORD)y); PutW(p, (WORD)cx); PutW(p, (WORD)cy);
    PutW(p, id);
    PutW(p, 0xFFFF); PutW(p, atom);               // предопределённый класс: 0x80 кнопка, 0x81 поле, 0x82 текст, 0x83 список
    PutS(p, text);
    PutW(p, 0);                                   // данных создания нет
}

// Подгоняет высоту окна под текст: меряет текст элемента id по его ширине и шрифту, меняет высоту элемента,
// сдвигает всё, что ниже, на разницу, растягивает окно и ставит его по центру рабочей области.
static void FitTextCtl(HWND d, int id, int minH) {
    HWND st = GetDlgItem(d, id);
    if (!st) return;
    RECT r;
    GetWindowRect(st, &r);
    POINT tl;
    tl.x = r.left;
    tl.y = r.top;
    ScreenToClient(d, &tl);
    const int w = r.right - r.left, oldH = r.bottom - r.top, oldBottom = tl.y + oldH;
    wchar_t t[800];
    if (GetWindowTextW(st, t, 800) <= 0) return;
    HDC dc = GetDC(st);
    if (!dc) return;
    HFONT f = reinterpret_cast<HFONT>(SendMessageW(st, WM_GETFONT, 0, 0));
    HGDIOBJ of = f ? SelectObject(dc, f) : NULL;
    RECT c;
    c.left = 0; c.top = 0; c.right = w; c.bottom = 0;
    DrawTextW(dc, t, -1, &c, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX | DT_LEFT);
    if (of) SelectObject(dc, of);
    ReleaseDC(st, dc);
    int newH = c.bottom + 4;
    if (newH < minH) newH = minH;
    const int delta = newH - oldH;
    if (!delta) return;
    SetWindowPos(st, NULL, 0, 0, w, newH, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    for (HWND ch = GetWindow(d, GW_CHILD); ch; ch = GetWindow(ch, GW_HWNDNEXT)) {
        if (ch == st) continue;
        RECT cr;
        GetWindowRect(ch, &cr);
        POINT p;
        p.x = cr.left;
        p.y = cr.top;
        ScreenToClient(d, &p);
        if (p.y >= oldBottom - 2)
            SetWindowPos(ch, NULL, p.x, p.y + delta, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    RECT wr;
    GetWindowRect(d, &wr);
    const int W = wr.right - wr.left, H = wr.bottom - wr.top + delta;
    RECT wa;
    MONITORINFO mi;
    mi.cbSize = sizeof(mi);
    HMONITOR hm = MonitorFromWindow(d, MONITOR_DEFAULTTONEAREST);
    if (hm && GetMonitorInfoW(hm, &mi)) wa = mi.rcWork;
    else SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int x = wa.left + (wa.right - wa.left - W) / 2, y = wa.top + (wa.bottom - wa.top - H) / 2;
    if (x < wa.left) x = wa.left;
    if (y < wa.top) y = wa.top;
    SetWindowPos(d, NULL, x, y, W, H, SWP_NOZORDER | SWP_NOACTIVATE);
}

// Сообщение: в светлой теме обычное окно Windows, в тёмной — своё тёмное окно
// (стандартное окно сообщений тёмным сделать нельзя).
static INT_PTR CALLBACK MsgProc(HWND d, UINT m, WPARAM w, LPARAM l) {
    DarkCtx* c = CtxOf(d);
    INT_PTR res = 0;
    if (m == WM_INITDIALOG) {
        c = reinterpret_cast<DarkCtx*>(l);
        SetWindowLongPtrW(d, GWLP_USERDATA, (LONG_PTR)c);
        DarkInit(d, c);
        SendMessageW(d, DM_SETDEFID, c->ask ? IDYES : IDOK, 0);
        SetDlgItemTextW(d, IDC_MSGTEXT, c->text);
        UINT kind = c->icon & 0xF0;               // MB_ICONMASK
        LPCWSTR id = (kind == MB_ICONERROR) ? IDI_ERROR : (kind == MB_ICONWARNING) ? IDI_WARNING
                   : (kind == MB_ICONQUESTION) ? IDI_QUESTION : NULL;
        if (id) {
            HICON ic = LoadIconW(NULL, id);
            if (ic) SendDlgItemMessageW(d, IDC_MSGICON, STM_SETICON, (WPARAM)ic, 0);
        }
        FitTextCtl(d, IDC_MSGTEXT, 32);           // высота окна — по тексту (иконка 20 единиц ≈ 32 px)
        return TRUE;
    }
    if (c && DarkColors(d, m, w, &res)) return res;
    switch (m) {
    case WM_DRAWITEM:
        if (c) { DrawDarkItem(reinterpret_cast<const DRAWITEMSTRUCT*>(l), c); return TRUE; }
        return FALSE;
    case WM_DESTROY:
        if (c) DarkFree(c);
        return FALSE;
    case WM_COMMAND:
        if (LOWORD(w) == IDYES) { EndDialog(d, 1); return TRUE; }
        if (LOWORD(w) == IDOK || LOWORD(w) == IDNO || LOWORD(w) == IDCANCEL) { EndDialog(d, 0); return TRUE; }
        break;
    }
    return FALSE;
}

// Сообщение или вопрос «Да / Нет» (ask = true); возвращает true, если нажато «Да»
static bool ShowMsgEx(HWND owner, const wchar_t* text, UINT icon, bool ask) {
    if (!IsDarkNow()) {
        int r = MessageBoxW(owner, text, L"pw_tool", ask ? (MB_YESNO | MB_ICONQUESTION) : icon);
        return ask && r == IDYES;
    }
    DarkCtx ctx;
    ctx.dark = true;
    ctx.bg = NULL;
    ctx.edit = NULL;
    ctx.sel = 0;
    ctx.pos = 0;
    ctx.text = text;
    ctx.icon = ask ? (UINT)MB_ICONQUESTION : icon;
    ctx.ask = ask ? 1 : 0;
    alignas(4) WORD buf[160];
    WORD* p = buf;
    PutD(p, DS_MODALFRAME | DS_SETFONT | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU);
    PutD(p, 0);
    PutW(p, ask ? 4 : 3);
    PutW(p, 0); PutW(p, 0); PutW(p, 250); PutW(p, 84);
    PutW(p, 0); PutW(p, 0);
    PutS(p, L"pw_tool");
    PutW(p, 8); PutS(p, L"MS Shell Dlg");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | SS_ICON, 10, 12, 20, 20, IDC_MSGICON, 0x0082, L"");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 38, 12, 204, 44, IDC_MSGTEXT, 0x0082, L"");
    if (ask) {
        PutItem(p, buf, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 66, 62, 54, 15, IDYES, 0x0080, L"Да");
        PutItem(p, buf, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 130, 62, 54, 15, IDNO, 0x0080, L"Нет");
    } else {
        PutItem(p, buf, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 98, 62, 54, 15, IDOK, 0x0080, L"OK");
    }
    return DialogBoxIndirectParamW(g_hInst, reinterpret_cast<LPCDLGTEMPLATEW>(buf), owner, MsgProc,
                                   reinterpret_cast<LPARAM>(&ctx)) == 1;
}

static void ShowMsg(HWND owner, const wchar_t* text, UINT icon) { ShowMsgEx(owner, text, icon, false); }

// Убирает пробелы и кавычки по краям и хвостовые обратные слэши
static void CleanPath(wchar_t* s) {
    wchar_t* a = s;
    while (*a == L' ' || *a == L'"') ++a;
    wchar_t* o = s;
    while (*a) *o++ = *a++;
    *o = 0;
    while (o > s && (o[-1] == L' ' || o[-1] == L'"' || o[-1] == L'\\')) *--o = 0;
}

// ---------- автозапуск: задача планировщика ----------
// Задача создаётся из XML сразу с нужными настройками: запуск при входе в Windows от администратора без
// запроса UAC, без остановки при переходе на батарею и без ограничения по времени работы (в
// настройках по умолчанию планировщик тихо убивал программу на батарее и через 3 суток).
#define TASK_NAME L"pw_tool"
static STARTUPINFOW        g_rsi;           // статические: нулевая инициализация без memset
static PROCESS_INFORMATION g_rpi;
static wchar_t             g_xml[4096];

// Дописывает строку в буфер; false — не поместилось
static bool Cat(wchar_t* dst, int cap, const wchar_t* s) {
    int n = lstrlenW(dst);
    for (; *s; ++s) {
        if (n >= cap - 1) { dst[n] = 0; return false; }
        dst[n++] = *s;
    }
    dst[n] = 0;
    return true;
}

// То же, но экранирует символы XML
static bool CatXml(wchar_t* dst, int cap, const wchar_t* s) {
    bool ok = true;
    for (; *s; ++s) {
        const wchar_t* r = (*s == L'&') ? L"&amp;" : (*s == L'<') ? L"&lt;" : (*s == L'>') ? L"&gt;" : NULL;
        if (r) {
            ok = Cat(dst, cap, r) && ok;
        } else {
            wchar_t one[2] = { *s, 0 };
            ok = Cat(dst, cap, one) && ok;
        }
    }
    return ok;
}

// Запускает программу без окна и ждёт её завершения; возвращает код выхода или -1
static int RunHidden(wchar_t* cmd, DWORD timeoutMs) {
    g_rsi.cb = sizeof(g_rsi);
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &g_rsi, &g_rpi)) return -1;
    DWORD code = (DWORD)-1;
    if (WaitForSingleObject(g_rpi.hProcess, timeoutMs) == WAIT_OBJECT_0) GetExitCodeProcess(g_rpi.hProcess, &code);
    else TerminateProcess(g_rpi.hProcess, 1);            // завис: не оставляем висеть
    CloseHandle(g_rpi.hProcess);
    CloseHandle(g_rpi.hThread);
    return (int)code;
}

static int Schtasks(const wchar_t* args) {
    wchar_t sys[MAX_PATH], cmd[2 * MAX_PATH + 64];
    UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    if (!n || n >= MAX_PATH) return -1;
    const int C = 2 * MAX_PATH + 64;
    cmd[0] = 0;
    if (!Cat(cmd, C, L"\"") || !Cat(cmd, C, sys) || !Cat(cmd, C, L"\\schtasks.exe\" ") || !Cat(cmd, C, args)) return -1;
    return RunHidden(cmd, 20000);
}

static bool AutostartExists() {
    wchar_t sys[MAX_PATH], p[MAX_PATH];
    UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    if (n && n < MAX_PATH && MakePath(p, sys, L"Tasks\\" TASK_NAME)) {       // файл задачи: быстро и без запуска процессов
        if (GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES) return true;
        DWORD e = GetLastError();
        if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) return false;
    }
    return Schtasks(L"/query /tn \"" TASK_NAME L"\"") == 0;                  // нет доступа к папке задач: спрашиваем планировщик
}

static bool AutostartRemove() {
    return Schtasks(L"/delete /tn \"" TASK_NAME L"\" /f") == 0;
}

static bool BuildTaskXml(const wchar_t* exe, const wchar_t* dir, const wchar_t* user) {
    const int C = (int)(sizeof(g_xml) / sizeof(g_xml[0]));
    g_xml[0] = 0;
    bool ok = Cat(g_xml, C,
        L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>\r\n"
        L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\r\n"
        L"<RegistrationInfo><Description>pw_tool</Description></RegistrationInfo>\r\n"
        L"<Triggers><LogonTrigger><Enabled>true</Enabled>");
    if (user[0]) ok = Cat(g_xml, C, L"<UserId>") && CatXml(g_xml, C, user) && Cat(g_xml, C, L"</UserId>") && ok;
    ok = Cat(g_xml, C, L"</LogonTrigger></Triggers>\r\n<Principals><Principal id=\"Author\">") && ok;
    if (user[0]) ok = Cat(g_xml, C, L"<UserId>") && CatXml(g_xml, C, user) && Cat(g_xml, C, L"</UserId>") && ok;
    ok = Cat(g_xml, C,
        L"<LogonType>InteractiveToken</LogonType><RunLevel>HighestAvailable</RunLevel></Principal></Principals>\r\n"
        L"<Settings><MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>"
        L"<DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>"
        L"<StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>"
        L"<AllowHardTerminate>true</AllowHardTerminate><StartWhenAvailable>true</StartWhenAvailable>"
        L"<RunOnlyIfNetworkAvailable>false</RunOnlyIfNetworkAvailable><AllowStartOnDemand>true</AllowStartOnDemand>"
        L"<Enabled>true</Enabled><Hidden>false</Hidden><RunOnlyIfIdle>false</RunOnlyIfIdle>"
        L"<WakeToRun>false</WakeToRun><ExecutionTimeLimit>PT0S</ExecutionTimeLimit><Priority>7</Priority></Settings>\r\n"
        L"<Actions Context=\"Author\"><Exec><Command>") && ok;
    ok = CatXml(g_xml, C, exe) && ok;
    ok = Cat(g_xml, C, L"</Command><WorkingDirectory>") && ok;
    ok = CatXml(g_xml, C, dir) && ok;
    ok = Cat(g_xml, C, L"</WorkingDirectory></Exec></Actions>\r\n</Task>\r\n") && ok;
    return ok;
}

static bool AutostartAdd() {
    wchar_t exe[MAX_PATH], dir[MAX_PATH], tmpd[MAX_PATH], tmp[MAX_PATH], dom[64], usr[64], user[140];
    DWORD n = GetModuleFileNameW(NULL, exe, MAX_PATH);
    if (!n || n >= MAX_PATH) return false;
    CopyStr(dir, exe, MAX_PATH);
    int i = lstrlenW(dir);
    while (i > 0 && dir[i - 1] != L'\\') --i;
    if (i > 0) dir[i - 1] = 0;                                                // папка с программой
    user[0] = 0;
    DWORD nu = GetEnvironmentVariableW(L"USERNAME", usr, 64);
    DWORD nd = GetEnvironmentVariableW(L"USERDOMAIN", dom, 64);
    if (nu && nu < 64) {
        if (nd && nd < 64) { Cat(user, 140, dom); Cat(user, 140, L"\\"); }
        Cat(user, 140, usr);
    }
    if (!BuildTaskXml(exe, dir, user)) return false;
    UINT nt = GetTempPathW(MAX_PATH, tmpd);
    if (!nt || nt >= MAX_PATH || !GetTempFileNameW(tmpd, L"pwt", 0, tmp)) return false;
    bool ok = false;
    HANDLE h = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        WORD bom = 0xFEFF;                                                    // UTF-16 с BOM: как у экспорта планировщика
        DWORD w1 = 0, w2 = 0, bytes = (DWORD)lstrlenW(g_xml) * (DWORD)sizeof(wchar_t);
        ok = WriteFile(h, &bom, 2, &w1, NULL) && WriteFile(h, g_xml, bytes, &w2, NULL) && w1 == 2 && w2 == bytes;
        CloseHandle(h);
    }
    if (ok) {
        wchar_t args[2 * MAX_PATH + 64];
        const int C = 2 * MAX_PATH + 64;
        args[0] = 0;
        ok = Cat(args, C, L"/create /tn \"" TASK_NAME L"\" /xml \"") && Cat(args, C, tmp) && Cat(args, C, L"\" /f")
             && Schtasks(args) == 0;
    }
    DeleteFileW(tmp);
    return ok;
}

// ---------- запуск аккаунтов пачками (батники) ----------
// Батник годится, если в нём есть строка, начинающаяся с «start ElementClient.exe startbypatcher» и содержащая
// «user:» и «pwd:». Из строки берётся только логин (после «user:»); пароль нигде не сохраняется и не пишется в журнал.
// Список записей (порядок, флаг «отдельно», логин, имя файла) и названия пачек хранятся в pw_tool.ini, раздел [launch].
// Пачки — подряд идущие записи (кроме «отдельных») по N штук. Запуск идёт одним потоком на таймере, только пока
// очередь не пуста; в простое ничего не работает.

// >>> LOGIC (чистая логика без вызовов Win32: проверяется отдельными тестами)
#define MAX_ACC       64
#define MAX_BATCH_N   32
#define LA_LOGIN_LEN  32
#define LA_FILE_LEN   64
#define LA_NAME_LEN   24
#define LA_LBL        160
#define DEF_PER_BATCH 5
#define DEF_DELAY_S   20
#define MAX_DELAY_S   600
#define MIN_DELAY_S   3          // меньше смысла нет: окна и так не стартуют мгновенно
#define DEF_LOAD_S    45         // время загрузки одного окна до готовности, с (пока не замерено)
#define MAX_LOAD_S    600
// Параметры ПК: значения по умолчанию — грубая оценка; пользователь вводит их вручную или замеряет по запущенным окнам
#define DEF_CLIENT_MB   300      // память одного окна игры, МБ
// Резерв ОЗУ под Windows и обычные программы по умолчанию. ЗНАЧЕНИЯ ВЛАДЕЛЬЦА, актуальны на 2026-11-29 (НЕ ТЕРЯТЬ):
// Windows 10 = 2,8 ГБ, Windows 11 = 4,4 ГБ (в МБ по 1024: 2,8 x 1024 = 2867, 4,4 x 1024 = 4506).
#define RESERVE_W10_MB  2867
#define RESERVE_W11_MB  4506
#define WIN11_BUILD     22000    // с этого номера сборки Windows — это Windows 11
#define DEF_DEMAND_PCT  100      // нагрузка одного грузящегося окна, % одного ядра (100 = ядро целиком), пока не замерено
#define MIN_DEMAND_PCT  40       // ниже не верим замеру: часть времени окно ждёт диск/сеть, но ядра делят шину и кэш
#define MAX_DEMAND_PCT  800
#define SYS_CPU_PCT     50       // сколько процессора (% одного ядра) оставляем вашему активному окну и системе
#define LOW_MARGIN_MB   256      // запуск следующего окна ждёт, пока свободно не меньше «память окна + это»
#define MIN_CLIENT_MB   50
#define MAX_CLIENT_MB   4000
#define MAX_RESERVE_MB  32000
#define MAX_PAR         32

// single: 0 — запись только в пачке; 1 — отдельно в трее, из пачек убрана; 2 — отдельно в трее и остаётся в пачке
struct Acc { wchar_t login[LA_LOGIN_LEN]; wchar_t file[LA_FILE_LEN]; unsigned char single; };

static Acc  g_acc[MAX_ACC];            // список запуска (порядок = порядок в окне)
static int  g_accN;
static Acc  g_scan[MAX_ACC];           // результат последнего просмотра папки (по алфавиту)
static int  g_scanN;
static int  g_perBatch = DEF_PER_BATCH;   // окон в пачке
static int  g_delay    = DEF_DELAY_S;     // задержка между запусками, с
static int  g_loadT    = DEF_LOAD_S;      // время загрузки одного окна до готовности, с (вручную или замером)
static int  g_clientMb  = DEF_CLIENT_MB;  // память одного окна, МБ (вручную или замером)
static int  g_reserveMb = RESERVE_W10_MB; // резерв ОЗУ под систему, МБ (по версии Windows, при желании — вручную)
static int  g_demand    = DEF_DEMAND_PCT; // нагрузка окна при загрузке, % ядра (вручную или замером секундомером)
static wchar_t g_bname[MAX_ACC][LA_NAME_LEN];   // названия пачек по номеру пачки (пусто — подпись логинами)
static unsigned char g_bhide[MAX_ACC];          // 1 — пачка не показывается в меню верхнего уровня
static int  g_lq[MAX_ACC];             // очередь запуска: номера записей
static int  g_lqN, g_lqPos;
static bool g_lqOn;
static bool g_asked;                   // предложение добавить найденные батники уже показывалось

static int UtoW(wchar_t* out, unsigned v) {
    wchar_t t[12];
    int k = 0, n = 0;
    do { t[k++] = (wchar_t)(L'0' + v % 10); v /= 10; } while (v && k < 11);
    while (k) out[n++] = t[--k];
    out[n] = 0;
    return n;
}

static void KeyNum(wchar_t* out, wchar_t pfx, int n) {       // ключ ini вида «a12»
    out[0] = pfx;
    UtoW(out + 1, (unsigned)n);
}

static int CmpNoCase(const wchar_t* a, const wchar_t* b) {
    while (*a && LowerW(*a) == LowerW(*b)) { ++a; ++b; }
    return (int)LowerW(*a) - (int)LowerW(*b);
}

// Имя файла батника: только имя (без путей), заканчивается на .bat, помещается в запись
static bool IsBatName(const wchar_t* s) {
    int n = lstrlenW(s);
    if (n < 5 || n >= LA_FILE_LEN) return false;
    if (!(s[n - 4] == L'.' && LowerW(s[n - 3]) == L'b' && LowerW(s[n - 2]) == L'a' && LowerW(s[n - 1]) == L't')) return false;
    for (int i = 0; i < n; ++i) {
        wchar_t c = s[i];
        if (c == L'\\' || c == L'/' || c == L':' || c == L'|' || c == L'"' || c < 32) return false;
    }
    return true;
}

static int PerB() { return g_perBatch < 1 ? 1 : g_perBatch; }

static bool InBatch(const Acc& a) { return a.single != 1; }   // запись входит в пачки (0 и 2)

static int AccInBatches() {
    int c = 0;
    for (int i = 0; i < g_accN; ++i) if (InBatch(g_acc[i])) ++c;
    return c;
}

// Номер пачки (с 0) для записи idx; -1 — запись «отдельно, вне пачек» или неверный номер
static int BatchOfIdx(int idx) {
    if (idx < 0 || idx >= g_accN || !InBatch(g_acc[idx])) return -1;
    int c = 0;
    for (int i = 0; i < idx; ++i) if (InBatch(g_acc[i])) ++c;
    return c / PerB();
}

static int BatchTotal() {
    return (AccInBatches() + PerB() - 1) / PerB();
}

// Записи пачки k по порядку; возвращает их число
static int BatchMembers(int k, int* out) {
    int n = 0, c = 0;
    for (int i = 0; i < g_accN; ++i) {
        if (!InBatch(g_acc[i])) continue;
        if (c / PerB() == k && n < MAX_ACC) out[n++] = i;
        ++c;
    }
    return n;
}

// Все пачки подряд = все записи, входящие в пачки (кроме «отдельно, вне пачек»), по порядку
static int AllBatchIdx(int* out) {
    int n = 0;
    for (int i = 0; i < g_accN; ++i) if (InBatch(g_acc[i])) out[n++] = i;
    return n;
}

static void AccCopy(Acc& d, const Acc& s) {                 // без memcpy: копируем поля сами
    for (int i = 0; i < LA_LOGIN_LEN; ++i) d.login[i] = s.login[i];
    for (int i = 0; i < LA_FILE_LEN; ++i) d.file[i] = s.file[i];
    d.single = s.single;
}

static void AccDel(int i) {
    if (i < 0 || i >= g_accN) return;
    for (int j = i; j < g_accN - 1; ++j) AccCopy(g_acc[j], g_acc[j + 1]);
    --g_accN;
}

static bool AccMove(int i, int dir) {                       // dir = -1 вверх, +1 вниз
    int j = i + dir;
    if (i < 0 || i >= g_accN || j < 0 || j >= g_accN) return false;
    Acc t;
    AccCopy(t, g_acc[i]);
    AccCopy(g_acc[i], g_acc[j]);
    AccCopy(g_acc[j], t);
    return true;
}

static char LowerA(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

static bool StartsA(const char* s, int n, const char* pat) {   // s[0..n) начинается с pat (без учёта регистра)
    for (int i = 0; pat[i]; ++i)
        if (i >= n || LowerA(s[i]) != LowerA(pat[i])) return false;
    return true;
}

static int FindA(const char* s, int n, const char* pat) {      // индекс первого вхождения или -1
    for (int i = 0; i < n; ++i) if (StartsA(s + i, n - i, pat)) return i;
    return -1;
}

// Ищет в тексте батника нужную строку; логин (байтами) кладёт в login. Пароль не копируется.
static bool ParseBat(const char* b, int n, char* login, int cap) {
    int i = 0;
    if (n >= 3 && (unsigned char)b[0] == 0xEF && (unsigned char)b[1] == 0xBB && (unsigned char)b[2] == 0xBF) i = 3;
    while (i < n) {
        int e = i;
        while (e < n && b[e] != '\n') ++e;
        int p = i;
        while (p < e && (b[p] == ' ' || b[p] == '\t' || b[p] == '@')) ++p;
        if (StartsA(b + p, e - p, "start ElementClient.exe startbypatcher")) {
            int u = FindA(b + p, e - p, "user:");
            if (u >= 0 && FindA(b + p, e - p, "pwd:") >= 0) {
                int s = p + u + 5, k = 0;
                while (s < e && (unsigned char)b[s] > ' ' && b[s] != '"' && k < cap - 1) login[k++] = b[s++];
                login[k] = 0;
                return true;
            }
        }
        i = e + 1;
    }
    return false;
}

// Добавляет найденный батник в g_scan, сохраняя алфавитный порядок по имени файла
static void ScanAdd(const wchar_t* file, const wchar_t* login) {
    if (g_scanN >= MAX_ACC || !IsBatName(file)) return;
    int pos = g_scanN;
    while (pos > 0 && CmpNoCase(g_scan[pos - 1].file, file) > 0) { AccCopy(g_scan[pos], g_scan[pos - 1]); --pos; }
    CopyStr(g_scan[pos].file, file, LA_FILE_LEN);
    CopyStr(g_scan[pos].login, login, LA_LOGIN_LEN);
    for (int i = 0; g_scan[pos].login[i]; ++i) if (g_scan[pos].login[i] == L'|') g_scan[pos].login[i] = L'_';
    g_scan[pos].single = 0;
    ++g_scanN;
}

// Переносит найденное (g_scan) в список: новые — в конец по алфавиту, у известных обновляется логин.
// prune = true: записи, которых нет среди найденных (другая папка игры), убираются. Возвращает число добавленных.
static int MergeScan(bool prune) {
    if (prune) {
        for (int i = g_accN - 1; i >= 0; --i) {
            bool found = false;
            for (int j = 0; j < g_scanN; ++j)
                if (CmpNoCase(g_acc[i].file, g_scan[j].file) == 0) { found = true; break; }
            if (!found) AccDel(i);
        }
    }
    int added = 0;
    for (int j = 0; j < g_scanN; ++j) {
        int f = -1;
        for (int i = 0; i < g_accN; ++i)
            if (CmpNoCase(g_acc[i].file, g_scan[j].file) == 0) { f = i; break; }
        if (f >= 0) {
            CopyStr(g_acc[f].login, g_scan[j].login, LA_LOGIN_LEN);
        } else if (g_accN < MAX_ACC) {
            AccCopy(g_acc[g_accN], g_scan[j]);
            g_acc[g_accN].single = 0;
            ++g_accN;
            ++added;
        }
    }
    return added;
}

// Запись списка в ini: «флаг|логин|файл» (флаг: 0 — в пачке, 1 — отдельно вне пачек, 2 — отдельно и в пачке)
static bool AccToValue(const Acc& a, wchar_t* v, int cap) {
    wchar_t f[2];
    f[0] = (wchar_t)(L'0' + (a.single > 2 ? 0 : a.single));
    f[1] = 0;
    v[0] = 0;
    return Cat(v, cap, f) && Cat(v, cap, L"|") && Cat(v, cap, a.login) && Cat(v, cap, L"|") && Cat(v, cap, a.file);
}

static bool ParseAccValue(const wchar_t* v, Acc& a) {
    if (v[0] < L'0' || v[0] > L'2' || v[1] != L'|') return false;
    int i = 2, k = 0;
    while (v[i] && v[i] != L'|' && k < LA_LOGIN_LEN - 1) a.login[k++] = v[i++];
    a.login[k] = 0;
    if (v[i] != L'|') return false;
    ++i;
    if (!IsBatName(v + i)) return false;                    // из ini принимаем только имена .bat без пути
    CopyStr(a.file, v + i, LA_FILE_LEN);
    a.single = (unsigned char)(v[0] - L'0');
    return true;
}

// Свойства пачки в ini: «скрыта|название»
static bool ParseBatchValue(const wchar_t* v, int k) {
    if (k < 0 || k >= MAX_ACC || (v[0] != L'0' && v[0] != L'1') || v[1] != L'|') return false;
    g_bhide[k] = (v[0] == L'1') ? 1 : 0;
    CopyStr(g_bname[k], v + 2, LA_NAME_LEN);
    return true;
}

static bool BatchToValue(int k, wchar_t* v, int cap) {
    wchar_t f[2];
    f[0] = g_bhide[k] ? L'1' : L'0';
    f[1] = 0;
    v[0] = 0;
    return Cat(v, cap, f) && Cat(v, cap, L"|") && Cat(v, cap, g_bname[k]);
}

// ---- расчёт: сколько аккаунтов в пачке и какой интервал между запусками ----
// Три РАЗНЫЕ величины (их нельзя путать):
//  * cap — сколько окон могут одновременно ГРУЗИТЬСЯ без замедления (процессор и диск);
//  * fit — сколько окон вообще ПОМЕЩАЕТСЯ в ОЗУ (даже не грузящихся, а просто открытых);
//  * n   — сколько аккаунтов в пачке (окна, которые вы открываете и обрабатываете вместе).
// Конвейер: вы работаете в одном окне, остальные в это время грузятся. Грузятся не больше cap, плюс одно ваше окно:
// пачка = cap + 1, но не больше fit. Больше — окна только мешают друг другу и вам; меньше — вам нечем заняться,
// пока что-то грузится. Интервал: первое окно готово через T; следующее запускаем, когда освобождается «место» в cap,
// то есть через T / cap. Если окон в пачке не больше cap, они все грузятся без замедления: интервал минимальный.
// Модель оценочная: момент окончания загрузки программа не определяет.
struct Plan { int n, delay, cap, fit, cpuPct; unsigned ramMb; };

// Сколько окон грузятся одновременно без замедления. cpuPct — доступный процессор в % одного ядра (4 ядра = 400),
// demandPct — сколько % ядра занимает одно грузящееся окно (замер секундомером), SYS_CPU_PCT оставляем вам и системе;
// у HDD параллельно не больше 2.
static int CpuCap(int cpuPct, int demandPct, int disk) {
    if (demandPct < MIN_DEMAND_PCT) demandPct = MIN_DEMAND_PCT;
    if (demandPct > MAX_DEMAND_PCT) demandPct = MAX_DEMAND_PCT;
    int eff = cpuPct - SYS_CPU_PCT;
    int c = eff / demandPct;                                // eff <= 0 даёт 0 или отрицательное: ниже поднимется до 1
    if (c < 1) c = 1;
    if (c > MAX_PAR) c = MAX_PAR;
    if (disk == 2 && c > 2) c = 2;
    return c;
}

static int DelayFromT(int loadS, int cap) {
    if (loadS < 1) loadS = 1;
    if (loadS > MAX_LOAD_S) loadS = MAX_LOAD_S;
    if (cap < 1) cap = 1;
    int d = (loadS + cap - 1) / cap;
    if (d < MIN_DELAY_S) d = MIN_DELAY_S;
    if (d > MAX_DELAY_S) d = MAX_DELAY_S;
    return d;
}

// Сколько окон помещается в память
static int FitCount(unsigned winRamMb, int clientMb) {
    if (clientMb < 1) clientMb = 1;
    unsigned n = winRamMb / (unsigned)clientMb;
    if (n < 1) n = 1;
    if (n > MAX_BATCH_N) n = MAX_BATCH_N;
    return (int)n;
}

// Размер пачки при максимуме nmax и заданном числе аккаунтов: пачки получаются почти одинаковыми
static int BalancedN(int accounts, int nmax) {
    if (nmax < 1) nmax = 1;
    if (nmax > MAX_BATCH_N) nmax = MAX_BATCH_N;
    if (accounts <= 0) return nmax;
    if (accounts <= nmax) return accounts;
    int b = (accounts + nmax - 1) / nmax;
    return (accounts + b - 1) / b;
}

// byLoad = false: по характеристикам (все ядра, вся ОЗУ за вычетом резерва reserveMb). byLoad = true: по текущему состоянию
// (свободная доля ЦП и свободная ОЗУ сейчас). loadS — время загрузки одного окна до первого действия пользователя,
// accounts — записей в пачках, clientMb — память окна, demandPct — нагрузка окна при загрузке.
static void PlanLaunch(bool byLoad, int cpus, unsigned totalMb, unsigned availMb, int loadPct, int disk,
                       int loadS, int accounts, int clientMb, int reserveMb, int demandPct, Plan* o) {
    if (cpus < 1) cpus = 1;
    unsigned ram;
    int pct = cpus * 100;
    if (byLoad) {
        if (loadPct < 0) loadPct = 0;
        if (loadPct > 100) loadPct = 100;
        ram = availMb;
        pct = cpus * (100 - loadPct);
    } else {
        unsigned rs = reserveMb < 0 ? 0u : (unsigned)reserveMb;
        ram = totalMb > rs ? totalMb - rs : 0;
    }
    o->cpuPct = pct;
    o->ramMb = ram;
    o->cap = CpuCap(pct, demandPct, disk);
    o->fit = FitCount(ram, clientMb);
    int want = o->cap + 1;                                  // грузятся cap окон + то, в котором вы работаете
    if (want > o->fit) want = o->fit;
    o->n = BalancedN(accounts, want);
    o->delay = (o->n <= o->cap) ? MIN_DELAY_S : DelayFromT(loadS, o->cap);
}

// Резерв ОЗУ по умолчанию для версии Windows: build — номер сборки (0 — не определена: берём меньший, как для Windows 10).
// Резерв НЕ замеряется: замер давал бы снимок текущей загрузки ПК, а «По ПК» обязан давать одно и то же на одном железе.
static int ReserveForBuild(unsigned build) {
    return build >= WIN11_BUILD ? RESERVE_W11_MB : RESERVE_W10_MB;
}

// Нагрузка окна при загрузке, % одного ядра: cpu — процессорное время клиента (ядро + пользователь), wall — время от
// создания его процесса до «Стоп», expect — то же по секундомеру (все в единицах по 100 нс). Если wall и expect заметно
// расходятся (окно запущено не нами или раньше), замер недостоверен: -1. Итог не ниже MIN_DEMAND_PCT.
static int DemandPct(unsigned long long cpu, unsigned long long wall, unsigned long long expect) {
    if (wall < 10000000ULL || expect < 10000000ULL) return -1;       // короче 1 с
    unsigned long long diff = wall > expect ? wall - expect : expect - wall;
    unsigned long long tol = expect / 4;
    if (tol < 30000000ULL) tol = 30000000ULL;                        // допуск: четверть времени, не меньше 3 с
    if (diff > tol) return -1;
    unsigned long long p = 100ULL * cpu / wall;
    if (p < (unsigned long long)MIN_DEMAND_PCT) p = MIN_DEMAND_PCT;
    if (p > (unsigned long long)MAX_DEMAND_PCT) p = MAX_DEMAND_PCT;
    return (int)p;
}

// Можно ли запустить следующее окно очереди прямо сейчас. limitOpen — очередь «все пачки»: одновременно открыто не больше
// openLimit окон (закрытые через F12 освобождают место). Свободная ОЗУ должна вмещать окно и запас; если окон нет
// вообще (running = 0), память не проверяем: освобождать нечего.
enum { GATE_OK = 0, GATE_FULL = 1, GATE_RAM = 2 };
static int LaunchGate(bool limitOpen, int running, int openLimit, unsigned availMb, int clientMb) {
    if (openLimit < 1) openLimit = 1;
    if (limitOpen && running >= openLimit) return GATE_FULL;
    if (clientMb < 1) clientMb = 1;
    if (running > 0 && availMb < (unsigned)clientMb + LOW_MARGIN_MB) return GATE_RAM;
    return GATE_OK;
}

// Время секундомера «м:сс.д»
static void FmtTime(wchar_t* out, int cap, unsigned ms) {
    wchar_t num[12];
    out[0] = 0;
    UtoW(num, ms / 60000); Cat(out, cap, num); Cat(out, cap, L":");
    unsigned s = (ms / 1000) % 60;
    if (s < 10) Cat(out, cap, L"0");
    UtoW(num, s); Cat(out, cap, num); Cat(out, cap, L".");
    UtoW(num, (ms / 100) % 10); Cat(out, cap, num);
}

// Результат замера в целых секундах, 1..MAX_LOAD_S
static int SecFromMs(unsigned ms) {
    if (ms > 3600000u) return MAX_LOAD_S;
    unsigned s = (ms + 500) / 1000;
    if (s < 1) s = 1;
    if (s > MAX_LOAD_S) s = MAX_LOAD_S;
    return (int)s;
}

// Дописывает строку для меню: «&» удваивается (иначе в меню пропадёт и подчеркнёт следующую букву)
static void EscAmp(wchar_t* dst, int cap, const wchar_t* s) {
    for (; *s; ++s) {
        wchar_t one[3] = { *s, 0, 0 };
        if (*s == L'&') one[1] = L'&';
        if (!Cat(dst, cap, one)) return;
    }
}

// Начало подписи пачки k: «Название: » (если задано) или «Пачка k: »; дальше идут логины
static void BatchPrefix(int k, wchar_t* pre, int cap) {
    pre[0] = 0;
    if (k >= 0 && k < MAX_ACC && g_bname[k][0]) {
        EscAmp(pre, cap, g_bname[k]);
        Cat(pre, cap, L": ");
        return;
    }
    wchar_t num[12];
    UtoW(num, (unsigned)(k + 1));
    Cat(pre, cap, L"Пачка ");
    Cat(pre, cap, num);
    Cat(pre, cap, L": ");
}

typedef int (*MeasureFn)(const wchar_t*);                   // ширина строки в пикселях

// Подпись пачки: префикс + логины через запятую, сколько влезает в maxW пикселей; остальное — «…»
static void FitLogins(wchar_t* out, int cap, const wchar_t* prefix, const int* idx, int n, int maxW, MeasureFn meas) {
    out[0] = 0;
    Cat(out, cap, prefix);
    int added = 0;
    for (int m = 0; m < n; ++m) {
        wchar_t cand[LA_LBL], chk[LA_LBL + 8];
        CopyStr(cand, out, LA_LBL);
        if (added) Cat(cand, LA_LBL, L", ");
        EscAmp(cand, LA_LBL, g_acc[idx[m]].login);
        CopyStr(chk, cand, LA_LBL + 8);
        if (m < n - 1) Cat(chk, LA_LBL + 8, L", …");
        if (added > 0 && meas(chk) > maxW) break;
        CopyStr(out, cand, cap);
        ++added;
    }
    if (added < n) Cat(out, cap, L", …");
}
// <<< LOGIC

static const unsigned LA_BUF = 8192;
static char g_sbuf[8192];                                   // чтение начала батника (только при просмотре папки)
static STARTUPINFOW        g_lsi;
static PROCESS_INFORMATION g_lpi;

// Просматривает папку игры: все *.bat, подходящие под условие, попадают в g_scan (по алфавиту)
static void ScanDir(const wchar_t* dir) {
    g_scanN = 0;
    wchar_t pat[MAX_PATH], path[MAX_PATH];
    if (!MakePath(pat, dir, L"*.bat")) return;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (!IsBatName(fd.cFileName) || !MakePath(path, dir, fd.cFileName)) continue;
        HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        if (f == INVALID_HANDLE_VALUE) continue;
        DWORD got = 0;
        BOOL ok = ReadFile(f, g_sbuf, LA_BUF, &got, NULL);
        CloseHandle(f);
        char l8[LA_LOGIN_LEN];
        if (!ok || !ParseBat(g_sbuf, (int)got, l8, LA_LOGIN_LEN)) continue;
        wchar_t lw[LA_LOGIN_LEN];
        int n = l8[0] ? MultiByteToWideChar(CP_ACP, 0, l8, -1, lw, LA_LOGIN_LEN) : 0;
        if (n <= 1) {                                       // логин пуст: подписываем именем файла без «.bat»
            int len = lstrlenW(fd.cFileName) - 4, k = 0;
            for (; k < len && k < LA_LOGIN_LEN - 1; ++k) lw[k] = fd.cFileName[k];
            lw[k] = 0;
        }
        ScanAdd(fd.cFileName, lw);
    } while (g_scanN < MAX_ACC && FindNextFileW(h, &fd));
    FindClose(h);
}

// Номер сборки Windows (0 — не удалось определить)
static unsigned OsBuild() {
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    RtlGetVersionFn rv = nt ? reinterpret_cast<RtlGetVersionFn>(Proc(nt, "RtlGetVersion")) : NULL;
    if (!rv) return 0;
    OSVERSIONINFOW vi;
    vi.dwOSVersionInfoSize = sizeof(vi);
    vi.dwBuildNumber = 0;
    return rv(&vi) == 0 ? (unsigned)vi.dwBuildNumber : 0u;
}

static void LoadLaunch() {
    g_accN = 0;
    for (int k = 0; k < MAX_ACC; ++k) { g_bname[k][0] = 0; g_bhide[k] = 0; }
    g_perBatch = DEF_PER_BATCH;
    g_delay = DEF_DELAY_S;
    g_loadT = DEF_LOAD_S;
    g_clientMb = DEF_CLIENT_MB;
    const int dres = ReserveForBuild(OsBuild());
    g_reserveMb = dres;
    g_demand = DEF_DEMAND_PCT;
    g_asked = false;
    if (!g_ini[0]) return;
    int v = (int)GetPrivateProfileIntW(L"launch", L"perbatch", DEF_PER_BATCH, g_ini);
    g_perBatch = (v >= 1 && v <= MAX_BATCH_N) ? v : DEF_PER_BATCH;
    v = (int)GetPrivateProfileIntW(L"launch", L"delay", DEF_DELAY_S, g_ini);
    g_delay = (v >= 1 && v <= MAX_DELAY_S) ? v : DEF_DELAY_S;
    v = (int)GetPrivateProfileIntW(L"launch", L"loadsec", DEF_LOAD_S, g_ini);
    g_loadT = (v >= 1 && v <= MAX_LOAD_S) ? v : DEF_LOAD_S;
    v = (int)GetPrivateProfileIntW(L"launch", L"clientmb", DEF_CLIENT_MB, g_ini);
    g_clientMb = (v >= MIN_CLIENT_MB && v <= MAX_CLIENT_MB) ? v : DEF_CLIENT_MB;
    v = (int)GetPrivateProfileIntW(L"launch", L"reserve", dres, g_ini);     // ключ есть, только если вы изменили резерв
    g_reserveMb = (v >= 0 && v <= MAX_RESERVE_MB) ? v : dres;
    v = (int)GetPrivateProfileIntW(L"launch", L"demand", DEF_DEMAND_PCT, g_ini);
    g_demand = (v >= MIN_DEMAND_PCT && v <= MAX_DEMAND_PCT) ? v : DEF_DEMAND_PCT;
    g_asked = GetPrivateProfileIntW(L"launch", L"asked", 0, g_ini) != 0;
    int cnt = (int)GetPrivateProfileIntW(L"launch", L"count", 0, g_ini);
    if (cnt > MAX_ACC) cnt = MAX_ACC;
    wchar_t key[12], val[LA_LBL];
    for (int i = 1; i <= cnt; ++i) {
        KeyNum(key, L'a', i);
        GetPrivateProfileStringW(L"launch", key, L"", val, LA_LBL, g_ini);
        if (g_accN < MAX_ACC && ParseAccValue(val, g_acc[g_accN])) ++g_accN;
    }
    int bt = BatchTotal();
    for (int k = 0; k < bt; ++k) {
        KeyNum(key, L'b', k + 1);
        GetPrivateProfileStringW(L"launch", key, L"", val, LA_LBL, g_ini);
        ParseBatchValue(val, k);
    }
}

static void SaveLaunch() {
    if (!g_ini[0]) return;
    wchar_t key[12], val[LA_LBL], num[12];
    int old = (int)GetPrivateProfileIntW(L"launch", L"count", 0, g_ini);
    if (old > MAX_ACC) old = MAX_ACC;
    UtoW(num, (unsigned)g_perBatch);
    WritePrivateProfileStringW(L"launch", L"perbatch", num, g_ini);
    UtoW(num, (unsigned)g_delay);
    WritePrivateProfileStringW(L"launch", L"delay", num, g_ini);
    UtoW(num, (unsigned)g_loadT);
    WritePrivateProfileStringW(L"launch", L"loadsec", num, g_ini);
    UtoW(num, (unsigned)g_clientMb);
    WritePrivateProfileStringW(L"launch", L"clientmb", num, g_ini);
    WritePrivateProfileStringW(L"launch", L"reservemb", NULL, g_ini);       // старый ключ (замеренный резерв) больше не читается
    if (g_reserveMb == ReserveForBuild(OsBuild())) {
        WritePrivateProfileStringW(L"launch", L"reserve", NULL, g_ini);     // как по умолчанию для вашей Windows: не храним
    } else {
        UtoW(num, (unsigned)g_reserveMb);
        WritePrivateProfileStringW(L"launch", L"reserve", num, g_ini);
    }
    UtoW(num, (unsigned)g_demand);
    WritePrivateProfileStringW(L"launch", L"demand", num, g_ini);
    WritePrivateProfileStringW(L"launch", L"parmax", NULL, g_ini);       // старый ключ (потолок параллельной загрузки) больше не используется
    WritePrivateProfileStringW(L"launch", L"asked", g_asked ? L"1" : L"0", g_ini);
    UtoW(num, (unsigned)g_accN);
    WritePrivateProfileStringW(L"launch", L"count", num, g_ini);
    for (int i = 0; i < g_accN; ++i) {
        KeyNum(key, L'a', i + 1);
        if (AccToValue(g_acc[i], val, LA_LBL)) WritePrivateProfileStringW(L"launch", key, val, g_ini);
    }
    for (int i = g_accN; i < old; ++i) {                    // записи, которых больше нет
        KeyNum(key, L'a', i + 1);
        WritePrivateProfileStringW(L"launch", key, NULL, g_ini);
    }
    for (int k = 0; k < MAX_ACC; ++k) {
        KeyNum(key, L'b', k + 1);
        if ((g_bname[k][0] || g_bhide[k]) && BatchToValue(k, val, LA_LBL))
            WritePrivateProfileStringW(L"launch", key, val, g_ini);
        else
            WritePrivateProfileStringW(L"launch", key, NULL, g_ini);
    }
}

// ---------- запуск ----------
static bool LaunchBat(int i) {
    wchar_t bat[MAX_PATH], sys[MAX_PATH], cmd[2 * MAX_PATH + 24];
    DWORD err = 0;
    bool ok = false;
    UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    if (i >= 0 && i < g_accN && n && n < MAX_PATH && MakePath(bat, g_dir, g_acc[i].file)) {
        DWORD a = GetFileAttributesW(bat);
        if (a == INVALID_FILE_ATTRIBUTES || (a & FILE_ATTRIBUTE_DIRECTORY)) {
            err = ERROR_FILE_NOT_FOUND;
        } else {
            const int C = 2 * MAX_PATH + 24;
            cmd[0] = 0;
            // cmd.exe /c ""путь\файл.bat"" — без окна консоли; рабочая папка — папка игры
            if (Cat(cmd, C, L"\"") && Cat(cmd, C, sys) && Cat(cmd, C, L"\\cmd.exe\" /c \"\"") && Cat(cmd, C, bat) && Cat(cmd, C, L"\"\"")) {
                g_lsi.cb = sizeof(g_lsi);
                if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, g_dir, &g_lsi, &g_lpi)) {
                    CloseHandle(g_lpi.hProcess);
                    CloseHandle(g_lpi.hThread);
                    ok = true;
                } else {
                    err = GetLastError();
                }
            } else {
                err = ERROR_BAD_PATHNAME;
            }
        }
    } else {
        err = ERROR_BAD_PATHNAME;
    }
    if (!ok) {
        LogBuf l;
        l.n = 0;
        LbAdd(l, "launch failed: ");
        if (i >= 0 && i < g_accN) LbAddW(l, g_acc[i].file);
        LbAdd(l, " err=");
        LbAddNum(l, err, false);
        LogOut(l);
    }
    return ok;
}

static DWORD g_lqNextAt, g_lqLast;     // когда можно запускать следующее окно; когда запущено последнее
static bool  g_lqLimit, g_lqBlocked;   // очередь «все пачки» (ограничение открытых окон); очередь ждёт условий

static int CountClients() {
    DWORD p[MAX_CLIENTS];
    int n = FindTargets(p);
    return n < 0 ? 0 : n;
}

static void LaunchStop(bool say) {
    bool was = g_lqOn;
    KillTimer(g_hwnd, TIMER_LAUNCH);
    g_lqOn = false;
    g_lqLimit = false;
    g_lqBlocked = false;
    g_lqN = g_lqPos = 0;
    if (was && say) ShowToast(L"Запуск остановлен");
}

// Один шаг очереди; таймер тикает раз в секунду, пока очередь не пуста. Окно запускается, когда прошёл интервал и
// выполнены условия LaunchGate по ФАКТИЧЕСКОМУ состоянию (сколько клиентов сейчас открыто, сколько ОЗУ свободно), а не
// по расчёту: закрытые через F12 окна освобождают место следующим аккаунтам.
static void LaunchStep() {
    if (!g_lqOn) return;
    DWORD now = GetTickCount();
    if ((int)(now - g_lqNextAt) < 0) return;
    if (g_lqPos >= g_lqN) { LaunchStop(false); return; }
    int running = CountClients();
    if (g_lqPos > 0 && (DWORD)(now - g_lqLast) < 3000) ++running;   // только что запущенное окно может ещё не быть в списке процессов
    unsigned avail = 0xFFFFFFFFu;                                  // не удалось узнать — не блокируем
    MEMORYSTATUSEX ms;
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) avail = (unsigned)(ms.ullAvailPhys >> 20);
    int gate = LaunchGate(g_lqLimit, running, g_perBatch, avail, g_clientMb);
    if (gate != GATE_OK) {
        if (!g_lqBlocked) {
            g_lqBlocked = true;
            ShowToast(gate == GATE_FULL ? L"Запуск ждёт: закройте готовые окна (F12)" : L"Запуск ждёт: не хватает свободной ОЗУ");
        }
        return;
    }
    g_lqBlocked = false;
    int i = g_lq[g_lqPos++];
    if (!LaunchBat(i)) ShowToast(L"Не удалось запустить батник (см. pw_tool.log)");
    g_lqLast = now;
    g_lqNextAt = now + (DWORD)g_delay * 1000u;
    if (g_lqPos >= g_lqN) { KillTimer(g_hwnd, TIMER_LAUNCH); g_lqOn = false; g_lqBlocked = false; }
    RearmHook();                                            // запуск процесса мог задержать ответ хуку: ставим хук заново
}

static void LaunchStart(const int* idx, int n, bool limitOpen) {
    if (n <= 0) return;
    if (g_lqOn) { ShowToast(L"Запуск уже идёт: дождитесь конца или остановите его в меню"); return; }
    if (n > MAX_ACC) n = MAX_ACC;
    for (int i = 0; i < n; ++i) g_lq[i] = idx[i];
    g_lqN = n;
    g_lqPos = 0;
    g_lqOn = true;
    g_lqLimit = limitOpen;
    g_lqBlocked = false;
    g_lqNextAt = GetTickCount();
    wchar_t t[96], num[12];
    t[0] = 0;
    Cat(t, 96, L"Запуск окон: ");
    UtoW(num, (unsigned)n);
    Cat(t, 96, num);
    if (n > 1) {
        Cat(t, 96, L", интервал ");
        UtoW(num, (unsigned)g_delay);
        Cat(t, 96, num);
        Cat(t, 96, L" с");
    }
    if (limitOpen && n > g_perBatch) {
        Cat(t, 96, L", открыто не больше ");
        UtoW(num, (unsigned)g_perBatch);
        Cat(t, 96, num);
    }
    ShowToast(t);
    SetTimer(g_hwnd, TIMER_LAUNCH, 1000, NULL);
    LaunchStep();                                           // первое окно сразу (если хватает ОЗУ), остальные по таймеру
}

static void LaunchBatch(int k) {
    int idx[MAX_ACC];
    LaunchStart(idx, BatchMembers(k, idx), false);
}

static void LaunchAll() {
    int idx[MAX_ACC];
    LaunchStart(idx, AllBatchIdx(idx), true);                // все пачки подряд: одновременно открыто не больше размера пачки
}

static void LaunchOne(int i) {
    if (i >= 0 && i < g_accN) LaunchStart(&i, 1, false);
}

// ---------- подбор числа окон и задержки ----------
struct PwStorQuery { DWORD id, type; BYTE extra[1]; };            // STORAGE_PROPERTY_QUERY
struct PwSeekDesc  { DWORD ver, size; BYTE penalty; BYTE pad[3]; };   // DEVICE_SEEK_PENALTY_DESCRIPTOR

// Диск с игрой: 1 — SSD, 2 — HDD (есть задержка позиционирования), 0 — определить не удалось
static int DiskKind(const wchar_t* dir) {
    if (!dir[0] || dir[1] != L':') return 0;
    wchar_t dev[8];
    dev[0] = L'\\'; dev[1] = L'\\'; dev[2] = L'.'; dev[3] = L'\\'; dev[4] = dir[0]; dev[5] = L':'; dev[6] = 0;
    HANDLE h = CreateFileW(dev, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    PwStorQuery q;
    q.id = 7;                                        // StorageDeviceSeekPenaltyProperty
    q.type = 0;                                      // PropertyStandardQuery
    q.extra[0] = 0;
    PwSeekDesc sd;
    sd.ver = 0; sd.size = 0; sd.penalty = 0; sd.pad[0] = sd.pad[1] = sd.pad[2] = 0;
    DWORD got = 0;
    int r = 0;
    if (DeviceIoControl(h, 0x002D1400 /* IOCTL_STORAGE_QUERY_PROPERTY */, &q, sizeof(q), &sd, sizeof(sd), &got, NULL) && got >= 9)
        r = sd.penalty ? 2 : 1;
    CloseHandle(h);
    return r;
}

static ULONGLONG FtU(const FILETIME& f) { return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime; }

static void AddNum(wchar_t* out, int cap, unsigned v) {
    wchar_t num[12];
    UtoW(num, v);
    Cat(out, cap, num);
}

// Собирает сведения о компьютере и считает пачку и интервал (PlanLaunch); в info — понятное описание для сообщения.
// byLoad: учитывать текущую загрузку ЦП (замер 0,3 с) и свободную ОЗУ сейчас, иначе — только характеристики ПК.
static void CalcPlan(bool byLoad, int loadS, int clientMb, int reserveMb, int demandPct, Plan* pl, wchar_t* info, int cap) {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    int cpus = (int)si.dwNumberOfProcessors;
    unsigned totalMb = 4096, availMb = 2048;
    MEMORYSTATUSEX ms;
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) {
        totalMb = (unsigned)(ms.ullTotalPhys >> 20);
        availMb = (unsigned)(ms.ullAvailPhys >> 20);
    }
    int load = 0;
    if (byLoad) {
        FILETIME i0, k0, u0, i1, k1, u1;
        if (GetSystemTimes(&i0, &k0, &u0)) {
            Sleep(300);
            if (GetSystemTimes(&i1, &k1, &u1)) {
                ULONGLONG di = FtU(i1) - FtU(i0), tot = (FtU(k1) - FtU(k0)) + (FtU(u1) - FtU(u0));
                if (tot > 0 && di <= tot) load = (int)(100 * (tot - di) / tot);
            }
        }
    }
    int disk = DiskKind(g_dir);
    PlanLaunch(byLoad, cpus, totalMb, availMb, load, disk, loadS, AccInBatches(), clientMb, reserveMb, demandPct, pl);
    info[0] = 0;
    Cat(info, cap, byLoad ? L"Расчёт по текущей нагрузке: загрузка ЦП и свободная ОЗУ на этот момент считаются постоянными.\n"
                          : L"Расчёт по характеристикам ПК: не зависит от того, что запущено сейчас.\n");
    Cat(info, cap, L"Аккаунтов в пачке: "); AddNum(info, cap, (unsigned)pl->n);
    Cat(info, cap, L", интервал: "); AddNum(info, cap, (unsigned)pl->delay);
    Cat(info, cap, L" с.\nПочему: одновременно без замедления грузятся окон: ");
    AddNum(info, cap, (unsigned)pl->cap);
    Cat(info, cap, L" (ядер ");
    AddNum(info, cap, (unsigned)cpus);
    if (byLoad) { Cat(info, cap, L", загрузка ЦП "); AddNum(info, cap, (unsigned)load); Cat(info, cap, L"%"); }
    Cat(info, cap, L"; окно при загрузке занимает ");
    AddNum(info, cap, (unsigned)demandPct);
    Cat(info, cap, L"% ядра; диск ");
    Cat(info, cap, disk == 1 ? L"SSD" : disk == 2 ? L"HDD, не больше 2" : L"не определён");
    Cat(info, cap, L"), плюс одно окно — ваше: пачка = ");
    AddNum(info, cap, (unsigned)pl->cap + 1);
    Cat(info, cap, L". В ОЗУ влезает окон: ");
    AddNum(info, cap, (unsigned)pl->fit);
    Cat(info, cap, L" (");
    AddNum(info, cap, pl->ramMb);
    if (byLoad) {
        Cat(info, cap, L" МБ свободно сейчас).");
    } else {
        Cat(info, cap, L" МБ = вся ОЗУ минус резерв ");
        AddNum(info, cap, (unsigned)(reserveMb < 0 ? 0 : reserveMb));
        Cat(info, cap, L" МБ).");
    }
    Cat(info, cap, L"\nЭто оценка по модели: проверьте на практике.");
    RearmHook();                                            // замер блокировал поток на 0,3 с
}

// ---------- замер памяти окон игры ----------
// Память окна — PrivateUsage (выделенная процессу память: столбец «Выделенная память» в Диспетчере задач); как оценка
// «сколько окон влезет» она с запасом. Резерв ОЗУ НЕ замеряется (см. ReserveForBuild): он зависел бы от того, что запущено
// в момент замера, а «По ПК» должен давать одинаковый результат на одном железе.
// Нагрузка на ЦП при загрузке (только секундомер, ровно одно окно): процессорное время клиента ÷ время от создания
// его процесса до «Стоп». Это загрузка без ваших действий — при условии, что «Стоп» нажат сразу на экране выбора сервера.
struct PwPmc { DWORD cb, faults; SIZE_T peakWs, ws, qpp, qp, qpnp, qnp, pagefile, peakPagefile, priv; };   // PROCESS_MEMORY_COUNTERS_EX
typedef BOOL (WINAPI *GetPmiFn)(HANDLE, PwPmc*, DWORD);

// n — окон измерено (0 — ничего); clientMb — средняя память окна; demandPct: -1 — не замерено; wallMs — интервал, по которому считалась нагрузка
struct Meas { int n, clientMb, demandPct, wallMs; };

static void MeasureClients(Meas* m, bool wantDemand, unsigned expectMs) {
    m->n = 0; m->clientMb = 0; m->demandPct = -1; m->wallMs = 0;
    HMODULE k = GetModuleHandleW(L"kernel32.dll");
    GetPmiFn gp = k ? reinterpret_cast<GetPmiFn>(Proc(k, "K32GetProcessMemoryInfo")) : NULL;
    if (!gp) return;
    DWORD pids[MAX_CLIENTS];
    int cnt = FindTargets(pids);
    if (cnt <= 0) return;
    FILETIME nowFt;
    GetSystemTimeAsFileTime(&nowFt);
    ULONGLONG sumPriv = 0;
    int ok = 0;
    for (int i = 0; i < cnt; ++i) {
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pids[i]);
        if (!h) continue;
        PwPmc pc;
        pc.cb = sizeof(pc);
        pc.priv = 0;
        if (gp(h, &pc, sizeof(pc)) && pc.priv) {
            sumPriv += pc.priv;
            ++ok;
            if (wantDemand && cnt == 1) {
                FILETIME cr, ex, kr, us;
                if (GetProcessTimes(h, &cr, &ex, &kr, &us) && FtU(nowFt) > FtU(cr)) {
                    ULONGLONG wall = FtU(nowFt) - FtU(cr), cpu = FtU(kr) + FtU(us);
                    m->wallMs = (int)(wall / 10000);
                    m->demandPct = DemandPct(cpu, wall, (ULONGLONG)expectMs * 10000ULL);
                }
            }
        }
        CloseHandle(h);
    }
    if (!ok) return;
    m->n = ok;
    unsigned avg = (unsigned)((sumPriv / (ULONGLONG)ok) >> 20);
    m->clientMb = avg < MIN_CLIENT_MB ? MIN_CLIENT_MB : (avg > MAX_CLIENT_MB ? MAX_CLIENT_MB : (int)avg);
}

// ---------- секундомер: замер времени и нагрузки загрузки одного окна ----------
// Окно поверх всех: «Запустить» открывает выбранный аккаунт и включает отсчёт, «Стоп» — когда появился первый экран, где нужно
// ваше действие (выбор сервера). Измеряется только загрузка: от запуска окна до «Стоп», без ваших действий в игре.
struct SwCtx {
    DarkCtx d;                 // первым: общие обработчики темы работают через CtxOf()
    int state;                 // 0 — ждём запуска, 1 — идёт отсчёт, 2 — остановлен
    DWORD t0, el;              // начало и прошедшее время, мс
    int acc;                   // какой аккаунт запускаем
    int result;                // результат, с
    Meas meas;                 // замер нагрузки на ЦП, сделанный при «Стоп»
};

static void SwShow(HWND d, const SwCtx* c) {
    wchar_t t[24];
    FmtTime(t, 24, (unsigned)c->el);
    SetDlgItemTextW(d, IDC_SW_TIME, t);
}

static INT_PTR CALLBACK SwProc(HWND d, UINT m, WPARAM w, LPARAM l) {
    SwCtx* c = reinterpret_cast<SwCtx*>(CtxOf(d));
    INT_PTR res = 0;
    if (m == WM_INITDIALOG) {
        c = reinterpret_cast<SwCtx*>(l);
        SetWindowLongPtrW(d, GWLP_USERDATA, (LONG_PTR)c);
        if (c->d.dark) { DarkInit(d, &c->d); SendMessageW(d, DM_SETDEFID, IDC_SW_GO, 0); }
        SetWindowPos(d, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        wchar_t t[700];
        t[0] = 0;
        Cat(t, 700, L"Аккаунт: ");
        Cat(t, 700, g_acc[c->acc].login);
        Cat(t, 700, L"\nВажно: закройте все окна игры и тяжёлые программы (браузер, видео, загрузки): их нагрузка попадёт в замер. "
                    L"Нажмите «Запустить»: откроется этот аккаунт и пойдёт отсчёт. "
                    L"Нажмите «Стоп» сразу, как появится выбор сервера (первое место, где нужно ваше действие). "
                    L"Пока идёт отсчёт, ничего не делайте в окне: замеряются время загрузки и нагрузка окна на процессор.");
        SetDlgItemTextW(d, IDC_SW_HINT, t);
        FitTextCtl(d, IDC_SW_HINT, 24);
        return TRUE;
    }
    if (c && DarkColors(d, m, w, &res)) return res;
    switch (m) {
    case WM_DRAWITEM:
        if (c && c->d.dark) { DrawDarkItem(reinterpret_cast<const DRAWITEMSTRUCT*>(l), &c->d); return TRUE; }
        return FALSE;
    case WM_TIMER:
        if (w == TIMER_SW && c && c->state == 1) { c->el = GetTickCount() - c->t0; SwShow(d, c); }
        return TRUE;
    case WM_DESTROY:
        KillTimer(d, TIMER_SW);
        if (c) DarkFree(&c->d);
        return FALSE;
    case WM_COMMAND:
        if (!c) break;
        switch (LOWORD(w)) {
        case IDC_SW_GO:
            if (c->state == 0) {
                if (!LaunchBat(c->acc)) {
                    ShowMsg(d, L"Не удалось запустить батник (см. pw_tool.log).", MB_ICONERROR);
                    return TRUE;
                }
                RearmHook();
                c->t0 = GetTickCount();
                c->el = 0;
                c->state = 1;
                SetTimer(d, TIMER_SW, 100, NULL);
                SetDlgItemTextW(d, IDC_SW_GO, L"Стоп: выбор сервера");
            } else if (c->state == 1) {
                c->el = GetTickCount() - c->t0;
                c->state = 2;
                KillTimer(d, TIMER_SW);
                MeasureClients(&c->meas, true, (unsigned)c->el);   // нагрузка на ЦП за время загрузки (память здесь не берём: она ещё мала)
                SwShow(d, c);
                wchar_t t[40];
                t[0] = 0;
                Cat(t, 40, L"Принять: ");
                AddNum(t, 40, (unsigned)SecFromMs((unsigned)c->el));
                Cat(t, 40, L" с");
                SetDlgItemTextW(d, IDOK, t);
                SetDlgItemTextW(d, IDC_SW_GO, L"Готово");
                EnableWindow(GetDlgItem(d, IDOK), TRUE);
                EnableWindow(GetDlgItem(d, IDC_SW_GO), FALSE);
                SendMessageW(d, DM_SETDEFID, IDOK, 0);
            }
            InvalidateRect(GetDlgItem(d, IDC_SW_GO), NULL, TRUE);
            InvalidateRect(GetDlgItem(d, IDOK), NULL, TRUE);
            return TRUE;
        case IDOK:
            if (c->state == 2) { c->result = SecFromMs((unsigned)c->el); EndDialog(d, 1); }
            return TRUE;
        case IDCANCEL:
            EndDialog(d, 0);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

// Возвращает время загрузки в секундах или 0, если замер не принят
static int RunStopwatch(HWND owner, int acc, Meas* out) {
    SwCtx c;
    c.d.dark = IsDarkNow();
    c.d.bg = NULL;
    c.d.edit = NULL;
    c.d.sel = 0;
    c.d.pos = 0;
    c.d.text = NULL;
    c.d.icon = 0;
    c.d.ask = 0;
    c.state = 0;
    c.t0 = 0;
    c.el = 0;
    c.acc = acc;
    c.result = 0;
    c.meas.n = 0; c.meas.clientMb = 0; c.meas.demandPct = -1; c.meas.wallMs = 0;
    const bool dk = c.d.dark;
    const DWORD BTN = WS_CHILD | WS_VISIBLE | WS_TABSTOP | (dk ? BS_OWNERDRAW : 0);
    alignas(4) WORD buf[460];
    WORD* p = buf;
    PutD(p, DS_MODALFRAME | DS_SETFONT | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU);
    PutD(p, WS_EX_TOPMOST);
    PutW(p, 5);
    PutW(p, 0); PutW(p, 0); PutW(p, 230); PutW(p, 100);
    PutW(p, 0); PutW(p, 0);
    PutS(p, L"Замер времени загрузки окна");
    PutW(p, 8); PutS(p, L"MS Shell Dlg");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 8, 8, 214, 40, IDC_SW_HINT, 0x0082, L"");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | SS_CENTER, 8, 52, 214, 12, IDC_SW_TIME, 0x0082, L"0:00.0");
    PutItem(p, buf, BTN | WS_GROUP | (dk ? 0 : BS_DEFPUSHBUTTON), 8, 74, 100, 15, IDC_SW_GO, 0x0080, L"Запустить и начать");
    PutItem(p, buf, BTN | WS_DISABLED, 112, 74, 66, 15, IDOK, 0x0080, L"Принять");
    PutItem(p, buf, BTN, 182, 74, 40, 15, IDCANCEL, 0x0080, L"Отмена");
    DialogBoxIndirectParamW(g_hInst, reinterpret_cast<LPCDLGTEMPLATEW>(buf), owner, SwProc, reinterpret_cast<LPARAM>(&c));
    *out = c.meas;
    return c.result;
}

// ---------- замер памяти окна игры (окна можно запустить прямо отсюда) ----------
struct MmCtx {
    DarkCtx d;                 // первым: общие обработчики темы работают через CtxOf()
    int n;                     // сколько окон запускать для замера
    int mb;                    // замеренная память окна, МБ (0 — ещё не замеряли)
    int result;                // принятая память окна, МБ (0 — не принято)
    int shownOpen, shownLeft;  // что показано в строке состояния (чтобы не перерисовывать зря)
};

static int ReadNum(HWND d, int id, int lo, int hi, int dflt);

static void MmStatus(HWND d, MmCtx* c, bool force) {
    int open = CountClients();
    int left = g_lqOn ? g_lqN - g_lqPos : 0;
    if (!force && open == c->shownOpen && left == c->shownLeft) return;
    c->shownOpen = open;
    c->shownLeft = left;
    wchar_t t[160];
    t[0] = 0;
    Cat(t, 160, L"Окон игры открыто: ");
    AddNum(t, 160, (unsigned)open);
    if (left > 0) { Cat(t, 160, L". Ещё запускается: "); AddNum(t, 160, (unsigned)left); }
    SetDlgItemTextW(d, IDC_MM_STAT, t);
}

static INT_PTR CALLBACK MmProc(HWND d, UINT m, WPARAM w, LPARAM l) {
    MmCtx* c = reinterpret_cast<MmCtx*>(CtxOf(d));
    INT_PTR res = 0;
    if (m == WM_INITDIALOG) {
        c = reinterpret_cast<MmCtx*>(l);
        SetWindowLongPtrW(d, GWLP_USERDATA, (LONG_PTR)c);
        if (c->d.dark) { DarkInit(d, &c->d); SendMessageW(d, DM_SETDEFID, IDC_MM_GO, 0); }
        SetWindowPos(d, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        SetDlgItemInt(d, IDC_MM_N, (UINT)c->n, FALSE);
        SendDlgItemMessageW(d, IDC_MM_N, EM_LIMITTEXT, 1, 0);
        SetDlgItemTextW(d, IDC_MM_HINT,
            L"Зачем: по памяти одного окна считается, сколько окон влезет в ОЗУ.\n"
            L"Как замерить:\n"
            L"1. Укажите число окон (хватит 3) и нажмите «Запустить окна»: откроются первые аккаунты списка с вашим "
            L"интервалом. Если окна игры уже открыты, запускать не нужно.\n"
            L"2. В каждом окне дойдите до игры (персонаж в мире) и подождите минуту: на экране входа памяти меньше.\n"
            L"3. Нажмите «Замерить», затем «Принять».\n"
            L"Другие программы закрывать не нужно: меряется только память самих окон.");
        FitTextCtl(d, IDC_MM_HINT, 40);
        MmStatus(d, c, true);
        SetTimer(d, TIMER_MM, 1000, NULL);
        return TRUE;
    }
    if (c && DarkColors(d, m, w, &res)) return res;
    switch (m) {
    case WM_DRAWITEM:
        if (c && c->d.dark) { DrawDarkItem(reinterpret_cast<const DRAWITEMSTRUCT*>(l), &c->d); return TRUE; }
        return FALSE;
    case WM_TIMER:
        if (w == TIMER_MM && c) MmStatus(d, c, false);
        return TRUE;
    case WM_DESTROY:
        KillTimer(d, TIMER_MM);
        if (c) DarkFree(&c->d);
        return FALSE;
    case WM_COMMAND:
        if (!c) break;
        switch (LOWORD(w)) {
        case IDC_MM_RUN: {
            if (g_accN <= 0) {
                ShowMsg(d, L"Список пуст: сначала найдите батники в папке игры.", MB_ICONWARNING);
                return TRUE;
            }
            c->n = ReadNum(d, IDC_MM_N, 1, 8, c->n);
            if (CountClients() > 0 &&
                !ShowMsgEx(d, L"Окна игры уже открыты. Запуск тех же аккаунтов может выбросить вас из уже открытых окон. Запустить ещё?",
                           MB_ICONQUESTION, true))
                return TRUE;
            int idx[8], k = 0;
            for (int i = 0; i < g_accN && k < c->n; ++i) idx[k++] = i;
            LaunchStart(idx, k, false);
            MmStatus(d, c, true);
            return TRUE;
        }
        case IDC_MM_GO: {
            Meas ms;
            MeasureClients(&ms, false, 0);
            if (ms.n == 0) {
                ShowMsg(d, L"Не найдено окон игры (elementclient.exe). Нажмите «Запустить окна» (или откройте их сами), "
                           L"дойдите до игры и повторите замер.", MB_ICONWARNING);
                return TRUE;
            }
            c->mb = ms.clientMb;
            wchar_t t[160];
            t[0] = 0;
            Cat(t, 160, L"Среднее по окнам (");
            AddNum(t, 160, (unsigned)ms.n);
            Cat(t, 160, L"): ");
            AddNum(t, 160, (unsigned)ms.clientMb);
            Cat(t, 160, ms.n < 2 ? L" МБ. Окно одно: надёжнее по 3." : L" МБ.");
            SetDlgItemTextW(d, IDC_MM_RES, t);
            t[0] = 0;
            Cat(t, 160, L"Принять: ");
            AddNum(t, 160, (unsigned)ms.clientMb);
            Cat(t, 160, L" МБ");
            SetDlgItemTextW(d, IDOK, t);
            EnableWindow(GetDlgItem(d, IDOK), TRUE);
            InvalidateRect(GetDlgItem(d, IDOK), NULL, TRUE);
            return TRUE;
        }
        case IDOK:
            if (c->mb > 0) { c->result = c->mb; EndDialog(d, 1); }
            return TRUE;
        case IDCANCEL:
            EndDialog(d, 0);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

// Возвращает принятую память окна, МБ, или 0, если замер не принят
static int RunMemMeasure(HWND owner) {
    MmCtx c;
    c.d.dark = IsDarkNow();
    c.d.bg = NULL;
    c.d.edit = NULL;
    c.d.sel = 0;
    c.d.pos = 0;
    c.d.text = NULL;
    c.d.icon = 0;
    c.d.ask = 0;
    c.n = 3;
    c.mb = 0;
    c.result = 0;
    c.shownOpen = c.shownLeft = -1;
    const bool dk = c.d.dark;
    const DWORD BTN = WS_CHILD | WS_VISIBLE | WS_TABSTOP | (dk ? BS_OWNERDRAW : 0);
    alignas(4) WORD buf[480];
    WORD* p = buf;
    PutD(p, DS_MODALFRAME | DS_SETFONT | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU);
    PutD(p, WS_EX_TOPMOST);
    PutW(p, 9);
    PutW(p, 0); PutW(p, 0); PutW(p, 250); PutW(p, 140);
    PutW(p, 0); PutW(p, 0);
    PutS(p, L"Замер памяти окна игры");
    PutW(p, 8); PutS(p, L"MS Shell Dlg");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 8, 8, 234, 60, IDC_MM_HINT, 0x0082, L"");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 8, 74, 104, 10, 0xFFFF, 0x0082, L"Сколько окон запустить:");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL | ES_NUMBER, 116, 72, 22, 13, IDC_MM_N, 0x0081, L"");
    PutItem(p, buf, BTN, 144, 71, 98, 15, IDC_MM_RUN, 0x0080, L"Запустить окна");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 8, 92, 234, 10, IDC_MM_STAT, 0x0082, L"");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 8, 104, 234, 10, IDC_MM_RES, 0x0082, L"");
    PutItem(p, buf, BTN | WS_GROUP | (dk ? 0 : BS_DEFPUSHBUTTON), 8, 120, 70, 15, IDC_MM_GO, 0x0080, L"Замерить");
    PutItem(p, buf, BTN | WS_DISABLED, 82, 120, 100, 15, IDOK, 0x0080, L"Принять");
    PutItem(p, buf, BTN, 186, 120, 56, 15, IDCANCEL, 0x0080, L"Закрыть");
    DialogBoxIndirectParamW(g_hInst, reinterpret_cast<LPCDLGTEMPLATEW>(buf), owner, MmProc, reinterpret_cast<LPARAM>(&c));
    return c.result;
}

// ---------- предложение добавить найденные батники ----------
static void OfferLaunchScan(HWND owner, bool changed) {
    if (!changed && g_asked) return;                        // спрашиваем при смене папки и один раз при первом указании
    ScanDir(g_dir);
    if (g_scanN == 0) return;
    wchar_t t[LA_LBL], num[12];
    t[0] = 0;
    Cat(t, LA_LBL, L"Найдено батников запуска: ");
    UtoW(num, (unsigned)g_scanN);
    Cat(t, LA_LBL, num);
    Cat(t, LA_LBL, L".\nДобавить их в раздел запуска автоматически?");
    bool yes = ShowMsgEx(owner, t, MB_ICONQUESTION, true);
    g_asked = true;
    if (yes) {
        LaunchStop(false);
        MergeScan(changed);                                 // при смене папки старые записи без файла убираются
    }
    SaveLaunch();
}

// ---------- окно «Запуск аккаунтов» ----------
// Четыре блока: «Аккаунты и пачки», «Темп запуска», «Ресурсы компьютера», «Автоматический расчёт». Серые подписи объясняют поля.
struct LaCtx {
    DarkCtx d;                 // первым: общие обработчики темы работают через CtxOf()
    bool sync;                 // поле меняется программой: не реагировать на ввод
    int cpus;                  // сведения о ПК для строки-итога (читаются один раз при открытии окна)
    unsigned totalMb;
    int disk;
};

// Заголовок блока: акцентный жирный текст и линия до края (в обеих темах)
static void DrawSection(const DRAWITEMSTRUCT* di, bool dark) {
    HDC dc = di->hDC;
    RECT rc = di->rcItem;
    HBRUSH b = CreateSolidBrush(dark ? CL_BG : GetSysColor(COLOR_BTNFACE));
    FillRect(dc, &rc, b);
    DeleteObject(b);
    wchar_t t[48];
    int n = GetWindowTextW(di->hwndItem, t, 48);
    if (n < 0) n = 0;
    HFONT f = reinterpret_cast<HFONT>(SendMessageW(di->hwndItem, WM_GETFONT, 0, 0));
    HFONT bold = NULL;
    LOGFONTW lf;
    if (f && GetObjectW(f, sizeof(lf), &lf)) {
        lf.lfWeight = FW_BOLD;
        bold = CreateFontIndirectW(&lf);
    }
    HGDIOBJ of = SelectObject(dc, bold ? (HGDIOBJ)bold : (HGDIOBJ)f);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, dark ? RGB(110, 178, 240) : RGB(0, 84, 160));
    SIZE sz;
    sz.cx = 0;
    sz.cy = 0;
    GetTextExtentPoint32W(dc, t, n, &sz);
    DrawTextW(dc, t, n, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    HPEN pen = CreatePen(PS_SOLID, 1, dark ? CL_EDGE : RGB(190, 190, 190));
    HGDIOBJ op = SelectObject(dc, pen);
    int y = (rc.top + rc.bottom) / 2 + 1;
    MoveToEx(dc, rc.left + (int)sz.cx + 6, y, NULL);
    LineTo(dc, rc.right, y);
    SelectObject(dc, op);
    DeleteObject(pen);
    SelectObject(dc, of);
    if (bold) DeleteObject(bold);
}

static bool IsHintId(int id) { return (id >= IDC_LA_H1 && id <= IDC_LA_H5) || id == IDC_LA_H6; }

static void LaRelabel(HWND d) {                             // перезаполняет список, выделение сохраняется
    HWND lb = GetDlgItem(d, IDC_LA_LIST);
    int sel = (int)SendMessageW(lb, LB_GETCURSEL, 0, 0);
    SendMessageW(lb, LB_RESETCONTENT, 0, 0);
    for (int i = 0; i < g_accN; ++i) {
        wchar_t t[LA_LBL], num[12];
        t[0] = 0;
        int b = BatchOfIdx(i);
        if (b < 0) {
            Cat(t, LA_LBL, L"[отдельно] ");
        } else {
            UtoW(num, (unsigned)(b + 1));
            Cat(t, LA_LBL, L"[");
            Cat(t, LA_LBL, num);
            Cat(t, LA_LBL, g_acc[i].single == 2 ? L"+отд] " : L"] ");
        }
        Cat(t, LA_LBL, g_acc[i].login);
        Cat(t, LA_LBL, L"  (");
        Cat(t, LA_LBL, g_acc[i].file);
        Cat(t, LA_LBL, L")");
        SendMessageW(lb, LB_ADDSTRING, 0, (LPARAM)t);
    }
    if (sel >= g_accN) sel = g_accN - 1;
    if (sel >= 0) SendMessageW(lb, LB_SETCURSEL, (WPARAM)sel, 0);
}

static void LaSync(HWND d, LaCtx* c) {                      // кнопки и поля под выбранную запись
    int sel = (int)SendDlgItemMessageW(d, IDC_LA_LIST, LB_GETCURSEL, 0, 0);
    bool has = sel >= 0 && sel < g_accN;
    int b = has ? BatchOfIdx(sel) : -1;
    c->sync = true;
    SetDlgItemTextW(d, IDC_LA_NAME, (b >= 0) ? g_bname[b] : L"");
    c->sync = false;
    EnableWindow(GetDlgItem(d, IDC_LA_NAME), b >= 0);
    EnableWindow(GetDlgItem(d, IDC_LA_HIDE), b >= 0);
    EnableWindow(GetDlgItem(d, IDC_LA_SINGLE), has);
    EnableWindow(GetDlgItem(d, IDC_LA_UP), has);
    EnableWindow(GetDlgItem(d, IDC_LA_DOWN), has);
    EnableWindow(GetDlgItem(d, IDC_LA_DEL), has);
    SetDlgItemTextW(d, IDC_LA_SINGLE, !has ? L"Отдельно: нет" : g_acc[sel].single == 1 ? L"Отдельно: да, вне пачек"
                                : g_acc[sel].single == 2 ? L"Отдельно: да, и в пачке" : L"Отдельно: нет");
    SetDlgItemTextW(d, IDC_LA_HIDE, (b >= 0 && g_bhide[b]) ? L"Пачка в трее: скрыта" : L"Пачка в трее: показана");
    for (int id = IDC_LA_UP; id <= IDC_LA_HIDE; ++id) InvalidateRect(GetDlgItem(d, id), NULL, TRUE);   // самодельные кнопки перерисовать
}

static int ReadNum(HWND d, int id, int lo, int hi, int dflt) {   // число из поля; если пусто или вне границ — dflt
    BOOL ok = FALSE;
    UINT v = GetDlgItemInt(d, id, &ok, FALSE);
    return (ok && v >= (UINT)lo && v <= (UINT)hi) ? (int)v : dflt;
}

static void LaSetNum(HWND d, LaCtx* c, int id, int v) {          // записать число в поле, не вызывая реакцию на ввод
    c->sync = true;
    SetDlgItemInt(d, id, (UINT)v, FALSE);
    c->sync = false;
}

// Строка под «Ресурсами»: два разных предела по текущим значениям полей (по характеристикам ПК)
static void LaInfo(HWND d, LaCtx* c) {
    int cap = CpuCap(c->cpus * 100, g_demand, c->disk);
    unsigned rs = (unsigned)(g_reserveMb < 0 ? 0 : g_reserveMb);
    int fit = FitCount(c->totalMb > rs ? c->totalMb - rs : 0, g_clientMb);
    wchar_t t[200];
    t[0] = 0;
    Cat(t, 200, L"Без замедления грузятся окон: ");
    AddNum(t, 200, (unsigned)cap);
    Cat(t, 200, L" (ядер ");
    AddNum(t, 200, (unsigned)c->cpus);
    Cat(t, 200, L", диск ");
    Cat(t, 200, c->disk == 1 ? L"SSD" : c->disk == 2 ? L"HDD" : L"не определён");
    Cat(t, 200, L"). В ОЗУ влезает окон: ");
    AddNum(t, 200, (unsigned)fit);
    Cat(t, 200, L".");
    SetDlgItemTextW(d, IDC_LA_INFO, t);
}

// Поля «Интервал», «Время загрузки», «Память», «Резерв», «Нагрузка» -> настройки (при вводе: неполное число игнорируется)
static void LaReadRes(HWND d, LaCtx* c) {
    g_delay = ReadNum(d, IDC_LA_DELAY, 1, MAX_DELAY_S, g_delay);
    g_loadT = ReadNum(d, IDC_LA_LOAD, 1, MAX_LOAD_S, g_loadT);
    g_clientMb = ReadNum(d, IDC_LA_MEMMB, MIN_CLIENT_MB, MAX_CLIENT_MB, g_clientMb);
    g_reserveMb = ReadNum(d, IDC_LA_RESMB, 0, MAX_RESERVE_MB, g_reserveMb);
    g_demand = ReadNum(d, IDC_LA_DEMAND, MIN_DEMAND_PCT, MAX_DEMAND_PCT, g_demand);
    LaInfo(d, c);
}

static void LaSelect(HWND d, int i) {
    if (i >= g_accN) i = g_accN - 1;
    if (i >= 0) SendDlgItemMessageW(d, IDC_LA_LIST, LB_SETCURSEL, (WPARAM)i, 0);
}

static INT_PTR CALLBACK LaProc(HWND d, UINT m, WPARAM w, LPARAM l) {
    LaCtx* c = reinterpret_cast<LaCtx*>(CtxOf(d));
    INT_PTR res = 0;
    if (m == WM_INITDIALOG) {
        c = reinterpret_cast<LaCtx*>(l);
        SetWindowLongPtrW(d, GWLP_USERDATA, (LONG_PTR)c);
        if (c->d.dark) {
            DarkInit(d, &c->d);
            SendMessageW(d, DM_SETDEFID, IDOK, 0);
            HMODULE ux = GetModuleHandleW(L"uxtheme.dll");
            SetWindowThemeFn swt = ux ? reinterpret_cast<SetWindowThemeFn>((void*)GetProcAddress(ux, "SetWindowTheme")) : NULL;
            if (swt) swt(GetDlgItem(d, IDC_LA_LIST), L"DarkMode_Explorer", NULL);
        }
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        c->cpus = si.dwNumberOfProcessors < 1 ? 1 : (int)si.dwNumberOfProcessors;
        c->totalMb = 4096;
        MEMORYSTATUSEX ms;
        ms.dwLength = sizeof(ms);
        if (GlobalMemoryStatusEx(&ms)) c->totalMb = (unsigned)(ms.ullTotalPhys >> 20);
        c->disk = DiskKind(g_dir);
        c->sync = true;
        SetDlgItemInt(d, IDC_LA_N, (UINT)g_perBatch, FALSE);
        SetDlgItemInt(d, IDC_LA_DELAY, (UINT)g_delay, FALSE);
        SetDlgItemInt(d, IDC_LA_LOAD, (UINT)g_loadT, FALSE);
        SetDlgItemInt(d, IDC_LA_MEMMB, (UINT)g_clientMb, FALSE);
        SetDlgItemInt(d, IDC_LA_RESMB, (UINT)g_reserveMb, FALSE);
        SetDlgItemInt(d, IDC_LA_DEMAND, (UINT)g_demand, FALSE);
        c->sync = false;
        SendDlgItemMessageW(d, IDC_LA_NAME, EM_LIMITTEXT, LA_NAME_LEN - 1, 0);
        SendDlgItemMessageW(d, IDC_LA_N, EM_LIMITTEXT, 2, 0);
        SendDlgItemMessageW(d, IDC_LA_DELAY, EM_LIMITTEXT, 3, 0);
        SendDlgItemMessageW(d, IDC_LA_LOAD, EM_LIMITTEXT, 3, 0);
        SendDlgItemMessageW(d, IDC_LA_MEMMB, EM_LIMITTEXT, 4, 0);
        SendDlgItemMessageW(d, IDC_LA_RESMB, EM_LIMITTEXT, 5, 0);
        SendDlgItemMessageW(d, IDC_LA_DEMAND, EM_LIMITTEXT, 3, 0);
        LaRelabel(d);
        LaSelect(d, 0);
        LaSync(d, c);
        LaInfo(d, c);
        return TRUE;
    }
    if (m == WM_CTLCOLORSTATIC && c && IsHintId(GetDlgCtrlID(reinterpret_cast<HWND>(l)))) {   // серые пояснения
        HDC dc = reinterpret_cast<HDC>(w);
        if (c->d.dark) {
            SetTextColor(dc, RGB(150, 150, 150));
            SetBkColor(dc, CL_BG);
            return (INT_PTR)c->d.bg;
        }
        SetTextColor(dc, GetSysColor(COLOR_GRAYTEXT));
        SetBkMode(dc, TRANSPARENT);
        return (INT_PTR)GetSysColorBrush(COLOR_BTNFACE);
    }
    if (c && DarkColors(d, m, w, &res)) return res;
    switch (m) {
    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT* di = reinterpret_cast<const DRAWITEMSTRUCT*>(l);
        if (c && di->CtlID >= IDC_LA_SEC1 && di->CtlID <= IDC_LA_SEC4) { DrawSection(di, c->d.dark); return TRUE; }
        if (c && c->d.dark) { DrawDarkItem(di, &c->d); return TRUE; }
        return FALSE;
    }
    case WM_DESTROY:
        if (c) DarkFree(&c->d);
        return FALSE;
    case WM_COMMAND: {
        if (!c) break;
        int sel = (int)SendDlgItemMessageW(d, IDC_LA_LIST, LB_GETCURSEL, 0, 0);
        switch (LOWORD(w)) {
        case IDC_LA_LIST:
            if (HIWORD(w) == LBN_SELCHANGE) LaSync(d, c);
            return TRUE;
        case IDC_LA_UP:
        case IDC_LA_DOWN: {
            int dir = (LOWORD(w) == IDC_LA_UP) ? -1 : 1;
            if (AccMove(sel, dir)) { LaRelabel(d); LaSelect(d, sel + dir); LaSync(d, c); }
            return TRUE;
        }
        case IDC_LA_DEL:
            if (sel >= 0 && sel < g_accN) { AccDel(sel); LaRelabel(d); LaSelect(d, sel); LaSync(d, c); }
            return TRUE;
        case IDC_LA_SINGLE:
            if (sel >= 0 && sel < g_accN) { g_acc[sel].single = (unsigned char)((g_acc[sel].single + 1) % 3); LaRelabel(d); LaSync(d, c); }
            return TRUE;
        case IDC_LA_HIDE: {
            int b = BatchOfIdx(sel);
            if (b >= 0) { g_bhide[b] = g_bhide[b] ? 0 : 1; LaSync(d, c); }
            return TRUE;
        }
        case IDC_LA_NAME:
            if (HIWORD(w) == EN_CHANGE && !c->sync) {
                int b = BatchOfIdx(sel);
                if (b >= 0) GetDlgItemTextW(d, IDC_LA_NAME, g_bname[b], LA_NAME_LEN);
            }
            return TRUE;
        case IDC_LA_N:
            if (HIWORD(w) == EN_CHANGE && !c->sync) {       // пачки пересчитываются сразу, пока набираем число
                BOOL ok = FALSE;
                UINT v = GetDlgItemInt(d, IDC_LA_N, &ok, FALSE);
                if (ok && v >= 1 && v <= MAX_BATCH_N) { g_perBatch = (int)v; LaRelabel(d); LaSync(d, c); }
            }
            return TRUE;
        case IDC_LA_DELAY:
        case IDC_LA_LOAD:
        case IDC_LA_MEMMB:
        case IDC_LA_RESMB:
        case IDC_LA_DEMAND:
            if (HIWORD(w) == EN_CHANGE && !c->sync) LaReadRes(d, c);
            return TRUE;
        case IDC_LA_SCAN:
            if (!IsDir(g_dir)) {
                ShowMsg(d, L"Папка игры не найдена. Укажите её в настройках.", MB_ICONERROR);
            } else {
                ScanDir(g_dir);
                if (g_scanN == 0) {
                    ShowMsg(d, L"В папке игры нет подходящих батников (нужна строка start ElementClient.exe "
                               L"startbypatcher ... user: ... pwd: ...).", MB_ICONWARNING);
                } else {
                    int found = g_scanN, added = MergeScan(false);
                    LaRelabel(d);
                    LaSelect(d, sel < 0 ? 0 : sel);
                    LaSync(d, c);
                    wchar_t t[LA_LBL];
                    t[0] = 0;
                    Cat(t, LA_LBL, L"Найдено: ");
                    AddNum(t, LA_LBL, (unsigned)found);
                    Cat(t, LA_LBL, L", добавлено новых: ");
                    AddNum(t, LA_LBL, (unsigned)added);
                    Cat(t, LA_LBL, L".");
                    ShowMsg(d, t, MB_ICONINFORMATION);
                }
            }
            return TRUE;
        case IDC_LA_MEAS: {
            if (g_accN <= 0) {
                ShowMsg(d, L"Список пуст: сначала найдите батники в папке игры.", MB_ICONWARNING);
                return TRUE;
            }
            Meas ms;
            int sec = RunStopwatch(d, sel >= 0 ? sel : 0, &ms);
            if (sec > 0) {
                g_loadT = sec;
                LaSetNum(d, c, IDC_LA_LOAD, sec);
                wchar_t info[560];
                info[0] = 0;
                Cat(info, 560, L"Время загрузки: ");
                AddNum(info, 560, (unsigned)sec);
                Cat(info, 560, L" с (от запуска до «Стоп»).\n");
                if (ms.demandPct >= 0) {
                    g_demand = ms.demandPct;
                    LaSetNum(d, c, IDC_LA_DEMAND, ms.demandPct);
                    Cat(info, 560, L"Нагрузка окна при загрузке: ");
                    AddNum(info, 560, (unsigned)ms.demandPct);
                    Cat(info, 560, L"% одного ядра (процессорное время клиента за ");
                    AddNum(info, 560, (unsigned)((ms.wallMs + 500) / 1000));
                    Cat(info, 560, L" с загрузки). Подставлено в поле.");
                } else if (ms.n == 1) {
                    Cat(info, 560, L"Нагрузка не замерена: время жизни окна не совпало с секундомером (возможно, окно игры уже было открыто до замера). "
                                   L"Закройте все окна игры и повторите.");
                } else if (ms.n == 0) {
                    Cat(info, 560, L"Нагрузка не замерена: при «Стоп» не найдено окон игры (elementclient.exe).");
                } else {
                    Cat(info, 560, L"Нагрузка не замерена: нужно ровно одно открытое окно игры, а их было несколько.");
                }
                Cat(info, 560, L"\nПамять окна замеряйте кнопкой «Замерить память окон...» (шаг 2).");
                LaReadRes(d, c);
                ShowMsg(d, info, MB_ICONINFORMATION);
            }
            return TRUE;
        }
        case IDC_LA_MEASMEM: {
            int mb = RunMemMeasure(d);
            LaunchStop(false);                              // недозапущенные окна не продолжаем: список может измениться
            if (mb > 0) { g_clientMb = mb; LaSetNum(d, c, IDC_LA_MEMMB, mb); LaInfo(d, c); }
            return TRUE;
        }
        case IDC_LA_CALC:
        case IDC_LA_CALC2: {
            wchar_t info[800];
            Plan pl;
            LaReadRes(d, c);                                // берём значения прямо из полей
            CalcPlan(LOWORD(w) == IDC_LA_CALC2, g_loadT, g_clientMb, g_reserveMb, g_demand, &pl, info, 800);
            g_perBatch = pl.n;
            g_delay = pl.delay;
            LaSetNum(d, c, IDC_LA_N, pl.n);
            LaSetNum(d, c, IDC_LA_DELAY, pl.delay);
            LaRelabel(d);
            LaSync(d, c);
            ShowMsg(d, info, MB_ICONINFORMATION);
            return TRUE;
        }
        case IDOK: {
            BOOL ok = FALSE;
            UINT v = GetDlgItemInt(d, IDC_LA_N, &ok, FALSE);
            if (ok && v >= 1) g_perBatch = (v > MAX_BATCH_N) ? MAX_BATCH_N : (int)v;
            v = GetDlgItemInt(d, IDC_LA_DELAY, &ok, FALSE);
            if (ok && v >= 1) g_delay = (v > MAX_DELAY_S) ? MAX_DELAY_S : (int)v;
            v = GetDlgItemInt(d, IDC_LA_LOAD, &ok, FALSE);
            if (ok && v >= 1) g_loadT = (v > MAX_LOAD_S) ? MAX_LOAD_S : (int)v;
            g_clientMb = ReadNum(d, IDC_LA_MEMMB, MIN_CLIENT_MB, MAX_CLIENT_MB, g_clientMb);
            g_reserveMb = ReadNum(d, IDC_LA_RESMB, 0, MAX_RESERVE_MB, g_reserveMb);
            v = GetDlgItemInt(d, IDC_LA_DEMAND, &ok, FALSE);
            if (ok && v >= 1) g_demand = (v < (UINT)MIN_DEMAND_PCT) ? MIN_DEMAND_PCT : (v > (UINT)MAX_DEMAND_PCT ? MAX_DEMAND_PCT : (int)v);
            SaveLaunch();
            EndDialog(d, 1);
            return TRUE;
        }
        case IDCANCEL:
            LoadLaunch();                                   // правки отменяются: список возвращается из ini
            EndDialog(d, 0);
            return TRUE;
        }
        break;
    }
    }
    return FALSE;
}

static void OpenLaunch(HWND owner) {
    LaunchStop(false);                                      // список будет меняться: текущий запуск прерываем
    LaCtx c;
    c.d.dark = IsDarkNow();
    c.d.bg = NULL;
    c.d.edit = NULL;
    c.d.sel = 0;
    c.d.pos = 0;
    c.d.text = NULL;
    c.d.icon = 0;
    c.d.ask = 0;
    c.sync = false;
    c.cpus = 1;
    c.totalMb = 4096;
    c.disk = 0;
    const bool dk = c.d.dark;
    const DWORD BTN = WS_CHILD | WS_VISIBLE | WS_TABSTOP | (dk ? BS_OWNERDRAW : 0);
    const DWORD EDT = WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL;
    const DWORD LBL = WS_CHILD | WS_VISIBLE | SS_NOPREFIX;
    const DWORD SEC = WS_CHILD | WS_VISIBLE | SS_OWNERDRAW;
    alignas(4) WORD buf[2800];
    WORD* p = buf;
    PutD(p, DS_MODALFRAME | DS_SETFONT | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU);
    PutD(p, 0);
    PutW(p, 38);
    PutW(p, 0); PutW(p, 0); PutW(p, 380); PutW(p, 332);
    PutW(p, 0); PutW(p, 0);
    PutS(p, L"Запуск аккаунтов");
    PutW(p, 8); PutS(p, L"MS Shell Dlg");
    // ----- левая колонка: аккаунты, пачки, интервал -----
    PutItem(p, buf, SEC, 8, 6, 178, 10, IDC_LA_SEC1, 0x0082, L"Аккаунты, пачки и интервал");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
            8, 18, 178, 64, IDC_LA_LIST, 0x0083, L"");
    PutItem(p, buf, BTN, 8,   86, 56, 14, IDC_LA_UP,   0x0080, L"Вверх");
    PutItem(p, buf, BTN, 66,  86, 56, 14, IDC_LA_DOWN, 0x0080, L"Вниз");
    PutItem(p, buf, BTN, 124, 86, 62, 14, IDC_LA_DEL,  0x0080, L"Убрать");
    PutItem(p, buf, BTN, 8, 102, 178, 14, IDC_LA_SCAN,   0x0080, L"Найти батники в папке игры");
    PutItem(p, buf, BTN, 8, 118, 178, 14, IDC_LA_SINGLE, 0x0080, L"");
    PutItem(p, buf, BTN, 8, 134, 178, 14, IDC_LA_HIDE,   0x0080, L"");
    PutItem(p, buf, LBL, 8, 153, 66, 10, 0xFFFF, 0x0082, L"Название пачки:");
    PutItem(p, buf, EDT, 76, 150, 110, 13, IDC_LA_NAME, 0x0081, L"");
    PutItem(p, buf, LBL, 8, 169, 82, 10, 0xFFFF, 0x0082, L"Аккаунтов в пачке:");
    PutItem(p, buf, EDT | ES_NUMBER, 92, 166, 26, 13, IDC_LA_N, 0x0081, L"");
    PutItem(p, buf, LBL, 8, 185, 122, 10, 0xFFFF, 0x0082, L"Интервал между запусками, с:");
    PutItem(p, buf, EDT | ES_NUMBER, 134, 182, 30, 13, IDC_LA_DELAY, 0x0081, L"");
    PutItem(p, buf, LBL, 8, 198, 178, 34, IDC_LA_H1, 0x0082,
            L"Пачка — окна, что запускаются одним пунктом меню. Интервал — пауза между стартами; расчёт ставит его: "
            L"время загрузки ÷ окон, грузящихся сразу.");
    // ----- правая колонка: шаг 1 и шаг 2 -----
    PutItem(p, buf, SEC, 196, 6, 176, 10, IDC_LA_SEC2, 0x0082, L"1. Время загрузки и нагрузка окна");
    PutItem(p, buf, LBL, 196, 20, 126, 10, 0xFFFF, 0x0082, L"Время загрузки окна, с:");
    PutItem(p, buf, EDT | ES_NUMBER, 326, 18, 30, 13, IDC_LA_LOAD, 0x0081, L"");
    PutItem(p, buf, LBL, 196, 35, 126, 10, 0xFFFF, 0x0082, L"Нагрузка окна при загрузке, %:");
    PutItem(p, buf, EDT | ES_NUMBER, 326, 33, 30, 13, IDC_LA_DEMAND, 0x0081, L"");
    PutItem(p, buf, BTN, 196, 49, 176, 14, IDC_LA_MEAS, 0x0080, L"Замерить секундомером...");
    PutItem(p, buf, LBL, 196, 65, 176, 34, IDC_LA_H3, 0x0082,
            L"Закройте окна игры и тяжёлые программы. Секундомер сам запустит аккаунт; «Стоп» — на выборе сервера. "
            L"Заполнит оба поля.");
    PutItem(p, buf, SEC, 196, 104, 176, 10, IDC_LA_SEC3, 0x0082, L"2. Память окна и резерв ОЗУ");
    PutItem(p, buf, LBL, 196, 118, 126, 10, 0xFFFF, 0x0082, L"Память одного окна, МБ:");
    PutItem(p, buf, EDT | ES_NUMBER, 326, 116, 34, 13, IDC_LA_MEMMB, 0x0081, L"");
    PutItem(p, buf, LBL, 196, 134, 126, 10, 0xFFFF, 0x0082, L"Резерв ОЗУ под систему, МБ:");
    PutItem(p, buf, EDT | ES_NUMBER, 326, 132, 34, 13, IDC_LA_RESMB, 0x0081, L"");
    PutItem(p, buf, BTN, 196, 148, 176, 14, IDC_LA_MEASMEM, 0x0080, L"Замерить память окон...");
    PutItem(p, buf, LBL, 196, 164, 176, 34, IDC_LA_H4, 0x0082,
            L"Резерв — память Windows и программ. По умолчанию: Win 10 — 2,8 ГБ, Win 11 — 4,4 ГБ. "
            L"Замер сам запустит окна.");
    PutItem(p, buf, LBL, 196, 200, 176, 24, IDC_LA_INFO, 0x0082, L"");
    // ----- внизу на всю ширину: шаг 3 -----
    PutItem(p, buf, SEC, 8, 235, 364, 10, IDC_LA_SEC4, 0x0082, L"3. Автоматический расчёт: «Аккаунтов в пачке» и «Интервал»");
    PutItem(p, buf, BTN, 8, 248, 84, 15, IDC_LA_CALC, 0x0080, L"По ПК");
    PutItem(p, buf, LBL, 98, 247, 274, 26, IDC_LA_H5, 0x0082,
            L"По железу: ядра, вся ОЗУ, диск. На одном ПК всегда одинаково и не зависит от запущенных программ. "
            L"Использует поля справа (шаги 1–2) и резерв ОЗУ.");
    PutItem(p, buf, BTN, 8, 276, 84, 15, IDC_LA_CALC2, 0x0080, L"По нагрузке");
    PutItem(p, buf, LBL, 98, 275, 274, 26, IDC_LA_H6, 0x0082,
            L"Берёт загрузку ЦП и свободную ОЗУ в момент нажатия и считает их постоянными на время игры. "
            L"Нажимайте, когда запущено всё, что будет работать. Резерв не нужен.");
    PutItem(p, buf, LBL, 8, 304, 236, 24, IDC_LA_ORDER, 0x0082,
            L"Порядок: шаги 1 и 2 — один раз на спокойном ПК (или впишите числа сами), потом шаг 3. "
            L"Без нагрузки обе кнопки дают близкие числа.");
    PutItem(p, buf, BTN | WS_GROUP | (dk ? 0 : BS_DEFPUSHBUTTON), 252, 307, 58, 15, IDOK, 0x0080, L"Сохранить");
    PutItem(p, buf, BTN, 314, 307, 58, 15, IDCANCEL, 0x0080, L"Отмена");
    DialogBoxIndirectParamW(g_hInst, reinterpret_cast<LPCDLGTEMPLATEW>(buf), owner, LaProc,
                            reinterpret_cast<LPARAM>(&c));
}

// ---------- своё окно выбора папки ----------
// Строка пути (можно вставить), быстрые кнопки «Компьютер», «Рабочий стол», «Диск C:\» и список папок.
struct FpCtx {
    DarkCtx d;                 // первым: общие обработчики темы работают через CtxOf()
    wchar_t cur[MAX_PATH];     // текущая папка
    bool pc;                   // показан список дисков («Компьютер»)
    bool sync;                 // строка пути меняется программой: не реагировать на ввод
    wchar_t* out;              // сюда кладётся выбранный путь
};

// Родитель папки; false — это корень диска (выше только «Компьютер»)
static bool ParentOf(const wchar_t* p, wchar_t* out) {
    CopyStr(out, p, MAX_PATH);
    int n = lstrlenW(out);
    while (n > 0 && out[n - 1] == L'\\') out[--n] = 0;
    int i = n;
    while (i > 0 && out[i - 1] != L'\\') --i;
    if (i == 0) return false;
    out[i - 1] = 0;
    if (i - 1 == 2 && out[1] == L':') { out[2] = L'\\'; out[3] = 0; }       // «C:» -> «C:\»
    return true;
}

static void SysDrive(wchar_t* root) {                                        // «C:\» — системный диск
    wchar_t e[8];
    DWORD n = GetEnvironmentVariableW(L"SystemDrive", e, 8);
    if (!n || n >= 8 || e[1] != L':') { e[0] = L'C'; e[1] = L':'; }
    root[0] = e[0];
    root[1] = L':';
    root[2] = L'\\';
    root[3] = 0;
}

typedef HRESULT (WINAPI *SHGetFolderPathWFn)(HWND, int, HANDLE, DWORD, LPWSTR);
static bool DesktopPath(wchar_t* out) {
    bool ok = false;
    HMODULE sh = LoadLibraryW(L"shell32.dll");
    if (sh) {
        SHGetFolderPathWFn f = reinterpret_cast<SHGetFolderPathWFn>(Proc(sh, "SHGetFolderPathW"));
        ok = f && SUCCEEDED(f(NULL, 0x10 /* CSIDL_DESKTOPDIRECTORY */, NULL, 0, out));
        FreeLibrary(sh);
    }
    return ok;
}

static void FpSetEdit(HWND d, FpCtx* c, const wchar_t* t) {
    c->sync = true;
    SetDlgItemTextW(d, IDC_FP_EDIT, t);
    c->sync = false;
}

static void FpFill(HWND d, FpCtx* c) {
    SendDlgItemMessageW(d, IDC_FP_LIST, LB_RESETCONTENT, 0, 0);
    if (c->pc) {
        DWORD mask = GetLogicalDrives();
        for (int i = 0; i < 26; ++i) {
            if (!(mask & (1u << i))) continue;
            wchar_t root[4] = { (wchar_t)(L'A' + i), L':', L'\\', 0 };
            UINT t = GetDriveTypeW(root);
            if (t == DRIVE_FIXED || t == DRIVE_REMOVABLE || t == DRIVE_REMOTE)
                SendDlgItemMessageW(d, IDC_FP_LIST, LB_ADDSTRING, 0, (LPARAM)root);
        }
        return;
    }
    SendDlgItemMessageW(d, IDC_FP_LIST, LB_ADDSTRING, 0, (LPARAM)L"..");
    wchar_t pat[MAX_PATH];
    if (!MakePath(pat, c->cur, L"*")) return;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    int n = 0;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        if (fd.cFileName[0] == L'.' && (fd.cFileName[1] == 0 || (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0))) continue;
        const DWORD hs = FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM;
        if ((fd.dwFileAttributes & hs) == hs) continue;                      // служебные папки («$Recycle.Bin» и т.п.)
        SendDlgItemMessageW(d, IDC_FP_LIST, LB_ADDSTRING, 0, (LPARAM)fd.cFileName);
    } while (++n < 4000 && FindNextFileW(h, &fd));
    FindClose(h);
}

static void FpGo(HWND d, FpCtx* c, const wchar_t* path, bool setEdit) {
    CopyStr(c->cur, path, MAX_PATH);
    c->pc = false;
    if (setEdit) FpSetEdit(d, c, c->cur);
    FpFill(d, c);
}

static void FpComputer(HWND d, FpCtx* c) {
    c->pc = true;
    c->cur[0] = 0;
    FpSetEdit(d, c, L"");
    FpFill(d, c);
}

// Текст выделенной строки списка; false — ничего не выделено
static bool FpSelected(HWND d, wchar_t* t) {
    int i = (int)SendDlgItemMessageW(d, IDC_FP_LIST, LB_GETCURSEL, 0, 0);
    if (i < 0) return false;
    int len = (int)SendDlgItemMessageW(d, IDC_FP_LIST, LB_GETTEXTLEN, (WPARAM)i, 0);
    if (len < 0 || len >= MAX_PATH) return false;
    SendDlgItemMessageW(d, IDC_FP_LIST, LB_GETTEXT, (WPARAM)i, (LPARAM)t);
    return true;
}

static void FpEnter(HWND d, FpCtx* c) {                                       // двойной щелчок по строке списка
    wchar_t t[MAX_PATH], np[MAX_PATH];
    if (!FpSelected(d, t)) return;
    if (c->pc) { FpGo(d, c, t, true); return; }                               // диск
    if (t[0] == L'.' && t[1] == L'.' && t[2] == 0) {                          // вверх
        if (ParentOf(c->cur, np)) FpGo(d, c, np, true);
        else FpComputer(d, c);
        return;
    }
    if (MakePath(np, c->cur, t)) FpGo(d, c, np, true);
}

static void FpSelChange(HWND d, FpCtx* c) {                                   // выбранная папка сразу подставляется в строку пути
    wchar_t t[MAX_PATH], np[MAX_PATH];
    if (!FpSelected(d, t)) return;
    if (c->pc) { FpSetEdit(d, c, t); return; }
    if (t[0] == L'.' && t[1] == L'.' && t[2] == 0) return;
    if (MakePath(np, c->cur, t)) FpSetEdit(d, c, np);
}

static INT_PTR CALLBACK FpProc(HWND d, UINT m, WPARAM w, LPARAM l) {
    FpCtx* c = reinterpret_cast<FpCtx*>(CtxOf(d));
    INT_PTR res = 0;
    if (m == WM_INITDIALOG) {
        c = reinterpret_cast<FpCtx*>(l);
        SetWindowLongPtrW(d, GWLP_USERDATA, (LONG_PTR)c);
        if (c->d.dark) {
            DarkInit(d, &c->d);
            SendMessageW(d, DM_SETDEFID, IDOK, 0);
            HMODULE ux = GetModuleHandleW(L"uxtheme.dll");                    // тёмные полосы прокрутки списка (если система умеет)
            SetWindowThemeFn swt = ux ? reinterpret_cast<SetWindowThemeFn>((void*)GetProcAddress(ux, "SetWindowTheme")) : NULL;
            if (swt) swt(GetDlgItem(d, IDC_FP_LIST), L"DarkMode_Explorer", NULL);
        }
        wchar_t root[4], lab[16] = L"Диск ";
        SysDrive(root);
        lab[5] = root[0]; lab[6] = L':'; lab[7] = L'\\'; lab[8] = 0;
        SetDlgItemTextW(d, IDC_FP_SYS, lab);
        FpSetEdit(d, c, c->pc ? L"" : c->cur);
        FpFill(d, c);
        return TRUE;
    }
    if (c && DarkColors(d, m, w, &res)) return res;
    switch (m) {
    case WM_DRAWITEM:
        if (c && c->d.dark) { DrawDarkItem(reinterpret_cast<const DRAWITEMSTRUCT*>(l), &c->d); return TRUE; }
        return FALSE;
    case WM_DESTROY:
        KillTimer(d, TIMER_FP);
        if (c) DarkFree(&c->d);
        return FALSE;
    case WM_TIMER:
        if (w == TIMER_FP && c) {                                            // вставили или набрали путь: переходим туда
            KillTimer(d, TIMER_FP);
            wchar_t buf[MAX_PATH];
            GetDlgItemTextW(d, IDC_FP_EDIT, buf, MAX_PATH);
            CleanPath(buf);
            if (buf[0] && IsDir(buf)) FpGo(d, c, buf, false);
        }
        return TRUE;
    case WM_COMMAND:
        if (!c) break;
        switch (LOWORD(w)) {
        case IDC_FP_EDIT:
            if (HIWORD(w) == EN_CHANGE && !c->sync) SetTimer(d, TIMER_FP, 300, NULL);
            return TRUE;
        case IDC_FP_LIST:
            if (HIWORD(w) == LBN_SELCHANGE) FpSelChange(d, c);
            else if (HIWORD(w) == LBN_DBLCLK) FpEnter(d, c);
            return TRUE;
        case IDC_FP_PC:
            FpComputer(d, c);
            return TRUE;
        case IDC_FP_DESK: {
            wchar_t dp[MAX_PATH];
            if (DesktopPath(dp)) FpGo(d, c, dp, true);
            return TRUE;
        }
        case IDC_FP_SYS: {
            wchar_t root[4];
            SysDrive(root);
            FpGo(d, c, root, true);
            return TRUE;
        }
        case IDOK: {
            wchar_t buf[MAX_PATH];
            GetDlgItemTextW(d, IDC_FP_EDIT, buf, MAX_PATH);
            CleanPath(buf);
            if (buf[0] && IsDir(buf)) {
                CopyStr(c->out, buf, MAX_PATH);
                EndDialog(d, 1);
            } else {
                ShowMsg(d, L"Такой папки нет. Выберите существующую папку или вставьте путь к ней.", MB_ICONERROR);
            }
            return TRUE;
        }
        case IDCANCEL:
            EndDialog(d, 0);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

static bool PickFolder(HWND owner, const wchar_t* initial, wchar_t* out) {
    FpCtx c;
    c.d.dark = IsDarkNow();
    c.d.bg = NULL;
    c.d.edit = NULL;
    c.d.sel = 0;
    c.d.pos = 0;
    c.d.text = NULL;
    c.d.icon = 0;
    c.d.ask = 0;
    c.sync = false;
    c.out = out;
    c.cur[0] = 0;
    c.pc = true;
    wchar_t p[MAX_PATH], par[MAX_PATH];
    CopyStr(p, initial, MAX_PATH);
    CleanPath(p);
    while (p[0]) {                                                           // ближайшая существующая папка вверх по пути
        if (IsDir(p)) { CopyStr(c.cur, p, MAX_PATH); c.pc = false; break; }
        if (!ParentOf(p, par)) break;
        CopyStr(p, par, MAX_PATH);
    }
    const bool dk = c.d.dark;
    const DWORD BTN = WS_CHILD | WS_VISIBLE | WS_TABSTOP;
    alignas(4) WORD buf[320];
    WORD* q = buf;
    PutD(q, DS_MODALFRAME | DS_SETFONT | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU);
    PutD(q, 0);
    PutW(q, 7);
    PutW(q, 0); PutW(q, 0); PutW(q, 300); PutW(q, 192);
    PutW(q, 0); PutW(q, 0);
    PutS(q, L"Выбор папки с игрой");
    PutW(q, 8); PutS(q, L"MS Shell Dlg");
    PutItem(q, buf, WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL, 8, 8, 284, 13, IDC_FP_EDIT, 0x0081, L"");
    PutItem(q, buf, BTN | (dk ? BS_OWNERDRAW : 0), 8,   26, 62, 15, IDC_FP_PC,   0x0080, L"Компьютер");
    PutItem(q, buf, BTN | (dk ? BS_OWNERDRAW : 0), 74,  26, 72, 15, IDC_FP_DESK, 0x0080, L"Рабочий стол");
    PutItem(q, buf, BTN | (dk ? BS_OWNERDRAW : 0), 150, 26, 62, 15, IDC_FP_SYS,  0x0080, L"Диск C:\\");
    PutItem(q, buf, WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
            8, 46, 284, 120, IDC_FP_LIST, 0x0083, L"");
    PutItem(q, buf, BTN | WS_GROUP | (dk ? BS_OWNERDRAW : BS_DEFPUSHBUTTON), 180, 172, 54, 15, IDOK, 0x0080, L"Выбрать");
    PutItem(q, buf, BTN | (dk ? BS_OWNERDRAW : 0), 238, 172, 54, 15, IDCANCEL, 0x0080, L"Отмена");
    return DialogBoxIndirectParamW(g_hInst, reinterpret_cast<LPCDLGTEMPLATEW>(buf), owner, FpProc,
                                   reinterpret_cast<LPARAM>(&c)) == 1;
}

// ---------- окно настроек ----------
static void BrowseForFolder(HWND d) {
    wchar_t cur[MAX_PATH], res[MAX_PATH];
    GetDlgItemTextW(d, IDC_PATH, cur, MAX_PATH);
    CleanPath(cur);
    if (PickFolder(d, cur, res)) SetDlgItemTextW(d, IDC_PATH, res);
}

static void SaveSettings(HWND d) {
    wchar_t buf[MAX_PATH], chk[MAX_PATH];
    GetDlgItemTextW(d, IDC_PATH, buf, MAX_PATH);
    CleanPath(buf);
    if (!MakePath(chk, buf, L"userdata") || !IsDir(chk)) {
        ShowMsg(d, L"В этой папке нет подпапки userdata.\nУкажите папку игры, например "
                   L"C:\\Program Files\\Comeback146.pw\\element", MB_ICONERROR);
        return;                                   // окно остаётся открытым
    }
    DarkCtx* c = CtxOf(d);
    if (c) { g_theme = c->sel; g_toastPos = c->pos; }   // тема и положение уведомлений применятся при следующем показе
    wchar_t oldDir[MAX_PATH];
    CopyStr(oldDir, g_dir, MAX_PATH);
    CleanPath(oldDir);
    bool dirChanged = !EqNoCase(oldDir, buf);
    CopyStr(g_dir, buf, MAX_PATH);
    SaveGameDir();
    SaveIni();                                    // сохраняет и тему, и положение уведомлений
    if (!EnsureTemplates(g_dir))
        ShowMsg(d, L"Не удалось создать файлы SystemSettings_minimal.ini и "
                   L"SystemSettings_usual.ini в папке userdata.", MB_ICONWARNING);
    RefreshTip();
    TrayNotify(NIM_MODIFY);
    OfferLaunchScan(d, dirChanged);                 // предложить добавить найденные батники в раздел запуска
    EndDialog(d, 1);
}

static const wchar_t* AutostartLabel() {
    return AutostartExists() ? L"Убрать из автозапуска" : L"Добавить в автозапуск";
}

static INT_PTR CALLBACK DlgProc(HWND d, UINT m, WPARAM w, LPARAM l) {
    DarkCtx* c = CtxOf(d);
    INT_PTR res = 0;
    if (m == WM_INITDIALOG) {
        c = reinterpret_cast<DarkCtx*>(l);
        SetWindowLongPtrW(d, GWLP_USERDATA, (LONG_PTR)c);
        SetDlgItemTextW(d, IDC_PATH, g_dir);
        SetDlgItemTextW(d, IDC_AUTOSTART, AutostartLabel());
        if (c->dark) {
            DarkInit(d, c);
            SendMessageW(d, DM_SETDEFID, IDOK, 0);       // у самодельных кнопок Enter = «Сохранить»
        } else {
            CheckRadioButton(d, IDC_TH_SYS, IDC_TH_LIGHT, IDC_TH_SYS + c->sel);
        }
        return TRUE;                              // фокус на поле ввода, текст выделен
    }
    if (c && DarkColors(d, m, w, &res)) return res;
    switch (m) {
    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT* di = reinterpret_cast<const DRAWITEMSTRUCT*>(l);
        if (c && di->CtlID == IDC_POS) { DrawPosPicker(di, c); return TRUE; }
        if (c && c->dark) { DrawDarkItem(di, c); return TRUE; }
        return FALSE;
    }
    case WM_DESTROY:
        if (c) DarkFree(c);
        return FALSE;
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDC_BROWSE: BrowseForFolder(d); return TRUE;
        case IDC_LAUNCH: OpenLaunch(d); return TRUE;
        case IDC_TH_SYS: case IDC_TH_DARK: case IDC_TH_LIGHT:
            if (c) {
                c->sel = LOWORD(w) - IDC_TH_SYS;
                if (c->dark)                      // самодельные переключатели перерисовываем сами
                    for (int i = IDC_TH_SYS; i <= IDC_TH_LIGHT; ++i) InvalidateRect(GetDlgItem(d, i), NULL, TRUE);
            }
            return TRUE;
        case IDC_POS:
            if (c && HIWORD(w) == STN_CLICKED) {
                POINT pt;
                GetCursorPos(&pt);
                HWND ph = GetDlgItem(d, IDC_POS);
                ScreenToClient(ph, &pt);
                RECT cr;
                GetClientRect(ph, &cr);
                c->pos = PosAt(cr.right, cr.bottom, pt.x, pt.y);
                InvalidateRect(ph, NULL, TRUE);
            }
            return TRUE;
        case IDC_AUTOSTART: {
            bool had = AutostartExists();
            bool ok = had ? AutostartRemove() : AutostartAdd();
            if (!ok)
                ShowMsg(d, had ? L"Не удалось убрать программу из автозапуска."
                               : L"Не удалось добавить программу в автозапуск (нужны права администратора).", MB_ICONERROR);
            SetDlgItemTextW(d, IDC_AUTOSTART, AutostartLabel());
            return TRUE;
        }
        case IDOK:     SaveSettings(d); return TRUE;
        case IDCANCEL: EndDialog(d, 0); return TRUE;
        }
        break;
    }
    return FALSE;
}

static void OpenSettings(HWND owner) {
    if (g_dlgOpen) return;
    g_dlgOpen = true;
    DarkCtx ctx;
    ctx.dark = IsDarkNow();
    ctx.bg = NULL;
    ctx.edit = NULL;
    ctx.sel = g_theme;
    ctx.pos = g_toastPos;
    ctx.text = NULL;
    ctx.icon = 0;
    ctx.ask = 0;
    const bool dk = ctx.dark;
    const DWORD BTN = WS_CHILD | WS_VISIBLE | WS_TABSTOP;
    const DWORD RAD = dk ? (BTN | BS_OWNERDRAW) : (WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON);
    alignas(4) WORD buf[TPL_WORDS];
    WORD* p = buf;
    PutD(p, DS_MODALFRAME | DS_SETFONT | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU);
    PutD(p, 0);
    PutW(p, 13);                                  // число элементов
    PutW(p, 0); PutW(p, 0); PutW(p, 312); PutW(p, 172);
    PutW(p, 0); PutW(p, 0);                       // без меню, стандартный класс окна
    PutS(p, L"Настройки pw_tool");
    PutW(p, 8); PutS(p, L"MS Shell Dlg");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE, 8, 8, 296, 10, 0xFFFF, 0x0082,
            L"Папка с игрой (в ней должна быть папка userdata):");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL,
            8, 22, 238, 13, IDC_PATH, 0x0081, L"");
    PutItem(p, buf, BTN | (dk ? BS_OWNERDRAW : 0), 250, 21, 54, 15, IDC_BROWSE, 0x0080, L"Обзор...");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE, 8, 46, 140, 10, 0xFFFF, 0x0082, L"Тема оформления:");
    PutItem(p, buf, RAD | (dk ? 0 : (WS_GROUP | WS_TABSTOP)), 14, 58, 134, 11, IDC_TH_SYS,   0x0080, L"Как в системе");
    PutItem(p, buf, RAD,                                       14, 71, 134, 11, IDC_TH_DARK,  0x0080, L"Тёмная");
    PutItem(p, buf, RAD,                                       14, 84, 134, 11, IDC_TH_LIGHT, 0x0080, L"Светлая");
    PutItem(p, buf, BTN | (dk ? BS_OWNERDRAW : 0), 8, 106, 140, 15, IDC_AUTOSTART, 0x0080, L"Добавить в автозапуск");
    PutItem(p, buf, BTN | (dk ? BS_OWNERDRAW : 0), 8, 126, 140, 15, IDC_LAUNCH, 0x0080, L"Запуск аккаунтов...");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE, 160, 46, 144, 10, 0xFFFF, 0x0082, L"Расположение уведомлений:");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | SS_OWNERDRAW | SS_NOTIFY, 160, 58, 128, 66, IDC_POS, 0x0082, L"");
    PutItem(p, buf, BTN | WS_GROUP | (dk ? BS_OWNERDRAW : BS_DEFPUSHBUTTON), 196, 150, 54, 15, IDOK, 0x0080, L"Сохранить");
    PutItem(p, buf, BTN | (dk ? BS_OWNERDRAW : 0), 254, 150, 54, 15, IDCANCEL, 0x0080, L"Отмена");
    SetForegroundWindow(owner);
    DialogBoxIndirectParamW(g_hInst, reinterpret_cast<LPCDLGTEMPLATEW>(buf), owner, DlgProc,
                            reinterpret_cast<LPARAM>(&ctx));
    g_dlgOpen = false;
}

// ---------- меню в трее ----------
// ---------- пункты запуска в меню трея ----------
static HDC g_mdc;                                   // контекст со шрифтом меню на время построения меню
static int MenuMeasure(const wchar_t* s) {
    int len = lstrlenW(s);
    SIZE sz;
    sz.cx = len * 7;                                // запасной вариант без шрифта
    sz.cy = 0;
    if (g_mdc) GetTextExtentPoint32W(g_mdc, s, len, &sz);
    return (int)sz.cx;
}

static void AddBatchItem(HMENU m, int k, int maxW) {
    int idx[MAX_ACC];
    int n = BatchMembers(k, idx);
    if (n == 0) return;
    wchar_t lab[LA_LBL], pre[64];
    BatchPrefix(k, pre, 64);                        // «Название: » или «Пачка k: », дальше логины, сколько влезет
    FitLogins(lab, LA_LBL, pre, idx, n, maxW, MenuMeasure);
    AppendMenuW(m, MF_STRING, ID_BATCH + k, lab);
}

static void AddSingleItem(HMENU m, int i) {
    wchar_t lab[LA_LBL];
    lab[0] = 0;
    Cat(lab, LA_LBL, L"Запуск: ");
    EscAmp(lab, LA_LBL, g_acc[i].login);
    AppendMenuW(m, MF_STRING, ID_ONE + i, lab);
}

// Верхний уровень: нескрытые пачки, отдельные батники, «Запустить все пачки»; подменю «Все пачки и аккаунты» — всё
static void AddLaunchMenu(HMENU m) {
    if (g_accN <= 0) return;
    HFONT mf = NULL;
    HGDIOBJ of = NULL;
    g_mdc = CreateCompatibleDC(NULL);
    if (g_mdc) {
        NONCLIENTMETRICSW ncm;
        ncm.cbSize = sizeof(ncm);
        if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)) {
            mf = CreateFontIndirectW(&ncm.lfMenuFont);
            if (mf) of = SelectObject(g_mdc, mf);
        }
    }
    const int maxW = GetSystemMetrics(SM_CXSCREEN) * 40 / 100;     // подпись пачки не шире 40% экрана
    int bt = BatchTotal();
    if (g_lqOn) {
        wchar_t t[96];
        t[0] = 0;
        Cat(t, 96, L"Остановить запуск (осталось ");
        AddNum(t, 96, (unsigned)(g_lqN - g_lqPos));
        if (g_lqBlocked) Cat(t, 96, L"; ждёт: закройте готовые окна или освободите ОЗУ");
        Cat(t, 96, L")");
        AppendMenuW(m, MF_STRING, ID_STOP, t);
    }
    for (int k = 0; k < bt; ++k) if (!g_bhide[k]) AddBatchItem(m, k, maxW);
    for (int i = 0; i < g_accN; ++i) if (g_acc[i].single) AddSingleItem(m, i);
    if (bt > 0) AppendMenuW(m, MF_STRING, ID_ALLB, L"Запустить все пачки");
    HMENU sub = CreatePopupMenu();
    if (sub) {
        for (int k = 0; k < bt; ++k) AddBatchItem(sub, k, maxW);
        for (int i = 0; i < g_accN; ++i) if (g_acc[i].single) AddSingleItem(sub, i);
        AppendMenuW(m, MF_POPUP | MF_STRING, (UINT_PTR)sub, L"Все пачки и аккаунты");   // подменю уничтожается вместе с меню
    }
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    if (of) SelectObject(g_mdc, of);
    if (mf) DeleteObject(mf);
    if (g_mdc) DeleteDC(g_mdc);
    g_mdc = NULL;
}

static void ShowMenu(HWND h) {
    POINT pt;
    GetCursorPos(&pt);
    HMENU m = CreatePopupMenu();
    if (!m) return;
    int gs = DetectGfx();                         // текущая графика: просто информация, пункт не нажимается
    AppendMenuW(m, MF_STRING | MF_DISABLED | MF_GRAYED, ID_INFO,
                gs == 1 ? L"Графика Perfect World: Минимальная"
                        : (gs == 2 ? L"Графика Perfect World: Обычная" : L"Графика Perfect World: не определена"));
    SetMenuDefaultItem(m, ID_INFO, FALSE);        // жирным шрифтом, как заголовок
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AddLaunchMenu(m);
    AppendMenuW(m, MF_STRING | (g_affOn  ? MF_CHECKED : 0), ID_AFFINITY, L"Раскидывание по ядрам");
    AppendMenuW(m, MF_STRING | (g_killOn ? MF_CHECKED : 0), ID_KILL,     L"Убийство по F12");
    AppendMenuW(m, MF_STRING | (g_gfxOn  ? MF_CHECKED : 0), ID_GFX,      L"Переключение графики по F11");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, ID_SETTINGS, L"Настройки...");
    AppendMenuW(m, MF_STRING, ID_EXIT,     L"Закрыть программу");

    SetForegroundWindow(h);   // без этого меню не закрывается кликом мимо
    bool dark = IsDarkNow();
    if (dark) SetMenuDark(true);                  // тёмное меню только на время показа
    int cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
                                  pt.x, pt.y, 0, h, NULL);
    if (dark) SetMenuDark(false);                 // и сразу назад: в простое тема ничего не держит
    PostMessageW(h, WM_NULL, 0, 0);
    DestroyMenu(m);

    if (cmd == ID_AFFINITY) {
        SetAffinityOn(!g_affOn);
        SaveIni();
    } else if (cmd == ID_KILL) {
        SetKillOn(!g_killOn);
        SaveIni();
    } else if (cmd == ID_GFX) {
        SetGfxOn(!g_gfxOn);
        SaveIni();
    } else if (cmd == ID_STOP) {
        LaunchStop(true);
    } else if (cmd == ID_ALLB) {
        LaunchAll();
    } else if (cmd >= ID_BATCH && cmd < ID_BATCH + MAX_ACC) {
        LaunchBatch(cmd - ID_BATCH);
    } else if (cmd >= ID_ONE && cmd < ID_ONE + MAX_ACC) {
        LaunchOne(cmd - ID_ONE);
    } else if (cmd == ID_SETTINGS) {
        OpenSettings(h);
    } else if (cmd == ID_EXIT) {
        g_exiting = true;                             // только этот путь завершает программу
        LogMsg("exit: tray menu");
        TrayNotify(NIM_DELETE);
        DestroyWindow(h);
    }
    Trim();
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (g_msgTaskbar && m == g_msgTaskbar) {   // Проводник перезапустился: вернуть значок
        TrayNotify(NIM_ADD);
        Trim();
        return 0;
    }
    switch (m) {
    case WM_TRAY:
        if (l == WM_RBUTTONUP || l == WM_LBUTTONUP) ShowMenu(h);
        return 0;
    case WM_KILL:
        if (g_killOn) KillWindow((HWND)w);
        Trim();
        return 0;
    case WM_HOTKEY:
        if (w == HK_GFX && g_gfxOn) ToggleGraphics();
        else if (w == HK_KILL && g_killOn) { LogMsg("F12 via hotkey fallback (hook was inactive)"); KillWindow(GetForegroundWindow()); }
        Trim();
        return 0;
    case WM_TIMER:
        if (w == TIMER_AFF) {
            if (g_affOn) UpdateAffinity();
        } else if (w == TIMER_LAUNCH) {
            LaunchStep();
        } else if (w == TIMER_SND) {
            if (g_sndState == 1) SndFinish();           // «закончил» не пришло — закрываем сами
            else SndUnload();                           // через 3 с после звука выгружаем winmm
        } else if (w == TIMER_TRIM) {
            if (!g_trimLong) {
                g_trimLong = true;                      // после первой обрезки переходим на редкий интервал
                SetTimer(h, TIMER_TRIM, TRIM_EVERY_MS, NULL);
            }
            RearmHook();
            if (++g_beat >= BEAT_EVERY) { g_beat = 0; LogMsg("alive"); }
        }
        Trim();
        return 0;
    case 0x3BD:                                         // MM_WOM_DONE: звук закончился
        if (g_sndState == 1) SndFinish();
        Trim();
        return 0;
    case 0x3BC:                                         // MM_WOM_CLOSE
        return 0;
    case WM_CLOSE:                                      // чужие «закрыть окно» игнорируем: выход только из меню
        LogMsg("WM_CLOSE received and ignored (exit only via tray menu)");
        return 0;
    case WM_QUERYENDSESSION:
        return TRUE;
    case WM_ENDSESSION:
        if (w) LogMsg("session is ending (logoff or shutdown)");
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// Windows цепляет к любому процессу с окном службы текстового ввода (MSCTF, textinputframework,
// CoreMessaging, combase и т.д.) — это сотни КБ, а нашему окну ввод текста не нужен.
// Функции недокументированные, поэтому берём их динамически; нет функции — просто пропускаем.
typedef BOOL (WINAPI *ImmDisableFn)(DWORD);

static void DisableTextServices() {
    HMODULE imm = LoadLibraryW(L"imm32.dll");   // у GUI-процесса она и так загружена; не выгружаем
    if (!imm) return;
    ImmDisableFn tfs = reinterpret_cast<ImmDisableFn>(Proc(imm, "ImmDisableTextFrameService"));
    ImmDisableFn ime = reinterpret_cast<ImmDisableFn>(Proc(imm, "ImmDisableIME"));
    if (tfs) tfs((DWORD)-1);
    if (ime) ime((DWORD)-1);
}

// Необработанное исключение: пишем в журнал и запускаем программу заново (настройки подхватятся
// из ini). Если упали в первые 20 секунд после старта, не перезапускаемся, чтобы не зациклиться.
static STARTUPINFOW        g_si;     // статические: при сбое стек может быть повреждён
static PROCESS_INFORMATION g_pi;
static LogBuf                  g_crashLb;

static LONG WINAPI CrashFilter(PEXCEPTION_POINTERS ep) {
    g_crashLb.n = 0;
    LbAdd(g_crashLb, "CRASH code=0x");
    LbAddNum(g_crashLb, ep->ExceptionRecord->ExceptionCode, true);
    LbAdd(g_crashLb, " addr=0x");
    LbAddNum(g_crashLb, (ULONG_PTR)ep->ExceptionRecord->ExceptionAddress, true);
    bool restart = (DWORD)(GetTickCount() - g_startTick) > RESTART_MIN_UPTIME;
    LbAdd(g_crashLb, restart ? " -> restarting" : " -> not restarting (crashed right after start)");
    LogOut(g_crashLb);
    if (restart) {
        wchar_t path[MAX_PATH];
        DWORD n = GetModuleFileNameW(NULL, path, MAX_PATH);
        if (n && n < MAX_PATH) {
            if (g_mutex) { CloseHandle(g_mutex); g_mutex = NULL; }   // иначе новый экземпляр решит, что уже запущен
            g_si.cb = sizeof(g_si);
            if (CreateProcessW(path, NULL, NULL, NULL, FALSE, 0, NULL, NULL, &g_si, &g_pi)) {
                CloseHandle(g_pi.hProcess);
                CloseHandle(g_pi.hThread);
            }
        }
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

static void Run() {
    InitPaths();
    g_startTick = GetTickCount();
    SetUnhandledExceptionFilter(CrashFilter);

    bool elevated = IsElevated();
    if (!elevated) RelaunchElevated();

    // Один экземпляр: два хука = два убийства за одно нажатие
    g_mutex = CreateMutexW(NULL, FALSE, L"Local\\pw_tool_affinity_killer");
    if (!g_mutex || GetLastError() == ERROR_ALREADY_EXISTS) ExitProcess(0);

#ifndef NO_TSF_DISABLE
    DisableTextServices();   // до создания окна, пока поток ещё не подключён к службам ввода
#endif
    g_hInst = GetModuleHandleW(NULL);
    LoadIni();
    LoadLaunch();
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    if (u32) g_hungFromGhost = reinterpret_cast<HungFromGhostFn>(Proc(u32, "HungWindowFromGhostWindow"));
    {
        LogBuf l;
        l.n = 0;
        LbAdd(l, "start pid=");
        LbAddNum(l, GetCurrentProcessId(), false);
        LbAdd(l, elevated ? " admin" : " NOT admin");
        LogOut(l);
    }

    // Поток хука должен получать CPU даже когда клиенты грузят процессор на 100%
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);

    g_msgTaskbar = RegisterWindowMessageW(L"TaskbarCreated");

    g_wc.lpfnWndProc   = WndProc;
    g_wc.hInstance     = g_hInst;
    g_wc.lpszClassName = L"pw_tool_wnd";
    RegisterClassW(&g_wc);
    g_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, L"pw_tool_wnd", L"pw_tool", WS_POPUP,
                             0, 0, 0, 0, NULL, NULL, g_hInst, NULL);
    if (!g_hwnd) {
        ShowMsg(NULL, L"Не удалось создать окно.", MB_ICONERROR);
        ExitProcess(1);
    }
    // Программа работает от админа: без этого сообщение о перезапуске Проводника не дойдёт
    if (g_msgTaskbar) ChangeWindowMessageFilterEx(g_hwnd, g_msgTaskbar, MSGFLT_ALLOW, NULL);

    // Иконка из ресурсов exe (icon.o); если её нет, стандартная
    int sm = GetSystemMetrics(SM_CXSMICON);
    g_hIcon = (HICON)LoadImageW(g_hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, sm, sm, LR_DEFAULTCOLOR);
    if (!g_hIcon) g_hIcon = LoadIconW(NULL, IDI_APPLICATION);

    g_nid.cbSize           = sizeof(g_nid);
    g_nid.hWnd             = g_hwnd;
    g_nid.uID              = 1;
    g_nid.uFlags           = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon            = g_hIcon;
    RefreshTip();
    TrayNotify(NIM_ADD);

    // Применяем сохранённые (или стандартные) настройки
    bool wantKill = g_killOn, wantAff = g_affOn, wantGfx = g_gfxOn;
    g_killOn = false;
    g_affOn  = false;
    g_gfxOn  = false;
    if (wantKill) {
        SetKillOn(true);
        if (!g_killOn)
            ShowMsg(NULL, L"Не удалось установить хук клавиатуры. Убийство по F12 выключено.", MB_ICONERROR);
    }
    if (wantGfx) {
        SetGfxOn(true);
        if (!g_gfxOn)
            ShowMsg(NULL, L"Не удалось занять клавишу F11 (её уже использует другая программа). "
                          L"Переключение графики выключено.", MB_ICONERROR);
    }
    if (wantAff) SetAffinityOn(true);
    SetTimer(g_hwnd, TIMER_TRIM, TRIM_FIRST_MS, NULL);   // отложенная обрезка памяти, см. выше
    Trim();

    // Цикл завершается только по выбору «Закрыть программу». Чужой WM_QUIT или ошибка GetMessage
    // (из-за которых программа раньше тихо исчезала) игнорируются, и работа продолжается.
    MSG msg;
    for (;;) {
        while (GetMessageW(&msg, NULL, 0, 0) > 0)
            DispatchMessageW(&msg);
        if (g_exiting) break;
        if (++g_quitIgnored <= 5) LogMsg("message loop ended unexpectedly (WM_QUIT or error): ignored, continuing");
        Sleep(50);                                      // не крутим цикл вхолостую, если ошибка повторяется
    }

    SetKillOn(false);
    SetGfxOn(false);
    if (g_affOn) ReleaseAffinity();   // при выходе клиенты снова свободны
    ExitProcess(0);
}

// Лёгкий вход (используется с -nostartfiles -Wl,-e,tiny_entry)
extern "C" void tiny_entry() {
    Run();
    ExitProcess(0);
}

// Обычный вход (если собрать без -nostartfiles, например прежней командой)
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    Run();
    return 0;
}
