// main.cpp — трей-программа для elementclient.exe
//   * F12 — завершает процесс активного окна (освобождает ОЗУ сразу)
//   * F10 — то же для окна игры, но без отметки «проработано»; в умном запуске аккаунт возвращается в очередь
//   * Alt+Ё (можно сменить в трее) — следующее окно игры по кругу в порядке запуска
//   * F11 — переключает графику: в userdata\SystemSettings.ini переносятся настройки графики из шаблона
//           SystemSettings_minimal.ini или SystemSettings_usual.ini (видеокарта, звук и интерфейс не меняются)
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
// Плашка окна: логин, ник, время и ресурсы активного окна игры (настройки → «Плашка окна...», по умолчанию выкл).
// История запусков: pw_tool.hist (запуски окон и пачек, отмены, убийства по F12, окна, пропавшие сами, ручные отметки);
// окно истории — трей и «Настройки». Событие дописывается в файл сразу (одна запись 64 байта), очистка по размеру и сроку.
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
static const DWORD          KILL2_VK    = VK_F10;          // то же для окна игры, но без отметки «проработано»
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
#define TIMER_QU     53       // окно «Очередь запуска»: обновление раз в секунду, только пока открыто
#define TIMER_SW     51       // таймер секундомера (только пока открыто его окно)
#define HK_GFX       1
#define HK_KILL      2        // запасной путь F12: системная горячая клавиша (хук Windows может молча сняться)
#define HK_NEXT      3        // «следующее окно игры»
#define ID_NEXT      400      // 400 + номер варианта клавиши (0 — выключено)
#define NEXT_KEYS    4        // число вариантов
#define IDC_PATH     100
#define IDC_BROWSE   101
#define IDC_TH_SYS   110      // переключатель темы: 110 + номер (0 система, 1 тёмная, 2 светлая)
#define IDC_TH_DARK  111
#define IDC_TH_LIGHT 112
#define IDC_MSGICON  120
#define IDC_MSGTEXT  121
#define TPL_WORDS    2000     // размер буфера шаблона окна настроек (слов)
#define IDC_AUTOSTART 130     // кнопка «Добавить в автозапуск» / «Убрать из автозапуска»
#define IDC_KSET     145      // кнопка «Переключение после F12...» в настройках
#define IDC_POS      131      // схема расположения уведомлений
#define IDC_FP_EDIT  140      // окно выбора папки: путь, быстрые кнопки, список
#define IDC_FP_LIST  141
#define IDC_FP_PC    142
#define IDC_FP_DESK  143
#define IDC_FP_SYS   144
#define ID_INFO      6        // строка «Графика: ...» в меню (не нажимается)
#define ID_STOP      7        // «Остановить запуск»
#define ID_ALLB      8        // «Запустить все пачки»
#define ID_RESUME    9        // «Продолжить запуск» (остаток очереди после остановки)
#define ID_FROM      500      // 500 + позиция в списке «все пачки»: «Запустить начиная с…»
#define ID_SPAUSE    10       // «Пауза умного запуска»
#define ID_SCANCEL   11       // «Отменить умный запуск»
#define ID_HIST      12       // «История запусков...»
#define ID_KILLALL   13       // «Убить все процессы игры»
#define ID_LMODE     14       // «Режим запуска: ручной / очередь»
#define ID_QUEUE     15       // «Очередь запуска...»
#define ID_QHOLD     16       // «Пауза очереди» / «Продолжить очередь»
#define ID_BATCH     200      // 200 + номер пачки (0..63)
#define ID_ONE       300      // 300 + номер записи (0..63): один батник
#define TIMER_LAUNCH 5        // следующий запуск из очереди
#define TIMER_TRK    7        // слежение за закрытием окон (только пока есть запущенные из трея окна или идёт сессия)
#define IDC_MINGFX   133      // галочка «Минимум графики перед запуском» в настройках
#define IDC_SET_INFO 134      // кнопка «Плашка окна...» в настройках
#define IDC_MARKS    135      // галочка «Отмечать запущенные и закрытые окна» в настройках
#define IDC_RESET    136      // поле «Сброс отметок в ЧЧ:ММ»
#define IDC_SET_HIST 137      // кнопка «История запусков...» в настройках
#define IDC_EXPAND   138      // галочка «Раскрывать пачки в верхнем меню» в настройках
#define IDC_EXHINT   139      // серое пояснение под ней
#define IDC_NODUP    670      // галочка «Не запускать уже запущенный аккаунт»
#define IDC_NDHINT   671      // серое пояснение под ней
#define IDC_REQ      672      // кнопка «Вылеты и F10: в начало / в конец очереди»
#define IDC_RQHINT   673      // серое пояснение под ней
#define IDC_NMODE    146      // кнопка «Подпись в трее: …» в настройках
#define IDC_GFXT     148      // кнопка «Шаблоны графики...» в настройках
#define IDC_NMHINT   147      // серое пояснение под ней
#define IDC_AFFN     149      // справочная надпись про «Раскидывание по ядрам» в настройках
#define IDC_LK_BASE  240      // замки полей окна «Запуск аккаунтов»: 240 + номер бита (0..5)
#define IDC_LK_ACC   246      // замок логина и ника выбранного аккаунта
#define IDC_LA_H9    184      // пояснение про замки
#define IDC_LA_LKTXT 185      // подпись у замка аккаунта
#define IDC_LA_H8    199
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
#define IDC_LA_MEAS  163      // «Замерить все параметры...» (мастер замера)
#define IDC_LA_MEMMB 164      // память окна, МБ
#define IDC_LA_RESMB 165      // резерв ОЗУ, МБ
#define IDC_LA_DEMAND 166     // нагрузка окна при загрузке, % ядра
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
#define IDC_LA_H6    196
#define IDC_LA_MODE  167      // кнопка «Режим запуска: ...»
#define IDC_LA_MAXOPEN 168    // поле «Макс. открытых окон»
#define IDC_LA_H7    198      // серое пояснение к режиму
#define IDC_LA_ORDER 197      // строка «Порядок» внизу окна «Запуск аккаунтов» (обычным цветом, не серым)
#define IDC_HI_M1    700      // окно «История запусков»: режимы, фильтры, список, отметка, настройки журнала
#define IDC_HI_M2    701
#define IDC_HI_F0    710      // 710..715 — галочки фильтра по типам событий
#define IDC_HI_PER   716
#define IDC_HI_LIST  720
#define IDC_HI_HINT  721
#define IDC_HI_MARK  722
#define IDC_HI_KB    723
#define IDC_HI_DAYS  724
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
static int       g_nextKey = 1;        // выбранная клавиша «следующее окно»: 0 выкл, 1 Alt+Ё, 2 Ctrl+Ё, 3 Pause
static bool      g_nextOn;             // клавиша зарегистрирована
static bool      g_killSw = true;      // после F12 на окне игры переключать на другое окно (см. KillTargetPrepare)
static int       g_killMode;           // куда: 0 следующее после убитого, 1 первое по порядку запуска, 2 последнее
#define KS_CHECKS_DEF 6                      // проверок фокуса после закрытия окна (настройка, 1..KS_CHECKS_MAX)
#define KS_CHECKS_MAX 20
#define KS_PAUSE_DEF  25                     // пауза между проверками, мс (настройка, KS_PAUSE_MIN..KS_PAUSE_MAX)
#define KS_PAUSE_MIN  5
#define KS_PAUSE_MAX  100
static int       g_killChecks = KS_CHECKS_DEF;
static int       g_killPauseMs = KS_PAUSE_DEF;
static DWORD     g_nextPid;            // окно, на которое переключились в последний раз
static DWORD     g_lastEvent;
static DWORD     g_pid[MAX_CLIENTS];   // PID -> индекс ядра (раздача не «плывёт»)
static unsigned char g_core[MAX_CLIENTS];
static int       g_n;
static WNDCLASSW        g_wc;          // глобальные: нулевая инициализация без memset
static NOTIFYICONDATAW  g_nid;
static wchar_t   g_ini[MAX_PATH + 8];
static wchar_t   g_dir[MAX_PATH];      // папка с игрой
static wchar_t   g_log[MAX_PATH + 8];  // журнал pw_tool.log рядом с exe
static wchar_t   g_histPath[MAX_PATH + 8];   // история запусков pw_tool.hist рядом с exe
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
    MakeSibling(g_histPath, L".hist");
}

static int UtoW(wchar_t* out, unsigned v);   // определена ниже, в блоке LOGIC

static void LoadIni() {
    if (!g_ini[0]) { CopyStr(g_dir, DEFAULT_GAME_DIR, MAX_PATH); return; }
    g_affOn  = GetPrivateProfileIntW(L"main", L"affinity", 0, g_ini) != 0;
    g_killOn = GetPrivateProfileIntW(L"main", L"kill",     1, g_ini) != 0;
    g_gfxOn  = GetPrivateProfileIntW(L"main", L"gfx",      1, g_ini) != 0;
    g_theme  = (int)GetPrivateProfileIntW(L"main", L"theme", 0, g_ini);
    if (g_theme < 0 || g_theme > 2) g_theme = 0;
    g_toastPos = (int)GetPrivateProfileIntW(L"main", L"toastpos", 8, g_ini);
    if (g_toastPos < 0 || g_toastPos > 8) g_toastPos = 8;
    g_nextKey = (int)GetPrivateProfileIntW(L"main", L"nextkey", 1, g_ini);
    if (g_nextKey < 0 || g_nextKey >= NEXT_KEYS) g_nextKey = 1;
    g_killSw = GetPrivateProfileIntW(L"main", L"killswitch", 1, g_ini) != 0;
    g_killMode = (int)GetPrivateProfileIntW(L"main", L"killmode", 0, g_ini);
    if (g_killMode < 0 || g_killMode > 2) g_killMode = 0;
    g_killChecks = (int)GetPrivateProfileIntW(L"main", L"killchecks", KS_CHECKS_DEF, g_ini);
    if (g_killChecks < 1 || g_killChecks > KS_CHECKS_MAX) g_killChecks = KS_CHECKS_DEF;
    g_killPauseMs = (int)GetPrivateProfileIntW(L"main", L"killpause", KS_PAUSE_DEF, g_ini);
    if (g_killPauseMs < KS_PAUSE_MIN || g_killPauseMs > KS_PAUSE_MAX) g_killPauseMs = KS_PAUSE_DEF;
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
    wchar_t nk[2] = { (wchar_t)(L'0' + ((g_nextKey < 0 || g_nextKey >= NEXT_KEYS) ? 1 : g_nextKey)), 0 };
    WritePrivateProfileStringW(L"main", L"nextkey", nk, g_ini);
    WritePrivateProfileStringW(L"main", L"killswitch", g_killSw ? L"1" : L"0", g_ini);
    wchar_t km[2] = { (wchar_t)(L'0' + ((g_killMode < 0 || g_killMode > 2) ? 0 : g_killMode)), 0 };
    WritePrivateProfileStringW(L"main", L"killmode", km, g_ini);
    wchar_t kn[12];
    UtoW(kn, (unsigned)g_killChecks);
    WritePrivateProfileStringW(L"main", L"killchecks", kn, g_ini);
    UtoW(kn, (unsigned)g_killPauseMs);
    WritePrivateProfileStringW(L"main", L"killpause", kn, g_ini);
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
static void HistLog(int type, int sub, int batch, int cnt, const wchar_t* login, const wchar_t* file);   // история запусков (ниже)
static void HistKillOther(const wchar_t* exe);
static void TrkLogin(DWORD pid, wchar_t* out);
static void TrkKilled(const wchar_t* login, bool noMark);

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
// Переключение на другое окно игры после F12 (настройки): вкл/выкл и куда: 0 — следующее после убитого по порядку запуска,
// 1 — первое по порядку запуска (самое старое), 2 — последнее (самое новое). Цель выбирается ДО убийства (g_kt*), фокус
// переносится сразу после TerminateProcess, не дожидаясь смерти процесса.
static bool      g_kt;                  // цель выбрана
static HWND      g_ktWnd;
static DWORD     g_ktPid;
static void KillTargetPrepare(DWORD killPid, ULONGLONG killBorn);
static void KillTargetFocus();
static void KillTargetVerify();

// Завершает процесс; true — TerminateProcess принят. После вызова ждёт до 0,5 с и пишет в журнал результат.
static bool KillPid(HWND w, DWORD pid, bool noMark) {
    g_lastProtected = false;
    g_kt = false;
    const DWORD acc = PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE;
    HANDLE h = OpenProcess(acc, FALSE, pid);
    if (!h && GetLastError() == ERROR_ACCESS_DENIED && !g_dbgTried) {
        EnableDebugPriv();
        h = OpenProcess(acc, FALSE, pid);
    }
    if (!h) { LogKill("cannot open process", w, pid, NULL, GetLastError()); return false; }
    wchar_t name[MAX_PATH];
    bool ok = false;
    wchar_t klog[32];                              // логин убиваемого клиента игры (для истории); 32 = LA_LOGIN_LEN
    klog[0] = 0;
    const bool named = ExeName(h, name);
    const bool game = named && EqNoCase(name, TARGET_EXE);
    if (game) {
        TrkLogin(pid, klog);                       // читается ДО завершения процесса
        FILETIME cr, ex, kr, us;
        ULONGLONG born = 0;                        // место убиваемого в порядке запуска (у живого процесса)
        if (GetProcessTimes(h, &cr, &ex, &kr, &us)) born = ((ULONGLONG)cr.dwHighDateTime << 32) | cr.dwLowDateTime;
        KillTargetPrepare(pid, born);              // цель выбирается заранее, чтобы после убийства не терять время
    }
    if (!named) {
        LogKill("unknown process", w, pid, NULL, GetLastError());   // не опознали: не трогаем
    } else if (noMark && !game) {
        LogMsg("F10: not a game process, skipped");               // F10 закрывает только игру
    } else if (IsProtectedName(name)) {
        g_lastProtected = true;
        LogKill("protected process", w, pid, name, 0);
    } else if (!TerminateProcess(h, 1)) {
        LogKill("TerminateProcess failed", w, pid, name, GetLastError());
    } else {
        ok = true;
        if (g_kt) KillTargetFocus();              // сразу, не дожидаясь смерти процесса: переключение мгновенное
        const bool dead = WaitForSingleObject(h, 500) == WAIT_OBJECT_0;
        if (g_kt) KillTargetVerify();             // система при исчезновении окна могла перебить выбор: поправляем
        LogBuf l;
        l.n = 0;
        if (dead) {
            LbAdd(l, noMark ? "F10: killed pid=" : "F12: killed pid=");
        } else {
            LbAdd(l, "F12: TerminateProcess accepted but process still alive after 0.5s (stuck in kernel/IO?) pid=");
        }
        LbAddNum(l, pid, false);
        LbAdd(l, " exe=");
        LbAddW(l, name);
        LogOut(l);
        if (game) TrkKilled(klog, noMark); else HistKillOther(name);   // история; после F12 у окна ставится «проработано»
        RearmHook();                              // ожидание и запись истории могли задержать ответ хуку
    }
    CloseHandle(h);
    return ok;
}

// Завершает процесс окна, которое было в фокусе в момент нажатия F12. Если окно — призрак или фокуса нет
// и штатно процесс не определился/не завершился, ищем зависшее окно игры сами.
static void KillWindow(HWND w, bool noMark = false) {
    wchar_t cls[8];
    cls[0] = 0;
    bool ghost = w && GetClassNameW(w, cls, 8) && EqNoCase(cls, L"Ghost");
    DWORD self = GetCurrentProcessId();
    DWORD pid = TargetPid(w);
    if (pid == self) return;
    if (pid && KillPid(w, pid, noMark)) return;
    if (w && !ghost && pid && !g_lastProtected) return;   // обычное окно игры/другой программы: запасной поиск не нужен
    DWORD fb = HungGamePid(ghost ? w : NULL);
    if (fb && fb != pid && fb != self) {
        KillPid(w, fb, noMark);
    } else if (!fb) {
        LogKill(ghost ? "ghost: real hung game window not found" : "no foreground window, no hung game window", w, pid, NULL, 0);
    }
}

static bool IsGamePid(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h && GetLastError() == ERROR_ACCESS_DENIED && !g_dbgTried) {
        EnableDebugPriv();
        h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    }
    if (!h) return false;
    wchar_t name[MAX_PATH];
    const bool game = ExeName(h, name) && EqNoCase(name, TARGET_EXE);
    CloseHandle(h);
    return game;
}

// Окно игры (в том числе «призрак» зависшего): только для него перехватывается F10, в других программах клавиша работает как обычно
static bool IsGameTarget(HWND w) {
    if (!w) return HungGamePid(NULL) != 0;
    const DWORD pid = TargetPid(w);
    if (pid && IsGamePid(pid)) return true;
    wchar_t cls[8];
    if (!GetClassNameW(w, cls, 8) || !EqNoCase(cls, L"Ghost")) return false;
    DWORD own = 0;
    GetWindowThreadProcessId(w, &own);
    return pid == own && HungGamePid(w) != 0;            // настоящее окно не нашлось: есть зависшее окно игры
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

// Состояние второй клавиши закрытия (F10): ours — это нажатие забрано программой (его повторы и отпускание тоже)
// >>> KEY2
struct Key2 { bool down, ours; unsigned last; };
static bool Key2Down(Key2& k, unsigned now) {            // true — новое нажатие, а не автоповтор
    const bool fresh = !(k.down && now - k.last < 1500u);
    k.down = true;
    k.last = now;
    return fresh;
}
static bool Key2Up(Key2& k) {                            // true — отпускание забрать вместе с нажатием
    const bool ours = k.ours;
    k.down = false;
    k.ours = false;
    return ours;
}
// <<< KEY2
static Key2 g_key2;

// ---------- хук клавиатуры (F12, F10) ----------
// Только запоминает активное окно и отправляет сообщение своему окну: возвращается
// мгновенно, поэтому Windows не отключает хук по таймауту. Убийство идёт уже в WndProc.
static LRESULT CALLBACK KeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION) {
        const KBDLLHOOKSTRUCT* k = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
        if (k->vkCode == KILL2_VK && !(k->flags & LLKHF_INJECTED)) {
            if (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) {          // F10 приходит как системная клавиша
                if (Key2Down(g_key2, GetTickCount())) {
                    HWND w = GetForegroundWindow();
                    g_key2.ours = IsGameTarget(w);
                    if (g_key2.ours) PostMessageW(g_hwnd, WM_KILL, (WPARAM)w, 1);
                }
                if (g_key2.ours) return 1;
            } else if (Key2Up(g_key2)) {
                return 1;
            }
        }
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
        Key2Up(g_key2);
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

static bool Cat(wchar_t* dst, int cap, const wchar_t* s);   // определена ниже

// >>> INI (чистая логика без Win32: настройки игры в тексте ini и таблица параметров редактора; проверяется test_queue.cpp)
#define INI_CAP 8192                 // файлы настроек ~1,8 КБ; больше INI_CAP-1 байт — считаем нечитаемым

static char IniLow(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }
static bool IniEqA(const char* a, int an, const char* z) {        // кусок длиной an равен строке z (без учёта регистра)
    int i = 0;
    for (; i < an && z[i]; ++i) if (IniLow(a[i]) != IniLow(z[i])) return false;
    return i == an && !z[i];
}
static int IniLen(const char* s) { int n = 0; while (s[n]) ++n; return n; }

struct IniLine { int sec, secN, key, keyN, val, valN, next; bool isSec; };   // смещения в тексте
// Разбирает строку с позиции pos. keyN = 0 — не «ключ = значение». sec/secN переносятся от строки к строке.
static bool IniNext(const char* b, int n, int pos, IniLine* l) {
    if (pos >= n) return false;
    if (pos == 0 && n >= 3 && (unsigned char)b[0] == 0xEF && (unsigned char)b[1] == 0xBB && (unsigned char)b[2] == 0xBF) pos = 3;
    int e = pos;
    while (e < n && b[e] != '\n') ++e;
    l->next = e < n ? e + 1 : n;
    l->key = l->keyN = l->val = l->valN = 0;
    l->isSec = false;
    int a = pos, z = e;
    while (a < z && (b[a] == ' ' || b[a] == '\t')) ++a;
    while (z > a && (b[z - 1] == '\r' || b[z - 1] == ' ' || b[z - 1] == '\t')) --z;
    if (a >= z || b[a] == ';') return true;
    if (b[a] == '[') {
        int c = a + 1;
        while (c < z && b[c] != ']') ++c;
        l->sec = a + 1; l->secN = c - a - 1; l->isSec = true;
        return true;
    }
    int q = a;
    while (q < z && b[q] != '=') ++q;
    if (q >= z) return true;
    int k = q;
    while (k > a && (b[k - 1] == ' ' || b[k - 1] == '\t')) --k;
    int v = q + 1;
    while (v < z && (b[v] == ' ' || b[v] == '\t')) ++v;
    l->key = a; l->keyN = k - a; l->val = v; l->valN = z - v;
    return true;
}

static bool IniFind(const char* b, int n, const char* sec, const char* key, int* val, int* valN) {
    IniLine l;
    l.sec = 0; l.secN = 0;
    for (int p = 0; IniNext(b, n, p, &l); p = l.next)
        if (l.keyN && IniEqA(b + l.sec, l.secN, sec) && IniEqA(b + l.key, l.keyN, key)) { *val = l.val; *valN = l.valN; return true; }
    return false;
}

// Заменяет кусок [at, at+del) на ins (длиной insN); false — не помещается
static bool IniSplice(char* b, int* n, int cap, int at, int del, const char* ins, int insN) {
    const int nn = *n - del + insN;
    if (at < 0 || del < 0 || at + del > *n || nn >= cap) return false;
    if (insN > del) for (int i = *n - 1; i >= at + del; --i) b[i + insN - del] = b[i];
    else for (int i = at + del; i < *n; ++i) b[i + insN - del] = b[i];
    for (int i = 0; i < insN; ++i) b[at + i] = ins[i];
    *n = nn;
    return true;
}

// Ставит значение; нет ключа — дописывает в конец раздела; нет раздела — создаёт раздел в конце
static bool IniSet(char* b, int* n, int cap, const char* sec, const char* key, const char* v, int vn) {
    int at, len;
    if (IniFind(b, *n, sec, key, &at, &len)) return IniSplice(b, n, cap, at, len, v, vn);
    IniLine l;
    l.sec = 0; l.secN = 0;
    int after = -1;
    for (int p = 0; IniNext(b, *n, p, &l); p = l.next)
        if ((l.keyN || l.isSec) && IniEqA(b + l.sec, l.secN, sec)) after = l.next;
    char line[200];
    int k = 0;
    const int kn = IniLen(key), sn = IniLen(sec);
    if (kn + vn + sn + 16 > (int)sizeof(line)) return false;
    const bool needNl = (after < 0 ? *n : after) > 0 && b[(after < 0 ? *n : after) - 1] != '\n';
    if (needNl) { line[k++] = '\r'; line[k++] = '\n'; }
    if (after < 0) {
        line[k++] = '[';
        for (int i = 0; i < sn; ++i) line[k++] = sec[i];
        line[k++] = ']'; line[k++] = '\r'; line[k++] = '\n';
    }
    for (int i = 0; i < kn; ++i) line[k++] = key[i];
    line[k++] = ' '; line[k++] = '='; line[k++] = ' ';
    for (int i = 0; i < vn; ++i) line[k++] = v[i];
    line[k++] = '\r'; line[k++] = '\n';
    return IniSplice(b, n, cap, after < 0 ? *n : after, 0, line, k);
}

// Настройки, которые входят в шаблон графики: [Video], [Optimize], [Comeback]. Звук, интерфейс и видеокарта ([Info], [Audio],
// [UI], [VoiceChat], качество звука и масштаб интерфейса) при переключении не меняются и не сравниваются.
static bool IniSwitched(const char* sec, int secN, const char* key, int keyN) {
    if (IniEqA(sec, secN, "Video")) return !IniEqA(key, keyN, "SoundQuality");
    if (IniEqA(sec, secN, "Comeback")) return !IniEqA(key, keyN, "UIScale");
    return IniEqA(sec, secN, "Optimize");
}

// Длина числа без незначащих нулей дробной части («75.000000» = «75»); не число — длина как есть
static int IniNumLen(const char* s, int n) {
    int i = (n > 0 && s[0] == '-') ? 1 : 0, digits = 0, dot = -1;
    for (; i < n; ++i) {
        if (s[i] >= '0' && s[i] <= '9') ++digits;
        else if (s[i] == '.' && dot < 0) dot = i;
        else return n;
    }
    if (!digits || dot < 1 || s[dot - 1] < '0') return n;
    while (n > dot + 1 && s[n - 1] == '0') --n;
    return n == dot + 1 ? dot : n;
}
static bool IniValEq(const char* a, int an, const char* b, int bn) {
    an = IniNumLen(a, an); bn = IniNumLen(b, bn);
    if (an != bn) return false;
    for (int i = 0; i < an; ++i) if (IniLow(a[i]) != IniLow(b[i])) return false;
    return true;
}

// Копирует в s нули-терминированные имя раздела и ключ строки; false — слишком длинные
static bool IniNames(const char* b, const IniLine& l, char* sec, char* key) {
    if (l.secN >= 32 || l.keyN >= 64) return false;
    for (int i = 0; i < l.secN; ++i) sec[i] = b[l.sec + i];
    sec[l.secN] = 0;
    for (int i = 0; i < l.keyN; ++i) key[i] = b[l.key + i];
    key[l.keyN] = 0;
    return true;
}

// Все настройки шаблона tpl есть в game с теми же значениями (и их хотя бы одна)
static bool IniSameGfx(const char* game, int gn, const char* tpl, int tn) {
    IniLine l;
    l.sec = 0; l.secN = 0;
    int cnt = 0;
    char sec[32], key[64];
    for (int p = 0; IniNext(tpl, tn, p, &l); p = l.next) {
        if (!l.keyN || !IniSwitched(tpl + l.sec, l.secN, tpl + l.key, l.keyN)) continue;
        int at, len;
        if (!IniNames(tpl, l, sec, key) || !IniFind(game, gn, sec, key, &at, &len)) return false;
        if (!IniValEq(game + at, len, tpl + l.val, l.valN)) return false;
        ++cnt;
    }
    return cnt > 0;
}

// Переносит настройки графики из tpl в dst; остальное в dst не трогает. false — переносить нечего или не помещается
static bool IniMergeGfx(char* dst, int* dn, int cap, const char* tpl, int tn) {
    IniLine l;
    l.sec = 0; l.secN = 0;
    int cnt = 0;
    char sec[32], key[64];
    for (int p = 0; IniNext(tpl, tn, p, &l); p = l.next) {
        if (!l.keyN || !IniSwitched(tpl + l.sec, l.secN, tpl + l.key, l.keyN) || !IniNames(tpl, l, sec, key)) continue;
        int at, len;
        ++cnt;
        if (IniFind(dst, *dn, sec, key, &at, &len) && IniValEq(dst + at, len, tpl + l.val, l.valN)) continue;
        if (!IniSet(dst, dn, cap, sec, key, tpl + l.val, l.valN)) return false;
    }
    return cnt > 0;
}

// ---- таблица параметров редактора ----
#define GP_VIDEO 0
#define GP_OPT   1
#define GP_FUNC  2
#define GP_SOUND 3
#define GP_UI    4
#define GP_PAGES 5
#define K_SW     0       // переключатель 0/1
#define K_SL     1       // ползунок
#define K_SLI    2       // ползунок, у которого слева большее число (0 в файле — лучшее качество)
#define K_CH     3       // выбор из списка (значение = номер варианта)
#define K_RES    4       // размер окна: RenderWid и RenderHei
#define K_RO     5       // только просмотр
#define F_INT    0       // целое
#define F_FLT    1       // целое в виде «75.000000»
#define F_PCT    2       // доля: «1.000000» показывается как 100 %

struct GParam {
    unsigned char page, kind, fmt, guess;            // guess = 1: назначение или диапазон — по названию ключа, не проверено
    const char* sec; const char* key;
    short mn, mx, step;
    const wchar_t* name; const wchar_t* opts; const wchar_t* desc;
};

#define V_ "Video"
#define O_ "Optimize"
#define C_ "Comeback"
#define A_ "Audio"
#define U_ "UI"
#define H_ "VoiceChat"
#define ON_(pg, s, k, g, nm, ds) { pg, K_SW, F_INT, g, s, k, 0, 1, 1, nm, L"", ds }
static const GParam GPARAMS[] = {
    // ----- видео -----
    { GP_VIDEO, K_SL, F_INT, 1, V_, "Level", 0, 4, 1, L"Общее качество", L"", L"Верхний ползунок «Качество» в настройках игры: общий уровень графики. Чем больше, тем красивее и тяжелее." },
    { GP_VIDEO, K_RES, F_INT, 0, V_, "RenderWid", 0, 0, 1, L"Размер изображения", L"", L"Разрешение окна игры. Меньше — легче для видеокарты и меньше окно на экране." },
    { GP_VIDEO, K_CH, F_INT, 0, V_, "FullScreen", 0, 1, 1, L"Режим окна", L"В окне|Весь экран", L"«В окне» нужно для нескольких клиентов: полный экран мешает переключаться между окнами." },
    { GP_VIDEO, K_SW, F_INT, 0, V_, "WideScreen", 0, 1, 1, L"HD 16:9", L"", L"Широкоформатное изображение под экран 16:9." },
    { GP_VIDEO, K_SW, F_INT, 0, V_, "ScaleUI", 0, 1, 1, L"Масштаб", L"", L"Галочка «Масштаб» в строке «Дисплей»: растягивает интерфейс под размер изображения." },
    { GP_VIDEO, K_SL, F_INT, 1, V_, "Gamma", 0, 100, 5, L"Яркость", L"", L"Ползунок «Яркость». На скорость почти не влияет. Диапазон значений не проверен." },
    { GP_VIDEO, K_SLI, F_INT, 0, V_, "TexDetail", 0, 2, 1, L"Текстуры", L"", L"Чёткость поверхностей. Вправо — качественнее (в файле это 0). Низкое качество экономит память." },
    { GP_VIDEO, K_SL, F_INT, 0, V_, "Sight", 0, 4, 1, L"Дистанция", L"", L"Дальность прорисовки мира. Сильно влияет на память и процессор." },
    { GP_VIDEO, K_SL, F_INT, 0, V_, "WaterEffect", 0, 2, 1, L"Вода", L"", L"Качество воды: от простой поверхности до волн." },
    { GP_VIDEO, K_CH, F_INT, 1, V_, "AdvancedWaterUD", 0, 1, 1, L"Отражения", L"Закрыть|Открыть", L"Отражения на воде. Заметно нагружают видеокарту." },
    { GP_VIDEO, K_SL, F_INT, 0, V_, "TreeDetail", 0, 4, 1, L"Деревья", L"", L"Детализация деревьев. Меньше — быстрее в лесах и городах." },
    { GP_VIDEO, K_SL, F_INT, 0, V_, "GrassDetail", 0, 4, 1, L"Растения", L"", L"Количество травы и мелких растений." },
    { GP_VIDEO, K_SL, F_INT, 0, V_, "CloudDetail", 0, 4, 1, L"Облака", L"", L"Детализация облаков." },
    { GP_VIDEO, K_CH, F_INT, 0, V_, "SimpleTerrain", 0, 1, 1, L"Местность", L"Подробная|Простая", L"Простая местность быстрее: меньше деталей рельефа." },
    { GP_VIDEO, K_SW, F_INT, 0, V_, "Shadow", 0, 1, 1, L"Тени", L"", L"Тени персонажей и объектов. Дорогой эффект, на слабом ПК лучше выключить." },
    ON_(GP_VIDEO, V_, "FullGlow", 1, L"Дин. свет", L"Свечение и динамическое освещение. Нагружает видеокарту."),
    ON_(GP_VIDEO, V_, "SpaceWarp", 0, L"Искажения", L"Искажение пространства от умений и эффектов."),
    ON_(GP_VIDEO, V_, "SunFlare", 0, L"Блики", L"Солнечные блики на экране."),
    ON_(GP_VIDEO, V_, "MipMapBias", 1, L"Чёткость", L"Более резкие текстуры вдали."),
    ON_(GP_VIDEO, V_, "VerticalSync", 0, L"Вертикальная синхронизация", L"Ограничивает кадры частотой экрана: нет разрывов картинки и меньше греется ПК, но возможна задержка."),
    // ----- оптимизация -----
    ON_(GP_OPT, O_, "AutoModelSimplify", 0, L"Автоматическая оптимизация", L"Игра сама упрощает модели, когда кадров не хватает."),
    { GP_OPT, K_CH, F_INT, 0, O_, "SimplifyMode", 0, 4, 1, L"Как показывать игроков", L"Шаблон по умолчанию|Скрытие лица|Простой шаблон|Только важные|Только свои шаблоны", L"Переключатель на вкладке «Шаблон» окна «Оптимизация». «Только важные» — самый лёгкий вариант в толпе." },
    ON_(GP_OPT, O_, "ExcludeHost", 0, L"Настройки не влияют на вас", L"Ваш персонаж и его эффекты видны полностью, даже если у остальных они скрыты."),
    ON_(GP_OPT, O_, "HidePlayerCast", 0, L"Скрыть проклятия: игроки", L"Не показывать эффект произнесения умения у игроков."),
    ON_(GP_OPT, O_, "HideNPCCast", 0, L"Скрыть проклятия: NPC", L"Не показывать эффект произнесения умения у монстров и NPC."),
    ON_(GP_OPT, O_, "HidePlayerAttack", 0, L"Скрыть атаки: игроки", L"Не показывать эффекты атак игроков."),
    ON_(GP_OPT, O_, "HideNPCAttack", 0, L"Скрыть атаки: NPC", L"Не показывать эффекты атак монстров и NPC."),
    ON_(GP_OPT, O_, "HidePlayerFly", 0, L"Скрыть эффект полёта: игроки", L"Не показывать эффекты полёта игроков."),
    ON_(GP_OPT, O_, "HideNPCFly", 0, L"Скрыть эффект полёта: NPC", L"Не показывать эффекты полёта монстров и NPC."),
    ON_(GP_OPT, O_, "HidePlayerHit", 0, L"Скрыть удары: игроки", L"Не показывать эффекты попаданий по игрокам."),
    ON_(GP_OPT, O_, "HideNPCHit", 0, L"Скрыть удары: NPC", L"Не показывать эффекты попаданий по монстрам и NPC."),
    ON_(GP_OPT, O_, "HidePlayerState", 0, L"Скрыть состояния: игроки", L"Не показывать эффекты баффов и дебаффов на игроках."),
    ON_(GP_OPT, O_, "HideNPCState", 0, L"Скрыть состояния: NPC", L"Не показывать эффекты баффов и дебаффов на монстрах и NPC."),
    ON_(GP_OPT, O_, "HideWeaponStone", 0, L"Скрыть инкрустацию оружия", L"Не показывать свечение камней в оружии."),
    ON_(GP_OPT, O_, "HideArmorStone", 0, L"Скрыть инкрустацию брони", L"Не показывать свечение камней в броне."),
    ON_(GP_OPT, O_, "HideSuite", 0, L"Скрыть эффект комплекта", L"Не показывать эффект полного комплекта одежды."),
    ON_(GP_OPT, O_, "HideFace", 1, L"Скрыть лица", L"Служебный ключ режима «Скрытие лица»: упрощает лица персонажей."),
    ON_(GP_OPT, O_, "HideEquipment", 1, L"Скрыть снаряжение", L"Не прорисовывать снаряжение других персонажей."),
    ON_(GP_OPT, O_, "HideCustomize", 1, L"Скрыть чужую внешность", L"Не показывать настройки внешности других персонажей."),
    ON_(GP_OPT, O_, "UseSimpleModel", 1, L"Простые модели", L"Служебный ключ режима «Простой шаблон»: упрощённые модели персонажей."),
    ON_(GP_OPT, O_, "ImportantMode", 1, L"Режим важных игроков", L"Служебный ключ режима «Только важные игроки»."),
    { GP_OPT, K_RO, F_INT, 1, O_, "ImportantFlags", 0, 0, 1, L"Кто считается важным", L"", L"Служебное число (набор признаков), его меняет сама игра. Изменить можно только в Блокноте." },
    // ----- функции Comeback -----
    ON_(GP_FUNC, C_, "RenderNoFocus", 0, L"Разморозка окна", L"Окно продолжает рисоваться, когда оно не активно. С несколькими окнами заметно нагружает ПК."),
    ON_(GP_FUNC, C_, "ShowPlayerTargetHP", 0, L"ХП персонажей", L"Показывать здоровье выбранного персонажа."),
    ON_(GP_FUNC, C_, "ShowPlayerTargetOfTargetHP", 0, L"ХП таргет цели", L"Показывать здоровье цели вашей цели."),
    ON_(GP_FUNC, C_, "EnableNoZoom", 0, L"Бесконечный зум", L"Камеру можно отдалять без обычного ограничения."),
    ON_(GP_FUNC, C_, "HideElfOrSpriteRender", 0, L"Отключить джиннов", L"Не показывать джиннов."),
    ON_(GP_FUNC, C_, "HideTreeRender", 0, L"Отключить деревья", L"Не рисовать деревья."),
    ON_(GP_FUNC, C_, "HideGrassRender", 0, L"Отключить траву", L"Не рисовать траву."),
    ON_(GP_FUNC, C_, "HideQuestLightRender", 0, L"Отключить подсветку мобов и ресурсов", L"Убирает подсветку заданий над монстрами и ресурсами."),
    ON_(GP_FUNC, C_, "EnableDarkProfImgWhenTeamMemberExceedDist", 0, L"Индикация расстояния в отряде", L"Затемнять значок члена отряда, когда он дальше заданного расстояния."),
    { GP_FUNC, K_SL, F_FLT, 1, C_, "MaxTeamMemberDistLightProfImg", 0, 200, 5, L"Расстояние для индикации", L"", L"С какого расстояния значок члена отряда темнеет. Диапазон не проверен." },
    ON_(GP_FUNC, C_, "HidePetRender", 0, L"Скрыть питомцев", L"Не показывать питомцев."),
    ON_(GP_FUNC, C_, "SaveAutoHPMP", 1, L"Сохранение сферы алхимика", L"Запоминает включённую сферу алхимика (авто HP/MP)."),
    ON_(GP_FUNC, C_, "HideFashionWeaponRender", 0, L"Скрыть стили оружия других", L"Не показывать стили оружия других игроков."),
    ON_(GP_FUNC, C_, "HideSelfFashionWeapon", 0, L"Скрыть свой стиль оружия", L"Не показывать стиль оружия своего персонажа."),
    ON_(GP_FUNC, C_, "HideSelfWings", 0, L"Отключить свой полёт", L"Не показывать крылья и средство полёта своего персонажа."),
    ON_(GP_FUNC, C_, "HideOtherWings", 0, L"Отключить полёт других", L"Не показывать крылья и средства полёта других игроков."),
    ON_(GP_FUNC, C_, "SaveFlyHeight", 0, L"Запоминать высоту полёта", L"Помнить последнюю высоту полёта."),
    ON_(GP_FUNC, C_, "HideCats", 0, L"Отключить котов", L"Не показывать котов."),
    { GP_FUNC, K_SL, F_FLT, 1, C_, "NameRenderDist", 0, 200, 5, L"Дальность прорисовки ников", L"", L"Ползунок «Расстояние» для ников: 0 — крайнее левое положение. Диапазон не проверен." },
    ON_(GP_FUNC, C_, "TeammainLockDragDrop", 1, L"Закрепить окно отряда", L"Запрещает перетаскивать окно отряда мышью."),
    { GP_FUNC, K_CH, F_INT, 1, C_, "ItemIconMode", 0, 2, 1, L"Иконки предметов", L"По полу|Мужские|Женские", L"Какие картинки предметов показывать в инвентаре." },
    ON_(GP_FUNC, C_, "AutoAttackAfterSkillCast", 1, L"Автоатака после умения", L"После применения умения персонаж продолжает обычную атаку."),
    // ----- звук (не переключается вместе с графикой) -----
    { GP_SOUND, K_SL, F_INT, 0, A_, "MusicVol", 0, 100, 5, L"Музыка", L"", L"Громкость музыки." },
    { GP_SOUND, K_SL, F_INT, 0, A_, "SoundVol", 0, 100, 5, L"Эффекты", L"", L"Громкость звуков игры." },
    { GP_SOUND, K_SL, F_INT, 0, V_, "SoundQuality", 0, 2, 1, L"Качество звука", L"", L"Ползунок «Качество» в блоке звука. Вправо — лучше." },
    { GP_SOUND, K_SL, F_INT, 1, H_, "BroadcastMode", 0, 2, 1, L"Голосовой чат: режим", L"", L"Режим передачи голоса." },
    { GP_SOUND, K_RO, F_INT, 1, H_, "RecorderDevice", 0, 0, 1, L"Микрофон", L"", L"Устройство записи для голосового чата. Изменить можно только в Блокноте." },
    { GP_SOUND, K_RO, F_INT, 1, H_, "PlaybackDevice", 0, 0, 1, L"Устройство вывода", L"", L"Устройство воспроизведения голосового чата. Изменить можно только в Блокноте." },
    { GP_SOUND, K_SL, F_PCT, 1, H_, "RecorderVolume", 0, 200, 10, L"Громкость микрофона, %", L"", L"Усиление микрофона в голосовом чате. 100 — без изменений." },
    { GP_SOUND, K_SL, F_PCT, 1, H_, "PlaybackVolume", 0, 200, 10, L"Громкость голосов, %", L"", L"Громкость чужих голосов. 100 — без изменений." },
    ON_(GP_SOUND, H_, "VoiceAutoConnect", 1, L"Подключать голос сам", L"Подключаться к голосовому чату автоматически."),
    // ----- интерфейс (не переключается вместе с графикой) -----
    { GP_UI, K_CH, F_INT, 0, U_, "Theme", 0, 2, 1, L"Интерфейс", L"1.4.6+|1.5.3+|KMSH", L"Внешний вид интерфейса. После смены вернитесь к выбору персонажа и зайдите снова." },
    { GP_UI, K_SL, F_INT, 1, C_, "UIScale", 0, 100, 5, L"Масштаб интерфейса", L"", L"Ползунок «Масштаб интерфейса» на вкладке «Интерфейс». Диапазон не проверен." },
    ON_(GP_UI, U_, "SkipSelectTransmitMap", 1, L"Без карты при телепорте", L"Не открывать выбор точки на карте при телепортации."),
};
#define GP_COUNT ((int)(sizeof(GPARAMS) / sizeof(GPARAMS[0])))

static const short GP_RES[][2] = { {800,600}, {1024,768}, {1152,864}, {1280,720}, {1280,800}, {1280,1024}, {1366,768},
                                   {1440,900}, {1600,900}, {1680,1050}, {1920,1080} };
#define GP_RES_N ((int)(sizeof(GP_RES) / sizeof(GP_RES[0])))

// Номера параметров вкладки page; возвращает число
static int GpPage(int page, int* out) {
    int n = 0;
    for (int i = 0; i < GP_COUNT; ++i) if (GPARAMS[i].page == page) out[n++] = i;
    return n;
}

// Число из значения: «12», «-1», «75.000000»; F_PCT — в сотых. false — не число
static bool GpParse(const char* s, int n, int fmt, int* v) {
    int i = 0, sign = 1;
    long long r = 0;
    if (n > 0 && s[0] == '-') { sign = -1; i = 1; }
    const int start = i;
    for (; i < n && s[i] >= '0' && s[i] <= '9'; ++i) { r = r * 10 + (s[i] - '0'); if (r > 2147483647LL) return false; }
    if (i == start) return false;
    if (fmt == F_PCT) r *= 100;
    if (i < n) {
        if (s[i] != '.') return false;
        ++i;
        for (int d = 0; i < n; ++i, ++d) {
            if (s[i] < '0' || s[i] > '9') return false;
            if (fmt == F_PCT && d < 2) r += (s[i] - '0') * (d == 0 ? 10 : 1);
        }
    }
    if (r > 2147483647LL) return false;
    *v = sign * (int)r;
    return true;
}

static int GpNum(char* out, int v) {                        // десятичное число, возвращает длину
    char t[12];
    int k = 0, n = 0;
    unsigned u = v < 0 ? (unsigned)(-(v + 1)) + 1u : (unsigned)v;
    do { t[k++] = (char)('0' + u % 10); u /= 10; } while (u);
    if (v < 0) out[n++] = '-';
    while (k) out[n++] = t[--k];
    return n;
}

static int GpFormat(char* out, int fmt, int v) {            // out не меньше 24 байт
    if (fmt == F_PCT) {
        if (v < 0) v = 0;
        int n = GpNum(out, v / 100);
        out[n++] = '.'; out[n++] = (char)('0' + v / 10 % 10); out[n++] = (char)('0' + v % 10);
        for (int i = 0; i < 4; ++i) out[n++] = '0';
        return n;
    }
    int n = GpNum(out, v);
    if (fmt == F_FLT) { out[n++] = '.'; for (int i = 0; i < 6; ++i) out[n++] = '0'; }
    return n;
}

static bool GpGet(const GParam& p, const char* key, const char* b, int n, int* v) {
    int at, len;
    return IniFind(b, n, p.sec, key, &at, &len) && GpParse(b + at, len, p.fmt, v);
}

static bool GpPut(const GParam& p, const char* key, char* b, int* n, int cap, int v) {
    char t[24];
    const int len = GpFormat(t, p.fmt, v);
    return IniSet(b, n, cap, p.sec, key, t, len);
}

// Текущий размер из списка; -1 — своего размера в списке нет или ключей нет
static int GpResIndex(int w, int h) {
    for (int i = 0; i < GP_RES_N; ++i) if (GP_RES[i][0] == w && GP_RES[i][1] == h) return i;
    return -1;
}

// Значение ползунка по положению x на дорожке шириной w (для K_SLI шкала перевёрнута), с учётом шага и границ
static int GpSlide(const GParam& p, int x, int w) {
    if (w < 1) w = 1;
    if (x < 0) x = 0;
    if (x > w) x = w;
    const int steps = (p.mx - p.mn) / (p.step > 0 ? p.step : 1);
    int k = (x * steps + w / 2) / w;
    if (p.kind == K_SLI) k = steps - k;
    return p.mn + k * p.step;
}

// Положение ручки 0..w для значения v (значение вне диапазона прижимается к краю, в файле не меняется)
static int GpKnob(const GParam& p, int v, int w) {
    if (v < p.mn) v = p.mn;
    if (v > p.mx) v = p.mx;
    int x = p.mx > p.mn ? (int)((long long)(v - p.mn) * w / (p.mx - p.mn)) : 0;
    return p.kind == K_SLI ? w - x : x;
}

// Вариант номер idx из «a|b|c»; false — нет такого
static bool GpOpt(const wchar_t* opts, int idx, wchar_t* out, int cap) {
    out[0] = 0;
    if (idx < 0) return false;
    for (; idx > 0; --idx) {
        while (*opts && *opts != L'|') ++opts;
        if (!*opts) return false;
        ++opts;
    }
    int k = 0;
    while (*opts && *opts != L'|' && k < cap - 1) out[k++] = *opts++;
    out[k] = 0;
    return k > 0;
}
// <<< INI

// ---------- переключение графики (F11) ----------
// >>> GFX (файлы настроек графики; проверяется test_queue.cpp на поддельной файловой системе)
static char g_ib1[INI_CAP], g_ib2[INI_CAP];          // статические: в простое только прочитанные страницы, потом обрезаются

static bool IsDir(const wchar_t* p) {
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

// Читает файл целиком; -1 — нет, не читается или не помещается в INI_CAP-1
static int ReadSmall(const wchar_t* path, char* buf) {
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return -1;
    int n = 0;
    for (;;) {
        DWORD got = 0;
        if (!ReadFile(h, buf + n, (DWORD)(INI_CAP - n), &got, NULL)) { n = -1; break; }
        if (!got) break;
        n += (int)got;
        if (n >= INI_CAP) { n = -1; break; }
    }
    CloseHandle(h);
    return n;
}

// Записывает файл через временный (при сбое прежний остаётся цел); «только чтение» снимается и возвращается
static bool WriteAtomic(const wchar_t* path, const char* data, int len) {
    wchar_t tmp[MAX_PATH + 8];
    CopyStr(tmp, path, MAX_PATH);
    if (!Cat(tmp, MAX_PATH + 8, L".tmp")) return false;
    HANDLE h = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD w = 0;
    bool ok = WriteFile(h, data, (DWORD)len, &w, NULL) && w == (DWORD)len;
    CloseHandle(h);
    if (ok) {
        const DWORD at = GetFileAttributesW(path);
        const bool ro = (at != INVALID_FILE_ATTRIBUTES) && (at & FILE_ATTRIBUTE_READONLY);
        if (ro) SetFileAttributesW(path, at & ~(DWORD)FILE_ATTRIBUTE_READONLY);
        ok = MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING) != 0;
        if (ro) SetFileAttributesW(path, at);
    }
    if (!ok) DeleteFileW(tmp);
    return ok;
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

// Отличаются ли настройки графики шаблона на диске от встроенного: 1 — стандартный, 0 — изменён, -1 — не читается
static int TemplateState(const wchar_t* dir, bool minimal) {
    wchar_t p[MAX_PATH];
    if (!MakePath(p, dir, minimal ? F_MIN : F_USUAL)) return -1;
    const int n = ReadSmall(p, g_ib1);
    if (n < 0) return -1;
    const char* d = minimal ? INI_MIN : INI_USUAL;
    const int dn = minimal ? (int)(sizeof(INI_MIN) - 1) : (int)(sizeof(INI_USUAL) - 1);
    return IniSameGfx(g_ib1, n, d, dn) && IniSameGfx(d, dn, g_ib1, n) ? 1 : 0;
}

// Заменяет шаблон встроенным
static bool ResetTemplate(const wchar_t* dir, bool minimal) {
    wchar_t p[MAX_PATH];
    if (!MakePath(p, dir, minimal ? F_MIN : F_USUAL)) return false;
    return WriteAtomic(p, minimal ? INI_MIN : INI_USUAL,
                       minimal ? (int)(sizeof(INI_MIN) - 1) : (int)(sizeof(INI_USUAL) - 1));
}

// «Взять из игры»: шаблон становится копией нынешнего файла игры
static bool TemplateFromGame(const wchar_t* dir, bool minimal) {
    wchar_t cur[MAX_PATH], p[MAX_PATH];
    if (!MakePath(cur, dir, F_CUR) || !MakePath(p, dir, minimal ? F_MIN : F_USUAL)) return false;
    const int n = ReadSmall(cur, g_ib1);
    return n > 0 && WriteAtomic(p, g_ib1, n);
}

// Ставит графику из шаблона: в файле игры меняются только настройки графики; видеокарта, звук и интерфейс остаются.
// Файла игры нет — копируется весь шаблон.
static bool ApplyGfx(bool minimal) {
    wchar_t cur[MAX_PATH], src[MAX_PATH];
    if (!MakePath(cur, g_dir, F_CUR) || !MakePath(src, g_dir, minimal ? F_MIN : F_USUAL)) return false;
    const int tn = ReadSmall(src, g_ib2);
    if (tn <= 0) return false;
    if (GetFileAttributesW(cur) == INVALID_FILE_ATTRIBUTES) {
        const DWORD e = GetLastError();
        return (e == ERROR_FILE_NOT_FOUND) && WriteAtomic(cur, g_ib2, tn);
    }
    int n = ReadSmall(cur, g_ib1);
    return n > 0 && IniMergeGfx(g_ib1, &n, INI_CAP, g_ib2, tn) && WriteAtomic(cur, g_ib1, n);
}

// Какая графика сейчас в SystemSettings.ini: сравниваются только настройки графики (см. IniSwitched). Эталон — шаблоны
// НА ДИСКЕ; отсутствующий шаблон создаётся из встроенного в exe.
// 1 — минимальная, 2 — обычная, 3 — пользовательская (не совпала ни с одним), 0 — рабочего файла нет, -1 — не прочитался.
static int ReadGfx() {
    wchar_t cur[MAX_PATH], t[MAX_PATH];
    EnsureTemplates(g_dir);
    if (!MakePath(cur, g_dir, F_CUR)) return 0;
    if (GetFileAttributesW(cur) == INVALID_FILE_ATTRIBUTES) {
        const DWORD e = GetLastError();
        return (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) ? 0 : -1;
    }
    const int n = ReadSmall(cur, g_ib1);
    if (n < 0) return -1;
    const int mn = MakePath(t, g_dir, F_MIN) ? ReadSmall(t, g_ib2) : -1;
    if (mn >= 0 && IniSameGfx(g_ib1, n, g_ib2, mn)) return 1;
    const int us = MakePath(t, g_dir, F_USUAL) ? ReadSmall(t, g_ib2) : -1;
    if (us >= 0 && IniSameGfx(g_ib1, n, g_ib2, us)) return 2;
    return (mn >= 0 && us >= 0) ? 3 : -1;
}

static int g_gfxKnown;          // последнее достоверное состояние (0 — ещё не было)
static int g_gfxShown;          // состояние, записанное в подсказку значка

// То же, но если файл на миг занят или не читается — последнее достоверное состояние
static int DetectGfx() {
    const int s = ReadGfx();
    if (s >= 0) g_gfxKnown = s;
    return g_gfxKnown;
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
    g_gfxShown = DetectGfx();
    const wchar_t* t = (g_gfxShown == 1) ? L"pw_tool: графика — минимальная"
                     : (g_gfxShown == 2) ? L"pw_tool: графика — обычная"
                     : (g_gfxShown == 3) ? L"pw_tool: графика — пользовательская"
                                         : L"pw_tool: файл настроек графики не читается";
    CopyStr(g_nid.szTip, t, (int)(sizeof(g_nid.szTip) / sizeof(g_nid.szTip[0])));
}

// Перечитывает файл и обновляет значок, только если состояние изменилось (игра или пользователь поменяли файлы)
static void SyncTip() {
    if (DetectGfx() == g_gfxShown) return;
    RefreshTip();
    TrayNotify(NIM_MODIFY);
}

// <<< GFX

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
static void ShowToast(const wchar_t* text, UINT ms = 2500);

static void ToggleGraphics() {
    EnsureTemplates(g_dir);                       // если шаблонов нет — создаём
    const int to = (DetectGfx() == 1) ? 2 : 1;    // сейчас «минимум» -> обычная, иначе -> минимум
    const bool ok = ApplyGfx(to == 1);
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

// Ставит графику «минимум» (не переключает: если уже минимум — ничего не копирует). Вызывается перед запуском окон
// из очереди, если включена галочка «Минимум графики перед запуском». Обратно «обычную» программа не возвращает.
static bool SetMinGraphics() {
    EnsureTemplates(g_dir);
    if (ReadGfx() == 1) return true;              // только по свежему чтению
    if (!ApplyGfx(true)) {
        LogMsg("launch: could not set minimal graphics");
        return false;
    }
    RefreshTip();
    TrayNotify(NIM_MODIFY);
    return true;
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
    int mingfx;              // галочка «Минимум графики перед запуском» в окне настроек
    int marks;               // галочка «Отмечать запущенные и закрытые окна» в окне настроек
    int expand;              // галочка «Раскрывать пачки в верхнем меню» в окне настроек
    int nodup;               // галочка «Не запускать уже запущенный аккаунт» в окне настроек
    int nameMode;            // подпись аккаунтов в трее (0..2) в окне настроек
    int requeue;             // закрытые по F10: 1 — в начало очереди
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

    const bool theme = di->CtlID >= IDC_TH_SYS && di->CtlID <= IDC_TH_LIGHT;
    if (theme || di->CtlID == IDC_MINGFX || di->CtlID == IDC_MARKS || di->CtlID == IDC_EXPAND || di->CtlID == IDC_NODUP) {                              // переключатель темы или галочка: скруглённый квадрат
        HBRUSH b = CreateSolidBrush(CL_BG);
        FillRect(dc, &rc, b);
        DeleteObject(b);
        const int S = 14;
        int bx = rc.left + 2;
        int by = (rc.top + rc.bottom - S) / 2 + 1;                         // по центру строки текста (+1: буквы визуально чуть ниже)
        bool on = theme ? (int)(di->CtlID - IDC_TH_SYS) == c->sel : (di->CtlID == IDC_MARKS ? c->marks != 0 : di->CtlID == IDC_EXPAND ? c->expand != 0 : di->CtlID == IDC_NODUP ? c->nodup != 0 : c->mingfx != 0);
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
#define TOAST_MARGIN  12
static const wchar_t TOAST_CLASS[] = L"pw_tool_toast";
static HWND     g_toast;
static HFONT    g_toastFont;
static bool     g_toastDark, g_toastReg;
static wchar_t  g_toastText[640];       // сводка запуска — несколько строк
static WNDCLASSW g_twc;

static void ToastLayout() {
    HDC dc = GetDC(g_toast);
    HGDIOBJ of = SelectObject(dc, g_toastFont);
    SIZE sz;
    sz.cx = 0;
    sz.cy = 0;
    RECT m;
    m.left = 0; m.top = 0; m.right = 0; m.bottom = 0;
    DrawTextW(dc, g_toastText, -1, &m, DT_CALCRECT | DT_LEFT | DT_NOPREFIX);   // учитывает переводы строк
    sz.cx = m.right;
    sz.cy = m.bottom;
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
        RECT m;
        m.left = 0; m.top = 0; m.right = 0; m.bottom = 0;
        DrawTextW(dc, g_toastText, -1, &m, DT_CALCRECT | DT_LEFT | DT_NOPREFIX);
        tr.top = (rc.bottom - m.bottom) / 2;                     // по центру по высоте
        DrawTextW(dc, g_toastText, -1, &tr, DT_LEFT | DT_NOPREFIX);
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

static void ShowToast(const wchar_t* text, UINT ms) {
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
    SetTimer(g_toast, TIMER_TOAST, ms, NULL);   // повторный показ только обновляет текст и продлевает время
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
#define LA_NICK_LEN   24         // ник персонажа (role:) до 23 символов
#define NICK_W        64         // рабочий буфер для перекодировки ника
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
struct Acc { wchar_t login[LA_LOGIN_LEN]; wchar_t file[LA_FILE_LEN]; unsigned char single; wchar_t nick[LA_NICK_LEN]; unsigned char lock; };   // lock = 1: логин и ник не обновляются поиском батников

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
static bool g_minGfx;                  // перед запуском окон сама ставить графику «минимум» (обратно не возвращает)
static int  g_launchMode;              // режим запуска: 0 — ручной (сразу), 1 — очередь (всё встаёт в конец одной очереди)
static int  g_maxOpen;                 // макс. одновременно открытых окон (умный запуск и очередь); 0 — как размер пачки
static unsigned char g_lqTag[MAX_ACC]; // у записи очереди: 0 — отдельное окно, k+1 — окно из пачки k
static bool g_lqHold;                  // очередь на паузе (таймер остановлен)
static int  g_nameMode;                // подпись аккаунта в трее: 0 — ник, если нет — логин; 1 — только логин; 2 — ник (логин)
static bool g_noDup = true;            // не запускать аккаунт, клиент которого уже есть (сравнение по логину)
static bool g_requeueFront;            // умный запуск: закрытый по F10 аккаунт встаёт в начало очереди (иначе в конец)
static bool g_inGame[MAX_ACC];         // клиент аккаунта сейчас открыт (заполняется при открытии меню трея)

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

// Сколько окон игры может быть открыто одновременно при умном запуске и в режиме «очередь»; 0 в настройке — как размер пачки
static int MaxOpen() { return g_maxOpen >= 1 ? (g_maxOpen > MAX_BATCH_N ? MAX_BATCH_N : g_maxOpen) : PerB(); }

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
    for (int i = 0; i < LA_NICK_LEN; ++i) d.nick[i] = s.nick[i];
    d.single = s.single;
    d.lock = s.lock;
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

// ---- ники: перекодировка ----
// cmd.exe читает батник по OEM-кодовой странице (у русской Windows cp866), поэтому в командной строке игры ник из батника,
// сохранённого в cp1251 или UTF-8, приходит искажённым. Восстановление: символы строки возвращаются в байты (по cp866 или cp1251,
// как читал cmd), байты читаются как UTF-8 / cp1251 / cp866; выбирается вариант без «мусорных» символов. Таблицы встроены
// (без Win32), чтобы не зависеть от кодовой страницы системы.
static const unsigned short CP866_B0[48] = {
    0x2591,0x2592,0x2593,0x2502,0x2524,0x2561,0x2562,0x2556,0x2555,0x2563,0x2551,0x2557,0x255D,0x255C,0x255B,0x2510,
    0x2514,0x2534,0x252C,0x251C,0x2500,0x253C,0x255E,0x255F,0x255A,0x2554,0x2569,0x2566,0x2560,0x2550,0x256C,0x2567,
    0x2568,0x2564,0x2565,0x2559,0x2558,0x2552,0x2553,0x256B,0x256A,0x2518,0x250C,0x2588,0x2584,0x258C,0x2590,0x2580 };
static const unsigned short CP866_F0[16] = {
    0x0401,0x0451,0x0404,0x0454,0x0407,0x0457,0x040E,0x045E,0x00B0,0x2219,0x00B7,0x221A,0x2116,0x00A4,0x25A0,0x00A0 };
static const unsigned short CP1251_80[64] = {
    0x0402,0x0403,0x201A,0x0453,0x201E,0x2026,0x2020,0x2021,0x20AC,0x2030,0x0409,0x2039,0x040A,0x040C,0x040B,0x040F,
    0x0452,0x2018,0x2019,0x201C,0x201D,0x2022,0x2013,0x2014,0xFFFD,0x2122,0x0459,0x203A,0x045A,0x045C,0x045B,0x045F,
    0x00A0,0x040E,0x045E,0x0408,0x00A4,0x0490,0x00A6,0x00A7,0x0401,0x00A9,0x0404,0x00AB,0x00AC,0x00AD,0x00AE,0x0407,
    0x00B0,0x00B1,0x0406,0x0456,0x0491,0x00B5,0x00B6,0x00B7,0x0451,0x2116,0x0454,0x00BB,0x0458,0x0405,0x0455,0x0457 };

static wchar_t Cp866ToW(unsigned char b) {
    if (b < 0x80) return (wchar_t)b;
    if (b < 0xB0) return (wchar_t)(0x0410 + (b - 0x80));
    if (b < 0xE0) return (wchar_t)CP866_B0[b - 0xB0];
    if (b < 0xF0) return (wchar_t)(0x0440 + (b - 0xE0));
    return (wchar_t)CP866_F0[b - 0xF0];
}

static wchar_t Cp1251ToW(unsigned char b) {
    if (b < 0x80) return (wchar_t)b;
    if (b < 0xC0) return (wchar_t)CP1251_80[b - 0x80];
    return (wchar_t)(0x0410 + (b - 0xC0));
}

static int WToByte(wchar_t c, bool cp866) {                 // обратное отображение; -1 — символа нет в кодовой странице
    if (c < 0x80) return (int)c;
    if (c == 0xFFFD) return -1;
    for (int b = 0x80; b < 0x100; ++b)
        if ((cp866 ? Cp866ToW((unsigned char)b) : Cp1251ToW((unsigned char)b)) == c) return b;
    return -1;
}

// Строгий UTF-8 (только символы до U+FFFF) в wchar_t; длина или -1, если байты не UTF-8
static int Utf8ToW(const unsigned char* b, int n, wchar_t* out, int cap) {
    int k = 0;
    for (int i = 0; i < n;) {
        unsigned c = b[i], cp;
        if (c < 0x80) {
            cp = c;
            i += 1;
        } else if (c >= 0xC2 && c <= 0xDF) {
            if (i + 1 >= n || (b[i + 1] & 0xC0) != 0x80) return -1;
            cp = ((c & 0x1Fu) << 6) | (b[i + 1] & 0x3Fu);
            i += 2;
        } else if (c >= 0xE0 && c <= 0xEF) {
            if (i + 2 >= n || (b[i + 1] & 0xC0) != 0x80 || (b[i + 2] & 0xC0) != 0x80) return -1;
            cp = ((c & 0x0Fu) << 12) | ((b[i + 1] & 0x3Fu) << 6) | (b[i + 2] & 0x3Fu);
            if (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF)) return -1;
            i += 3;
        } else {
            return -1;
        }
        if (k >= cap - 1) return -1;
        out[k++] = (wchar_t)cp;
    }
    out[k] = 0;
    return k;
}

// Символ, который может быть в нике: ASCII (печатный), русские и украинские буквы
static bool NickCharOk(wchar_t c) {
    if (c < 0x80) return c >= 0x20 && c < 0x7F;
    return (c >= 0x0410 && c <= 0x044F) || c == 0x0401 || c == 0x0451 || c == 0x0404 || c == 0x0454 ||
           c == 0x0406 || c == 0x0456 || c == 0x0407 || c == 0x0457 || c == 0x0490 || c == 0x0491;
}

static int NickBad(const wchar_t* s) {                      // сколько в строке «мусорных» символов (рамки, знаки, не те буквы)
    int n = 0;
    for (; *s; ++s) if (!NickCharOk(*s)) ++n;
    return n;
}

// «Редкость» букв: из двух вариантов без мусора правдоподобнее тот, где меньше редких для имён букв (ъ э щ ю ф ц ш ы ь), украинские — сильнее
static int NickPenalty(const wchar_t* s) {
    int p = 0;
    for (; *s; ++s) {
        wchar_t c = *s;
        if (c >= 0x0410 && c <= 0x042F) c = (wchar_t)(c + 32);
        if (c == 0x0404 || c == 0x0454 || c == 0x0406 || c == 0x0456 || c == 0x0407 || c == 0x0457 || c == 0x0490 || c == 0x0491) p += 3;
        else if (c == 0x044A || c == 0x044D || c == 0x0449 || c == 0x044E || c == 0x0444 || c == 0x0446 || c == 0x0448 || c == 0x044B || c == 0x044C) p += 1;
    }
    return p;
}

static bool EqW(const wchar_t* a, const wchar_t* b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

struct NickCand { wchar_t t[NICK_W]; };

// Варианты прочтения строки s: [0] — как есть; затем для чтения cmd по cp866 и по cp1251: байты как UTF-8, как «другая» 8-битная страница
static int NickCands(const wchar_t* s, NickCand* c) {
    int n = 0;
    CopyStr(c[n++].t, s, NICK_W);
    for (int src = 0; src < 2; ++src) {                      // 0 — cmd читал по cp866 (OEM), 1 — по cp1251
        unsigned char by[NICK_W];
        int bn = 0;
        bool ok = true;
        for (int i = 0; s[i]; ++i) {
            int b = WToByte(s[i], src == 0);
            if (b < 0 || bn >= NICK_W - 1) { ok = false; break; }
            by[bn++] = (unsigned char)b;
        }
        if (!ok) continue;
        if (Utf8ToW(by, bn, c[n].t, NICK_W) > 0) ++n;
        for (int i = 0; i < bn; ++i) c[n].t[i] = (src == 0) ? Cp1251ToW(by[i]) : Cp866ToW(by[i]);
        c[n].t[bn] = 0;
        ++n;
    }
    return n;
}

// Ник из командной строки процесса (s) -> исправленный ник в out. bat — ник этого аккаунта из батника (может быть пустым):
// если какой-то вариант прочтения совпал с ним — берётся он (снимает неоднозначность, например «ник» и «эшъ»); иначе лучший вариант
// без мусора; если мусор везде — ник из батника, а без него вариант с наименьшим мусором.
static void RecoverNick(const wchar_t* s, const wchar_t* bat, wchar_t* out, int cap) {
    bool high = false;
    for (int i = 0; s[i]; ++i) if (s[i] >= 0x80) high = true;
    if (!high) { CopyStr(out, s, cap); return; }              // чистый ASCII: перекодировать нечего
    NickCand c[5];
    int n = NickCands(s, c);
    if (bat[0]) for (int i = 0; i < n; ++i) if (EqW(c[i].t, bat)) { CopyStr(out, bat, cap); return; }
    int best = -1, bestPen = 0;
    for (int i = 0; i < n; ++i) {
        if (NickBad(c[i].t)) continue;
        int p = NickPenalty(c[i].t);
        if (best < 0 || p < bestPen) { best = i; bestPen = p; }
    }
    if (best < 0) {
        if (bat[0]) { CopyStr(out, bat, cap); return; }
        best = 0;
        for (int i = 1; i < n; ++i) if (NickBad(c[i].t) < NickBad(c[best].t)) best = i;
    }
    CopyStr(out, c[best].t, cap);
}

// Ник из байтов батника (кодировка неизвестна): UTF-8, иначе cp1251 или cp866 — где меньше мусора, при равенстве правдоподобнее
static void DecodeBatText(const char* raw, wchar_t* out, int cap) {
    const unsigned char* b = reinterpret_cast<const unsigned char*>(raw);
    wchar_t t[NICK_W], a[NICK_W], d[NICK_W];
    int n = 0;
    bool high = false;
    while (b[n] && n < NICK_W - 1) { if (b[n] >= 0x80) high = true; ++n; }
    if (!high || Utf8ToW(b, n, t, NICK_W) >= 0) {
        if (!high) { for (int i = 0; i < n; ++i) t[i] = (wchar_t)b[i]; t[n] = 0; }
        CopyStr(out, t, cap);
        return;
    }
    for (int i = 0; i < n; ++i) { a[i] = Cp1251ToW(b[i]); d[i] = Cp866ToW(b[i]); }
    a[n] = 0;
    d[n] = 0;
    int ba = NickBad(a), bd = NickBad(d);
    bool use866 = bd < ba || (bd == ba && NickPenalty(d) < NickPenalty(a));
    CopyStr(out, use866 ? d : a, cap);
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

// Ключ key (например «role:») как отдельное слово: в начале строки или после пробела, табуляции, кавычки; индекс или -1
static int FindKeyA(const char* s, int n, const char* key) {
    for (int i = 0; i < n; ++i) {
        if (i > 0 && s[i - 1] != ' ' && s[i - 1] != '\t' && s[i - 1] != '"') continue;
        if (StartsA(s + i, n - i, key)) return i;
    }
    return -1;
}

// Ищет в тексте батника нужную строку; логин (байтами) кладёт в login, ник (role:, сырые байты, кодировку определяет DecodeBatText)
// в role, если он задан. Пароль не копируется.
static bool ParseBat(const char* b, int n, char* login, int cap, char* role = NULL, int rcap = 0) {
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
                if (role && rcap > 0) {
                    role[0] = 0;
                    int r = FindKeyA(b + p, e - p, "role:");
                    if (r >= 0) {
                        int q = p + r + 5, k2 = 0;
                        const bool quoted = q < e && b[q] == '"';
                        if (quoted) ++q;
                        while (q < e && k2 < rcap - 1 && b[q] != '"' && b[q] != '\r' && (quoted || (unsigned char)b[q] > ' ')) role[k2++] = b[q++];
                        role[k2] = 0;
                    }
                }
                return true;
            }
        }
        i = e + 1;
    }
    return false;
}

// Добавляет найденный батник в g_scan, сохраняя алфавитный порядок по имени файла
static void ScanAdd(const wchar_t* file, const wchar_t* login, const wchar_t* nick = L"") {
    if (g_scanN >= MAX_ACC || !IsBatName(file)) return;
    int pos = g_scanN;
    while (pos > 0 && CmpNoCase(g_scan[pos - 1].file, file) > 0) { AccCopy(g_scan[pos], g_scan[pos - 1]); --pos; }
    CopyStr(g_scan[pos].file, file, LA_FILE_LEN);
    CopyStr(g_scan[pos].login, login, LA_LOGIN_LEN);
    for (int i = 0; g_scan[pos].login[i]; ++i) if (g_scan[pos].login[i] == L'|') g_scan[pos].login[i] = L'_';
    g_scan[pos].single = 0;
    g_scan[pos].lock = 0;
    CopyStr(g_scan[pos].nick, nick, LA_NICK_LEN);
    for (int i = 0; g_scan[pos].nick[i]; ++i) if (g_scan[pos].nick[i] == L'|') g_scan[pos].nick[i] = L'_';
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
            if (!g_acc[f].lock) {                           // замок: логин и ник этого аккаунта не обновляются
                CopyStr(g_acc[f].login, g_scan[j].login, LA_LOGIN_LEN);
                CopyStr(g_acc[f].nick, g_scan[j].nick, LA_NICK_LEN);
            }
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
    bool ok = Cat(v, cap, f) && Cat(v, cap, L"|") && Cat(v, cap, a.login) && Cat(v, cap, L"|") && Cat(v, cap, a.file);
    if (ok && (a.nick[0] || a.lock)) ok = Cat(v, cap, L"|") && Cat(v, cap, a.nick);   // ник — необязательное четвёртое поле (старые записи без него)
    if (ok && a.lock) ok = Cat(v, cap, L"|1");                                        // пятое — замок логина и ника
    return ok;
}

static bool ParseAccValue(const wchar_t* v, Acc& a) {
    if (v[0] < L'0' || v[0] > L'2' || v[1] != L'|') return false;
    int i = 2, k = 0;
    while (v[i] && v[i] != L'|' && k < LA_LOGIN_LEN - 1) a.login[k++] = v[i++];
    a.login[k] = 0;
    if (v[i] != L'|') return false;
    ++i;
    wchar_t fl[LA_FILE_LEN + 1];
    int fk = 0;
    while (v[i] && v[i] != L'|' && fk < LA_FILE_LEN) fl[fk++] = v[i++];
    fl[fk] = 0;
    if (!IsBatName(fl)) return false;                       // из ini принимаем только имена .bat без пути
    CopyStr(a.file, fl, LA_FILE_LEN);
    a.nick[0] = 0;
    a.lock = 0;
    if (v[i] == L'|') {
        int nk = 0;
        ++i;
        while (v[i] && v[i] != L'|' && nk < LA_NICK_LEN - 1) a.nick[nk++] = v[i++];
        a.nick[nk] = 0;
        while (v[i] && v[i] != L'|') ++i;                   // ник длиннее записи: остаток отбрасываем
        if (v[i] == L'|' && v[i + 1] == L'1') a.lock = 1;
    }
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

// Резерв ОЗУ по замеру (мастер замера, в игре): занято физической памяти минус память окон игры (то, что занимают Windows и
// ваши программы) плюс запас. Свободная память включает кэш, поэтому «занято» чуть занижено: запас это покрывает.
#define RESERVE_MARGIN_MB 300
static int ReserveFromMeasure(unsigned totalMb, unsigned availMb, unsigned gameMb) {
    unsigned used = totalMb > availMb ? totalMb - availMb : 0;
    unsigned other = used > gameMb ? used - gameMb : 0;
    unsigned r = other + RESERVE_MARGIN_MB;
    if (r > MAX_RESERVE_MB) r = MAX_RESERVE_MB;
    return (int)r;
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

// ---- замки полей окна «Запуск аккаунтов»: закрытое поле не редактируется и не перезаписывается замером и авторасчётом ----
#define LK_N        1            // Аккаунтов в пачке
#define LK_DELAY    2            // Интервал между запусками
#define LK_LOAD     4            // Время загрузки окна
#define LK_DEMAND   8            // Нагрузка окна при загрузке
#define LK_MEM      16           // Память одного окна
#define LK_RESERVE  32           // Резерв ОЗУ
#define LK_COUNT    6
#define LK_ALL      63
static unsigned g_locks;         // маска закрытых полей; по умолчанию 0 (всё открыто), хранится в ini

static unsigned LockMask(int v) { return (v < 0 || v > LK_ALL) ? 0u : (unsigned)v; }

static const wchar_t* LockName(int bit) {
    static const wchar_t* const nm[LK_COUNT] = { L"Аккаунтов в пачке", L"Интервал", L"Время загрузки", L"Нагрузка окна", L"Память окна", L"Резерв ОЗУ" };
    return (bit >= 0 && bit < LK_COUNT) ? nm[bit] : L"";
}

static void LockNames(wchar_t* out, int cap, unsigned mask) {   // имена полей из маски через запятую
    out[0] = 0;
    bool first = true;
    for (int b = 0; b < LK_COUNT; ++b) {
        if (!((mask >> b) & 1u)) continue;
        if (!first) Cat(out, cap, L", ");
        Cat(out, cap, LockName(b));
        first = false;
    }
}

// Пачка и интервал после авторасчёта с учётом замков: закрытое поле остаётся как есть; если закрыта пачка, а интервал нет,
// интервал считается под вашу пачку (не больше cap окон — грузятся все сразу, иначе время загрузки / cap)
static void PlanApplyLocks(const Plan& p, unsigned locks, int curN, int curDelay, int loadS, int* n, int* delay) {
    *n = (locks & LK_N) ? curN : p.n;
    if (locks & LK_DELAY) { *delay = curDelay; return; }
    if (locks & LK_N) *delay = (curN <= p.cap) ? MIN_DELAY_S : DelayFromT(loadS, p.cap);
    else *delay = p.delay;
}

// Какие поля замера можно записать: значение замерено (допустимо) и поле не закрыто замком. Маска LK_*
static unsigned MeasWriteMask(unsigned locks, int sec, int demandPct, int clientMb, int reserveMb) {
    unsigned m = 0;
    if (sec > 0) m |= LK_LOAD;
    if (demandPct >= 0) m |= LK_DEMAND;
    if (clientMb > 0) m |= LK_MEM;
    if (reserveMb >= 0) m |= LK_RESERVE;
    return m & ~locks;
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

// Подпись аккаунта по режиму: 0 — ник, если нет — логин; 1 — только логин; 2 — «ник (логин)», если ника нет — логин
static void AccLabelM(const Acc& a, int mode, wchar_t* out, int cap) {
    out[0] = 0;
    if (mode == 1 || !a.nick[0]) { Cat(out, cap, a.login); return; }
    Cat(out, cap, a.nick);
    if (mode == 2 && !EqW(a.nick, a.login)) { Cat(out, cap, L" ("); Cat(out, cap, a.login); Cat(out, cap, L")"); }
}

// Дописывает подпись аккаунта (по настройке g_nameMode) в строку меню
static void EscAcc(wchar_t* dst, int cap, const Acc& a) {
    wchar_t t[LA_LOGIN_LEN + LA_NICK_LEN + 8];
    AccLabelM(a, g_nameMode, t, LA_LOGIN_LEN + LA_NICK_LEN + 8);
    EscAmp(dst, cap, t);
}

// Отмечает «в игре» все записи с этим логином
static void MarkInGame(const wchar_t* login) {
    if (!login[0]) return;
    for (int i = 0; i < g_accN; ++i) if (CmpNoCase(g_acc[i].login, login) == 0) g_inGame[i] = true;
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
        EscAcc(cand, LA_LBL, g_acc[idx[m]]);
        if (g_inGame[idx[m]]) Cat(cand, LA_LBL, L" (в игре)");
        CopyStr(chk, cand, LA_LBL + 8);
        if (m < n - 1) Cat(chk, LA_LBL + 8, L", …");
        if (added > 0 && meas(chk) > maxW) break;
        CopyStr(out, cand, cap);
        ++added;
    }
    if (added < n) Cat(out, cap, L", …");
}
// Ник аккаунта i есть и у другого аккаунта (другой логин): по одному нику их не различить
static bool NickShared(int i) {
    if (i < 0 || i >= g_accN || !g_acc[i].nick[0]) return false;
    for (int j = 0; j < g_accN; ++j)
        if (j != i && CmpNoCase(g_acc[j].nick, g_acc[i].nick) == 0 && CmpNoCase(g_acc[j].login, g_acc[i].login) != 0) return true;
    return false;
}

// Имена для всплывашки (как в трее, без «&&»): через запятую, строки до lineLen символов, не больше maxLines; остальные — «…и ещё N».
// uniq: при одинаковых никах добавить логин (чтобы было видно, о каком аккаунте речь).
static void ToastNames(wchar_t* out, int cap, const int* idx, int n, int lineLen, int maxLines, bool uniq = false) {
    out[0] = 0;
    int line = 1, len = 0;
    for (int m = 0; m < n; ++m) {
        if (idx[m] < 0 || idx[m] >= g_accN) continue;
        wchar_t t[LA_LOGIN_LEN + LA_NICK_LEN + 8], num[12];
        AccLabelM(g_acc[idx[m]], (uniq && g_nameMode != 1 && NickShared(idx[m])) ? 2 : g_nameMode, t, LA_LOGIN_LEN + LA_NICK_LEN + 8);
        const int l = lstrlenW(t);
        const int tail = (line >= maxLines && m < n - 1) ? 11 : 0;   // место под «, …и ещё NN»
        if (len && len + 2 + l + tail > lineLen) {
            if (line >= maxLines) {
                Cat(out, cap, L", …и ещё ");
                UtoW(num, (unsigned)(n - m));
                Cat(out, cap, num);
                return;
            }
            Cat(out, cap, L",\n");
            ++line;
            len = 0;
        } else if (len) {
            Cat(out, cap, L", ");
            len += 2;
        }
        Cat(out, cap, t);
        len += l;
    }
}
// ---- защита от повторного запуска ----
// Между запуском батника и появлением процесса клиента проходят секунды: всё это время аккаунт считается запущенным.
// Как только клиент с этим логином увиден в списке процессов (или убит по F12), запись снимается: дальше решает только список.
#define DUP_PEND_MS 20000u
struct Pend { wchar_t login[LA_LOGIN_LEN]; unsigned t; bool on; };
static Pend g_pend[MAX_ACC];

static int PendFind(const wchar_t* login) {
    for (int i = 0; i < MAX_ACC; ++i) if (g_pend[i].on && CmpNoCase(g_pend[i].login, login) == 0) return i;
    return -1;
}

static void PendAdd(const wchar_t* login, unsigned now) {
    if (!login[0]) return;
    int k = PendFind(login);
    for (int i = 0; k < 0 && i < MAX_ACC; ++i) if (!g_pend[i].on || now - g_pend[i].t >= DUP_PEND_MS) k = i;
    if (k < 0) k = 0;
    CopyStr(g_pend[k].login, login, LA_LOGIN_LEN);
    g_pend[k].t = now;
    g_pend[k].on = true;
}

static void PendDrop(const wchar_t* login) {
    const int k = PendFind(login);
    if (k >= 0) g_pend[k].on = false;
}

static void PendClear() { for (int i = 0; i < MAX_ACC; ++i) g_pend[i].on = false; }

static bool PendHas(const wchar_t* login, unsigned now) {
    const int k = PendFind(login);
    return k >= 0 && now - g_pend[k].t < DUP_PEND_MS;
}

// «Уже запущен, пропущен: имя» / «Уже запущены, пропущены: имя, имя»
static void DupText(wchar_t* out, int cap, const int* idx, int n) {
    out[0] = 0;
    Cat(out, cap, n == 1 ? L"Уже запущен, пропущен: " : L"Уже запущены, пропущены: ");
    ToastNames(out + lstrlenW(out), cap - lstrlenW(out), idx, n, 56, 2, true);
}

// ---- плашка окна: чистая логика (поля, разбор командной строки, форматы, кольцо замеров, текст о расходе) ----
#define INFO_LOGIN   1
#define INFO_ROLE    2
#define INFO_PWD     4
#define INFO_START   8
#define INFO_UPTIME  16
#define INFO_MEMP    32          // ОЗУ выделенная (PrivateUsage)
#define INFO_MEMW    64          // ОЗУ физическая (рабочий набор)
#define INFO_CPU     128
#define INFO_CPUSYS  256         // загрузка ЦП всей системой
#define INFO_MEMPT   512         // «выделено / всего в ПК»
#define INFO_MEMWT   1024        // «физически / всего в ПК»
#define INFO_RAMTOT  2048        // ОЗУ в ПК всего
#define INFO_RAMUSE  4096        // ОЗУ занято в системе (вместе с RAMTOT: «занято / всего»)
#define INFO_ALL     8191
#define INFO_DEF     (INFO_LOGIN | INFO_ROLE | INFO_START | INFO_UPTIME)
#define INFO_CMD     (INFO_LOGIN | INFO_ROLE | INFO_PWD)          // читаются из командной строки процесса, один раз при смене окна
#define INFO_DYN     (INFO_UPTIME | INFO_MEMP | INFO_MEMW | INFO_CPU | INFO_CPUSYS | INFO_RAMUSE)   // меняются со временем: нужен таймер
#define INFO_EST_KB  300         // предварительная оценка ОЗУ на время показа, КБ (до первого замера)
#define COST_N       60          // замеры расхода хранятся только за последнюю минуту (раз в секунду)

static unsigned InfoMask(int v) { return (v < 0 || v > INFO_ALL) ? (unsigned)INFO_DEF : (unsigned)v; }
static bool InfoDyn(unsigned m) { return (m & INFO_DYN) != 0; }
static bool InfoCmd(unsigned m) { return (m & INFO_CMD) != 0; }

// Значение параметра key (например L"user:") из командной строки: ключ в начале строки или после пробела/табуляции/кавычки,
// значение до пробела или кавычки (или целиком в кавычках). false — параметра нет. Значение обрезается по cap.
static bool CmdArg(const wchar_t* s, const wchar_t* key, wchar_t* out, int cap) {
    out[0] = 0;
    int kn = lstrlenW(key);
    for (int i = 0; s[i]; ++i) {
        if (i > 0 && s[i - 1] != L' ' && s[i - 1] != L'\t' && s[i - 1] != L'"') continue;
        int j = 0;
        while (j < kn && s[i + j] && LowerW(s[i + j]) == LowerW(key[j])) ++j;
        if (j < kn) continue;
        int p = i + kn, k = 0;
        bool q = s[p] == L'"';
        if (q) ++p;
        while (s[p] && (q ? s[p] != L'"' : (s[p] > L' ' && s[p] != L'"')) && k < cap - 1) out[k++] = s[p++];
        out[k] = 0;
        return true;
    }
    return false;
}

// Загрузка ЦП процессом, % всех логических процессоров (0..100, как в диспетчере задач Windows 11): cpuD — прирост
// процессорного времени, wallD — прошедшее время (100 нс). Меньше 0,5 с — ещё не считаем (-1).
static int CpuPctOf(unsigned long long cpuD, unsigned long long wallD, unsigned ncpu) {
    if (wallD < 5000000ULL) return -1;
    const unsigned long long den = wallD * (ncpu ? ncpu : 1u);
    unsigned long long p = (100ULL * cpuD + den / 2ULL) / den;
    return p > 100ULL ? 100 : (int)p;
}

// Загрузка ЦП всей системой по приростам GetSystemTimes (total = ядро + пользователь, простой входит в ядро)
static int SysCpuPct(unsigned long long idleD, unsigned long long totalD) {
    if (!totalD || idleD > totalD) return -1;
    return (int)((100ULL * (totalD - idleD) + totalD / 2ULL) / totalD);
}

// «N МБ» или «N / M МБ» (totalMb = 0 — без общего объёма)
static void FmtMb(wchar_t* out, int cap, unsigned mb, unsigned totalMb) {
    wchar_t num[12];
    out[0] = 0;
    UtoW(num, mb); Cat(out, cap, num);
    if (totalMb) { Cat(out, cap, L" / "); UtoW(num, totalMb); Cat(out, cap, num); }
    Cat(out, cap, L" МБ");
}

// Что показывает оверлей. mode: 0 — только при игре в фокусе, 1 — всегда, 2 — пока открыто хотя бы одно окно игры.
enum { OSD_HIDE = 0, OSD_LIVE = 1, OSD_LAST = 2, OSD_SYS = 3 };
static int OsdView(int mode, bool fgGame, bool lastAlive, int games) {
    if (fgGame) return OSD_LIVE;
    if (mode != 1 && mode != 2) return OSD_HIDE;
    if (mode == 2 && games <= 0) return OSD_HIDE;
    return lastAlive ? OSD_LAST : OSD_SYS;
}

static void Pad2(wchar_t* out, int cap, unsigned v) {
    wchar_t num[12];
    if (v < 10) Cat(out, cap, L"0");
    UtoW(num, v);
    Cat(out, cap, num);
}

// «ч:мм:сс» (часы без ограничения 24)
static void FmtDur(wchar_t* out, int cap, unsigned long long sec) {
    wchar_t num[12];
    out[0] = 0;
    unsigned long long h = sec / 3600ULL;
    UtoW(num, h > 99999ULL ? 99999u : (unsigned)h);
    Cat(out, cap, num); Cat(out, cap, L":");
    Pad2(out, cap, (unsigned)((sec / 60ULL) % 60ULL)); Cat(out, cap, L":");
    Pad2(out, cap, (unsigned)(sec % 60ULL));
}

// «чч:мм:сс»
static void FmtClock(wchar_t* out, int cap, unsigned h, unsigned m, unsigned s) {
    out[0] = 0;
    Pad2(out, cap, h % 100); Cat(out, cap, L":");
    Pad2(out, cap, m % 100); Cat(out, cap, L":");
    Pad2(out, cap, s % 100);
}

// v / 10^dec с десятичной запятой: FmtFixed(15, 3) = «0,015»
static void FmtFixed(wchar_t* out, int cap, unsigned v, int dec) {
    wchar_t num[12];
    unsigned p = 1;
    for (int i = 0; i < dec; ++i) p *= 10;
    out[0] = 0;
    UtoW(num, v / p);
    Cat(out, cap, num);
    if (dec <= 0) return;
    Cat(out, cap, L",");
    unsigned f = v % p;
    for (int d = dec - 1; d >= 0; --d) {
        unsigned q = 1;
        for (int k = 0; k < d; ++k) q *= 10;
        wchar_t ch[2] = { (wchar_t)(L'0' + (f / q) % 10), 0 };
        Cat(out, cap, ch);
    }
}

// Кольцо замеров расхода плашки (микросекунды на одно обновление): последние COST_N штук, не на диске
struct CostRing { unsigned us[COST_N]; int n, pos; unsigned mask; };

static void CostReset(CostRing* r, unsigned mask) {
    for (int i = 0; i < COST_N; ++i) r->us[i] = 0;
    r->n = 0; r->pos = 0; r->mask = mask;
}

static void CostAdd(CostRing* r, unsigned us) {
    r->us[r->pos] = us;
    r->pos = (r->pos + 1) % COST_N;
    if (r->n < COST_N) ++r->n;
}

static unsigned CostAvg(const CostRing* r) {
    if (r->n <= 0) return 0;
    unsigned long long s = 0;
    for (int i = 0; i < r->n; ++i) s += r->us[i];
    return (unsigned)(s / (unsigned long long)r->n);
}

// Предварительная оценка времени одного обновления, мкс (пока замеров нет); 0 — таймера нет
static unsigned InfoEstUs(unsigned m) {
    if (!InfoDyn(m)) return 0;
    unsigned u = 80;                                        // обновление строк и перерисовка окна
    if (m & INFO_UPTIME) u += 20;
    if (m & (INFO_MEMP | INFO_MEMW)) u += 40;
    if (m & INFO_CPU) u += 30;
    if (m & INFO_CPUSYS) u += 20;
    if (m & INFO_RAMUSE) u += 20;
    return u;
}

// Текст о расходе функции для окна настроек. Замер учитывается, только если он снят при тех же полях (ring->mask == mask).
static void InfoCostText(wchar_t* out, int cap, bool on, unsigned mask, const CostRing* ring, unsigned memKb, bool memOk) {
    wchar_t num[16];
    out[0] = 0;
    if (!on) {
        Cat(out, cap, L"Выключено: окна, подписки на смену окна и таймеров нет, ресурсы не расходуются.");
        return;
    }
    if (!InfoDyn(mask)) {
        Cat(out, cap, L"ЦП: поля не меняются; пока оверлей виден, раз в секунду только проверка активного окна (не замерялась). ");
    } else if (ring->n > 0 && ring->mask == mask) {
        unsigned us = CostAvg(ring);
        Cat(out, cap, L"ЦП: ≈ ");
        FmtFixed(num, 16, us / 10, 3); Cat(out, cap, num);
        Cat(out, cap, L"% ядра по замеру за последние ");
        UtoW(num, (unsigned)ring->n); Cat(out, cap, num);
        Cat(out, cap, L" с (");
        UtoW(num, us); Cat(out, cap, num);
        Cat(out, cap, L" мкс на обновление раз в секунду). ");
    } else {
        FmtFixed(num, 16, InfoEstUs(mask) / 10, 3);
        Cat(out, cap, L"ЦП: ≈ "); Cat(out, cap, num);
        Cat(out, cap, L"% ядра — предварительная оценка, замеров ещё нет. ");
    }
    if (memOk) {
        Cat(out, cap, L"ОЗУ при показе: +");
        UtoW(num, memKb); Cat(out, cap, num);
        Cat(out, cap, L" КБ (замер).");
    } else {
        Cat(out, cap, L"ОЗУ при показе: ≈ +");
        UtoW(num, (unsigned)INFO_EST_KB); Cat(out, cap, num);
        Cat(out, cap, L" КБ (предварительная оценка).");
    }
}
// ---- отметки («галочки»), сброс по времени суток, прогноз оставшегося времени ----
#define DEF_RESET_MIN   1        // сброс отметок по умолчанию в 00:01 (минут от полуночи)
#define HIST_N          30       // сколько последних замеров «время на окно» хранится
#define HIST_MIN_N      5        // меньше замеров — прогноз помечается «мало данных»
#define DEF_WIN_S       300      // время на окно, пока замеров нет (оценка), с
#define MIN_SAMPLE_S    3
#define MAX_SAMPLE_S    1800     // дольше — вас отвлекли: замер не учитывается

static wchar_t g_done[MAX_ACC][LA_FILE_LEN];     // аккаунты, окно которых запущено из трея и уже закрыто (по имени файла)
static int     g_doneN;

static int DoneFind(const wchar_t* file) {
    for (int i = 0; i < g_doneN; ++i) if (CmpNoCase(g_done[i], file) == 0) return i;
    return -1;
}

static void DonePrune() {                                    // убирает отметки аккаунтов, которых уже нет в списке
    int k = 0;
    for (int i = 0; i < g_doneN; ++i) {
        bool have = false;
        for (int j = 0; j < g_accN; ++j) if (CmpNoCase(g_acc[j].file, g_done[i]) == 0) { have = true; break; }
        if (have) { if (k != i) CopyStr(g_done[k], g_done[i], LA_FILE_LEN); ++k; }
    }
    g_doneN = k;
}

static bool DoneAdd(const wchar_t* file) {
    if (!file[0] || DoneFind(file) >= 0) return false;
    if (g_doneN >= MAX_ACC) DonePrune();
    if (g_doneN >= MAX_ACC) return false;
    CopyStr(g_done[g_doneN++], file, LA_FILE_LEN);
    return true;
}

static void DoneClear() { g_doneN = 0; }
static bool AccDone(int i) { return i >= 0 && i < g_accN && DoneFind(g_acc[i].file) >= 0; }
static int  AccByFile(const wchar_t* f) {
    for (int i = 0; i < g_accN; ++i) if (CmpNoCase(g_acc[i].file, f) == 0) return i;
    return -1;
}

// Пачка отмечена, когда закрыты окна всех её аккаунтов
static bool BatchDone(int k) {
    int m[MAX_ACC];
    int n = BatchMembers(k, m);
    if (n == 0) return false;
    for (int j = 0; j < n; ++j) if (!AccDone(m[j])) return false;
    return true;
}

// Номер дня (дней от 1970-01-01) по гражданской дате
static int DaySerial(int y, int m, int d) {
    y -= (m <= 2) ? 1 : 0;
    int era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (unsigned)((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1);
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int)doe - 719468;
}

// Номер дня последнего по расписанию сброса, который уже наступил: сегодняшний, если время сброса прошло, иначе вчерашний
static int ResetSched(int daySerial, int nowMin, int resetMin) { return nowMin >= resetMin ? daySerial : daySerial - 1; }

// Пора сбрасывать: последний выполненный сброс (last, номер дня) раньше последнего наступившего по расписанию
static bool ResetDue(int daySerial, int nowMin, int resetMin, int last) { return last < ResetSched(daySerial, nowMin, resetMin); }

// «ЧЧ:ММ» или «Ч:ММ» (разделитель «:» или «.») -> минуты от полуночи; -1 — не время
static int ParseHM(const wchar_t* s) {
    int i = 0, h = 0, nh = 0;
    while (s[i] >= L'0' && s[i] <= L'9' && nh < 2) { h = h * 10 + (s[i] - L'0'); ++i; ++nh; }
    if (nh == 0 || (s[i] != L':' && s[i] != L'.')) return -1;
    ++i;
    int mn = 0, nm = 0;
    while (s[i] >= L'0' && s[i] <= L'9' && nm < 2) { mn = mn * 10 + (s[i] - L'0'); ++i; ++nm; }
    if (nm != 2 || s[i] || h > 23 || mn > 59) return -1;
    return h * 60 + mn;
}

static void FmtHM(wchar_t* out, int cap, int minutes) {
    if (minutes < 0 || minutes >= 1440) minutes = 0;
    out[0] = 0;
    Pad2(out, cap, (unsigned)(minutes / 60)); Cat(out, cap, L":");
    Pad2(out, cap, (unsigned)(minutes % 60));
}

// Последние HIST_N замеров «сколько времени уходит на одно окно» (интервал между закрытиями окон)
struct Hist { unsigned v[HIST_N]; int n, pos; };
static Hist g_hist;

static bool HistAdd(Hist* h, unsigned sec) {
    if (sec < MIN_SAMPLE_S || sec > MAX_SAMPLE_S) return false;
    h->v[h->pos] = sec;
    h->pos = (h->pos + 1) % HIST_N;
    if (h->n < HIST_N) ++h->n;
    return true;
}

static unsigned HistAvg(const Hist* h) {
    if (h->n <= 0) return 0;
    unsigned long long s = 0;
    for (int i = 0; i < h->n; ++i) s += h->v[i];
    return (unsigned)(s / (unsigned long long)h->n);
}

// Прогноз: avg — среднее время на окно (0 — замеров нет), n — сколько замеров, elapsed — сколько уже идёт текущее окно,
// remBatch/remSess — сколько окон осталось в текущей пачке и во всей сессии (включая текущее)
struct Fc { unsigned win, batch, sess; bool few; };
static void FcCalc(unsigned avg, int n, unsigned elapsed, int remBatch, int remSess, Fc* o) {
    unsigned a = (n > 0 && avg > 0) ? avg : DEF_WIN_S;
    o->few = n < HIST_MIN_N;
    o->win = o->batch = o->sess = 0;
    if (remSess <= 0) return;
    if (remBatch > remSess) remBatch = remSess;
    unsigned w = a > elapsed ? a - elapsed : 0;
    o->win = w;
    o->batch = remBatch > 0 ? w + (unsigned)(remBatch - 1) * a : 0;
    o->sess = w + (unsigned)(remSess - 1) * a;
}
// ---- история событий: формат записи, форматирование, фильтры, обрезка по размеру и сроку ----
// Файл pw_tool.hist: записи по HREC = 64 байта, дописываются в конец (время хранится по местным часам: секунды от 1970-01-01
// «по настенным часам», чтобы показ и границы суток считались арифметикой без часовых поясов).
// Запись: 0..3 время, 4 тип, 5 подтип, 6 номер пачки (0 — нет), 7 число (окон/осталось), 8..11 хэш имени батника, 12 метка, 16..63 логин (24 символа).
#define HE_WIN     1             // окно запущено (подтип 1 — запуск не удался)
#define HE_QUEUE   2             // начат запуск: 1 пачка, 2 умный запуск, 3 начиная с аккаунта, 4 продолжение
#define HE_CANCEL  3             // остановка: 1 из меню, 2 пауза умного запуска, 3 отмена умного запуска, 4 прервано (правка списка и т.п.)
#define HE_KILL    4             // убито по F12 (подтип 1 — не игра, в поле логина имя программы; подтип 2 — «Убить все процессы игры», в числе — сколько убито)
#define HE_GONE    5             // окно пропало само, без F12 (подтип 1 — не появилось в течение 2 минут)
#define HE_MARK    6             // ручная отметка «проработано» (подтип 0 — поставлена, 1 — снята)
#define HE_END     7             // умный запуск завершён
#define HE_MAX     7
#define HREC       64
#define HREC_MARK  0x48
#define HL_LOGIN   24
#define HIST_DEF_KB    512
#define HIST_MIN_KB    32
#define HIST_MAX_KB    8192
#define HIST_DEF_DAYS  60
#define HIST_MAX_DAYS  3650
#define HF_ALL         63        // все шесть групп фильтра

static_assert(LA_LOGIN_LEN == 32, "KillPid держит логин в wchar_t[32]");

struct HEv { unsigned t; unsigned char type, sub, batch, cnt; unsigned fh; wchar_t login[HL_LOGIN]; };

static unsigned HistHash(const wchar_t* s) {              // хэш имени батника без учёта регистра; 0 — «файла нет»
    unsigned h = 2166136261u;
    for (; *s; ++s) { h ^= (unsigned)LowerW(*s) & 0xFFFFu; h *= 16777619u; }
    return h ? h : 1u;
}

static void HistPutU32(unsigned char* b, unsigned v) { b[0] = (unsigned char)v; b[1] = (unsigned char)(v >> 8); b[2] = (unsigned char)(v >> 16); b[3] = (unsigned char)(v >> 24); }
static unsigned HistGetU32(const unsigned char* b) { return (unsigned)b[0] | ((unsigned)b[1] << 8) | ((unsigned)b[2] << 16) | ((unsigned)b[3] << 24); }

static void HistEncode(const HEv& e, unsigned char* b) {
    HistPutU32(b, e.t);
    b[4] = e.type; b[5] = e.sub; b[6] = e.batch; b[7] = e.cnt;
    HistPutU32(b + 8, e.fh);
    b[12] = HREC_MARK; b[13] = 0; b[14] = 0; b[15] = 0;
    bool end = false;
    for (int i = 0; i < HL_LOGIN; ++i) {                  // после конца строки — нули
        wchar_t c = end ? (wchar_t)0 : e.login[i];
        if (!c) end = true;
        b[16 + 2 * i] = (unsigned char)((unsigned)c & 0xFFu);
        b[17 + 2 * i] = (unsigned char)(((unsigned)c >> 8) & 0xFFu);
    }
    b[16 + 2 * (HL_LOGIN - 1)] = 0; b[17 + 2 * (HL_LOGIN - 1)] = 0;   // последний символ — всегда конец строки
}

static bool HistDecode(const unsigned char* b, HEv* e) {  // false — запись повреждена (метка, тип)
    if (b[12] != HREC_MARK || b[4] < 1 || b[4] > HE_MAX) return false;
    e->t = HistGetU32(b);
    e->type = b[4]; e->sub = b[5]; e->batch = b[6]; e->cnt = b[7];
    e->fh = HistGetU32(b + 8);
    for (int i = 0; i < HL_LOGIN; ++i) e->login[i] = (wchar_t)((unsigned)b[16 + 2 * i] | ((unsigned)b[17 + 2 * i] << 8));
    e->login[HL_LOGIN - 1] = 0;
    return true;
}

static unsigned HistTimeOf(const unsigned char* b) { return b[12] == HREC_MARK ? HistGetU32(b) : 0u; }   // 0 — запись повреждена

static void CivilFromDays(int z, int* y, int* m, int* d) {   // обратная к DaySerial
    z += 719468;
    int era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;
    unsigned dd = doy - (153 * mp + 2) / 5 + 1;
    unsigned mm = mp < 10 ? mp + 3 : mp - 9;
    *y = (int)yoe + era * 400 + (mm <= 2 ? 1 : 0);
    *m = (int)mm;
    *d = (int)dd;
}

static unsigned LocalSecs(int y, int mo, int d, int h, int mi, int s) {
    int day = DaySerial(y, mo, d);
    if (day < 0) return 0;
    return (unsigned)day * 86400u + (unsigned)h * 3600u + (unsigned)mi * 60u + (unsigned)s;
}

// «ДД.ММ ЧЧ:ММ:СС» (date — с датой, secs — с секундами; без даты и секунд — «ЧЧ:ММ»)
static void HistFmtStamp(wchar_t* out, int cap, unsigned t, bool date, bool secs) {
    int y, mo, d;
    CivilFromDays((int)(t / 86400u), &y, &mo, &d);
    unsigned sod = t % 86400u;
    out[0] = 0;
    if (date) { Pad2(out, cap, (unsigned)d); Cat(out, cap, L"."); Pad2(out, cap, (unsigned)mo); Cat(out, cap, L" "); }
    Pad2(out, cap, sod / 3600u); Cat(out, cap, L":"); Pad2(out, cap, (sod / 60u) % 60u);
    if (secs) { Cat(out, cap, L":"); Pad2(out, cap, sod % 60u); }
}

static const wchar_t* HistTypeName(int type, int sub) {
    switch (type) {
    case HE_WIN:    return sub == 1 ? L"Запуск не удался" : L"Окно запущено";
    case HE_QUEUE:  return sub == 2 ? L"Умный запуск" : sub == 3 ? L"Запуск с аккаунта" : sub == 4 ? L"Запуск продолжен" : L"Пачка запущена";
    case HE_CANCEL: return sub == 2 ? L"Пауза умного запуска" : sub == 3 ? L"Умный запуск отменён" : sub == 4 ? L"Запуск прерван" : L"Запуск остановлен";
    case HE_KILL:   return sub == 1 ? L"F12: другой процесс" : sub == 2 ? L"Убиты все окна игры" : sub == 3 ? L"Закрыто без отметки" : L"Убито по F12";
    case HE_GONE:   return sub == 1 ? L"Окно не появилось" : L"Пропало само";
    case HE_MARK:   return sub == 1 ? L"Отметка снята" : L"Отмечено вручную";
    case HE_END:    return L"Умный запуск завершён";
    }
    return L"?";
}

// Строка списка: «время \t событие \t логин \t подробности» (колонки разделяются табуляцией)
static void HistFmtEvent(wchar_t* out, int cap, const HEv& e) {
    wchar_t num[12];
    HistFmtStamp(out, cap, e.t, true, true);
    Cat(out, cap, L"\t"); Cat(out, cap, HistTypeName(e.type, e.sub));
    Cat(out, cap, L"\t"); Cat(out, cap, e.login);
    Cat(out, cap, L"\t");
    if (e.type == HE_QUEUE) {
        Cat(out, cap, L"окон: "); UtoW(num, e.cnt); Cat(out, cap, num);
        if (e.batch) { Cat(out, cap, L", пачка "); UtoW(num, e.batch); Cat(out, cap, num); }
    } else if (e.type == HE_CANCEL) {
        Cat(out, cap, L"осталось: "); UtoW(num, e.cnt); Cat(out, cap, num);
    } else if (e.type == HE_KILL && e.sub == 2) {            // «Убить все процессы игры»: сколько процессов убито
        Cat(out, cap, L"окон: "); UtoW(num, e.cnt); Cat(out, cap, num);
    } else if (e.batch) {
        Cat(out, cap, L"пачка "); UtoW(num, e.batch); Cat(out, cap, num);
    }
}

// Группы фильтра: 1 запуск окна, 2 запуск пачки (и конец умного запуска), 4 отмены, 8 убийства F12, 16 пропало само, 32 ручные отметки
static bool HistFilterOk(unsigned mask, int type) {
    unsigned bit = type == HE_WIN ? 1u : (type == HE_QUEUE || type == HE_END) ? 2u : type == HE_CANCEL ? 4u
                 : type == HE_KILL ? 8u : type == HE_GONE ? 16u : type == HE_MARK ? 32u : 0u;
    return (mask & bit) != 0;
}

// Начало периода показа: 0 — всё время, 1 — с начала сегодняшних суток, 2 — последние 7 суток
static unsigned HistPeriodFrom(int period, unsigned nowT) {
    if (period == 1) return nowT / 86400u * 86400u;
    if (period == 2) return nowT > 7u * 86400u ? nowT - 7u * 86400u : 0u;
    return 0;
}

// Начало «сегодняшнего» периода для статуса аккаунтов: момент последнего сброса отметок по расписанию
static unsigned HistTodayFrom(unsigned nowT, int resetMin) {
    int day = (int)(nowT / 86400u), nm = (int)((nowT % 86400u) / 60u);
    int s = ResetSched(day, nm, resetMin);
    return s <= 0 ? 0u : (unsigned)s * 86400u + (unsigned)resetMin * 60u;
}

// Состояние аккаунта с хэшем fh за период (события не раньше sinceT): последний запуск и то, чем закончился ИМЕННО он
// (закрытие от прежнего захода при новом запуске сбрасывается). win/close/mark — номера событий или -1, starts — удачных запусков.
// «Убиты все окна игры» (одно общее событие без хэша) закрывает удачный запуск, у которого ещё нет своего закрытия.
struct HStat { int win, close, mark, starts; };
static void HistStat(const HEv* ev, int n, unsigned fh, unsigned sinceT, HStat* o) {
    o->win = o->close = o->mark = -1;
    o->starts = 0;
    for (int i = 0; i < n; ++i) {
        if (ev[i].t < sinceT) continue;
        const int ty = ev[i].type;
        if (ty == HE_KILL && ev[i].sub == 2) {
            if (o->win >= 0 && o->close < 0 && ev[o->win].sub == 0) o->close = i;
            continue;
        }
        if (!fh || ev[i].fh != fh) continue;
        if (ty == HE_WIN) {
            o->win = i;
            o->close = -1;
            if (ev[i].sub == 0) ++o->starts;
        } else if (ty == HE_KILL || ty == HE_GONE) {
            o->close = i;
        } else if (ty == HE_MARK) {
            o->mark = i;
        }
    }
}

// «слово ЧЧ:ММ»; другой день — с датой
static void HistFmtAt(wchar_t* out, int cap, const wchar_t* word, unsigned t, unsigned nowT) {
    wchar_t st[16];
    HistFmtStamp(st, 16, t, t / 86400u != nowT / 86400u, false);
    out[0] = 0;
    Cat(out, cap, word);
    Cat(out, cap, L" ");
    Cat(out, cap, st);
}

// Три колонки строки аккаунта: «запуск \t закрытие \t отметка»
static void HistFmtRow(wchar_t* out, int cap, const HEv* ev, const HStat& s, bool done, unsigned nowT) {
    wchar_t t[48], num[12];
    out[0] = 0;
    if (s.win < 0) {
        Cat(out, cap, L"—");
    } else {
        const HEv& w = ev[s.win];
        HistFmtAt(t, 48, w.sub == 1 ? L"не удался" : L"запуск", w.t, nowT);
        Cat(out, cap, t);
        if (w.sub == 0 && s.starts > 1) {
            Cat(out, cap, L" (×"); UtoW(num, (unsigned)s.starts); Cat(out, cap, num); Cat(out, cap, L")");
        }
    }
    Cat(out, cap, L"\t");
    if (s.close < 0) {
        Cat(out, cap, L"—");
    } else {
        const HEv& c = ev[s.close];
        const wchar_t* word = c.type == HE_GONE ? (c.sub == 1 ? L"не появилось" : L"пропало") : (c.sub == 2 ? L"убиты все" : c.sub == 3 ? L"F10" : L"F12");
        HistFmtAt(t, 48, word, c.t, nowT);
        Cat(out, cap, t);
    }
    Cat(out, cap, L"\t");
    const HEv* m = s.mark >= 0 ? &ev[s.mark] : NULL;
    if (m && (m->sub == 0) == done) {                        // ручная отметка совпадает с нынешним состоянием
        HistFmtAt(t, 48, done ? L"вручную" : L"снята", m->t, nowT);
        if (done) Cat(out, cap, L"проработан, ");
        Cat(out, cap, t);
    } else {
        Cat(out, cap, done ? L"проработан" : L"не отмечен");
    }
}

// Итог по аккаунтам (каждый считается один раз, по последнему заходу)
struct HSum { int run, f12, all, gone, noshow, fail, nomark; };
static void HistSumAdd(HSum* u, const HEv* ev, const HStat& s) {
    if (s.win >= 0) { if (ev[s.win].sub == 0) ++u->run; else ++u->fail; }
    if (s.close < 0) return;
    const HEv& c = ev[s.close];
    if (c.type == HE_GONE) { if (c.sub == 1) ++u->noshow; else ++u->gone; }
    else if (c.sub == 2) ++u->all;
    else if (c.sub == 3) ++u->nomark;
    else ++u->f12;
}

static void HistSumPart(wchar_t* out, int cap, const wchar_t* head, int v) {
    wchar_t num[12];
    UtoW(num, (unsigned)v);
    Cat(out, cap, head);
    Cat(out, cap, num);
}

static void HistFmtSum(wchar_t* out, int cap, const HSum& u) {
    out[0] = 0;
    HistSumPart(out, cap, L"Запущено: ", u.run);
    HistSumPart(out, cap, L", убито по F12: ", u.f12);
    HistSumPart(out, cap, L", пропало: ", u.gone);
    if (u.all)    HistSumPart(out, cap, L", убиты все: ", u.all);
    if (u.noshow) HistSumPart(out, cap, L", не появилось: ", u.noshow);
    if (u.fail)   HistSumPart(out, cap, L", не удалось: ", u.fail);
    if (u.nomark) HistSumPart(out, cap, L", без отметки: ", u.nomark);
}

// Очистка: файл > maxKb КБ ужимается до 3/4 лимита (запас, чтобы не переписывать при каждом событии); записи старше срока убираются,
// но физически — лениво (когда самая старая старше срока + 1/8, не меньше суток): в окне события старше срока и так скрыты
static unsigned HistTargetRecs(unsigned kb) {
    unsigned long long r = (unsigned long long)kb * 1024ULL * 3ULL / 4ULL / HREC;
    return r < 16ULL ? 16u : (unsigned)r;
}
static bool HistOverSize(unsigned long long bytes, unsigned kb) { return bytes > (unsigned long long)kb * 1024ULL; }
static unsigned HistAgeCutoff(unsigned nowT, int days) {
    unsigned long long span = (unsigned long long)(days < 1 ? 1 : days) * 86400ULL;
    return nowT > span ? (unsigned)(nowT - span) : 0u;
}
static bool HistNeedAge(unsigned oldestT, unsigned nowT, int days) {
    int slack = days / 8;
    if (slack < 1) slack = 1;
    unsigned cut = HistAgeCutoff(nowT, days + slack);
    return cut > 0 && oldestT < cut;
}
// С какой записи (по счёту с 0) оставлять: не раньше первой «свежей» (по сроку) и не больше target записей с конца
static unsigned HistKeepStart(unsigned n, unsigned target, unsigned firstFresh) {
    unsigned s = firstFresh > n ? n : firstFresh;
    if (n > target && n - target > s) s = n - target;
    return s;
}

static bool DoneRemove(const wchar_t* file) {
    int i = DoneFind(file);
    if (i < 0) return false;
    for (int j = i; j < g_doneN - 1; ++j) CopyStr(g_done[j], g_done[j + 1], LA_FILE_LEN);
    --g_doneN;
    return true;
}

static int AccByLogin(const wchar_t* login) {
    if (!login[0]) return -1;
    for (int i = 0; i < g_accN; ++i) if (CmpNoCase(g_acc[i].login, login) == 0) return i;
    return -1;
}

// ---- очередь запуска: записи и правка ----
// Очередь — g_lq[g_lqPos..g_lqN). «Запись» очереди: подряд идущие окна одной пачки (одинаковый ненулевой g_lqTag) или одно окно.
static int QRuns(int* start, int* len) {
    int r = 0;
    for (int i = g_lqPos; i < g_lqN;) {
        int j = i + 1;
        if (g_lqTag[i]) while (j < g_lqN && g_lqTag[j] == g_lqTag[i]) ++j;
        start[r] = i; len[r] = j - i; ++r;
        i = j;
    }
    return r;
}

// Добавляет окна в конец очереди; уже стоящие в очереди и неверные номера пропускает. Возвращает число добавленных.
static int QAppend(const int* idx, int n, int tag) {
    int added = 0;
    for (int m = 0; m < n; ++m) {
        const int a = idx[m];
        if (a < 0 || a >= g_accN) continue;
        bool have = false;
        for (int i = g_lqPos; i < g_lqN; ++i) if (g_lq[i] == a) { have = true; break; }
        if (have) continue;
        if (g_lqN >= MAX_ACC && g_lqPos > 0) {              // место занято уже запущенными: сдвигаем очередь к началу
            for (int i = g_lqPos; i < g_lqN; ++i) { g_lq[i - g_lqPos] = g_lq[i]; g_lqTag[i - g_lqPos] = g_lqTag[i]; }
            g_lqN -= g_lqPos;
            g_lqPos = 0;
        }
        if (g_lqN >= MAX_ACC) break;
        g_lq[g_lqN] = a;
        g_lqTag[g_lqN] = (unsigned char)tag;
        ++g_lqN;
        ++added;
    }
    return added;
}

// Меняет запись r местами с соседней (dir = -1 выше, +1 ниже)
static bool QMoveRun(int r, int dir) {
    int st[MAX_ACC], ln[MAX_ACC];
    const int n = QRuns(st, ln);
    const int q = r + dir;
    if (r < 0 || r >= n || q < 0 || q >= n || (dir != -1 && dir != 1)) return false;
    const int a = r < q ? r : q;
    const int s = st[a], la = ln[a], lb = ln[a + 1];
    int ti[MAX_ACC];
    unsigned char tg[MAX_ACC];
    int k = 0;
    for (int i = 0; i < lb; ++i) { ti[k] = g_lq[s + la + i]; tg[k++] = g_lqTag[s + la + i]; }
    for (int i = 0; i < la; ++i) { ti[k] = g_lq[s + i]; tg[k++] = g_lqTag[s + i]; }
    for (int i = 0; i < k; ++i) { g_lq[s + i] = ti[i]; g_lqTag[s + i] = (unsigned char)tg[i]; }
    return true;
}

// Возврат аккаунта a в список остатка (пауза): в начало или в конец; false — уже стоит или нет места
static bool ListReturn(int* list, int* n, int a, bool front) {
    if (a < 0 || a >= g_accN || *n < 0 || *n >= MAX_ACC) return false;
    for (int i = 0; i < *n; ++i) if (list[i] == a) return false;
    int at = *n;
    if (front) { for (int i = *n; i > 0; --i) list[i] = list[i - 1]; at = 0; }
    list[at] = a;
    ++*n;
    return true;
}

// То же для идущей очереди: «в начало» — перед первым ещё не запущенным
static bool QReturn(int a, bool front) {
    if (a < 0 || a >= g_accN) return false;
    for (int i = g_lqPos; i < g_lqN; ++i) if (g_lq[i] == a) return false;
    if (g_lqN >= MAX_ACC && g_lqPos > 0) {
        for (int i = g_lqPos; i < g_lqN; ++i) { g_lq[i - g_lqPos] = g_lq[i]; g_lqTag[i - g_lqPos] = g_lqTag[i]; }
        g_lqN -= g_lqPos;
        g_lqPos = 0;
    }
    if (g_lqN >= MAX_ACC) return false;
    int at = g_lqN;
    if (front) {
        for (int i = g_lqN; i > g_lqPos; --i) { g_lq[i] = g_lq[i - 1]; g_lqTag[i] = g_lqTag[i - 1]; }
        at = g_lqPos;
    }
    g_lq[at] = a;
    g_lqTag[at] = 0;
    ++g_lqN;
    return true;
}

// Убирает запись r из очереди; возвращает, сколько окон убрано (0 — записи нет)
static int QDelRun(int r) {
    int st[MAX_ACC], ln[MAX_ACC];
    const int n = QRuns(st, ln);
    if (r < 0 || r >= n) return 0;
    const int s = st[r], l = ln[r];
    for (int i = s; i + l < g_lqN; ++i) { g_lq[i] = g_lq[i + l]; g_lqTag[i] = g_lqTag[i + l]; }
    g_lqN -= l;
    return l;
}

// Превращает пачку в отдельные окна (чтобы двигать и убирать их по одному); false — запись не пачка или нет такой
static bool QSplitRun(int r) {
    int st[MAX_ACC], ln[MAX_ACC];
    const int n = QRuns(st, ln);
    if (r < 0 || r >= n || ln[r] < 2) return false;
    for (int i = st[r]; i < st[r] + ln[r]; ++i) g_lqTag[i] = 0;
    return true;
}
// <<< LOGIC

static bool g_expandTop;                 // пачки в верхнем меню раскрываются списком аккаунтов (иначе пачка запускается одним щелчком)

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
        char l8[LA_LOGIN_LEN], r8[NICK_W];
        if (!ok || !ParseBat(g_sbuf, (int)got, l8, LA_LOGIN_LEN, r8, NICK_W)) continue;
        wchar_t lw[LA_LOGIN_LEN];
        int n = l8[0] ? MultiByteToWideChar(CP_ACP, 0, l8, -1, lw, LA_LOGIN_LEN) : 0;
        if (n <= 1) {                                       // логин пуст: подписываем именем файла без «.bat»
            int len = lstrlenW(fd.cFileName) - 4, k = 0;
            for (; k < len && k < LA_LOGIN_LEN - 1; ++k) lw[k] = fd.cFileName[k];
            lw[k] = 0;
        }
        wchar_t nw[LA_NICK_LEN];
        DecodeBatText(r8, nw, LA_NICK_LEN);
        ScanAdd(fd.cFileName, lw, nw);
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
    g_minGfx = false;
    g_noDup = true;
    g_requeueFront = false;
    g_expandTop = false;
    g_nameMode = 0;
    g_launchMode = 0;
    g_maxOpen = 0;
    g_locks = 0;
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
    g_minGfx = GetPrivateProfileIntW(L"launch", L"mingfx", 0, g_ini) != 0;
    g_noDup = GetPrivateProfileIntW(L"launch", L"nodup", 1, g_ini) != 0;
    g_requeueFront = GetPrivateProfileIntW(L"launch", L"requeue", 0, g_ini) == 1;
    g_expandTop = GetPrivateProfileIntW(L"launch", L"expandtop", 0, g_ini) != 0;
    v = (int)GetPrivateProfileIntW(L"launch", L"namemode", 0, g_ini);
    g_nameMode = (v >= 0 && v <= 2) ? v : 0;
    g_launchMode = GetPrivateProfileIntW(L"launch", L"mode", 0, g_ini) == 1 ? 1 : 0;
    v = (int)GetPrivateProfileIntW(L"launch", L"maxopen", 0, g_ini);
    g_maxOpen = (v >= 1 && v <= MAX_BATCH_N) ? v : 0;                       // нет ключа: как размер пачки
    g_locks = LockMask((int)GetPrivateProfileIntW(L"launch", L"locks", 0, g_ini));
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
    WritePrivateProfileStringW(L"launch", L"mingfx", g_minGfx ? L"1" : L"0", g_ini);
    WritePrivateProfileStringW(L"launch", L"nodup", g_noDup ? L"1" : L"0", g_ini);
    WritePrivateProfileStringW(L"launch", L"requeue", g_requeueFront ? L"1" : L"0", g_ini);
    WritePrivateProfileStringW(L"launch", L"expandtop", g_expandTop ? L"1" : L"0", g_ini);
    UtoW(num, (unsigned)(g_nameMode < 0 || g_nameMode > 2 ? 0 : g_nameMode));
    WritePrivateProfileStringW(L"launch", L"namemode", num, g_ini);
    WritePrivateProfileStringW(L"launch", L"mode", g_launchMode == 1 ? L"1" : L"0", g_ini);
    if (g_maxOpen >= 1) { UtoW(num, (unsigned)MaxOpen()); WritePrivateProfileStringW(L"launch", L"maxopen", num, g_ini); }
    else WritePrivateProfileStringW(L"launch", L"maxopen", NULL, g_ini);
    if (g_locks) { UtoW(num, g_locks); WritePrivateProfileStringW(L"launch", L"locks", num, g_ini); }
    else WritePrivateProfileStringW(L"launch", L"locks", NULL, g_ini);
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

// Ники известных аккаунтов из батников (список и порядок не меняются, новые аккаунты не добавляются)
static void RefreshNicks() {
    ScanDir(g_dir);
    for (int j = 0; j < g_scanN; ++j) {
        int f = AccByFile(g_scan[j].file);
        if (f >= 0 && !g_acc[f].lock) CopyStr(g_acc[f].nick, g_scan[j].nick, LA_NICK_LEN);
    }
}

// ---------- отметки: настройки, список закрытых окон, статистика (pw_tool.ini) ----------
static bool g_marksOn = true;                  // отмечать галочками пачки и аккаунты, чьи окна запущены из трея и закрыты
static int  g_resetMin = DEF_RESET_MIN;        // время суточного сброса отметок, минут от полуночи
static int  g_lastReset;                       // номер дня последнего выполненного сброса (0 — ещё не было)

static void SaveMarksIni() {
    if (!g_ini[0]) return;
    wchar_t n[12];
    WritePrivateProfileStringW(L"marks", L"on", g_marksOn ? L"1" : L"0", g_ini);
    UtoW(n, (unsigned)g_resetMin);
    WritePrivateProfileStringW(L"marks", L"resetmin", n, g_ini);
    UtoW(n, (unsigned)(g_lastReset < 0 ? 0 : g_lastReset));
    WritePrivateProfileStringW(L"marks", L"lastreset", n, g_ini);
}

static void SaveDoneIni() {
    if (!g_ini[0]) return;
    wchar_t key[12], num[12];
    int old = (int)GetPrivateProfileIntW(L"marks", L"count", 0, g_ini);
    if (old > MAX_ACC) old = MAX_ACC;
    UtoW(num, (unsigned)g_doneN);
    WritePrivateProfileStringW(L"marks", L"count", num, g_ini);
    for (int i = 0; i < g_doneN; ++i) {
        KeyNum(key, L'f', i + 1);
        WritePrivateProfileStringW(L"marks", key, g_done[i], g_ini);
    }
    for (int i = g_doneN; i < old; ++i) {
        KeyNum(key, L'f', i + 1);
        WritePrivateProfileStringW(L"marks", key, NULL, g_ini);
    }
}

static void SaveHistSlot(int slot) {             // записывает один замер и положение кольца
    if (!g_ini[0] || slot < 0 || slot >= HIST_N) return;
    wchar_t key[12], num[12];
    KeyNum(key, L'w', slot + 1);
    UtoW(num, g_hist.v[slot]);
    WritePrivateProfileStringW(L"stats", key, num, g_ini);
    UtoW(num, (unsigned)g_hist.n);
    WritePrivateProfileStringW(L"stats", L"n", num, g_ini);
    UtoW(num, (unsigned)g_hist.pos);
    WritePrivateProfileStringW(L"stats", L"pos", num, g_ini);
}

static void LoadMarksIni() {
    g_marksOn = true;
    g_resetMin = DEF_RESET_MIN;
    g_lastReset = 0;
    DoneClear();
    g_hist.n = 0;
    g_hist.pos = 0;
    if (!g_ini[0]) return;
    g_marksOn = GetPrivateProfileIntW(L"marks", L"on", 1, g_ini) != 0;
    int v = (int)GetPrivateProfileIntW(L"marks", L"resetmin", DEF_RESET_MIN, g_ini);
    g_resetMin = (v >= 0 && v < 1440) ? v : DEF_RESET_MIN;
    g_lastReset = (int)GetPrivateProfileIntW(L"marks", L"lastreset", 0, g_ini);
    if (g_lastReset < 0) g_lastReset = 0;
    int cnt = (int)GetPrivateProfileIntW(L"marks", L"count", 0, g_ini);
    if (cnt > MAX_ACC) cnt = MAX_ACC;
    wchar_t key[12], val[LA_FILE_LEN];
    for (int i = 1; i <= cnt; ++i) {
        KeyNum(key, L'f', i);
        GetPrivateProfileStringW(L"marks", key, L"", val, LA_FILE_LEN, g_ini);
        if (IsBatName(val)) DoneAdd(val);
    }
    v = (int)GetPrivateProfileIntW(L"stats", L"n", 0, g_ini);
    g_hist.n = (v >= 0 && v <= HIST_N) ? v : 0;
    v = (int)GetPrivateProfileIntW(L"stats", L"pos", 0, g_ini);
    g_hist.pos = (v >= 0 && v < HIST_N) ? v : 0;
    for (int k = 0; k < HIST_N; ++k) {
        KeyNum(key, L'w', k + 1);
        unsigned u = GetPrivateProfileIntW(L"stats", key, 0, g_ini);
        g_hist.v[k] = (u >= MIN_SAMPLE_S && u <= MAX_SAMPLE_S) ? u : 0;
    }
    int good = 0;
    for (int k = 0; k < g_hist.n; ++k) if (g_hist.v[k]) ++good;
    if (good != g_hist.n) { g_hist.n = 0; g_hist.pos = 0; }      // повреждённая статистика: начинаем заново
}

// ---------- история запусков: файл pw_tool.hist ----------
// Событие дописывается сразу одной записью в 64 байта (WriteFile без принудительного сброса на диск; событий десятки в день,
// износ диска ничтожен). Откладывать запись нельзя: при сбое или отключении питания именно последние события и нужны.
// Очистка: когда файл перерос лимит (флаг при записи) или раз в сутки (проверка при обрезке памяти, раз в 30 с без обращений
// к диску): свежий хвост копируется во временный файл, который атомарно подменяет основной. Отдельного таймера нет.
// Читается файл только при открытии окна истории и при очистке; в простое ничего не занимает.
static int  g_histKb = HIST_DEF_KB, g_histDays = HIST_DEF_DAYS;
static bool g_histCompact, g_histErr;
static int  g_histDay;                                       // сутки последней проверки сроков (0 — ещё не проверяли)
static unsigned char g_hbuf[HREC * 64];                      // кусок файла при чтении/копировании (64 записи)

static unsigned NowLocalSec() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    return LocalSecs(st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
}

static void HistLog(int type, int sub, int batch, int cnt, const wchar_t* login, const wchar_t* file) {
    if (!g_histPath[0]) return;
    HEv e;
    e.t = NowLocalSec();
    e.type = (unsigned char)type;
    e.sub = (unsigned char)sub;
    e.batch = (unsigned char)(batch < 0 ? 0 : batch > 255 ? 255 : batch);
    e.cnt = (unsigned char)(cnt < 0 ? 0 : cnt > 255 ? 255 : cnt);
    e.fh = file ? HistHash(file) : 0u;
    CopyStr(e.login, login ? login : L"", HL_LOGIN);
    unsigned char b[HREC];
    HistEncode(e, b);
    HANDLE h = CreateFileW(g_histPath, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    bool ok = false;
    DWORD pos = 0;
    if (h != INVALID_HANDLE_VALUE) {
        DWORD sz = GetFileSize(h, NULL);
        if (sz != INVALID_FILE_SIZE) {
            pos = sz - sz % HREC;                            // обрезанный сбоем хвост перезаписывается
            DWORD w = 0;
            ok = SetFilePointer(h, (LONG)pos, NULL, FILE_BEGIN) != INVALID_SET_FILE_POINTER &&
                 WriteFile(h, b, HREC, &w, NULL) && w == HREC;
        }
        CloseHandle(h);
    }
    if (!ok) {
        if (!g_histErr) { g_histErr = true; LogMsg("history: cannot write pw_tool.hist"); }
    } else if (HistOverSize((unsigned long long)pos + HREC, (unsigned)g_histKb)) {
        g_histCompact = true;                                // ужмём при ближайшей обрезке памяти, не прямо сейчас
    }
}

static void HistKillOther(const wchar_t* exe) { HistLog(HE_KILL, 1, 0, 0, exe, NULL); }

static void HistGone(int sub, const wchar_t* login, const wchar_t* file) {
    int a = AccByFile(file);
    HistLog(HE_GONE, sub, a >= 0 ? BatchOfIdx(a) + 1 : 0, 0, login, file);
}

// Последние (не старше срока хранения) события, не более cap, по порядку записи; возвращает число
static int HistLoad(HEv* out, int cap) {
    if (!g_histPath[0] || cap <= 0) return 0;
    HANDLE h = CreateFileW(g_histPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    int cnt = 0;
    DWORD sz = GetFileSize(h, NULL);
    if (sz != INVALID_FILE_SIZE) {
        const unsigned n = sz / HREC, first = n > (unsigned)cap ? n - (unsigned)cap : 0u;
        const unsigned minT = HistAgeCutoff(NowLocalSec(), g_histDays);
        unsigned left = n - first;
        if (SetFilePointer(h, (LONG)(first * HREC), NULL, FILE_BEGIN) != INVALID_SET_FILE_POINTER) {
            while (left > 0 && cnt < cap) {
                DWORD want = left > 64 ? 64 : left, got = 0;
                if (!ReadFile(h, g_hbuf, want * HREC, &got, NULL) || got < HREC) break;
                unsigned rec = got / HREC;
                for (unsigned k = 0; k < rec && cnt < cap; ++k)
                    if (HistDecode(g_hbuf + k * HREC, &out[cnt]) && out[cnt].t >= minT) ++cnt;
                left -= rec;
            }
        }
    }
    CloseHandle(h);
    return cnt;
}

// Очистка по размеру и сроку: оставляет свежий хвост, не больше 3/4 лимита. Копия во временный файл + атомарная подмена.
static void HistMaintain() {
    g_histCompact = false;
    if (!g_histPath[0]) return;
    HANDLE h = CreateFileW(g_histPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD sz = GetFileSize(h, NULL), got = 0;
    if (sz == INVALID_FILE_SIZE || sz < HREC) { CloseHandle(h); return; }
    const unsigned n = sz / HREC, nowT = NowLocalSec();
    unsigned oldest = 0;
    if (ReadFile(h, g_hbuf, HREC, &got, NULL) && got == HREC) oldest = HistTimeOf(g_hbuf);
    if (!HistOverSize(sz, (unsigned)g_histKb) && !(oldest && HistNeedAge(oldest, nowT, g_histDays))) { CloseHandle(h); return; }
    const unsigned cutoff = HistAgeCutoff(nowT, g_histDays);
    unsigned fresh = n, idx = 0;                             // первая запись не старше срока
    SetFilePointer(h, 0, NULL, FILE_BEGIN);
    while (idx < n && fresh == n) {
        DWORD want = (n - idx) > 64 ? 64 : (n - idx);
        if (!ReadFile(h, g_hbuf, want * HREC, &got, NULL) || got < HREC) break;
        unsigned rec = got / HREC;
        for (unsigned k = 0; k < rec; ++k) if (HistTimeOf(g_hbuf + k * HREC) >= cutoff) { fresh = idx + k; break; }
        idx += rec;
    }
    if (fresh == n && idx < n) fresh = 0;                    // не смогли прочитать: по сроку ничего не отбрасываем
    const unsigned start = HistKeepStart(n, HistTargetRecs((unsigned)g_histKb), fresh);
    bool ok = true;
    if (start > 0) {
        wchar_t tmp[MAX_PATH + 8];
        CopyStr(tmp, g_histPath, MAX_PATH + 8);
        Cat(tmp, MAX_PATH + 8, L".tmp");
        HANDLE o = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        ok = o != INVALID_HANDLE_VALUE;
        if (ok) {
            ok = SetFilePointer(h, (LONG)(start * HREC), NULL, FILE_BEGIN) != INVALID_SET_FILE_POINTER;
            unsigned left = n - start;
            while (ok && left > 0) {
                DWORD want = left > 64 ? 64 : left, w = 0;
                if (!ReadFile(h, g_hbuf, want * HREC, &got, NULL) || got < HREC) { ok = false; break; }
                DWORD rec = got / HREC;
                ok = WriteFile(o, g_hbuf, rec * HREC, &w, NULL) && w == rec * HREC;
                left -= rec;
            }
            CloseHandle(o);
        }
        CloseHandle(h);
        h = INVALID_HANDLE_VALUE;
        if (ok) ok = MoveFileExW(tmp, g_histPath, MOVEFILE_REPLACE_EXISTING) != 0;
        if (!ok) DeleteFileW(tmp);
        LogBuf l;
        l.n = 0;
        LbAdd(l, ok ? "history: trimmed, kept " : "history: trim failed, records ");
        LbAddNum(l, ok ? n - start : n, false);
        LogOut(l);
    }
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
}

// Вызывается при обрезке памяти (раз в 30 с): без обращений к диску, пока не пора (файл перерос лимит или сменились сутки)
static void HistTick() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    int day = DaySerial(st.wYear, st.wMonth, st.wDay);
    if (g_histCompact || g_histDay != day) { g_histDay = day; HistMaintain(); }
}

static void LoadHistIni() {
    g_histKb = HIST_DEF_KB;
    g_histDays = HIST_DEF_DAYS;
    if (!g_ini[0]) return;
    int v = (int)GetPrivateProfileIntW(L"hist", L"kb", HIST_DEF_KB, g_ini);
    g_histKb = (v >= HIST_MIN_KB && v <= HIST_MAX_KB) ? v : HIST_DEF_KB;
    v = (int)GetPrivateProfileIntW(L"hist", L"days", HIST_DEF_DAYS, g_ini);
    g_histDays = (v >= 1 && v <= HIST_MAX_DAYS) ? v : HIST_DEF_DAYS;
}

static void SaveHistIni() {
    if (!g_ini[0]) return;
    wchar_t n[12];
    UtoW(n, (unsigned)g_histKb);
    WritePrivateProfileStringW(L"hist", L"kb", n, g_ini);
    UtoW(n, (unsigned)g_histDays);
    WritePrivateProfileStringW(L"hist", L"days", n, g_ini);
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
    if (i >= 0 && i < g_accN) HistLog(HE_WIN, ok ? 0 : 1, BatchOfIdx(i) + 1, 0, g_acc[i].login, g_acc[i].file);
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

static void TrkLaunched(int i);          // слежение за окном запущенного аккаунта (ниже, после плашки)
static void SessCancel(bool say);        // отмена умного запуска (ниже)
static void SessSave();
static int  g_sess;                      // умный запуск: 0 нет, 1 идёт, 2 на паузе
static void TrkSeen(int i, const wchar_t* login);     // уже открытое окно аккаунта берётся под слежение

// >>> DUP
// Уже запущен ли аккаунт: логин берётся из его батника СЕЙЧАС и сверяется с user: в командной строке каждого живого
// elementclient.exe. Командная строка есть с создания процесса, поэтому видны и грузящиеся, и зависшие окна. Ник (role:)
// не участвует. Логин неизвестен или командная строка не читается — запуск не блокируется.
struct DupKey { wchar_t a[LA_LOGIN_LEN], b[LA_LOGIN_LEN]; };   // две кодировки: программы (ANSI) и cmd.exe (OEM)

static void DupKeys(int i, DupKey* k) {
    k->a[0] = 0;
    k->b[0] = 0;
    wchar_t path[MAX_PATH];
    if (i < 0 || i >= g_accN || !MakePath(path, g_dir, g_acc[i].file)) return;
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD got = 0;
    const BOOL ok = ReadFile(f, g_sbuf, LA_BUF, &got, NULL);
    CloseHandle(f);
    char l8[LA_LOGIN_LEN];
    l8[0] = 0;
    if (ok && ParseBat(g_sbuf, (int)got, l8, LA_LOGIN_LEN) && l8[0]) {
        if (MultiByteToWideChar(CP_ACP, 0, l8, -1, k->a, LA_LOGIN_LEN) <= 1) k->a[0] = 0;
        if (MultiByteToWideChar(CP_OEMCP, 0, l8, -1, k->b, LA_LOGIN_LEN) <= 1) k->b[0] = 0;
    }
    for (unsigned j = 0; j < LA_BUF; ++j) g_sbuf[j] = 0;          // в батнике есть пароль
}

// Есть ли живой клиент с таким логином; login получает его логин из командной строки
static bool DupRunning(const DupKey& k, wchar_t* login) {
    DWORD pid[MAX_CLIENTS];
    const int n = FindTargets(pid);
    for (int j = 0; j < n; ++j) {
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid[j]);
        if (!h) continue;
        DWORD code = 0;
        const bool alive = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE;   // завершённые, но ещё в списке, не в счёт
        CloseHandle(h);
        if (!alive) continue;
        TrkLogin(pid[j], login);
        if (login[0] && (EqNoCase(login, k.a) || EqNoCase(login, k.b))) return true;
    }
    login[0] = 0;
    return false;
}

// true — аккаунт i уже запущен или только что запущен; seen — логин найденного клиента (пусто, если клиента ещё нет)
static bool DupCheck(int i, wchar_t* seen) {
    seen[0] = 0;
    if (!g_noDup) return false;
    DupKey k;
    DupKeys(i, &k);
    if (!k.a[0]) return false;
    if (DupRunning(k, seen)) { PendDrop(k.a); return true; }
    return PendHas(k.a, GetTickCount());
}

// Для очереди: то же, и открытое окно берётся под слежение (закрытие по F12 поставит галочку)
static bool DupSkip(int i) {
    wchar_t seen[LA_LOGIN_LEN];
    if (!DupCheck(i, seen)) return false;
    if (seen[0]) TrkSeen(i, seen);
    return true;
}

static void DupLaunched(int i) {
    if (!g_noDup) return;
    DupKey k;
    DupKeys(i, &k);
    PendAdd(k.a, GetTickCount());
}
// <<< DUP

static DWORD g_lqNextAt, g_lqLast;     // когда можно запускать следующее окно; когда запущено последнее
static bool  g_lqLimit, g_lqBlocked;   // у очереди есть ограничение открытых окон (умный запуск, режим «очередь»); очередь ждёт условий
static bool  g_lqHaveLast;             // хотя бы одно окно уже запускалось (g_lqLast верен)
static int   g_rs[MAX_ACC], g_rsN;     // остаток очереди после остановки из меню (g_rsN = 0 — продолжать нечего)
static bool  g_rsLimit;                // у остановленной очереди было ограничение открытых окон
static int   g_hcSub;                  // причина остановки для истории: 2 пауза, 3 отмена умного запуска; 0 — по умолчанию (из меню / прервано)

static int CountClients() {
    DWORD p[MAX_CLIENTS];
    int n = FindTargets(p);
    return n < 0 ? 0 : n;
}

static void LaunchStop(bool say) {                          // say = true: остановка из меню, остаток очереди запоминается
    bool was = g_lqOn;
    if (was && g_lqPos < g_lqN) HistLog(HE_CANCEL, g_hcSub ? g_hcSub : (say ? 1 : 4), 0, g_lqN - g_lqPos, NULL, NULL);   // история: сколько не запущено
    g_hcSub = 0;
    g_rsN = 0;
    if (was && say && g_lqPos < g_lqN) {
        for (int k = g_lqPos; k < g_lqN; ++k) g_rs[k - g_lqPos] = g_lq[k];
        g_rsN = g_lqN - g_lqPos;
        g_rsLimit = g_lqLimit;
    }
    KillTimer(g_hwnd, TIMER_LAUNCH);
    g_lqOn = false;
    g_lqLimit = false;
    g_lqBlocked = false;
    g_lqN = g_lqPos = 0;
    g_lqHold = false;
    if (was && say) ShowToast(L"Запуск остановлен");
}

static bool    g_lqCompose;            // идёт LaunchStart: сообщение первого шага входит в сводку, а не затирает её
static wchar_t g_lqNote[300];

static void LaunchNote(const wchar_t* t) {
    if (g_lqCompose) CopyStr(g_lqNote, t, 300);
    else ShowToast(t);
}

// «head» + имя аккаунта (как в трее) + «tail»
static void NameLine(wchar_t* out, int cap, const wchar_t* head, int i, const wchar_t* tail) {
    out[0] = 0;
    Cat(out, cap, head);
    ToastNames(out + lstrlenW(out), cap - lstrlenW(out), &i, 1, 200, 1);
    Cat(out, cap, tail);
}

// Снимает с головы очереди уже запущенные аккаунты (интервал и лимит окон на них не тратятся)
static int DupDrop(int* skip, int ns) {
    while (g_lqPos < g_lqN && ns < MAX_ACC && DupSkip(g_lq[g_lqPos])) skip[ns++] = g_lq[g_lqPos++];
    return ns;
}

// Один шаг очереди; таймер тикает раз в секунду, пока очередь не пуста. Окно запускается, когда прошёл интервал и
// выполнены условия LaunchGate по ФАКТИЧЕСКОМУ состоянию (сколько клиентов сейчас открыто, сколько ОЗУ свободно), а не
// по расчёту: закрытые через F12 окна освобождают место следующим аккаунтам.
static void LaunchStep() {
    if (!g_lqOn || g_lqHold) return;
    DWORD now = GetTickCount();
    if ((int)(now - g_lqNextAt) < 0) return;
    int skip[MAX_ACC];
    int ns = g_lqBlocked ? 0 : DupDrop(skip, 0);     // пока очередь ждёт, процессы и батник каждую секунду не читаются
    wchar_t dt[300];
    int running = CountClients();
    if (g_lqHaveLast && (DWORD)(now - g_lqLast) < 3000) ++running;   // только что запущенное окно может ещё не быть в списке процессов
    unsigned avail = 0xFFFFFFFFu;                                  // не удалось узнать — не блокируем
    MEMORYSTATUSEX ms;
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) avail = (unsigned)(ms.ullAvailPhys >> 20);
    int gate = LaunchGate(g_lqLimit, running, MaxOpen(), avail, g_clientMb);
    if (gate != GATE_OK && g_lqPos < g_lqN) {
        dt[0] = 0;
        if (ns) DupText(dt, 300, skip, ns);
        if (!g_lqBlocked) {
            g_lqBlocked = true;
            wchar_t w[300];
            NameLine(w, 300, L"Ждёт запуска: ", g_lq[g_lqPos],
                     gate == GATE_FULL ? L" — закройте готовые окна (F12)" : L" — не хватает свободной ОЗУ");
            if (ns) { Cat(w, 300, L"\n"); Cat(w, 300, dt); }
            LaunchNote(w);
        }
        return;
    }
    if (g_lqBlocked) ns = DupDrop(skip, ns);                       // пока ждали, аккаунт могли запустить вручную
    if (g_lqPos >= g_lqN) {                                        // остались только уже запущенные
        if (ns) { DupText(dt, 300, skip, ns); LaunchNote(dt); }
        LaunchStop(false);
        return;
    }
    g_lqBlocked = false;
    int i = g_lq[g_lqPos++];
    const bool ok = LaunchBat(i);
    if (ok) { TrkLaunched(i); DupLaunched(i); }
    wchar_t head[64], note[300], num[12];
    head[0] = 0;
    if (g_lqCompose) {                                      // первое окно: строка внутри сводки
        Cat(head, 64, ok ? L"Сейчас: " : L"Не удалось запустить: ");
    } else {
        Cat(head, 64, ok ? L"Запущено " : L"Не удалось запустить ");
        UtoW(num, (unsigned)g_lqPos); Cat(head, 64, num);
        Cat(head, 64, L" из ");
        UtoW(num, (unsigned)g_lqN); Cat(head, 64, num);
        Cat(head, 64, L": ");
    }
    NameLine(note, 300, head, i, ok ? L"" : L" (см. pw_tool.log)");
    if (ns) { DupText(dt, 300, skip, ns); Cat(note, 300, L"\n"); Cat(note, 300, dt); }
    LaunchNote(note);
    g_lqLast = now;
    g_lqHaveLast = true;
    g_lqNextAt = now + (DWORD)g_delay * 1000u;
    if (g_lqPos >= g_lqN) { KillTimer(g_hwnd, TIMER_LAUNCH); g_lqOn = false; g_lqBlocked = false; }
    RearmHook();                                            // запуск процесса мог задержать ответ хуку: ставим хук заново
}

// Когда можно запускать следующее окно: интервал отсчитывается от последнего запуска (даже если та очередь уже закончилась)
static DWORD QNextAt(DWORD now) {
    if (g_lqHaveLast) {
        const DWORD el = now - g_lqLast, iv = (DWORD)g_delay * 1000u;
        if (el < iv) return now + (iv - el);
    }
    return now;
}

// Пауза очереди без отмены: таймер останавливается, очередь и её порядок сохраняются
static void LaunchHold(bool on) {
    if (!g_lqOn || on == g_lqHold) return;
    wchar_t t[96], num[12];
    t[0] = 0;
    if (on) {
        g_lqHold = true;
        KillTimer(g_hwnd, TIMER_LAUNCH);
        Cat(t, 96, L"Очередь на паузе (осталось ");
        UtoW(num, (unsigned)(g_lqN - g_lqPos)); Cat(t, 96, num);
        Cat(t, 96, L"). Продолжить — в меню трея");
        ShowToast(t);
    } else {
        g_lqHold = false;
        g_lqBlocked = false;
        g_lqNextAt = QNextAt(GetTickCount());
        SetTimer(g_hwnd, TIMER_LAUNCH, 1000, NULL);
        ShowToast(L"Очередь продолжается");
        LaunchStep();
    }
}

// Режим «очередь», очередь уже идёт: новые окна встают в её конец (уже стоящие в очереди пропускаются)
static void LaunchEnqueue(const int* idx, int n, int tag, int kind, int kbatch) {
    const int ahead = g_lqN - g_lqPos;
    const int added = QAppend(idx, n, tag);
    if (added == 0) { ShowToast(n == 1 ? L"Этот аккаунт уже стоит в очереди" : L"Эти аккаунты уже стоят в очереди"); return; }
    g_lqLimit = true;
    wchar_t t[400], num[12];
    t[0] = 0;
    Cat(t, 400, L"В очередь добавлено: ");
    if (tag >= 1 && tag <= MAX_ACC && g_bname[tag - 1][0]) {
        Cat(t, 400, g_bname[tag - 1]);
    } else if (tag) {
        Cat(t, 400, L"Пачка ");
        UtoW(num, (unsigned)tag); Cat(t, 400, num);
    } else {
        ToastNames(t + lstrlenW(t), 400 - lstrlenW(t), idx, n, 56, 2);
    }
    Cat(t, 400, L" (окон: ");
    UtoW(num, (unsigned)added); Cat(t, 400, num);
    Cat(t, 400, L")\nВпереди в очереди окон: ");
    UtoW(num, (unsigned)ahead); Cat(t, 400, num);
    if (added < n) Cat(t, 400, L"\n(часть окон уже была в очереди)");
    if (g_lqHold) Cat(t, 400, L"\nОчередь на паузе: продолжить — в меню трея");
    if (kind) HistLog(HE_QUEUE, kind, kbatch, added, (idx[0] >= 0 && idx[0] < g_accN) ? g_acc[idx[0]].login : L"", NULL);
    ShowToast(t, 4000);
}

static void LaunchStart(const int* idx, int n, bool limitOpen, int kind = 0, int kbatch = 0) {   // kind для истории: 1 пачка, 2 умный запуск, 3 начиная с, 4 продолжение
    if (n <= 0) return;
    const bool qm = g_launchMode == 1;                      // режим «очередь»: всё встаёт в одну очередь, всегда с лимитом открытых окон
    const int tag = (kind == 1 && kbatch >= 1 && kbatch <= MAX_ACC) ? kbatch : 0;
    if (g_lqOn && !qm) { ShowToast(L"Запуск уже идёт: дождитесь конца или остановите его в меню"); return; }
    {                                                       // всё, что просят, уже запущено: очередь, графика и история не трогаются
        int dup[MAX_ACC];
        int nd = 0;
        while (nd < n && nd < MAX_ACC && DupSkip(idx[nd])) { dup[nd] = idx[nd]; ++nd; }
        if (nd == n) {
            wchar_t d[300];
            DupText(d, 300, dup, nd);
            if (kind == 4) g_rsN = 0;                       // продолжать нечего
            ShowToast(d, 4000);
            return;
        }
    }
    if (g_lqOn) {
        LaunchEnqueue(idx, n, tag, kind, kbatch);
        return;
    }
    if (n > MAX_ACC) n = MAX_ACC;
    g_rsN = 0;                                              // новая очередь заменяет запомненный остаток
    for (int i = 0; i < n; ++i) { g_lq[i] = idx[i]; g_lqTag[i] = (unsigned char)tag; }
    g_lqN = n;
    g_lqPos = 0;
    g_lqOn = true;
    g_lqHold = false;
    g_lqLimit = limitOpen || qm;
    g_lqBlocked = false;
    g_lqNextAt = qm ? QNextAt(GetTickCount()) : GetTickCount();
    if (kind) HistLog(HE_QUEUE, kind, kbatch, n, (g_lq[0] >= 0 && g_lq[0] < g_accN) ? g_acc[g_lq[0]].login : L"", NULL);
    bool gfxBad = g_minGfx && !SetMinGraphics();             // «минимум» ставится один раз до первого окна
    g_lqNote[0] = 0;
    SetTimer(g_hwnd, TIMER_LAUNCH, 1000, NULL);
    g_lqCompose = true;
    LaunchStep();                                           // первое окно сразу (если хватает ОЗУ), остальные по таймеру
    g_lqCompose = false;
    wchar_t t[640], num[12];
    t[0] = 0;
    if (n > 1) {                                            // сводка: что запускается, имена, темп и первое окно
        if (kind == 1 && kbatch >= 1 && kbatch <= MAX_ACC && g_bname[kbatch - 1][0]) {
            Cat(t, 640, g_bname[kbatch - 1]);
        } else if (kind == 1) {
            Cat(t, 640, L"Пачка ");
            UtoW(num, (unsigned)kbatch); Cat(t, 640, num);
        } else {
            Cat(t, 640, kind == 2 ? L"Умный запуск" : kind == 3 ? L"Запуск с аккаунта" : kind == 4 ? L"Продолжение запуска" : L"Запуск");
        }
        Cat(t, 640, L" — окон: ");
        UtoW(num, (unsigned)n); Cat(t, 640, num);
        Cat(t, 640, L"\n");
        ToastNames(t + lstrlenW(t), 640 - lstrlenW(t), g_lq, n, 56, 4);
        Cat(t, 640, L"\nИнтервал ");
        UtoW(num, (unsigned)g_delay); Cat(t, 640, num);
        Cat(t, 640, L" с");
        if (g_lqLimit && n > MaxOpen()) {
            Cat(t, 640, L", открыто не больше ");
            UtoW(num, (unsigned)MaxOpen()); Cat(t, 640, num);
        }
        Cat(t, 640, L"\n");
        Cat(t, 640, g_lqNote);
    } else if (g_lqPos > 0 && !g_lqBlocked) {               // одно окно: «Запуск: имя» или причина неудачи
        if (g_lqNote[0] == L'С') NameLine(t, 640, L"Запуск: ", g_lq[0], L"");
        else Cat(t, 640, g_lqNote);
    } else {
        Cat(t, 640, g_lqNote);
    }
    if (gfxBad) Cat(t, 640, L"\nМинимальную графику поставить не удалось");
    ShowToast(t, 5000);
}

static void LaunchBatch(int k) {
    int idx[MAX_ACC];
    LaunchStart(idx, BatchMembers(k, idx), false, 1, k + 1);
}

static void LaunchAll() {
    int idx[MAX_ACC];
    LaunchStart(idx, AllBatchIdx(idx), true, 2);                // все пачки подряд: одновременно открыто не больше размера пачки
}

static void LaunchOne(int i) {
    if (i >= 0 && i < g_accN) LaunchStart(&i, 1, false);
}

// Продолжает остановленную очередь с первого не запущенного аккаунта (тот же режим: с ограничением открытых окон или без)
static void LaunchResume() {
    int idx[MAX_ACC];
    int n = g_rsN;
    if (n <= 0 || n > MAX_ACC) return;
    for (int i = 0; i < n; ++i) idx[i] = g_rs[i];
    LaunchStart(idx, n, g_rsLimit, 4);
}

// «Все пачки» начиная с позиции pos списка (позиции — как в AllBatchIdx): остальные аккаунты подряд, открыто не больше размера пачки
static void LaunchFrom(int pos) {
    int idx[MAX_ACC];
    int n = AllBatchIdx(idx);
    if (pos < 0 || pos >= n) return;
    LaunchStart(idx + pos, n - pos, true, 3);
}

// Умный запуск: аккаунт, закрытый без отметки (F10), возвращается в очередь. 0 — умного запуска нет, 1 — добавлен, 2 — уже стоит
static int SessRequeue(int a) {
    if (g_sess == 2 && g_rsN > 0) {                          // пауза: в запомненный остаток
        if (!ListReturn(g_rs, &g_rsN, a, g_requeueFront)) return 2;
        SessSave();
        return 1;
    }
    if (g_sess != 1) return 0;
    if (g_lqOn) return QReturn(a, g_requeueFront) ? 1 : 2;
    g_lqN = g_lqPos = 0;                                     // все окна уже были запущены: очередь поднимается заново
    if (!QReturn(a, g_requeueFront)) return 0;
    g_rsN = 0;
    g_lqOn = true;
    g_lqHold = false;
    g_lqLimit = true;
    g_lqBlocked = false;
    g_lqNextAt = QNextAt(GetTickCount());
    if (g_minGfx) SetMinGraphics();
    SetTimer(g_hwnd, TIMER_LAUNCH, 1000, NULL);
    return 1;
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
    Cat(info, cap, L" (лимит открытых окон: "); AddNum(info, cap, (unsigned)pl->n); Cat(info, cap, L")");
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

// ---------- замер окон игры ----------
// Память окна — PrivateUsage (выделенная процессу память: столбец «Выделенная память» в Диспетчере задач); как оценка
// «сколько окон влезет» она с запасом. Резерв ОЗУ = занято физической памяти минус окна игры (ReserveFromMeasure); замеряется
// в мастере, когда окно уже в игре. Значение по умолчанию задаёт версия Windows (ReserveForBuild); замер его уточняет, и
// дальше «По ПК» считает по сохранённому числу, а не по текущей загрузке.
// Нагрузка на ЦП при загрузке (только секундомер, ровно одно окно): процессорное время клиента ÷ время от создания
// его процесса до «Стоп». Это загрузка без ваших действий — при условии, что «Стоп» нажат сразу на экране выбора сервера.
struct PwPmc { DWORD cb, faults; SIZE_T peakWs, ws, qpp, qp, qpnp, qnp, pagefile, peakPagefile, priv; };   // PROCESS_MEMORY_COUNTERS_EX
typedef BOOL (WINAPI *GetPmiFn)(HANDLE, PwPmc*, DWORD);

// n — окон измерено (0 — ничего); clientMb — средняя память окна; demandPct: -1 — не замерено; wallMs — интервал, по которому считалась нагрузка
struct Meas { int n, clientMb, demandPct, wallMs, resMb, reserveMb, n1; };   // resMb — сколько физической памяти заняли окна игры

static void MeasZero(Meas* m) { m->n = 0; m->clientMb = 0; m->demandPct = -1; m->wallMs = 0; m->resMb = 0; m->reserveMb = -1; m->n1 = 0; }

static void MeasureClients(Meas* m, bool wantDemand, unsigned expectMs) {
    MeasZero(m);
    HMODULE k = GetModuleHandleW(L"kernel32.dll");
    GetPmiFn gp = k ? reinterpret_cast<GetPmiFn>(Proc(k, "K32GetProcessMemoryInfo")) : NULL;
    if (!gp) return;
    DWORD pids[MAX_CLIENTS];
    int cnt = FindTargets(pids);
    if (cnt <= 0) return;
    FILETIME nowFt;
    GetSystemTimeAsFileTime(&nowFt);
    ULONGLONG sumPriv = 0, sumRes = 0;
    int ok = 0;
    for (int i = 0; i < cnt; ++i) {
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pids[i]);
        if (!h) continue;
        PwPmc pc;
        pc.cb = sizeof(pc);
        pc.priv = 0;
        if (gp(h, &pc, sizeof(pc)) && pc.priv) {
            sumPriv += pc.priv;
            sumRes += (pc.ws < pc.priv) ? pc.ws : pc.priv;        // физически занято окном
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
    m->resMb = (int)(sumRes >> 20);
    unsigned avg = (unsigned)((sumPriv / (ULONGLONG)ok) >> 20);
    m->clientMb = avg < MIN_CLIENT_MB ? MIN_CLIENT_MB : (avg > MAX_CLIENT_MB ? MAX_CLIENT_MB : (int)avg);
}

// ---------- мастер замера: время и нагрузка загрузки, память окна, резерв ОЗУ ----------
// Одно окно, три шага: «Запустить и начать» (аккаунт запускается сам, идёт отсчёт) -> «Стоп» на выборе сервера (время и нагрузка
// окна на ЦП) -> вы доходите до игры и жмёте «Я в игре» (память окна и резерв ОЗУ) -> «Принять всё». Число окон не выбирается:
// нужно ровно одно, то самое, что запущено мастером.
struct SwCtx {
    DarkCtx d;                 // первым: общие обработчики темы работают через CtxOf()
    int state;                 // 0 — ждём запуска, 1 — идёт отсчёт, 2 — ждём «Я в игре», 3 — всё замерено
    DWORD t0, el;              // начало и прошедшее время, мс
    int acc;                   // какой аккаунт запускаем
    int result;                // результат, с
    Meas m1;                   // при «Стоп»: нагрузка на ЦП
    Meas m2;                   // при «Я в игре»: память окна
    Meas out;                  // итог для вызывающего
};

static void SwShow(HWND d, const SwCtx* c) {
    wchar_t t[24];
    FmtTime(t, 24, (unsigned)c->el);
    SetDlgItemTextW(d, IDC_SW_TIME, t);
}

static void SwButtons(HWND d) {
    InvalidateRect(GetDlgItem(d, IDC_SW_GO), NULL, TRUE);
    InvalidateRect(GetDlgItem(d, IDOK), NULL, TRUE);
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
        Cat(t, 700, L"Замер всё сделает сам: запустит аккаунт «");
        Cat(t, 700, g_acc[c->acc].login);
        Cat(t, 700, L"», засечёт время загрузки и нагрузку окна на процессор, а в игре — память окна и резерв ОЗУ. "
                    L"Окна открывать и считать ничего не нужно.\n"
                    L"Перед началом закройте окна игры и тяжёлые программы (видео, загрузки): их нагрузка попадёт в замер. "
                    L"Нажмите «Запустить и начать».");
        SetDlgItemTextW(d, IDC_SW_HINT, t);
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
                if (CountClients() > 0 &&
                    !ShowMsgEx(d, L"Окна игры уже открыты: время и нагрузка замерятся неточно, а запуск того же аккаунта может "
                                  L"выбросить вас из игры. Всё равно начать?", MB_ICONQUESTION, true))
                    return TRUE;
                wchar_t seen[LA_LOGIN_LEN];
                if (DupCheck(c->acc, seen)) {
                    ShowMsg(d, L"Этот аккаунт уже запущен, а замеру нужно новое окно. Закройте его окно или выберите другой аккаунт.",
                            MB_ICONWARNING);
                    return TRUE;
                }
                if (!LaunchBat(c->acc)) {
                    ShowMsg(d, L"Не удалось запустить батник (см. pw_tool.log).", MB_ICONERROR);
                    return TRUE;
                }
                DupLaunched(c->acc);
                RearmHook();
                c->t0 = GetTickCount();
                c->el = 0;
                c->state = 1;
                SetTimer(d, TIMER_SW, 100, NULL);
                SetDlgItemTextW(d, IDC_SW_GO, L"Стоп: выбор сервера");
                SetDlgItemTextW(d, IDC_SW_HINT, L"Идёт отсчёт. Ничего не делайте в окне игры. "
                                                L"Нажмите «Стоп» сразу, как появится выбор сервера (первое место, где нужно ваше действие).");
            } else if (c->state == 1) {
                c->el = GetTickCount() - c->t0;
                c->state = 2;
                KillTimer(d, TIMER_SW);
                MeasureClients(&c->m1, true, (unsigned)c->el);       // нагрузка на ЦП за время загрузки
                SwShow(d, c);
                SetDlgItemTextW(d, IDC_SW_GO, L"Я в игре: замерить");
                SetDlgItemTextW(d, IDC_SW_HINT,
                    L"Время загрузки замерено. Теперь войдите в игру: выберите сервер и персонажа, дождитесь игрового мира и "
                    L"подождите ещё около 30 секунд: на входе памяти меньше, чем в игре.\n"
                    L"Если вы обычно играете с открытыми браузером, мессенджером и т.п., откройте их сейчас: они войдут в резерв ОЗУ. "
                    L"Потом нажмите «Я в игре: замерить».");
            } else if (c->state == 2) {
                MeasureClients(&c->m2, false, 0);
                if (c->m2.n == 0) {
                    ShowMsg(d, L"Не найдено окон игры (elementclient.exe). Дождитесь, пока окно откроется и загрузится, и нажмите снова.",
                            MB_ICONWARNING);
                    return TRUE;
                }
                unsigned total = 0, avail = 0;
                MEMORYSTATUSEX ms;
                ms.dwLength = sizeof(ms);
                if (GlobalMemoryStatusEx(&ms)) { total = (unsigned)(ms.ullTotalPhys >> 20); avail = (unsigned)(ms.ullAvailPhys >> 20); }
                c->out = c->m2;
                c->out.demandPct = c->m1.demandPct;
                c->out.wallMs = c->m1.wallMs;
                c->out.n1 = c->m1.n;
                c->out.reserveMb = total ? ReserveFromMeasure(total, avail, (unsigned)c->m2.resMb) : -1;
                c->state = 3;
                wchar_t t[700];
                t[0] = 0;
                Cat(t, 700, L"Готово.\nВремя загрузки: "); AddNum(t, 700, (unsigned)SecFromMs((unsigned)c->el));
                Cat(t, 700, L" с.\nНагрузка окна при загрузке: ");
                if (c->out.demandPct >= 0) { AddNum(t, 700, (unsigned)c->out.demandPct); Cat(t, 700, L"% одного ядра."); }
                else Cat(t, 700, c->m1.n == 0 ? L"не замерена (при «Стоп» не нашлось окон игры)."
                               : c->m1.n == 1 ? L"не замерена (окно игры уже было открыто до замера)."
                                              : L"не замерена (было открыто несколько окон игры).");
                Cat(t, 700, L"\nПамять окна: "); AddNum(t, 700, (unsigned)c->m2.clientMb); Cat(t, 700, L" МБ");
                if (c->m2.n > 1) { Cat(t, 700, L" (среднее по окнам: "); AddNum(t, 700, (unsigned)c->m2.n); Cat(t, 700, L")"); }
                Cat(t, 700, L".\nРезерв ОЗУ: ");
                if (c->out.reserveMb >= 0) { AddNum(t, 700, (unsigned)c->out.reserveMb); Cat(t, 700, L" МБ (память Windows и ваших программ плюс запас)."); }
                else Cat(t, 700, L"не замерен.");
                const unsigned sk = g_locks & (LK_LOAD | LK_DEMAND | LK_MEM | LK_RESERVE);
                if (sk) {
                    wchar_t nm[100];
                    LockNames(nm, 100, sk);
                    Cat(t, 700, L"\nЗакрыты замком и не изменятся: "); Cat(t, 700, nm); Cat(t, 700, L".");
                }
                Cat(t, 700, L"\nНажмите «Принять всё»: замеренное подставится в поля (кроме закрытых замком). Лишнее поправьте вручную.");
                SetDlgItemTextW(d, IDC_SW_HINT, t);
                SetDlgItemTextW(d, IDOK, L"Принять всё");
                SetDlgItemTextW(d, IDC_SW_GO, L"Готово");
                EnableWindow(GetDlgItem(d, IDOK), TRUE);
                EnableWindow(GetDlgItem(d, IDC_SW_GO), FALSE);
                SendMessageW(d, DM_SETDEFID, IDOK, 0);
            }
            SwButtons(d);
            return TRUE;
        case IDOK:
            if (c->state == 3) { c->result = SecFromMs((unsigned)c->el); EndDialog(d, 1); }
            return TRUE;
        case IDCANCEL:
            EndDialog(d, 0);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

// Возвращает время загрузки в секундах или 0, если замер не принят; остальное — в out (demandPct, clientMb, reserveMb: -1/0 — не замерено)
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
    MeasZero(&c.m1);
    MeasZero(&c.m2);
    MeasZero(&c.out);
    const bool dk = c.d.dark;
    const DWORD BTN = WS_CHILD | WS_VISIBLE | WS_TABSTOP | (dk ? BS_OWNERDRAW : 0);
    alignas(4) WORD buf[460];
    WORD* p = buf;
    PutD(p, DS_MODALFRAME | DS_SETFONT | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU);
    PutD(p, WS_EX_TOPMOST);
    PutW(p, 5);
    PutW(p, 0); PutW(p, 0); PutW(p, 230); PutW(p, 160);
    PutW(p, 0); PutW(p, 0);
    PutS(p, L"Замер параметров окна и ПК");
    PutW(p, 8); PutS(p, L"MS Shell Dlg");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 8, 8, 214, 110, IDC_SW_HINT, 0x0082, L"");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | SS_CENTER, 8, 121, 214, 12, IDC_SW_TIME, 0x0082, L"0:00.0");
    PutItem(p, buf, BTN | WS_GROUP | (dk ? 0 : BS_DEFPUSHBUTTON), 8, 138, 100, 15, IDC_SW_GO, 0x0080, L"Запустить и начать");
    PutItem(p, buf, BTN | WS_DISABLED, 112, 138, 62, 15, IDOK, 0x0080, L"Принять всё");
    PutItem(p, buf, BTN, 176, 138, 46, 15, IDCANCEL, 0x0080, L"Отмена");
    DialogBoxIndirectParamW(g_hInst, reinterpret_cast<LPCDLGTEMPLATEW>(buf), owner, SwProc, reinterpret_cast<LPARAM>(&c));
    *out = c.out;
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
        SessCancel(true);
        MergeScan(changed);                                 // при смене папки старые записи без файла убираются
    }
    SaveLaunch();
}

// ---------- окно «Запуск аккаунтов» ----------
// Блоки: «Аккаунты, пачки и интервал», «1. Замер параметров» (один мастер заполняет четыре поля), «2. Автоматический расчёт». Серые подписи объясняют поля.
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
    wchar_t t[96];                                          // заголовок до 95 символов (раньше 47: длинный обрезался)
    int n = GetWindowTextW(di->hwndItem, t, 96);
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

static bool IsHintId(int id) { return (id >= IDC_LA_H1 && id <= IDC_LA_H5) || id == IDC_LA_H6 || id == IDC_LA_H7 || id == IDC_LA_H8 || id == IDC_LA_H9; }

static void LaModeRefresh(HWND d) {
    SetDlgItemTextW(d, IDC_LA_MODE, g_launchMode == 1 ? L"Режим: очередь (нажмите — ручной)" : L"Режим: ручной (нажмите — очередь)");
    SetDlgItemTextW(d, IDC_LA_H7, g_launchMode == 1
        ? L"Очередь: всё, что запускаете, встаёт в конец одной очереди и стартует по порядку с интервалом, не превышая лимит окон. "
          L"Править очередь: меню трея → «Очередь запуска...». «Макс. открытых окон» — лимит для умного запуска и очереди; расчёт ставит его равным пачке."
        : L"Ручной: окно или пачка стартуют сразу по вашей команде (в пачке — с интервалом). «Макс. открытых окон» — лимит для умного запуска "
          L"и очереди; расчёт ставит его равным пачке (если пачка не закрыта замком).");
    InvalidateRect(GetDlgItem(d, IDC_LA_MODE), NULL, TRUE);
}

// Поля с замками по номеру бита (порядок = LK_*)
static const int LK_EDIT[LK_COUNT] = { IDC_LA_N, IDC_LA_DELAY, IDC_LA_LOAD, IDC_LA_DEMAND, IDC_LA_MEMMB, IDC_LA_RESMB };

static int LockBitOfEdit(int id) {
    for (int b = 0; b < LK_COUNT; ++b) if (LK_EDIT[b] == id) return b;
    return -1;
}

static bool LaLockState(HWND d, int id) {
    if (id == IDC_LK_ACC) {
        int sel = (int)SendDlgItemMessageW(d, IDC_LA_LIST, LB_GETCURSEL, 0, 0);
        return sel >= 0 && sel < g_accN && g_acc[sel].lock != 0;
    }
    return id >= IDC_LK_BASE && id < IDC_LK_BASE + LK_COUNT && ((g_locks >> (id - IDC_LK_BASE)) & 1u) != 0;
}

// Замок: закрытый — залитый корпус и опущенная дужка, открытый — контур и приподнятая дужка. Рисуется кодом, без картинок
static void DrawLockBtn(const DRAWITEMSTRUCT* di, bool dark, bool locked) {
    HDC dc = di->hDC;
    RECT rc = di->rcItem;
    const COLORREF bgc = dark ? CL_BG : GetSysColor(COLOR_BTNFACE);
    HBRUSH b = CreateSolidBrush(bgc);
    FillRect(dc, &rc, b);
    DeleteObject(b);
    const bool off = (di->itemState & ODS_DISABLED) != 0;
    const COLORREF col = off ? (dark ? RGB(90, 90, 90) : GetSysColor(COLOR_GRAYTEXT))
                       : locked ? (dark ? RGB(110, 178, 240) : RGB(0, 84, 160))
                                : (dark ? RGB(150, 150, 150) : RGB(110, 110, 110));
    const int x0 = (rc.left + rc.right) / 2 - 5, y0 = (rc.top + rc.bottom) / 2 - 6;      // значок 11 x 13
    HPEN pen = CreatePen(PS_SOLID, 2, col);
    HGDIOBJ op = SelectObject(dc, pen);
    MoveToEx(dc, x0 + 2, y0 + 6, NULL);                                                // дужка
    LineTo(dc, x0 + 2, locked ? y0 + 2 : y0 + 1);
    LineTo(dc, x0 + 3, locked ? y0 + 1 : y0);
    LineTo(dc, x0 + 7, locked ? y0 + 1 : y0);
    LineTo(dc, x0 + 8, locked ? y0 + 2 : y0 + 1);
    LineTo(dc, x0 + 8, locked ? y0 + 6 : y0 + 3);
    SelectObject(dc, op);
    DeleteObject(pen);
    HPEN bp = CreatePen(PS_SOLID, 1, col);
    HBRUSH fb = CreateSolidBrush(locked ? col : bgc);
    op = SelectObject(dc, bp);
    HGDIOBJ ob = SelectObject(dc, fb);
    RoundRect(dc, x0, y0 + 6, x0 + 11, y0 + 13, 3, 3);                                 // корпус
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(fb);
    DeleteObject(bp);
    if (locked) {                                                                      // замочная скважина
        RECT kh;
        kh.left = x0 + 5; kh.top = y0 + 8; kh.right = x0 + 6; kh.bottom = y0 + 11;
        HBRUSH kb = CreateSolidBrush(bgc);
        FillRect(dc, &kh, kb);
        DeleteObject(kb);
    }
    if (di->itemState & ODS_FOCUS) { RECT fr = rc; InflateRect(&fr, -1, -1); DrawFocusRect(dc, &fr); }
}

static void LaLocksApply(HWND d) {                          // поля под замком становятся «только чтение»
    for (int b = 0; b < LK_COUNT; ++b) {
        SendDlgItemMessageW(d, LK_EDIT[b], EM_SETREADONLY, (WPARAM)((g_locks >> b) & 1u), 0);
        InvalidateRect(GetDlgItem(d, LK_EDIT[b]), NULL, TRUE);
        InvalidateRect(GetDlgItem(d, IDC_LK_BASE + b), NULL, TRUE);
    }
}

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
        wchar_t nl[LA_LOGIN_LEN + LA_NICK_LEN + 8];
        AccLabelM(g_acc[i], 2, nl, LA_LOGIN_LEN + LA_NICK_LEN + 8);           // в окне списка всегда видно и ник, и логин
        Cat(t, LA_LBL, nl);
        Cat(t, LA_LBL, L"  (");
        Cat(t, LA_LBL, g_acc[i].file);
        Cat(t, LA_LBL, L")");
        if (g_acc[i].lock) Cat(t, LA_LBL, L"  [замок]");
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
    EnableWindow(GetDlgItem(d, IDC_LK_ACC), has);
    SetDlgItemTextW(d, IDC_LA_LKTXT, (has && g_acc[sel].lock) ? L"Логин и ник закреплены замком" : L"Логин и ник обновляются поиском");
    InvalidateRect(GetDlgItem(d, IDC_LK_ACC), NULL, TRUE);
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
        SetDlgItemInt(d, IDC_LA_MAXOPEN, (UINT)MaxOpen(), FALSE);
        c->sync = false;
        SendDlgItemMessageW(d, IDC_LA_NAME, EM_LIMITTEXT, LA_NAME_LEN - 1, 0);
        SendDlgItemMessageW(d, IDC_LA_N, EM_LIMITTEXT, 2, 0);
        SendDlgItemMessageW(d, IDC_LA_DELAY, EM_LIMITTEXT, 3, 0);
        SendDlgItemMessageW(d, IDC_LA_LOAD, EM_LIMITTEXT, 3, 0);
        SendDlgItemMessageW(d, IDC_LA_MEMMB, EM_LIMITTEXT, 4, 0);
        SendDlgItemMessageW(d, IDC_LA_RESMB, EM_LIMITTEXT, 5, 0);
        SendDlgItemMessageW(d, IDC_LA_DEMAND, EM_LIMITTEXT, 3, 0);
        SendDlgItemMessageW(d, IDC_LA_MAXOPEN, EM_LIMITTEXT, 2, 0);
        LaModeRefresh(d);
        LaRelabel(d);
        LaSelect(d, 0);
        LaSync(d, c);
        LaInfo(d, c);
        LaLocksApply(d);
        return TRUE;
    }
    if (m == WM_CTLCOLORSTATIC && c) {                      // поле под замком: серый текст, фон как у окна (у обычных полей фон светлее)
        const int lb = LockBitOfEdit(GetDlgCtrlID(reinterpret_cast<HWND>(l)));
        if (lb >= 0 && ((g_locks >> lb) & 1u)) {
            HDC dc = reinterpret_cast<HDC>(w);
            if (c->d.dark) {
                SetTextColor(dc, RGB(150, 150, 150));
                SetBkColor(dc, CL_BG);
                return (INT_PTR)c->d.bg;
            }
            SetTextColor(dc, GetSysColor(COLOR_GRAYTEXT));
            SetBkColor(dc, GetSysColor(COLOR_BTNFACE));
            return (INT_PTR)GetSysColorBrush(COLOR_BTNFACE);
        }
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
        if (c && ((di->CtlID >= (UINT)IDC_LK_BASE && di->CtlID < (UINT)(IDC_LK_BASE + LK_COUNT)) || di->CtlID == (UINT)IDC_LK_ACC)) {
            DrawLockBtn(di, c->d.dark, LaLockState(d, (int)di->CtlID));
            return TRUE;
        }
        if (c && c->d.dark) { DrawDarkItem(di, &c->d); return TRUE; }
        return FALSE;
    }
    case WM_DESTROY:
        if (c) DarkFree(&c->d);
        return FALSE;
    case WM_COMMAND: {
        if (!c) break;
        int sel = (int)SendDlgItemMessageW(d, IDC_LA_LIST, LB_GETCURSEL, 0, 0);
        const int cid = LOWORD(w);
        if ((cid >= IDC_LK_BASE && cid < IDC_LK_BASE + LK_COUNT) || cid == IDC_LK_ACC) {      // замки
            if (HIWORD(w) == BN_CLICKED || HIWORD(w) == BN_DOUBLECLICKED) {
                if (cid == IDC_LK_ACC) {
                    if (sel >= 0 && sel < g_accN) { g_acc[sel].lock = g_acc[sel].lock ? 0 : 1; LaRelabel(d); LaSync(d, c); }
                } else {
                    g_locks ^= 1u << (cid - IDC_LK_BASE);
                    LaLocksApply(d);
                }
            }
            return TRUE;
        }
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
                if (ok && v >= 1 && v <= MAX_BATCH_N) {
                    g_perBatch = (int)v;
                    if (g_maxOpen == 0) LaSetNum(d, c, IDC_LA_MAXOPEN, PerB());   // лимит окон пока «как пачка»: поле следует за ней
                    LaRelabel(d); LaSync(d, c);
                }
            }
            return TRUE;
        case IDC_LA_MODE:
            g_launchMode = g_launchMode == 1 ? 0 : 1;
            LaModeRefresh(d);
            return TRUE;
        case IDC_LA_MAXOPEN:
            if (HIWORD(w) == EN_CHANGE && !c->sync) {
                const int v = ReadNum(d, IDC_LA_MAXOPEN, 1, MAX_BATCH_N, -1);
                if (v > 0) g_maxOpen = v;                  // с этого момента лимит задан явно и от размера пачки не зависит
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
            if (sec > 0) {                                  // принято: замеренное подставляется в поля, кроме закрытых замком
                const unsigned wm = MeasWriteMask(g_locks, sec, ms.demandPct, ms.clientMb, ms.reserveMb);
                if (wm & LK_LOAD) { g_loadT = sec; LaSetNum(d, c, IDC_LA_LOAD, sec); }
                if (wm & LK_DEMAND) { g_demand = ms.demandPct; LaSetNum(d, c, IDC_LA_DEMAND, ms.demandPct); }
                if (wm & LK_MEM) { g_clientMb = ms.clientMb; LaSetNum(d, c, IDC_LA_MEMMB, ms.clientMb); }
                if (wm & LK_RESERVE) { g_reserveMb = ms.reserveMb; LaSetNum(d, c, IDC_LA_RESMB, ms.reserveMb); }
                LaReadRes(d, c);
            }
            return TRUE;
        }
        case IDC_LA_CALC:
        case IDC_LA_CALC2: {
            wchar_t info[1100];
            Plan pl;
            LaReadRes(d, c);                                // берём значения прямо из полей
            CalcPlan(LOWORD(w) == IDC_LA_CALC2, g_loadT, g_clientMb, g_reserveMb, g_demand, &pl, info, 1100);
            int nn = 0, dd = 0;
            PlanApplyLocks(pl, g_locks, g_perBatch, g_delay, g_loadT, &nn, &dd);   // поля под замком остаются как есть
            g_perBatch = nn;
            g_delay = dd;
            if (!(g_locks & LK_N)) { g_maxOpen = nn; LaSetNum(d, c, IDC_LA_MAXOPEN, nn); }   // лимит открытых окон = рекомендуемая пачка (закрытая замком пачка лимит не двигает)
            LaSetNum(d, c, IDC_LA_N, nn);
            LaSetNum(d, c, IDC_LA_DELAY, dd);
            const unsigned lk = g_locks & (LK_N | LK_DELAY);
            if (lk) {
                wchar_t nm[100];
                LockNames(nm, 100, lk);
                Cat(info, 1100, L"\nЗамок: "); Cat(info, 1100, nm);
                Cat(info, 1100, L" — оставлено как у вас. Итог: аккаунтов в пачке ");
                AddNum(info, 1100, (unsigned)nn);
                Cat(info, 1100, L", интервал ");
                AddNum(info, 1100, (unsigned)dd);
                Cat(info, 1100, L" с.");
            }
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
    SessCancel(true);                                       // список будет меняться: текущий запуск (и умный запуск) прерываем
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
    const DWORD LKB = WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW;      // кнопка-замок (рисуется кодом в обеих темах)
    alignas(4) WORD buf[3600];
    WORD* p = buf;
    PutD(p, DS_MODALFRAME | DS_SETFONT | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU);
    PutD(p, 0);
    PutW(p, 49);
    PutW(p, 0); PutW(p, 0); PutW(p, 564); PutW(p, 292);
    PutW(p, 0); PutW(p, 0);
    PutS(p, L"Запуск аккаунтов");
    PutW(p, 8); PutS(p, L"MS Shell Dlg");
    // ----- левая колонка: аккаунты и пачки -----
    PutItem(p, buf, SEC, 8, 6, 178, 10, IDC_LA_SEC1, 0x0082, L"Аккаунты и пачки");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
            8, 18, 178, 54, IDC_LA_LIST, 0x0083, L"");
    PutItem(p, buf, BTN, 8,   75, 56, 14, IDC_LA_UP,   0x0080, L"Вверх");
    PutItem(p, buf, BTN, 66,  75, 56, 14, IDC_LA_DOWN, 0x0080, L"Вниз");
    PutItem(p, buf, BTN, 124, 75, 62, 14, IDC_LA_DEL,  0x0080, L"Убрать");
    PutItem(p, buf, BTN, 8, 92, 178, 14, IDC_LA_SCAN, 0x0080, L"Найти батники в папке игры");
    PutItem(p, buf, LBL, 8, 108, 178, 27, IDC_LA_H1, 0x0082,
            L"Меняет: список — добавляет новые батники, у известных обновляет логин и ник (кроме закрытых замком).");
    PutItem(p, buf, LKB, 8, 138, 14, 13, IDC_LK_ACC, 0x0080, L"");
    PutItem(p, buf, LBL, 26, 139, 160, 10, IDC_LA_LKTXT, 0x0082, L"");
    PutItem(p, buf, BTN, 8, 152, 178, 14, IDC_LA_SINGLE, 0x0080, L"");
    PutItem(p, buf, BTN, 8, 169, 178, 14, IDC_LA_HIDE,   0x0080, L"");
    PutItem(p, buf, LBL, 8, 185, 178, 27, IDC_LA_H8, 0x0082,
            L"«Отдельно» и «Пачка в трее» меняют только выбранный аккаунт или его пачку; название пачки — в поле ниже.");
    PutItem(p, buf, LBL, 8, 217, 66, 10, 0xFFFF, 0x0082, L"Название пачки:");
    PutItem(p, buf, EDT, 76, 214, 110, 13, IDC_LA_NAME, 0x0081, L"");
    // ----- правая колонка: шаг 1 (один замер заполняет четыре поля) -----
    PutItem(p, buf, SEC, 196, 6, 176, 10, IDC_LA_SEC2, 0x0082, L"1. Замер параметров окна и ПК");
    PutItem(p, buf, LBL, 196, 20, 118, 10, 0xFFFF, 0x0082, L"Время загрузки окна, с:");
    PutItem(p, buf, EDT | ES_NUMBER, 316, 18, 30, 13, IDC_LA_LOAD, 0x0081, L"");
    PutItem(p, buf, LKB, 354, 18, 14, 13, IDC_LK_BASE + 2, 0x0080, L"");
    PutItem(p, buf, LBL, 196, 36, 118, 10, 0xFFFF, 0x0082, L"Нагрузка окна, %:");
    PutItem(p, buf, EDT | ES_NUMBER, 316, 34, 30, 13, IDC_LA_DEMAND, 0x0081, L"");
    PutItem(p, buf, LKB, 354, 34, 14, 13, IDC_LK_BASE + 3, 0x0080, L"");
    PutItem(p, buf, LBL, 196, 52, 118, 10, 0xFFFF, 0x0082, L"Память окна, МБ:");
    PutItem(p, buf, EDT | ES_NUMBER, 316, 50, 34, 13, IDC_LA_MEMMB, 0x0081, L"");
    PutItem(p, buf, LKB, 354, 50, 14, 13, IDC_LK_BASE + 4, 0x0080, L"");
    PutItem(p, buf, LBL, 196, 68, 118, 10, 0xFFFF, 0x0082, L"Резерв ОЗУ, МБ:");
    PutItem(p, buf, EDT | ES_NUMBER, 316, 66, 34, 13, IDC_LA_RESMB, 0x0081, L"");
    PutItem(p, buf, LKB, 354, 66, 14, 13, IDC_LK_BASE + 5, 0x0080, L"");
    PutItem(p, buf, BTN, 196, 84, 176, 14, IDC_LA_MEAS, 0x0080, L"Замерить все параметры...");
    PutItem(p, buf, LBL, 196, 101, 176, 56, IDC_LA_H3, 0x0082,
            L"Меняет: время загрузки, нагрузку и память окна, резерв ОЗУ (кроме закрытых замком). Программа сама запустит "
            L"аккаунт: нажмите «Стоп» на выборе сервера и дойдите до игры. Резерв по умолчанию: Win 10 — 2,8 ГБ, Win 11 — 4,4 ГБ.");
    PutItem(p, buf, LBL, 196, 159, 176, 33, IDC_LA_H9, 0x0082,
            L"Замок справа от поля: закрыт — поле не редактируется, замер и расчёт его не меняют, но учитывают. Замки запоминаются.");
    PutItem(p, buf, LBL, 196, 194, 176, 28, IDC_LA_INFO, 0x0082, L"");
    // ----- третья колонка: шаг 2 (три колонки, чтобы окно помещалось по высоте при масштабе 125%) -----
    PutItem(p, buf, SEC, 380, 6, 176, 10, IDC_LA_SEC4, 0x0082, L"2. Автоматический расчёт");
    PutItem(p, buf, LBL, 380, 20, 116, 10, 0xFFFF, 0x0082, L"Аккаунтов в пачке:");
    PutItem(p, buf, EDT | ES_NUMBER, 500, 18, 30, 13, IDC_LA_N, 0x0081, L"");
    PutItem(p, buf, LKB, 538, 18, 14, 13, IDC_LK_BASE + 0, 0x0080, L"");
    PutItem(p, buf, LBL, 380, 36, 116, 10, 0xFFFF, 0x0082, L"Интервал запусков, с:");
    PutItem(p, buf, EDT | ES_NUMBER, 500, 34, 30, 13, IDC_LA_DELAY, 0x0081, L"");
    PutItem(p, buf, LKB, 538, 34, 14, 13, IDC_LK_BASE + 1, 0x0080, L"");
    PutItem(p, buf, LBL, 380, 52, 116, 10, 0xFFFF, 0x0082, L"Макс. открытых окон:");
    PutItem(p, buf, EDT | ES_NUMBER, 500, 50, 30, 13, IDC_LA_MAXOPEN, 0x0081, L"");
    PutItem(p, buf, BTN, 380, 66, 176, 14, IDC_LA_MODE, 0x0080, L"");
    PutItem(p, buf, LBL, 380, 83, 176, 62, IDC_LA_H7, 0x0082, L"");
    PutItem(p, buf, BTN, 380, 148, 176, 15, IDC_LA_CALC, 0x0080, L"По ПК");
    PutItem(p, buf, LBL, 380, 165, 176, 42, IDC_LA_H5, 0x0082,
            L"Меняет: «Аккаунтов в пачке» и «Интервал» (кроме закрытых замком). По железу: ядра, вся ОЗУ, диск; "
            L"не зависит от запущенных программ. Берёт поля шага 1.");
    PutItem(p, buf, BTN, 380, 209, 176, 15, IDC_LA_CALC2, 0x0080, L"По нагрузке");
    PutItem(p, buf, LBL, 380, 226, 176, 42, IDC_LA_H6, 0x0082,
            L"Меняет: «Аккаунтов в пачке» и «Интервал» (кроме закрытых замком). Берёт загрузку ЦП и свободную ОЗУ "
            L"в момент нажатия и считает их постоянными. Резерв не нужен.");
    PutItem(p, buf, LBL, 8, 240, 364, 20, IDC_LA_ORDER, 0x0082,
            L"Порядок: шаг 1 — один раз (или впишите числа сами), потом шаг 2. Нужное вам значение закройте замком.");
    PutItem(p, buf, BTN | WS_GROUP | (dk ? 0 : BS_DEFPUSHBUTTON), 434, 272, 58, 15, IDOK, 0x0080, L"Сохранить");
    PutItem(p, buf, BTN, 498, 272, 58, 15, IDCANCEL, 0x0080, L"Отмена");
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

// ---------- плашка окна ----------
// Показывает данные активного окна игры: логин, ник, пароль, время запуска и работы, ОЗУ, ЦП (набор полей выбирается в
// «Настройки → Плашка окна...»). По умолчанию ВЫКЛ. Пока выкл: нет окна, подписки на смену окна, таймера и класса окна.
// Вкл: одна событийная подписка SetWinEventHook на смену активного окна (без опроса). Плашка создаётся, когда в фокусе окно
// игры, и уничтожается при уходе из игры. Таймер раз в секунду есть, ТОЛЬКО если выбрано динамическое поле (время работы,
// память, ЦП); только статические поля — таймера нет вообще. Логин/ник/пароль читаются один раз при смене окна из командной
// строки процесса игры (ключи user:, role:, pwd: — те же, что в батнике); пароль читается только при включённой галочке,
// держится в памяти, пока плашка на экране, затем стирается и никогда не пишется в журнал. Плашка не берёт фокус и не
// перехватывает мышь. Расход на обновление замеряется (кольцо из последних 60 замеров, только в памяти) и выводится в настройках.
#define TIMER_INFO    6
#define INFO_MARGIN   12
#define IDC_IN_ON     600     // окно «Плашка окна»: галочки (600..602), поля (610..617), схема, итог
#define IDC_IN_TOP    601
#define IDC_IN_LINK   602
#define IDC_IN_F0     610     // 610..622 — поля, по биту маски
#define IN_FIELDS     13
#define IDC_IN_POS    630
#define IDC_IN_COST   631
#define IDC_IN_H1     632
#define IDC_IN_MODE   633
#define IDC_IN_H2     634
#define TIMER_OSDCHK  8       // на главном окне: перепроверка через 0,2 с после смены окна
#define TIMER_OSDGAME 9       // на главном окне: только режим «пока открыта игра», раз в 3 с
static const wchar_t INFO_CLASS[] = L"pw_tool_info";
static bool      g_infoOn;                  // функция включена
static bool      g_infoTop = true;          // поверх всех окон
static bool      g_infoLink;                // положение = положение уведомлений
static int       g_infoPos = 1;             // 0..8, по умолчанию сверху по центру
static unsigned  g_infoFields = INFO_DEF;
static HWINEVENTHOOK g_infoHook, g_infoHook2;
static int       g_infoMode;                // см. OsdView
static bool      g_infoLive;                // показанное окно игры сейчас в фокусе
static DWORD     g_infoSeen;                // PID активного окна при последнем обновлении
static int       g_cpuPct = -1, g_sysPct = -1;
static ULONGLONG g_sysIdle, g_sysTot, g_sysWall;
static HWND      g_info;
static HFONT     g_infoFont;
static bool      g_infoDark, g_infoReg;
static WNDCLASSW g_iwc;
static HANDLE    g_ih;                      // процесс показываемого окна (пока плашка на экране)
static DWORD     g_infoPid;
static ULONGLONG g_infoBorn, g_infoPrevCpu, g_infoPrevWall;
static HWND      g_infoFg;
static wchar_t   g_iLogin[LA_LOGIN_LEN], g_iRole[40], g_iPwd[40];
struct InfoLine { wchar_t lab[16]; wchar_t val[40]; };
static InfoLine  g_il[16];
static int       g_ilN, g_infoW, g_infoH, g_infoLW, g_infoLH;
static CostRing  g_cost;                    // замеры расхода за последнюю минуту
static unsigned  g_costKb;                  // прирост рабочего набора программы при показе, КБ
static bool      g_costKbOk;
static GetPmiFn  g_infoPmi;

typedef LONG (WINAPI *NtQipFn)(HANDLE, ULONG, PVOID, ULONG, PULONG);
struct PwUStr { USHORT len, max; PWSTR buf; };               // UNICODE_STRING
alignas(8) static BYTE g_ibuf[2304];                          // ответ ProcessCommandLineInformation (в нём пароль: стирается сразу)

static void InfoWipeSecrets() {
    for (int i = 0; i < (int)sizeof(g_ibuf); ++i) g_ibuf[i] = 0;
    for (int i = 0; i < 40; ++i) g_iPwd[i] = 0;
}

// Читает логин/ник/пароль (только выбранные поля) из командной строки процесса; нет данных — поля пустые
static void InfoReadCmd(HANDLE h, unsigned mask) {
    g_iLogin[0] = 0; g_iRole[0] = 0; g_iPwd[0] = 0;
    wchar_t rawRole[NICK_W];
    rawRole[0] = 0;
    if (!InfoCmd(mask)) return;
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    NtQipFn q = nt ? reinterpret_cast<NtQipFn>(Proc(nt, "NtQueryInformationProcess")) : NULL;
    if (!q) return;
    ULONG got = 0;
    LONG st = q(h, 60 /* ProcessCommandLineInformation */, g_ibuf, sizeof(g_ibuf), &got);
    bool found = false;
    if (st >= 0) {
        PwUStr* u = reinterpret_cast<PwUStr*>(g_ibuf);
        BYTE* b = reinterpret_cast<BYTE*>(u->buf);
        if (b && b >= g_ibuf + sizeof(PwUStr) && b + u->len + sizeof(wchar_t) <= g_ibuf + sizeof(g_ibuf)) {
            u->buf[u->len / sizeof(wchar_t)] = 0;
            if (mask & (INFO_LOGIN | INFO_ROLE)) found = CmdArg(u->buf, L"user:", g_iLogin, LA_LOGIN_LEN);   // логин нужен и для ника: ник сверяется с батником
            if (mask & INFO_ROLE) CmdArg(u->buf, L"role:", rawRole, NICK_W);
            if (mask & INFO_PWD) CmdArg(u->buf, L"pwd:", g_iPwd, 40);
        }
    }
    for (int i = 0; i < (int)sizeof(g_ibuf); ++i) g_ibuf[i] = 0;
    if ((mask & INFO_LOGIN) && !found) LogMsg("info: no user: in process command line");
    if (mask & INFO_ROLE) {                                 // cmd.exe мог исказить кодировку ника: восстанавливаем, при неудаче — ник из батника
        const int a = AccByLogin(g_iLogin);
        RecoverNick(rawRole, a >= 0 ? g_acc[a].nick : L"", g_iRole, 40);
    }
}

// Открывает процесс, если это клиент игры; иначе NULL
static HANDLE InfoOpenGame(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return NULL;
    wchar_t name[MAX_PATH];
    if (!ExeName(h, name) || !EqNoCase(name, TARGET_EXE)) { CloseHandle(h); return NULL; }
    return h;
}

static void InfoLineAdd(const wchar_t* lab, const wchar_t* val) {
    if (g_ilN >= 16) return;
    CopyStr(g_il[g_ilN].lab, lab, 16);
    CopyStr(g_il[g_ilN].val, val, 40);
    ++g_ilN;
}

static bool SessForecast(Fc* f);                            // прогноз умного запуска (ниже)
static void FcText(wchar_t* out, int cap, unsigned sec) {
    wchar_t t[24];
    FmtDur(t, 24, sec);
    out[0] = 0;
    Cat(out, cap, L"≈ ");
    Cat(out, cap, t);
}

static bool InfoAlive() {
    DWORD code = 0;
    return g_ih && GetExitCodeProcess(g_ih, &code) && code == STILL_ACTIVE;
}

// Строки оверлея по выбранным полям; обращается к системе только за выбранным
static void InfoBuild() {
    g_ilN = 0;
    wchar_t v[40];
    const unsigned f = g_infoFields;
    FILETIME cr, ex, kr, us, nowFt;
    bool haveT = false;
    if (g_ih && (f & (INFO_START | INFO_UPTIME | INFO_CPU))) haveT = GetProcessTimes(g_ih, &cr, &ex, &kr, &us) != 0;
    GetSystemTimeAsFileTime(&nowFt);
    const ULONGLONG now = FtU(nowFt);
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    unsigned totalMb = 0, usedMb = 0;
    if (f & (INFO_MEMPT | INFO_MEMWT | INFO_RAMTOT | INFO_RAMUSE)) {
        MEMORYSTATUSEX ms;
        ms.dwLength = sizeof(ms);
        if (GlobalMemoryStatusEx(&ms)) {
            totalMb = (unsigned)(ms.ullTotalPhys >> 20);
            usedMb = (unsigned)((ms.ullTotalPhys - ms.ullAvailPhys) >> 20);
        }
    }
    if (g_ih) {
        if (!g_infoLive) InfoLineAdd(L"Окно", L"не в фокусе");
        if (f & INFO_LOGIN) InfoLineAdd(L"Логин", g_iLogin[0] ? g_iLogin : L"не определён");
        if ((f & INFO_ROLE) && g_iRole[0]) InfoLineAdd(L"Ник", g_iRole);
        if (f & INFO_PWD) InfoLineAdd(L"Пароль", g_iPwd[0] ? g_iPwd : L"—");
        if (f & INFO_START) {
            FILETIME lf;
            SYSTEMTIME st;
            if (haveT && FileTimeToLocalFileTime(&cr, &lf) && FileTimeToSystemTime(&lf, &st)) FmtClock(v, 40, st.wHour, st.wMinute, st.wSecond);
            else CopyStr(v, L"—", 40);
            InfoLineAdd(L"Запущено", v);
        }
        if (f & INFO_UPTIME) {
            if (haveT && now > FtU(cr)) FmtDur(v, 40, (now - FtU(cr)) / 10000000ULL);
            else CopyStr(v, L"—", 40);
            InfoLineAdd(L"Работает", v);
        }
        if (f & (INFO_MEMP | INFO_MEMW)) {
            PwPmc pc;
            pc.cb = sizeof(pc);
            pc.priv = 0;
            pc.ws = 0;
            bool ok = g_infoPmi && g_infoPmi(g_ih, &pc, sizeof(pc));
            for (int k = 0; k < 2; ++k) {
                if (!(f & (k ? INFO_MEMW : INFO_MEMP))) continue;
                if (ok) FmtMb(v, 40, (unsigned)((k ? pc.ws : pc.priv) >> 20), (f & (k ? INFO_MEMWT : INFO_MEMPT)) ? totalMb : 0);
                else CopyStr(v, L"—", 40);
                InfoLineAdd(k ? L"ОЗУ физически" : L"ОЗУ выделено", v);
            }
        }
        if (f & INFO_CPU) {
            if (haveT) {
                ULONGLONG cpu = FtU(kr) + FtU(us);
                int p = CpuPctOf(cpu - g_infoPrevCpu, now - g_infoPrevWall, si.dwNumberOfProcessors);
                if (p >= 0) { g_cpuPct = p; g_infoPrevCpu = cpu; g_infoPrevWall = now; }
            }
            if (g_cpuPct >= 0) { UtoW(v, (unsigned)g_cpuPct); Cat(v, 40, L"%"); }
            else CopyStr(v, L"—", 40);
            InfoLineAdd(L"ЦП окна", v);
        }
    }
    if (f & INFO_CPUSYS) {
        FILETIME i, k, u;
        if (now - g_sysWall >= 5000000ULL && GetSystemTimes(&i, &k, &u)) {
            const ULONGLONG idle = FtU(i), tot = FtU(k) + FtU(u);
            if (g_sysWall) g_sysPct = SysCpuPct(idle - g_sysIdle, tot - g_sysTot);
            g_sysIdle = idle; g_sysTot = tot; g_sysWall = now;
        }
        if (g_sysPct >= 0) { UtoW(v, (unsigned)g_sysPct); Cat(v, 40, L"%"); }
        else CopyStr(v, L"—", 40);
        InfoLineAdd(L"ЦП системы", v);
    }
    if (f & (INFO_RAMTOT | INFO_RAMUSE)) {
        if (!totalMb) CopyStr(v, L"—", 40);
        else if (f & INFO_RAMUSE) FmtMb(v, 40, usedMb, (f & INFO_RAMTOT) ? totalMb : 0);
        else FmtMb(v, 40, totalMb, 0);
        InfoLineAdd((f & INFO_RAMUSE) ? L"ОЗУ занято" : L"ОЗУ в ПК", v);
    }
    Fc fc;
    if (SessForecast(&fc)) {                                // во время умного запуска: сколько осталось по прошлой работе
        FcText(v, 40, fc.win);   InfoLineAdd(L"До конца окна", v);
        FcText(v, 40, fc.batch); InfoLineAdd(L"До конца пачки", v);
        FcText(v, 40, fc.sess);  InfoLineAdd(L"До конца сессии", v);
        if (fc.few) InfoLineAdd(L"Прогноз", L"мало данных");
    }
}

// Уведомления должны быть выше плашки: после любого изменения порядка окон поднимаем уведомление
static void InfoKeepToastAbove() {
    if (g_toast) SetWindowPos(g_toast, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

// Размер и положение по строкам; first — первый показ или смена окна (размер пересчитывается заново, иначе только растёт)
static void InfoLayout(bool first) {
    if (!g_info || g_ilN <= 0) return;
    HDC dc = GetDC(g_info);
    HGDIOBJ of = SelectObject(dc, g_infoFont);
    int lw = 0, vw = 0, lh = 14;
    for (int i = 0; i < g_ilN; ++i) {
        SIZE a, b;
        a.cx = a.cy = b.cx = b.cy = 0;
        GetTextExtentPoint32W(dc, g_il[i].lab, lstrlenW(g_il[i].lab), &a);
        GetTextExtentPoint32W(dc, g_il[i].val, lstrlenW(g_il[i].val), &b);
        if (a.cx > lw) lw = a.cx;
        if (b.cx > vw) vw = b.cx;
        if (a.cy > lh) lh = a.cy;
    }
    SelectObject(dc, of);
    ReleaseDC(g_info, dc);
    int lineH = lh + 3;
    int w = 12 + lw + 10 + vw + 12, h = 16 + g_ilN * lineH - 3;
    if (!first && w <= g_infoW && h == g_infoH) return;     // на тиках окно только растёт: без дрожания ширины
    if (!first && w < g_infoW) w = g_infoW;
    g_infoW = w; g_infoH = h; g_infoLW = lw; g_infoLH = lineH;
    RECT wa;
    wa.left = 0; wa.top = 0; wa.right = GetSystemMetrics(SM_CXSCREEN); wa.bottom = GetSystemMetrics(SM_CYSCREEN);
    MONITORINFO mi;
    mi.cbSize = sizeof(mi);
    HMONITOR hm = MonitorFromWindow(g_infoFg, MONITOR_DEFAULTTOPRIMARY);
    if (hm && GetMonitorInfoW(hm, &mi)) wa = mi.rcWork;
    else SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int x, y;
    ToastPos(g_infoLink ? g_toastPos : g_infoPos, w, h, &wa, INFO_MARGIN, &x, &y);
    if (first) {
        SetWindowPos(g_info, g_infoTop ? HWND_TOPMOST : HWND_NOTOPMOST, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        InfoKeepToastAbove();
    } else {
        SetWindowPos(g_info, NULL, x, y, w, h, SWP_NOACTIVATE | SWP_NOZORDER);
    }
    SetWindowRgn(g_info, CreateRoundRectRgn(0, 0, w + 1, h + 1, 12, 12), TRUE);
    InvalidateRect(g_info, NULL, TRUE);
}

static void InfoRefresh(HWND fg, bool force);

// Сверка с настоящим активным окном (как F12): событие могло потеряться или прийти с устаревшим окном
static bool InfoSync() {
    HWND fg = GetForegroundWindow();
    DWORD pid = fg ? TargetPid(fg) : 0;
    if (pid == g_infoSeen && !(g_ih && !InfoAlive())) return false;
    InfoRefresh(fg, false);
    return true;
}

// Обновление по таймеру: сверка окна, затем пересборка строк; время работы замеряется для окна настроек
static void InfoTick() {
    if (!g_info || InfoSync()) return;
    if (!InfoDyn(g_infoFields) && g_sess != 1) return;
    LARGE_INTEGER t0, t1, fr;
    QueryPerformanceCounter(&t0);
    InfoBuild();
    InfoLayout(false);
    InvalidateRect(g_info, NULL, FALSE);
    UpdateWindow(g_info);                                   // перерисовка внутри замера
    QueryPerformanceCounter(&t1);
    QueryPerformanceFrequency(&fr);
    if (fr.QuadPart > 0 && t1.QuadPart >= t0.QuadPart) {
        if (g_cost.mask != g_infoFields) CostReset(&g_cost, g_infoFields);
        CostAdd(&g_cost, (unsigned)((t1.QuadPart - t0.QuadPart) * 1000000LL / fr.QuadPart));
    }
}

static LRESULT CALLBACK InfoProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        COLORREF bg = g_infoDark ? RGB(43, 43, 43)    : RGB(249, 249, 249);
        COLORREF fg = g_infoDark ? RGB(255, 255, 255) : RGB(32, 32, 32);
        COLORREF lb = g_infoDark ? RGB(150, 150, 150) : RGB(100, 100, 100);
        COLORREF bd = g_infoDark ? RGB(84, 84, 84)    : RGB(205, 205, 205);
        HBRUSH bb = CreateSolidBrush(bg);
        HPEN bp = CreatePen(PS_SOLID, 1, bd);
        HGDIOBJ ob = SelectObject(dc, bb);
        HGDIOBJ op = SelectObject(dc, bp);
        RoundRect(dc, 0, 0, rc.right, rc.bottom, 12, 12);
        SelectObject(dc, op);
        SelectObject(dc, ob);
        DeleteObject(bp);
        DeleteObject(bb);
        SetBkMode(dc, TRANSPARENT);
        HGDIOBJ of = SelectObject(dc, g_infoFont);
        for (int i = 0; i < g_ilN; ++i) {
            RECT r = rc;
            r.top = 8 + i * g_infoLH;
            r.bottom = r.top + g_infoLH;
            r.left = 12;
            r.right = 12 + g_infoLW;
            SetTextColor(dc, lb);
            DrawTextW(dc, g_il[i].lab, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            r.left = 12 + g_infoLW + 10;
            r.right = rc.right - 8;
            SetTextColor(dc, fg);
            DrawTextW(dc, g_il[i].val, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
        SelectObject(dc, of);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    case WM_TIMER:
        if (w == TIMER_INFO) InfoTick();
        return 0;
    case WM_DESTROY:
        KillTimer(h, TIMER_INFO);
        if (g_infoFont) { DeleteObject(g_infoFont); g_infoFont = NULL; }
        g_info = NULL;
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static bool InfoCreate() {
    if (!g_infoReg) {
        g_iwc.lpfnWndProc   = InfoProc;
        g_iwc.hInstance     = g_hInst;
        g_iwc.lpszClassName = INFO_CLASS;
        if (!RegisterClassW(&g_iwc)) return false;
        g_infoReg = true;
    }
    g_infoDark = IsDarkNow();
    g_info = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT | (g_infoTop ? WS_EX_TOPMOST : 0),
                             INFO_CLASS, L"", WS_POPUP, 0, 0, 10, 10, NULL, NULL, g_hInst, NULL);
    if (!g_info) return false;
    SetLayeredWindowAttributes(g_info, 0, 232, LWA_ALPHA);   // чуть прозрачная; с WS_EX_TRANSPARENT мышь проходит сквозь плашку
    g_infoFont = CreateFontW(-13, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    return true;
}

// Убирает плашку и всё, что к ней относится: окно, таймер, шрифт, дескриптор процесса, пароль в памяти
static void InfoHide() {
    bool was = g_info || g_ih;
    if (g_info) DestroyWindow(g_info);                      // WM_DESTROY: таймер, шрифт
    if (g_ih) { CloseHandle(g_ih); g_ih = NULL; }
    g_infoPid = 0;
    g_infoSeen = 0;
    g_infoLive = false;
    g_cpuPct = -1; g_sysPct = -1; g_sysWall = 0;
    g_iLogin[0] = 0; g_iRole[0] = 0;
    InfoWipeSecrets();
    if (!g_infoOn && g_infoReg && UnregisterClassW(INFO_CLASS, g_hInst)) g_infoReg = false;
    if (was) Trim();
}

// Приводит оверлей в соответствие с активным окном и режимом показа
static void InfoRefresh(HWND fg, bool force) {
    if (!g_infoOn) { InfoHide(); return; }
    const DWORD seen = fg ? TargetPid(fg) : 0;
    const DWORD pid = seen == GetCurrentProcessId() ? 0 : seen;
    const bool alive = InfoAlive();
    if (!force && g_info && seen == g_infoSeen && !(g_ih && !alive)) return;
    HANDLE h = pid ? InfoOpenGame(pid) : NULL;
    const int games = (!h && g_infoMode == 2) ? CountClients() : 0;
    const int view = OsdView(g_infoMode, h != NULL, alive, games);
    if (view == OSD_HIDE) {
        if (h) CloseHandle(h);
        InfoHide();
        g_infoSeen = seen;
        return;
    }
    g_infoSeen = seen;
    g_infoLive = view == OSD_LIVE;
    if (view == OSD_LIVE) {
        g_infoFg = fg;
        if (g_ih && alive && pid == g_infoPid && !force) {
            CloseHandle(h);
        } else {
            if (g_ih) CloseHandle(g_ih);
            g_ih = h;
            g_infoPid = pid;
            FILETIME cr, ex, kr, us, nowFt;
            g_infoBorn = 0;
            g_infoPrevCpu = 0;
            g_cpuPct = -1;
            GetSystemTimeAsFileTime(&nowFt);
            if (GetProcessTimes(h, &cr, &ex, &kr, &us)) { g_infoBorn = FtU(cr); g_infoPrevCpu = FtU(kr) + FtU(us); }
            g_infoPrevWall = FtU(nowFt);
            InfoReadCmd(h, g_infoFields);
        }
    } else if (view == OSD_LAST) {
        if (force) InfoReadCmd(g_ih, g_infoFields);          // набор полей мог измениться
    } else if (view == OSD_SYS) {
        if (g_ih) { CloseHandle(g_ih); g_ih = NULL; }
        g_infoPid = 0;
        g_iLogin[0] = 0; g_iRole[0] = 0;
        InfoWipeSecrets();
        g_infoFg = fg;
    }
    const bool fresh = (g_info == NULL);
    PwPmc pc;
    pc.cb = sizeof(pc);
    pc.ws = 0;
    bool haveMem = fresh && g_infoPmi && g_infoPmi(GetCurrentProcess(), &pc, sizeof(pc));
    SIZE_T before = pc.ws;
    if (fresh && !InfoCreate()) { InfoHide(); return; }
    InfoBuild();
    if (g_ilN == 0) { InfoHide(); g_infoSeen = seen; return; }   // показывать нечего
    InfoLayout(true);
    SetTimer(g_info, TIMER_INFO, 1000, NULL);               // сверка активного окна и динамические поля
    if (haveMem) {                                          // сколько рабочего набора добавило появление плашки (пик, потом обрезается)
        UpdateWindow(g_info);
        PwPmc p2;
        p2.cb = sizeof(p2);
        p2.ws = 0;
        if (g_infoPmi(GetCurrentProcess(), &p2, sizeof(p2))) {
            g_costKb = p2.ws > before ? (unsigned)((p2.ws - before) >> 10) : 0;
            g_costKbOk = true;
        }
    }
    Trim();
}

static void CALLBACK InfoWinEvent(HWINEVENTHOOK, DWORD ev, HWND hwnd, LONG, LONG, DWORD, DWORD) {
    (void)ev; (void)hwnd;                                   // окно из события не берём: спрашиваем настоящее активное
    if (!g_infoOn) return;
    InfoRefresh(GetForegroundWindow(), false);
    SetTimer(g_hwnd, TIMER_OSDCHK, 200, NULL);
}

static void InfoCheckTimer() {
    KillTimer(g_hwnd, TIMER_OSDCHK);
    if (g_infoOn) InfoRefresh(GetForegroundWindow(), false);
}

static void InfoGameTimer() {                              // режим «пока открыта игра»
    if (!g_infoOn || g_infoMode != 2) { KillTimer(g_hwnd, TIMER_OSDGAME); return; }
    const bool any = CountClients() > 0;
    if (!any && g_info) InfoHide();
    else if (any && !g_info) InfoRefresh(GetForegroundWindow(), true);
}

// Применяет текущие настройки: включает/выключает подписку и плашку (при выключении всё освобождается)
static void InfoApply() {
    if (g_infoOn) {
        if (!g_infoHook) {
            HMODULE k = GetModuleHandleW(L"kernel32.dll");
            g_infoPmi = k ? reinterpret_cast<GetPmiFn>(Proc(k, "K32GetProcessMemoryInfo")) : NULL;
            g_infoHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, NULL, InfoWinEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
            if (!g_infoHook) {
                LogMsg("info: SetWinEventHook failed");
                ShowToast(L"Оверлей: не удалось подписаться на смену окна");
                g_infoOn = false;
            }
        }
        if (g_infoOn && !g_infoHook2)
            g_infoHook2 = SetWinEventHook(EVENT_SYSTEM_MINIMIZEEND, EVENT_SYSTEM_MINIMIZEEND, NULL, InfoWinEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
        if (g_infoOn) InfoRefresh(GetForegroundWindow(), true);
    }
    if (g_infoOn && g_infoMode == 2) SetTimer(g_hwnd, TIMER_OSDGAME, 3000, NULL);
    else KillTimer(g_hwnd, TIMER_OSDGAME);
    if (!g_infoOn) {
        if (g_infoHook) { UnhookWinEvent(g_infoHook); g_infoHook = NULL; }
        if (g_infoHook2) { UnhookWinEvent(g_infoHook2); g_infoHook2 = NULL; }
        KillTimer(g_hwnd, TIMER_OSDCHK);
        InfoHide();
    }
    Trim();
}

static void LoadInfoIni() {
    g_infoOn = false; g_infoTop = true; g_infoLink = false; g_infoPos = 1; g_infoFields = INFO_DEF; g_infoMode = 0;
    if (!g_ini[0]) return;
    g_infoOn = GetPrivateProfileIntW(L"info", L"on", 0, g_ini) != 0;
    g_infoTop = GetPrivateProfileIntW(L"info", L"top", 1, g_ini) != 0;
    g_infoLink = GetPrivateProfileIntW(L"info", L"link", 0, g_ini) != 0;
    int p = (int)GetPrivateProfileIntW(L"info", L"pos", 1, g_ini);
    g_infoPos = (p >= 0 && p <= 8) ? p : 1;
    g_infoFields = InfoMask((int)GetPrivateProfileIntW(L"info", L"fields", INFO_DEF, g_ini));
    p = (int)GetPrivateProfileIntW(L"info", L"mode", 0, g_ini);
    g_infoMode = (p >= 0 && p <= 2) ? p : 0;
}

static void SaveInfoIni() {
    if (!g_ini[0]) return;
    wchar_t n[12];
    WritePrivateProfileStringW(L"info", L"on",   g_infoOn   ? L"1" : L"0", g_ini);
    WritePrivateProfileStringW(L"info", L"top",  g_infoTop  ? L"1" : L"0", g_ini);
    WritePrivateProfileStringW(L"info", L"link", g_infoLink ? L"1" : L"0", g_ini);
    UtoW(n, (unsigned)g_infoPos);
    WritePrivateProfileStringW(L"info", L"pos", n, g_ini);
    UtoW(n, g_infoFields);
    WritePrivateProfileStringW(L"info", L"fields", n, g_ini);
    UtoW(n, (unsigned)g_infoMode);
    WritePrivateProfileStringW(L"info", L"mode", n, g_ini);
}

static void InfoShutdown() {                                // выход из программы
    g_infoOn = false;
    InfoApply();
}

// ---------- умный запуск, отметки закрытых окон ----------
// Слежение за окнами, запущенными из трея: раз в 2 с (ТОЛЬКО пока есть такие окна или идёт умный запуск) сверяются логины
// запущенных клиентов (из их командной строки, ключ user:) с логинами аккаунтов. Окно закрылось — аккаунт отмечен; когда
// закрыты окна всех аккаунтов пачки, пачка отмечена в меню. Время между закрытиями окон копится в статистике и даёт прогноз.
struct Trk { wchar_t file[LA_FILE_LEN]; wchar_t login[LA_LOGIN_LEN]; DWORD t; unsigned char st; };   // st: 1 запущено, ещё не видно; 2 видно
static Trk  g_trk[MAX_ACC];
static int  g_trkN;
struct RunC { DWORD pid; wchar_t login[LA_LOGIN_LEN]; };
static RunC g_rc[MAX_CLIENTS];
static int  g_rcN;
static DWORD g_refT;                         // от какого момента считается время на текущее окно
static bool g_refOk, g_refFresh;             // отсчёт идёт; первый интервал после запуска (включает загрузку) в статистику не берётся
static bool g_sessAdopt;                     // после перезапуска программы: подхватить уже открытые окна при продолжении

static void TrkLogin(DWORD pid, wchar_t* out) {
    out[0] = 0;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return;
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    NtQipFn q = nt ? reinterpret_cast<NtQipFn>(Proc(nt, "NtQueryInformationProcess")) : NULL;
    if (q) {
        ULONG got = 0;
        if (q(h, 60 /* ProcessCommandLineInformation */, g_ibuf, sizeof(g_ibuf), &got) >= 0) {
            PwUStr* u = reinterpret_cast<PwUStr*>(g_ibuf);
            BYTE* b = reinterpret_cast<BYTE*>(u->buf);
            if (b && b >= g_ibuf + sizeof(PwUStr) && b + u->len + sizeof(wchar_t) <= g_ibuf + sizeof(g_ibuf)) {
                u->buf[u->len / sizeof(wchar_t)] = 0;
                CmdArg(u->buf, L"user:", out, LA_LOGIN_LEN);
            }
        }
        for (int i = 0; i < (int)sizeof(g_ibuf); ++i) g_ibuf[i] = 0;     // в строке есть пароль: стираем сразу
    }
    CloseHandle(h);
}

// Список запущенных клиентов с логинами (логин процесса читается один раз, дальше из кэша по PID)
static bool TrkRefreshRunning() {
    DWORD pids[MAX_CLIENTS];
    int m = FindTargets(pids);
    if (m < 0) return false;
    RunC nc[MAX_CLIENTS];
    for (int i = 0; i < m; ++i) {
        nc[i].pid = pids[i];
        int f = -1;
        for (int j = 0; j < g_rcN; ++j) if (g_rc[j].pid == pids[i]) { f = j; break; }
        if (f >= 0) CopyStr(nc[i].login, g_rc[f].login, LA_LOGIN_LEN);
        else TrkLogin(pids[i], nc[i].login);
    }
    for (int i = 0; i < m; ++i) { g_rc[i].pid = nc[i].pid; CopyStr(g_rc[i].login, nc[i].login, LA_LOGIN_LEN); }
    g_rcN = m;
    return true;
}

static bool TrkRunning(const wchar_t* login) {
    if (!login[0]) return false;
    for (int i = 0; i < g_rcN; ++i) if (g_rc[i].login[0] && EqNoCase(g_rc[i].login, login)) return true;
    return false;
}

static void TrkRemove(int t) {
    for (int j = t; j < g_trkN - 1; ++j) {
        CopyStr(g_trk[j].file, g_trk[j + 1].file, LA_FILE_LEN);
        CopyStr(g_trk[j].login, g_trk[j + 1].login, LA_LOGIN_LEN);
        g_trk[j].t = g_trk[j + 1].t;
        g_trk[j].st = g_trk[j + 1].st;
    }
    --g_trkN;
}

// >>> SEEN
static int TrkFind(const wchar_t* file) {
    for (int t = 0; t < g_trkN; ++t) if (CmpNoCase(g_trk[t].file, file) == 0) return t;
    return -1;
}

// Окно аккаунта уже открыто (запуск пропущен): берём под слежение, чтобы F12 поставил галочку и умный запуск его дождался.
// Один логин дважды не берётся (две записи одного аккаунта).
static void TrkSeen(int i, const wchar_t* login) {
    if (i < 0 || i >= g_accN || g_trkN >= MAX_ACC || TrkFind(g_acc[i].file) >= 0) return;
    for (int t = 0; t < g_trkN; ++t) if (EqNoCase(g_trk[t].login, login)) return;
    const int f = g_trkN++;
    CopyStr(g_trk[f].file, g_acc[i].file, LA_FILE_LEN);
    CopyStr(g_trk[f].login, login, LA_LOGIN_LEN);
    g_trk[f].t = GetTickCount();
    g_trk[f].st = 2;
    if (g_trkN == 1) { g_refT = g_trk[f].t; g_refOk = true; g_refFresh = true; }
    SetTimer(g_hwnd, TIMER_TRK, 2000, NULL);
}
// <<< SEEN

static void TrkLaunched(int i) {
    if (i < 0 || i >= g_accN) return;
    DWORD now = GetTickCount();
    int f = TrkFind(g_acc[i].file);
    if (f < 0) {
        if (g_trkN >= MAX_ACC) return;
        f = g_trkN++;
        CopyStr(g_trk[f].file, g_acc[i].file, LA_FILE_LEN);
    }
    CopyStr(g_trk[f].login, g_acc[i].login, LA_LOGIN_LEN);
    g_trk[f].t = now;
    g_trk[f].st = 1;
    if (g_trkN == 1) { g_refT = now; g_refOk = true; g_refFresh = true; }
    SetTimer(g_hwnd, TIMER_TRK, 2000, NULL);
}

// Окна, уже открытые к моменту продолжения паузы после перезапуска программы: подхватываем по логину
static void TrkAdopt() {
    if (!TrkRefreshRunning()) return;
    for (int c = 0; c < g_rcN; ++c) {
        if (!g_rc[c].login[0]) continue;
        for (int i = 0; i < g_accN; ++i) {
            if (!EqNoCase(g_acc[i].login, g_rc[c].login) || AccDone(i) || TrkFind(g_acc[i].file) >= 0 || g_trkN >= MAX_ACC) continue;
            int f = g_trkN++;
            CopyStr(g_trk[f].file, g_acc[i].file, LA_FILE_LEN);
            CopyStr(g_trk[f].login, g_acc[i].login, LA_LOGIN_LEN);
            g_trk[f].t = GetTickCount();
            g_trk[f].st = 2;
            break;
        }
    }
}

// Сколько окон осталось в текущей пачке и во всей сессии (включая то, что открыто и ждёт работы)
static void SessRemain(int* rb, int* rs) {
    int cand[MAX_ACC * 2], n = 0;
    for (int t = 0; t < g_trkN && n < MAX_ACC * 2; ++t) {
        int idx = AccByFile(g_trk[t].file);
        if (idx >= 0) cand[n++] = idx;
    }
    if (g_lqOn) { for (int k = g_lqPos; k < g_lqN && n < MAX_ACC * 2; ++k) cand[n++] = g_lq[k]; }
    else        { for (int k = 0; k < g_rsN && n < MAX_ACC * 2; ++k) cand[n++] = g_rs[k]; }
    *rs = n;
    *rb = 0;
    if (n == 0) return;
    int mn = cand[0];
    for (int i = 1; i < n; ++i) if (cand[i] < mn) mn = cand[i];
    int b = BatchOfIdx(mn);
    if (b < 0) { *rb = 1; return; }
    for (int i = 0; i < n; ++i) if (BatchOfIdx(cand[i]) == b) ++*rb;
}

static bool SessForecast(Fc* f) {
    if (g_sess != 1) return false;
    int rb = 0, rs = 0;
    SessRemain(&rb, &rs);
    if (rs <= 0) return false;
    unsigned el = g_refOk ? (unsigned)((GetTickCount() - g_refT) / 1000u) : 0;
    FcCalc(HistAvg(&g_hist), g_hist.n, el, rb, rs, f);
    return true;
}

static void SessPlateRefresh() {
    if (g_infoOn) InfoRefresh(GetForegroundWindow(), true);
}

static void SessSave() {                                   // пауза переживает перезапуск программы: остаток очереди в ini
    if (!g_ini[0]) return;
    WritePrivateProfileStringW(L"session", NULL, NULL, g_ini);
    if (g_sess != 2 || g_rsN <= 0) return;
    wchar_t key[12], num[12];
    UtoW(num, (unsigned)g_rsN);
    WritePrivateProfileStringW(L"session", L"count", num, g_ini);
    for (int i = 0; i < g_rsN; ++i) {
        KeyNum(key, L'q', i + 1);
        if (g_rs[i] >= 0 && g_rs[i] < g_accN) WritePrivateProfileStringW(L"session", key, g_acc[g_rs[i]].file, g_ini);
    }
}

static void SessLoad() {
    g_sess = 0;
    if (!g_ini[0]) return;
    int cnt = (int)GetPrivateProfileIntW(L"session", L"count", 0, g_ini);
    if (cnt <= 0 || cnt > MAX_ACC) return;
    wchar_t key[12], val[LA_FILE_LEN];
    int n = 0;
    for (int i = 1; i <= cnt; ++i) {
        KeyNum(key, L'q', i);
        GetPrivateProfileStringW(L"session", key, L"", val, LA_FILE_LEN, g_ini);
        int a = IsBatName(val) ? AccByFile(val) : -1;
        if (a >= 0 && n < MAX_ACC) g_rs[n++] = a;
    }
    if (n <= 0) { SessSave(); return; }
    g_rsN = n;
    g_rsLimit = true;
    g_sess = 2;
    g_sessAdopt = true;
    SetTimer(g_hwnd, TIMER_TRK, 2000, NULL);
}

static void SessCancel(bool say) {
    bool was = g_sess != 0;
    const bool q = g_lqOn;
    const int rem = q ? g_lqN - g_lqPos : g_rsN;
    if (was) g_hcSub = 3;                                    // для истории: отмена умного запуска, а не обычное прерывание
    LaunchStop(false);
    if (was && !(q && rem > 0)) HistLog(HE_CANCEL, 3, 0, rem, NULL, NULL);   // на паузе очереди нет: событие пишем здесь
    g_sess = 0;
    g_sessAdopt = false;
    if (was) { SessSave(); if (say) ShowToast(L"Умный запуск отменён"); SessPlateRefresh(); }
}

static void SessStart() {
    if (g_sess) { ShowToast(L"Умный запуск уже идёт: пауза и отмена — в меню трея"); return; }
    if (g_lqOn) { ShowToast(L"Сейчас идёт запуск: дождитесь конца очереди или остановите её в меню трея"); return; }
    int all[MAX_ACC], idx[MAX_ACC];
    int n = AllBatchIdx(all), m = 0;
    for (int k = 0; k < n; ++k) if (!(g_marksOn && AccDone(all[k]))) idx[m++] = all[k];    // уже проработанные пропускаем
    if (m == 0) { ShowToast(n ? L"Все аккаунты уже отмечены (проработаны). Отметки сбросятся в назначенное время" : L"В пачках нет аккаунтов"); return; }
    if (m == n) LaunchAll(); else LaunchStart(idx, m, true, 2);
    if (!g_lqOn) return;
    g_sess = 1;
    g_sessAdopt = false;
    g_refT = GetTickCount(); g_refOk = true; g_refFresh = true;
    SetTimer(g_hwnd, TIMER_TRK, 2000, NULL);
    SessPlateRefresh();
}

static void SessPause() {
    if (g_sess != 1 || !g_lqOn) return;
    g_hcSub = 2;                                             // для истории: пауза
    LaunchStop(true);                                        // остаток очереди запоминается
    if (g_rsN <= 0) return;
    g_sess = 2;
    g_refOk = false;
    SessSave();
    wchar_t t[96], num[12];
    t[0] = 0;
    Cat(t, 96, L"Умный запуск на паузе (осталось ");
    UtoW(num, (unsigned)g_rsN); Cat(t, 96, num);
    Cat(t, 96, L"). Продолжить — в меню трея");
    ShowToast(t);
    SessPlateRefresh();
}

static void SessResume() {
    if (g_sess != 2 || g_rsN <= 0 || g_lqOn) return;
    if (g_sessAdopt) { TrkAdopt(); g_sessAdopt = false; }
    g_sess = 1;
    g_refT = GetTickCount(); g_refOk = true; g_refFresh = true;
    LaunchResume();
    if (!g_lqOn && g_rsN > 0) { g_sess = 2; return; }       // остаток пуст (всё уже запущено) — сессия ждёт закрытия окон
    SessSave();
    SetTimer(g_hwnd, TIMER_TRK, 2000, NULL);
    SessPlateRefresh();
}

// Окно закрыто: аккаунт отмечается; интервал с прошлого закрытия — в статистику (кроме первого после запуска/продолжения)
static void TrkClosed(const wchar_t* file, DWORD now) {
    if (g_marksOn && DoneAdd(file)) SaveDoneIni();
    if (g_sess == 2) { g_refOk = false; return; }
    if (g_refOk && !g_refFresh) {
        unsigned sec = (now - g_refT) / 1000u;
        int slot = g_hist.pos;
        if (HistAdd(&g_hist, sec)) SaveHistSlot(slot);
    }
    g_refFresh = false;
    g_refT = now;
    g_refOk = true;
}

// F10 убил окно игры: отметки нет, интервал в прогноз не берётся; в умном запуске аккаунт возвращается в очередь
static void TrkDiscard(int t, int a, DWORD now) {
    if (t >= 0) {
        TrkRemove(t);
        if (g_sess != 2) { g_refT = now; g_refOk = true; g_refFresh = true; }
    }
    int q = 0;
    if (a >= 0 && InBatch(g_acc[a]) && !(g_marksOn && AccDone(a))) q = SessRequeue(a);
    wchar_t msg[300];
    if (a >= 0) NameLine(msg, 300, L"Закрыто без отметки: ", a, L"");
    else CopyStr(msg, g_sess ? L"Закрыто без отметки. Логин не определён: в очередь не добавлено" : L"Закрыто без отметки", 300);
    Cat(msg, 300, L"\n«Проработано» не поставлено");
    if (q == 1) Cat(msg, 300, g_requeueFront ? L"\nВозвращён в начало очереди" : L"\nВозвращён в конец очереди");
    else if (q == 2) Cat(msg, 300, L"\nУже стоит в очереди");
    ShowToast(msg, 4000);
    if (q == 1) SessPlateRefresh();
}

// F12 / F10 убили окно игры: событие в историю; после F12 у отслеживаемого окна ставится «проработано» (окно закрыто намеренно)
static void TrkKilled(const wchar_t* login, bool noMark) {
    PendDrop(login);                                        // убитый аккаунт можно запускать сразу
    int t = -1, a = -1;
    wchar_t f[LA_FILE_LEN];
    f[0] = 0;
    if (login[0]) for (int i = 0; i < g_trkN; ++i) if (EqNoCase(g_trk[i].login, login)) { t = i; break; }
    if (t >= 0) { CopyStr(f, g_trk[t].file, LA_FILE_LEN); a = AccByFile(f); }
    else if (login[0]) a = AccByLogin(login);
    HistLog(HE_KILL, noMark ? 3 : 0, a >= 0 ? BatchOfIdx(a) + 1 : 0, 0, login, a >= 0 ? g_acc[a].file : NULL);
    if (noMark) { TrkDiscard(t, a, GetTickCount()); return; }
    if (t >= 0) { TrkRemove(t); TrkClosed(f, GetTickCount()); }
}

// >>> GONE
// Есть клиент, чей логин не прочитался: не появившееся окно может быть им, второй раз такой аккаунт не запускаем
static bool TrkUnknownRunning() {
    for (int i = 0; i < g_rcN; ++i) if (!g_rc[i].login[0]) return true;
    return false;
}

// Окна пропали без F12/F10 (вылет, крестик, не появились): в умном запуске аккаунты возвращаются в очередь, без лимита.
// back — номера записей в порядке убывания места в списке слежения (-1 — запись не найдена).
static void TrkReturn(const int* back, int n) {
    int got[MAX_ACC], m = 0;
    for (int k = 0; k < n; ++k) {
        const int i = back[g_requeueFront ? k : n - 1 - k];   // чтобы в очереди остался порядок запуска
        if (i < 0 || !InBatch(g_acc[i]) || (g_marksOn && AccDone(i))) continue;
        if (SessRequeue(i) == 1) got[m++] = i;
    }
    if (!m) return;
    wchar_t msg[400];
    msg[0] = 0;
    Cat(msg, 400, L"Окно пропало: ");
    ToastNames(msg + lstrlenW(msg), 400 - lstrlenW(msg), got, m, 56, 3);
    Cat(msg, 400, g_requeueFront ? L"\nВозвращено в начало очереди" : L"\nВозвращено в конец очереди");
    ShowToast(msg, 4000);
    SessPlateRefresh();
}

static void TrkTick() {
    if (TrkRefreshRunning()) {
        int back[MAX_ACC], nb = 0;
        DWORD now = GetTickCount();
        for (int t = g_trkN - 1; t >= 0; --t) {
            if (TrkRunning(g_trk[t].login)) { g_trk[t].st = 2; continue; }
            if (g_trk[t].st == 2) {                             // окно пропало, а F12 по нему не нажимали (убитые сняты в TrkKilled): вылет, обрыв, закрыто вручную
                wchar_t f[LA_FILE_LEN], lg[LA_LOGIN_LEN];
                CopyStr(f, g_trk[t].file, LA_FILE_LEN);
                CopyStr(lg, g_trk[t].login, LA_LOGIN_LEN);
                TrkRemove(t);
                HistGone(0, lg, f);                             // отметка «проработано» НЕ ставится
                PendDrop(lg);                                   // вылет в первые 20 с: запуск не считать дублем
                back[nb++] = AccByFile(f);
                if (g_sess != 2) { g_refT = now; g_refOk = true; g_refFresh = true; }   // странный интервал в прогноз не берём
            } else if ((DWORD)(now - g_trk[t].t) > 120000u) {   // окно так и не появилось (сбой запуска или логин не определился)
                LogMsg("track: window not seen within 2 min, not marked");
                HistGone(1, g_trk[t].login, g_trk[t].file);
                if (!TrkUnknownRunning()) back[nb++] = AccByFile(g_trk[t].file);
                TrkRemove(t);
            }
        }
        TrkReturn(back, nb);                                    // до проверки «умный запуск завершён»
    }
    if (g_sess == 2 && g_rsN == 0) { g_sess = 0; SessSave(); }
    if (g_sess == 1 && !g_lqOn && g_rsN == 0 && g_trkN == 0) {
        g_sess = 0;
        SessSave();
        HistLog(HE_END, 0, 0, 0, NULL, NULL);
        ShowToast(L"Умный запуск завершён: все окна закрыты");
        SessPlateRefresh();
    }
    if (g_trkN == 0 && g_sess != 1) KillTimer(g_hwnd, TIMER_TRK);
}
// <<< GONE

// Суточный сброс отметок. Проверяется при старте, раз в 30 с (вместе с обрезкой памяти) и при показе меню: если программа
// не работала в назначенное время, сброс выполнится сразу при первой проверке. Отдельного таймера нет.
static void ResetCheck() {
    if (!g_marksOn) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    int day = DaySerial(st.wYear, st.wMonth, st.wDay), nm = st.wHour * 60 + st.wMinute;
    int sched = ResetSched(day, nm, g_resetMin);
    if (g_lastReset <= 0) { g_lastReset = sched; SaveMarksIni(); return; }          // первый запуск функции: сбрасывать нечего
    if (!ResetDue(day, nm, g_resetMin, g_lastReset)) return;
    g_lastReset = sched;
    DoneClear();
    SaveDoneIni();
    SaveMarksIni();
    wchar_t t[96], hm[8];
    t[0] = 0;
    Cat(t, 96, L"Галочки пачек и персонажей сброшены. Ресет в ");
    FmtHM(hm, 8, g_resetMin);
    Cat(t, 96, hm);
    ShowToast(t);
}

// Пункты умного запуска в меню трея (во время сессии или паузы)
static void SessMenu(HMENU m) {
    wchar_t t[LA_LBL];
    t[0] = 0;
    if (g_sess == 1) {
        if (g_lqOn) {
            Cat(t, LA_LBL, L"Пауза умного запуска (осталось ");
            AddNum(t, LA_LBL, (unsigned)(g_lqN - g_lqPos));
            if (g_lqBlocked) Cat(t, LA_LBL, L"; ждёт: закройте готовые окна или освободите ОЗУ");
            Cat(t, LA_LBL, L")");
            AppendMenuW(m, MF_STRING, ID_SPAUSE, t);
        }
    } else if (g_rsN > 0 && g_rs[0] >= 0 && g_rs[0] < g_accN) {
        Cat(t, LA_LBL, L"Продолжить умный запуск (осталось ");
        AddNum(t, LA_LBL, (unsigned)g_rsN);
        Cat(t, LA_LBL, L", дальше ");
        EscAcc(t, LA_LBL, g_acc[g_rs[0]]);
        Cat(t, LA_LBL, L")");
        AppendMenuW(m, MF_STRING, ID_RESUME, t);
    }
    AppendMenuW(m, MF_STRING, ID_SCANCEL, L"Отменить умный запуск");
}

// ---- окно настроек плашки ----
struct InCtx {
    DarkCtx d;                 // первым: общие обработчики темы работают через CtxOf()
    unsigned mask;             // выбранные поля
    unsigned flags;            // бит 0 — включена, 1 — поверх всех окон, 2 — как у уведомлений
    int pos;                   // выбранное положение
    int mode;                  // режим показа
};

static bool InGet(const InCtx* c, int id) {
    return id < IDC_IN_F0 ? ((c->flags >> (id - IDC_IN_ON)) & 1u) != 0 : ((c->mask >> (id - IDC_IN_F0)) & 1u) != 0;
}

static void InSet(InCtx* c, int id, bool on) {
    unsigned* v = id < IDC_IN_F0 ? &c->flags : &c->mask;
    unsigned bit = 1u << (id < IDC_IN_F0 ? id - IDC_IN_ON : id - IDC_IN_F0);
    if (on) *v |= bit; else *v &= ~bit;
}

static bool InIsCheck(int id) { return (id >= IDC_IN_ON && id <= IDC_IN_LINK) || (id >= IDC_IN_F0 && id < IDC_IN_F0 + IN_FIELDS); }

static void InCost(HWND d, const InCtx* c) {
    wchar_t t[400];
    InfoCostText(t, 400, (c->flags & 1u) != 0, c->mask, &g_cost, g_costKb, g_costKbOk);
    if ((c->flags & 1u) && c->mode == 2) Cat(t, 400, L" Плюс проверка процессов раз в 3 с (не замерялась).");
    SetDlgItemTextW(d, IDC_IN_COST, t);
}

// Галочка тёмной темы (как у «Минимум графики перед запуском»)
static void DrawDarkCheck(const DRAWITEMSTRUCT* di, bool on) {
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
    HBRUSH b = CreateSolidBrush(CL_BG);
    FillRect(dc, &rc, b);
    DeleteObject(b);
    const int S = 14;
    int bx = rc.left + 2, by = (rc.top + rc.bottom - S) / 2 + 1;
    HBRUSH fb = CreateSolidBrush(on ? CL_ACCENT : CL_EDIT);
    HPEN pen = CreatePen(PS_SOLID, 1, on ? CL_ACCENT : CL_EDGE_HOT);
    HGDIOBJ ob = SelectObject(dc, fb);
    HGDIOBJ op = SelectObject(dc, pen);
    RoundRect(dc, bx, by, bx + S, by + S, 5, 5);
    SelectObject(dc, op);
    SelectObject(dc, ob);
    DeleteObject(pen);
    DeleteObject(fb);
    if (on) {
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
    if (oldFont) SelectObject(dc, oldFont);
}

static const wchar_t* OsdModeLabel(int m) {
    return m == 1 ? L"Показ: всегда"
         : m == 2 ? L"Показ: пока открыта хотя бы одна игра"
                  : L"Показ: только когда игра в фокусе";
}

static INT_PTR CALLBACK InProc(HWND d, UINT m, WPARAM w, LPARAM l) {
    InCtx* c = reinterpret_cast<InCtx*>(CtxOf(d));
    INT_PTR res = 0;
    if (m == WM_INITDIALOG) {
        c = reinterpret_cast<InCtx*>(l);
        SetWindowLongPtrW(d, GWLP_USERDATA, (LONG_PTR)c);
        if (c->d.dark) {
            DarkInit(d, &c->d);
            SendMessageW(d, DM_SETDEFID, IDOK, 0);
        } else {
            for (int id = IDC_IN_ON; id < IDC_IN_F0 + IN_FIELDS; ++id)
                if (InIsCheck(id)) CheckDlgButton(d, id, InGet(c, id) ? BST_CHECKED : BST_UNCHECKED);
        }
        SetDlgItemTextW(d, IDC_IN_MODE, OsdModeLabel(c->mode));
        InCost(d, c);
        return TRUE;
    }
    if (m == WM_CTLCOLORSTATIC && c && (GetDlgCtrlID(reinterpret_cast<HWND>(l)) == IDC_IN_H1 || GetDlgCtrlID(reinterpret_cast<HWND>(l)) == IDC_IN_H2)) {   // серое пояснение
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
        if (!c) return FALSE;
        if (di->CtlID == IDC_IN_POS) {
            c->d.pos = (c->flags & 4u) ? g_toastPos : c->pos;     // при «как у уведомлений» схема показывает их положение
            DrawPosPicker(di, &c->d);
            return TRUE;
        }
        if (c->d.dark) {
            if (InIsCheck((int)di->CtlID)) DrawDarkCheck(di, InGet(c, (int)di->CtlID));
            else DrawDarkItem(di, &c->d);
            return TRUE;
        }
        return FALSE;
    }
    case WM_DESTROY:
        if (c) DarkFree(&c->d);
        return FALSE;
    case WM_COMMAND: {
        if (!c) break;
        int id = LOWORD(w);
        if (InIsCheck(id)) {
            if (HIWORD(w) == BN_CLICKED || HIWORD(w) == BN_DOUBLECLICKED) {
                if (c->d.dark) {
                    InSet(c, id, !InGet(c, id));
                    InvalidateRect(GetDlgItem(d, id), NULL, TRUE);
                } else {
                    InSet(c, id, IsDlgButtonChecked(d, id) == BST_CHECKED);
                }
                if (id == IDC_IN_LINK) InvalidateRect(GetDlgItem(d, IDC_IN_POS), NULL, TRUE);
                InCost(d, c);
            }
            return TRUE;
        }
        switch (id) {
        case IDC_IN_MODE:
            c->mode = (c->mode + 1) % 3;
            SetDlgItemTextW(d, IDC_IN_MODE, OsdModeLabel(c->mode));
            InvalidateRect(GetDlgItem(d, IDC_IN_MODE), NULL, TRUE);
            InCost(d, c);
            return TRUE;
        case IDC_IN_POS:
            if (HIWORD(w) == STN_CLICKED && !(c->flags & 4u)) {
                POINT pt;
                GetCursorPos(&pt);
                HWND ph = GetDlgItem(d, IDC_IN_POS);
                ScreenToClient(ph, &pt);
                RECT cr;
                GetClientRect(ph, &cr);
                c->pos = PosAt(cr.right, cr.bottom, pt.x, pt.y);
                InvalidateRect(ph, NULL, TRUE);
            }
            return TRUE;
        case IDOK:
            g_infoOn = (c->flags & 1u) != 0;
            g_infoTop = (c->flags & 2u) != 0;
            g_infoLink = (c->flags & 4u) != 0;
            g_infoPos = c->pos;
            g_infoFields = c->mask;
            g_infoMode = c->mode;
            SaveInfoIni();
            EndDialog(d, 1);
            return TRUE;
        case IDCANCEL:
            EndDialog(d, 0);
            return TRUE;
        }
        break;
    }
    }
    return FALSE;
}

static void OpenInfo(HWND owner) {
    InCtx c;
    c.d.dark = IsDarkNow();
    c.d.bg = NULL;
    c.d.edit = NULL;
    c.d.sel = 0;
    c.d.pos = 0;
    c.d.mingfx = 0;
    c.d.text = NULL;
    c.d.icon = 0;
    c.d.ask = 0;
    c.mask = g_infoFields;
    c.flags = (g_infoOn ? 1u : 0u) | (g_infoTop ? 2u : 0u) | (g_infoLink ? 4u : 0u);
    c.pos = g_infoPos;
    c.mode = g_infoMode;
    const bool dk = c.d.dark;
    const DWORD BTN = WS_CHILD | WS_VISIBLE | WS_TABSTOP;
    const DWORD CHK = BTN | (dk ? BS_OWNERDRAW : BS_AUTOCHECKBOX);
    alignas(4) WORD buf[1600];
    WORD* p = buf;
    PutD(p, DS_MODALFRAME | DS_SETFONT | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU);
    PutD(p, 0);
    PutW(p, 25);                                  // число элементов
    PutW(p, 0); PutW(p, 0); PutW(p, 300); PutW(p, 326);
    PutW(p, 0); PutW(p, 0);
    PutS(p, L"Экранный оверлей (OSD)");
    PutW(p, 8); PutS(p, L"MS Shell Dlg");
    PutItem(p, buf, CHK, 8, 8, 284, 11, IDC_IN_ON, 0x0080, L"Показывать оверлей");
    PutItem(p, buf, CHK, 8, 21, 284, 11, IDC_IN_TOP, 0x0080, L"Поверх всех окон");
    PutItem(p, buf, BTN | (dk ? BS_OWNERDRAW : 0), 8, 35, 284, 15, IDC_IN_MODE, 0x0080, L"");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE, 8, 55, 284, 10, 0xFFFF, 0x0082, L"Что показывать:");
    // порядок = биты маски; слева окно и ЦП, справа память
    static const wchar_t* const FN[IN_FIELDS] = {
        L"Логин", L"Ник персонажа", L"Пароль", L"Время запуска", L"Время работы", L"ОЗУ окна: выделено",
        L"ОЗУ окна: физически", L"ЦП окна", L"ЦП системы", L"  выделено / всего в ПК", L"  физически / всего в ПК",
        L"ОЗУ в ПК всего", L"ОЗУ занято в системе" };
    static const unsigned char COL[IN_FIELDS] = { 0, 0, 0, 0, 0, 1, 1, 0, 0, 1, 1, 1, 1 };
    static const unsigned char ROW[IN_FIELDS] = { 0, 1, 2, 3, 4, 0, 2, 5, 6, 1, 3, 4, 5 };
    for (int i = 0; i < IN_FIELDS; ++i)
        PutItem(p, buf, CHK, COL[i] ? 150 : 14, 67 + ROW[i] * 12, COL[i] ? 146 : 132, 11, (WORD)(IDC_IN_F0 + i), 0x0080, FN[i]);
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 8, 153, 284, 18, IDC_IN_H2, 0x0082,
            L"Две галочки «ОЗУ в ПК всего» и «ОЗУ занято» вместе дают одну строку «занято / всего».");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE, 8, 174, 130, 10, 0xFFFF, 0x0082, L"Расположение:");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | SS_OWNERDRAW | SS_NOTIFY, 8, 186, 128, 66, IDC_IN_POS, 0x0082, L"");
    PutItem(p, buf, CHK, 150, 186, 146, 11, IDC_IN_LINK, 0x0080, L"Как у уведомлений");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 150, 200, 146, 52, IDC_IN_H1, 0x0082,
            L"Пароль выводится на экран открытым текстом, в режимах «всегда» — и поверх других программ.");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 8, 258, 284, 42, IDC_IN_COST, 0x0082, L"");
    PutItem(p, buf, BTN | WS_GROUP | (dk ? BS_OWNERDRAW : BS_DEFPUSHBUTTON), 176, 306, 54, 15, IDOK, 0x0080, L"Сохранить");
    PutItem(p, buf, BTN | (dk ? BS_OWNERDRAW : 0), 234, 306, 54, 15, IDCANCEL, 0x0080, L"Отмена");
    if (DialogBoxIndirectParamW(g_hInst, reinterpret_cast<LPCDLGTEMPLATEW>(buf), owner, InProc, reinterpret_cast<LPARAM>(&c)) == 1)
        InfoApply();                              // применяется сразу: подписка, плашка, таймер — по новым настройкам
}

// ---------- окно «История запусков» ----------
// Два режима: «События» (список с фильтрами по типу и периоду) и «Сегодня по аккаунтам» (последний запуск и его закрытие
// у каждого аккаунта с момента последнего сброса отметок + кнопка ручной отметки «проработано»). Файл читается при открытии (последние HV_MAX
// событий, не старше срока хранения) и после ручной отметки; память под список занята только пока окно открыто.
#define HV_MAX 2000
static HEv g_hv[HV_MAX];
static int  g_hvN;
static bool g_hiOpen;
static const int HI_TABS_EV[3] = { 58, 150, 235 };           // колонки списка событий (единицы диалога)
static const int HI_TABS_ST[3] = { 104, 182, 258 };          // колонки списка аккаунтов: запуск, закрытие, отметка

struct HiCtx {
    DarkCtx d;                 // первым: общие обработчики темы работают через CtxOf()
    int mode;                  // 0 — события, 1 — сегодня по аккаунтам
    unsigned fmask;            // выбранные группы фильтра (биты 0..5)
    int period;                // 0 всё время, 1 сегодня, 2 7 дней
};

static bool HiIsCheck(int id) { return id >= IDC_HI_F0 && id < IDC_HI_F0 + 6; }

static void HiButtons(HWND d, const HiCtx* c) {
    SetDlgItemTextW(d, IDC_HI_M1, c->mode == 0 ? L"» События «" : L"События");
    SetDlgItemTextW(d, IDC_HI_M2, c->mode == 1 ? L"» Сегодня по аккаунтам «" : L"Сегодня по аккаунтам");
    wchar_t t[40];
    t[0] = 0;
    Cat(t, 40, L"Период: ");
    Cat(t, 40, c->period == 1 ? L"сегодня" : c->period == 2 ? L"7 дней" : L"всё время");
    SetDlgItemTextW(d, IDC_HI_PER, t);
    const int sh = c->mode == 0 ? SW_SHOW : SW_HIDE;
    for (int id = IDC_HI_F0; id <= IDC_HI_PER; ++id) ShowWindow(GetDlgItem(d, id), sh);   // фильтры нужны только списку событий
    EnableWindow(GetDlgItem(d, IDC_HI_MARK), c->mode == 1);
    const int ids[4] = { IDC_HI_M1, IDC_HI_M2, IDC_HI_PER, IDC_HI_MARK };
    for (int i = 0; i < 4; ++i) InvalidateRect(GetDlgItem(d, ids[i]), NULL, TRUE);       // самодельные кнопки перерисовать
}

static void HiHint(HWND d, const HiCtx* c, const HSum& sum) {
    wchar_t t[400], hm[8];
    t[0] = 0;
    if (c->mode == 0) {
        Cat(t, 400, L"Время местное. Хранятся события за ");
        AddNum(t, 400, (unsigned)g_histDays);
        Cat(t, 400, L" дн., файл до ");
        AddNum(t, 400, (unsigned)g_histKb);
        Cat(t, 400, L" КБ. В списке — не больше ");
        AddNum(t, 400, (unsigned)HV_MAX);
        Cat(t, 400, L" последних событий.");
    } else {
        HistFmtSum(t, 400, sum);
        FmtHM(hm, 8, g_resetMin);
        Cat(t, 400, L"\nС последнего сброса (");
        Cat(t, 400, hm);
        Cat(t, 400, L"). Кнопка меняет отметку «проработано» у выбранного.");
    }
    SetDlgItemTextW(d, IDC_HI_HINT, t);
}

static void HiFill(HWND d, HiCtx* c, bool keepSel) {
    HWND lb = GetDlgItem(d, IDC_HI_LIST);
    int sel = keepSel ? (int)SendMessageW(lb, LB_GETCURSEL, 0, 0) : -1;
    SendMessageW(lb, WM_SETREDRAW, FALSE, 0);
    SendMessageW(lb, LB_RESETCONTENT, 0, 0);
    const unsigned nowT = NowLocalSec();
    wchar_t line[260];
    HSum sum;
    sum.run = sum.f12 = sum.all = sum.gone = sum.noshow = sum.fail = sum.nomark = 0;
    if (c->mode == 0) {
        SendMessageW(lb, LB_SETTABSTOPS, 3, reinterpret_cast<LPARAM>(HI_TABS_EV));
        const unsigned from = HistPeriodFrom(c->period, nowT);
        for (int i = g_hvN - 1; i >= 0; --i) {               // новые сверху
            if (g_hv[i].t < from || !HistFilterOk(c->fmask, g_hv[i].type)) continue;
            HistFmtEvent(line, 260, g_hv[i]);
            SendMessageW(lb, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(line));
        }
    } else {
        SendMessageW(lb, LB_SETTABSTOPS, 3, reinterpret_cast<LPARAM>(HI_TABS_ST));
        const unsigned since = HistTodayFrom(nowT, g_resetMin);
        for (int i = 0; i < g_accN; ++i) {                   // номер строки = номер записи списка запуска
            wchar_t st[128], num[12];
            HStat hs;
            HistStat(g_hv, g_hvN, HistHash(g_acc[i].file), since, &hs);
            HistSumAdd(&sum, g_hv, hs);
            HistFmtRow(st, 128, g_hv, hs, AccDone(i), nowT);
            line[0] = 0;
            int b = BatchOfIdx(i);
            if (b < 0) {
                Cat(line, 260, L"[отдельно] ");
            } else {
                UtoW(num, (unsigned)(b + 1));
                Cat(line, 260, L"[");
                Cat(line, 260, num);
                Cat(line, 260, L"] ");
            }
            Cat(line, 260, g_acc[i].login);
            Cat(line, 260, L"\t");
            Cat(line, 260, st);
            SendMessageW(lb, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(line));
        }
        if (sel >= g_accN) sel = g_accN - 1;
        if (sel >= 0) SendMessageW(lb, LB_SETCURSEL, (WPARAM)sel, 0);
    }
    SendMessageW(lb, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(lb, NULL, TRUE);
    HiHint(d, c, sum);
    HiButtons(d, c);
}

static INT_PTR CALLBACK HiProc(HWND d, UINT m, WPARAM w, LPARAM l) {
    HiCtx* c = reinterpret_cast<HiCtx*>(CtxOf(d));
    INT_PTR res = 0;
    if (m == WM_INITDIALOG) {
        c = reinterpret_cast<HiCtx*>(l);
        SetWindowLongPtrW(d, GWLP_USERDATA, (LONG_PTR)c);
        if (c->d.dark) {
            DarkInit(d, &c->d);
            SendMessageW(d, DM_SETDEFID, IDOK, 0);
            HMODULE ux = GetModuleHandleW(L"uxtheme.dll");
            SetWindowThemeFn swt = ux ? reinterpret_cast<SetWindowThemeFn>((void*)GetProcAddress(ux, "SetWindowTheme")) : NULL;
            if (swt) swt(GetDlgItem(d, IDC_HI_LIST), L"DarkMode_Explorer", NULL);
        } else {
            for (int id = IDC_HI_F0; id < IDC_HI_F0 + 6; ++id)
                CheckDlgButton(d, id, ((c->fmask >> (id - IDC_HI_F0)) & 1u) ? BST_CHECKED : BST_UNCHECKED);
        }
        SetDlgItemInt(d, IDC_HI_KB, (UINT)g_histKb, FALSE);
        SetDlgItemInt(d, IDC_HI_DAYS, (UINT)g_histDays, FALSE);
        SendDlgItemMessageW(d, IDC_HI_KB, EM_LIMITTEXT, 4, 0);
        SendDlgItemMessageW(d, IDC_HI_DAYS, EM_LIMITTEXT, 4, 0);
        g_hvN = HistLoad(g_hv, HV_MAX);
        HiFill(d, c, false);
        return TRUE;
    }
    if (m == WM_CTLCOLORSTATIC && c && GetDlgCtrlID(reinterpret_cast<HWND>(l)) == IDC_HI_HINT) {   // серое пояснение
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
        if (!c || !c->d.dark) return FALSE;
        if (HiIsCheck((int)di->CtlID)) DrawDarkCheck(di, ((c->fmask >> (di->CtlID - IDC_HI_F0)) & 1u) != 0);
        else DrawDarkItem(di, &c->d);
        return TRUE;
    }
    case WM_DESTROY:
        if (c) DarkFree(&c->d);
        return FALSE;
    case WM_COMMAND: {
        if (!c) break;
        int id = LOWORD(w);
        if (HiIsCheck(id)) {
            if (HIWORD(w) == BN_CLICKED || HIWORD(w) == BN_DOUBLECLICKED) {
                unsigned bit = 1u << (id - IDC_HI_F0);
                if (c->d.dark) {
                    c->fmask ^= bit;
                    InvalidateRect(GetDlgItem(d, id), NULL, TRUE);
                } else {
                    if (IsDlgButtonChecked(d, id) == BST_CHECKED) c->fmask |= bit; else c->fmask &= ~bit;
                }
                HiFill(d, c, false);
            }
            return TRUE;
        }
        switch (id) {
        case IDC_HI_M1:
        case IDC_HI_M2:
            c->mode = (id == IDC_HI_M2) ? 1 : 0;
            HiFill(d, c, false);
            return TRUE;
        case IDC_HI_PER:
            c->period = (c->period + 1) % 3;
            HiFill(d, c, false);
            return TRUE;
        case IDC_HI_MARK: {                                  // ручная отметка: исправляет ошибки автоматики
            if (c->mode != 1) return TRUE;
            int sel = (int)SendDlgItemMessageW(d, IDC_HI_LIST, LB_GETCURSEL, 0, 0);
            if (sel < 0 || sel >= g_accN) { ShowMsg(d, L"Выберите аккаунт в списке.", MB_ICONINFORMATION); return TRUE; }
            if (!g_marksOn) {
                ShowMsg(d, L"Отметки выключены. Включите «Отмечать галочками запущенные и закрытые окна» в «Настройках».", MB_ICONWARNING);
                return TRUE;
            }
            const bool was = AccDone(sel);
            if (was) DoneRemove(g_acc[sel].file); else DoneAdd(g_acc[sel].file);
            SaveDoneIni();
            HistLog(HE_MARK, was ? 1 : 0, BatchOfIdx(sel) + 1, 0, g_acc[sel].login, g_acc[sel].file);
            g_hvN = HistLoad(g_hv, HV_MAX);                  // новое событие сразу попадает в статус
            HiFill(d, c, true);
            return TRUE;
        }
        case IDOK: {                                         // «Сохранить»: размер и срок хранения журнала
            BOOL ok1 = FALSE, ok2 = FALSE;
            UINT kb = GetDlgItemInt(d, IDC_HI_KB, &ok1, FALSE), dy = GetDlgItemInt(d, IDC_HI_DAYS, &ok2, FALSE);
            if (!ok1 || !ok2 || kb < (UINT)HIST_MIN_KB || kb > (UINT)HIST_MAX_KB || dy < 1 || dy > (UINT)HIST_MAX_DAYS) {
                wchar_t t[160];
                t[0] = 0;
                Cat(t, 160, L"Размер журнала: от ");
                AddNum(t, 160, HIST_MIN_KB); Cat(t, 160, L" до "); AddNum(t, 160, HIST_MAX_KB);
                Cat(t, 160, L" КБ. Срок хранения: от 1 до "); AddNum(t, 160, HIST_MAX_DAYS); Cat(t, 160, L" дней.");
                ShowMsg(d, t, MB_ICONERROR);
                return TRUE;
            }
            g_histKb = (int)kb;
            g_histDays = (int)dy;
            SaveHistIni();
            HistMaintain();                                  // лимиты могли уменьшиться: применяем сразу
            EndDialog(d, 1);
            return TRUE;
        }
        case IDCANCEL:
            EndDialog(d, 0);
            return TRUE;
        }
        break;
    }
    }
    return FALSE;
}

static void OpenHistory(HWND owner) {
    if (g_hiOpen) return;
    g_hiOpen = true;
    HiCtx c;
    c.d.dark = IsDarkNow();
    c.d.bg = NULL;
    c.d.edit = NULL;
    c.d.sel = 0;
    c.d.pos = 0;
    c.d.mingfx = 0;
    c.d.marks = 0;
    c.d.text = NULL;
    c.d.icon = 0;
    c.d.ask = 0;
    c.mode = 0;
    c.fmask = HF_ALL;
    c.period = 0;
    const bool dk = c.d.dark;
    const DWORD BTN = WS_CHILD | WS_VISIBLE | WS_TABSTOP;
    const DWORD BTN2 = BTN | (dk ? BS_OWNERDRAW : 0);
    const DWORD CHK = BTN | (dk ? BS_OWNERDRAW : BS_AUTOCHECKBOX);
    alignas(4) WORD buf[900];
    WORD* p = buf;
    PutD(p, DS_MODALFRAME | DS_SETFONT | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU);
    PutD(p, 0);
    PutW(p, 18);                                  // число элементов
    PutW(p, 0); PutW(p, 0); PutW(p, 380); PutW(p, 254);
    PutW(p, 0); PutW(p, 0);
    PutS(p, L"История запусков");
    PutW(p, 8); PutS(p, L"MS Shell Dlg");
    PutItem(p, buf, BTN2, 8, 6, 100, 14, IDC_HI_M1, 0x0080, L"» События «");
    PutItem(p, buf, BTN2, 112, 6, 150, 14, IDC_HI_M2, 0x0080, L"Сегодня по аккаунтам");
    static const wchar_t* const HN[6] = { L"Запуск окна", L"Запуск пачки", L"Отмена запуска",
                                          L"Убийство F12", L"Пропало само", L"Ручные отметки" };
    for (int i = 0; i < 6; ++i)
        PutItem(p, buf, CHK, 8 + (i % 3) * 92, 24 + (i / 3) * 13, 90, 11, (WORD)(IDC_HI_F0 + i), 0x0080, HN[i]);
    PutItem(p, buf, BTN2, 8, 50, 150, 14, IDC_HI_PER, 0x0080, L"Период: всё время");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_USETABSTOPS,
            8, 68, 364, 110, IDC_HI_LIST, 0x0083, L"");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 8, 181, 364, 29, IDC_HI_HINT, 0x0082, L"");
    PutItem(p, buf, BTN2 | WS_DISABLED, 8, 213, 200, 14, IDC_HI_MARK, 0x0080, L"Поставить / снять отметку «проработано»");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE, 8, 235, 72, 10, 0xFFFF, 0x0082, L"Макс. размер, КБ:");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL | ES_NUMBER, 82, 232, 32, 13, IDC_HI_KB, 0x0081, L"");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE, 122, 235, 60, 10, 0xFFFF, 0x0082, L"Хранить, дней:");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL | ES_NUMBER, 184, 232, 28, 13, IDC_HI_DAYS, 0x0081, L"");
    PutItem(p, buf, BTN | WS_GROUP | (dk ? BS_OWNERDRAW : BS_DEFPUSHBUTTON), 260, 231, 58, 15, IDOK, 0x0080, L"Сохранить");
    PutItem(p, buf, BTN2, 322, 231, 50, 15, IDCANCEL, 0x0080, L"Закрыть");
    SetForegroundWindow(owner);
    DialogBoxIndirectParamW(g_hInst, reinterpret_cast<LPCDLGTEMPLATEW>(buf), owner, HiProc, reinterpret_cast<LPARAM>(&c));
    g_hvN = 0;
    g_hiOpen = false;
    Trim();
}

// ---------- окно «Очередь запуска» ----------
// Показывает очередь (записи: пачка одной строкой или отдельное окно), даёт переставить, убрать, разделить пачку на окна,
// очистить, поставить на паузу. Очередь идёт и пока окно открыто; список обновляется раз в секунду (таймер только пока открыто).
#define IDC_QU_LIST  800
#define IDC_QU_UP    801
#define IDC_QU_DOWN  802
#define IDC_QU_DEL   803
#define IDC_QU_SPLIT 804
#define IDC_QU_CLEAR 805
#define IDC_QU_HOLD  806
#define IDC_QU_STAT  807
#define IDC_QU_HINT  808
static bool g_quOpen;

struct QuCtx {
    DarkCtx d;                 // первым: общие обработчики темы работают через CtxOf()
    unsigned sig;              // подпись очереди при последнем заполнении списка
};

static unsigned QuSig() {
    unsigned h = (unsigned)g_lqN * 31u + (unsigned)g_lqPos * 7u + (g_lqOn ? 1u : 0u) + (g_lqHold ? 2u : 0u);
    for (int i = g_lqPos; i < g_lqN; ++i) h = h * 1315423911u + (unsigned)g_lq[i] + (unsigned)g_lqTag[i] * 977u;
    return h;
}

// Строка списка: «N. ник (логин)» для окна, «N. Пачка k (окон: M): ник, ник…» для пачки
static void QuLine(wchar_t* t, int cap, int rn, int st, int ln) {
    t[0] = 0;
    AddNum(t, cap, (unsigned)(rn + 1));
    Cat(t, cap, L". ");
    const int tag = g_lqTag[st];
    if (tag >= 1 && tag <= MAX_ACC) {
        if (g_bname[tag - 1][0]) Cat(t, cap, g_bname[tag - 1]);
        else { Cat(t, cap, L"Пачка "); AddNum(t, cap, (unsigned)tag); }
        Cat(t, cap, L" (окон: ");
        AddNum(t, cap, (unsigned)ln);
        Cat(t, cap, L"): ");
    }
    for (int j = 0; j < ln; ++j) {
        const int a = g_lq[st + j];
        if (a < 0 || a >= g_accN) continue;
        wchar_t nl[LA_LOGIN_LEN + LA_NICK_LEN + 8];
        AccLabelM(g_acc[a], tag ? g_nameMode : 2, nl, LA_LOGIN_LEN + LA_NICK_LEN + 8);
        if (j) Cat(t, cap, L", ");
        if (!Cat(t, cap, nl)) break;
    }
}

static void QuButtons(HWND d) {
    int st[MAX_ACC], ln[MAX_ACC];
    const int n = QRuns(st, ln);
    const int sel = (int)SendDlgItemMessageW(d, IDC_QU_LIST, LB_GETCURSEL, 0, 0);
    const bool has = sel >= 0 && sel < n;
    EnableWindow(GetDlgItem(d, IDC_QU_UP), has && sel > 0);
    EnableWindow(GetDlgItem(d, IDC_QU_DOWN), has && sel < n - 1);
    EnableWindow(GetDlgItem(d, IDC_QU_DEL), has);
    EnableWindow(GetDlgItem(d, IDC_QU_SPLIT), has && ln[sel] > 1);
    EnableWindow(GetDlgItem(d, IDC_QU_CLEAR), n > 0);
    EnableWindow(GetDlgItem(d, IDC_QU_HOLD), g_lqOn && !g_sess);
    SetDlgItemTextW(d, IDC_QU_HOLD, g_lqHold ? L"Продолжить очередь" : L"Пауза очереди");
    for (int id = IDC_QU_UP; id <= IDC_QU_HOLD; ++id) InvalidateRect(GetDlgItem(d, id), NULL, TRUE);   // самодельные кнопки перерисовать
}

static void QuStat(HWND d) {
    wchar_t t[240];
    t[0] = 0;
    Cat(t, 240, L"В очереди окон: ");
    AddNum(t, 240, (unsigned)(g_lqN - g_lqPos));
    Cat(t, 240, L". Открыто сейчас: ");
    AddNum(t, 240, (unsigned)CountClients());
    Cat(t, 240, L" (лимит ");
    AddNum(t, 240, (unsigned)MaxOpen());
    Cat(t, 240, L").");
    if (g_lqHold) Cat(t, 240, L" Очередь на паузе.");
    else if (g_lqOn && g_lqBlocked) Cat(t, 240, L" Ждёт: закройте готовые окна (F12) или освободите ОЗУ.");
    SetDlgItemTextW(d, IDC_QU_STAT, t);
}

static void QuFill(HWND d, QuCtx* c) {
    HWND lb = GetDlgItem(d, IDC_QU_LIST);
    int sel = (int)SendMessageW(lb, LB_GETCURSEL, 0, 0);
    int st[MAX_ACC], ln[MAX_ACC];
    const int n = QRuns(st, ln);
    SendMessageW(lb, WM_SETREDRAW, FALSE, 0);
    SendMessageW(lb, LB_RESETCONTENT, 0, 0);
    for (int r = 0; r < n; ++r) {
        wchar_t t[LA_LBL];
        QuLine(t, LA_LBL, r, st[r], ln[r]);
        SendMessageW(lb, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(t));
    }
    if (sel >= n) sel = n - 1;
    if (sel >= 0) SendMessageW(lb, LB_SETCURSEL, (WPARAM)sel, 0);
    SendMessageW(lb, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(lb, NULL, TRUE);
    c->sig = QuSig();
    QuButtons(d);
    QuStat(d);
}

static void QuAfterEdit(HWND d, QuCtx* c) {                  // очередь изменена правкой: опустела — останавливаем, иначе перечитываем
    if (g_lqOn && g_lqPos >= g_lqN) LaunchStop(false);
    g_lqBlocked = false;                                     // название «ждёт» устарело: следующий отказ условий покажет новое
    QuFill(d, c);
}

static INT_PTR CALLBACK QuProc(HWND d, UINT m, WPARAM w, LPARAM l) {
    QuCtx* c = reinterpret_cast<QuCtx*>(CtxOf(d));
    INT_PTR res = 0;
    if (m == WM_INITDIALOG) {
        c = reinterpret_cast<QuCtx*>(l);
        SetWindowLongPtrW(d, GWLP_USERDATA, (LONG_PTR)c);
        if (c->d.dark) {
            DarkInit(d, &c->d);
            SendMessageW(d, DM_SETDEFID, IDCANCEL, 0);
            HMODULE ux = GetModuleHandleW(L"uxtheme.dll");
            SetWindowThemeFn swt = ux ? reinterpret_cast<SetWindowThemeFn>((void*)GetProcAddress(ux, "SetWindowTheme")) : NULL;
            if (swt) swt(GetDlgItem(d, IDC_QU_LIST), L"DarkMode_Explorer", NULL);
        }
        wchar_t t[400];
        t[0] = 0;
        Cat(t, 400, L"Окна стартуют по порядку сверху вниз с интервалом ");
        AddNum(t, 400, (unsigned)g_delay);
        Cat(t, 400, L" с; одновременно открыто не больше ");
        AddNum(t, 400, (unsigned)MaxOpen());
        Cat(t, 400, L". Выберите строку: «Вверх / Вниз» меняют порядок, «Убрать» отменяет запуск. «Разделить пачку» превращает её "
                    L"в отдельные окна, чтобы двигать и убирать их по одному. Лимит и интервал — в «Запуск аккаунтов».");
        SetDlgItemTextW(d, IDC_QU_HINT, t);
        QuFill(d, c);
        SetTimer(d, TIMER_QU, 1000, NULL);
        return TRUE;
    }
    if (m == WM_CTLCOLORSTATIC && c && GetDlgCtrlID(reinterpret_cast<HWND>(l)) == IDC_QU_HINT) {   // серое пояснение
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
    case WM_DRAWITEM:
        if (!c || !c->d.dark) return FALSE;
        DrawDarkItem(reinterpret_cast<const DRAWITEMSTRUCT*>(l), &c->d);
        return TRUE;
    case WM_TIMER:
        if (w == TIMER_QU && c) {
            if (QuSig() != c->sig) QuFill(d, c);
            else QuStat(d);
        }
        return TRUE;
    case WM_DESTROY:
        KillTimer(d, TIMER_QU);
        if (c) DarkFree(&c->d);
        return FALSE;
    case WM_COMMAND: {
        if (!c) break;
        const int sel = (int)SendDlgItemMessageW(d, IDC_QU_LIST, LB_GETCURSEL, 0, 0);
        switch (LOWORD(w)) {
        case IDC_QU_LIST:
            if (HIWORD(w) == LBN_SELCHANGE) QuButtons(d);
            return TRUE;
        case IDC_QU_UP:
        case IDC_QU_DOWN: {
            const int dir = LOWORD(w) == IDC_QU_UP ? -1 : 1;
            if (QMoveRun(sel, dir)) {
                QuFill(d, c);
                SendDlgItemMessageW(d, IDC_QU_LIST, LB_SETCURSEL, (WPARAM)(sel + dir), 0);
                QuButtons(d);
            }
            return TRUE;
        }
        case IDC_QU_DEL:
            if (QDelRun(sel) > 0) QuAfterEdit(d, c);
            return TRUE;
        case IDC_QU_SPLIT:
            if (QSplitRun(sel)) QuFill(d, c);
            return TRUE;
        case IDC_QU_CLEAR:
            if (g_lqPos < g_lqN && ShowMsgEx(d, L"Убрать из очереди все окна? Уже открытые окна игры не закрываются.", MB_ICONQUESTION, true)) {
                g_hcSub = 1;                                 // для истории: «Запуск остановлен»
                LaunchStop(false);
                QuFill(d, c);
            }
            return TRUE;
        case IDC_QU_HOLD:
            LaunchHold(!g_lqHold);
            QuFill(d, c);
            return TRUE;
        case IDCANCEL:
            EndDialog(d, 0);
            return TRUE;
        }
        break;
    }
    }
    return FALSE;
}

static void OpenQueue(HWND owner) {
    if (g_quOpen) return;
    g_quOpen = true;
    QuCtx c;
    c.d.dark = IsDarkNow();
    c.d.bg = NULL;
    c.d.edit = NULL;
    c.d.sel = 0;
    c.d.pos = 0;
    c.d.mingfx = 0;
    c.d.marks = 0;
    c.d.expand = 0;
    c.d.nameMode = 0;
    c.d.text = NULL;
    c.d.icon = 0;
    c.d.ask = 0;
    c.sig = 0;
    const DWORD BTN = WS_CHILD | WS_VISIBLE | WS_TABSTOP | (c.d.dark ? BS_OWNERDRAW : 0);
    alignas(4) WORD buf[800];
    WORD* p = buf;
    PutD(p, DS_MODALFRAME | DS_SETFONT | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU);
    PutD(p, 0);
    PutW(p, 10);                                  // число элементов
    PutW(p, 0); PutW(p, 0); PutW(p, 300); PutW(p, 208);
    PutW(p, 0); PutW(p, 0);
    PutS(p, L"Очередь запуска");
    PutW(p, 8); PutS(p, L"MS Shell Dlg");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
            8, 8, 284, 88, IDC_QU_LIST, 0x0083, L"");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 8, 100, 284, 20, IDC_QU_STAT, 0x0082, L"");
    PutItem(p, buf, BTN, 8,   123, 56,  15, IDC_QU_UP,    0x0080, L"Вверх");
    PutItem(p, buf, BTN, 68,  123, 56,  15, IDC_QU_DOWN,  0x0080, L"Вниз");
    PutItem(p, buf, BTN, 128, 123, 56,  15, IDC_QU_DEL,   0x0080, L"Убрать");
    PutItem(p, buf, BTN, 188, 123, 104, 15, IDC_QU_SPLIT, 0x0080, L"Разделить пачку");
    PutItem(p, buf, BTN, 8,   141, 100, 15, IDC_QU_CLEAR, 0x0080, L"Очистить очередь");
    PutItem(p, buf, BTN, 112, 141, 100, 15, IDC_QU_HOLD,  0x0080, L"Пауза очереди");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 8, 161, 284, 42, IDC_QU_HINT, 0x0082, L"");
    PutItem(p, buf, BTN | WS_GROUP | (c.d.dark ? 0 : BS_DEFPUSHBUTTON), 238, 141, 54, 15, IDCANCEL, 0x0080, L"Закрыть");
    SetForegroundWindow(owner);
    DialogBoxIndirectParamW(g_hInst, reinterpret_cast<LPCDLGTEMPLATEW>(buf), owner, QuProc, reinterpret_cast<LPARAM>(&c));
    g_quOpen = false;
    Trim();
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
    wchar_t rt[16];
    GetDlgItemTextW(d, IDC_RESET, rt, 16);
    { wchar_t* a = rt; while (*a == L' ') ++a; wchar_t* o = rt; while (*a) *o++ = *a++; *o = 0; while (o > rt && o[-1] == L' ') *--o = 0; }
    int resetMin = ParseHM(rt);
    if (resetMin < 0) {
        ShowMsg(d, L"Время сброса отметок укажите как ЧЧ:ММ, например 00:01.", MB_ICONERROR);
        return;                                   // окно остаётся открытым
    }
    DarkCtx* c = CtxOf(d);
    if (c) { g_theme = c->sel; g_toastPos = c->pos; }   // тема и положение уведомлений применятся при следующем показе
    if (c) {                                            // до OfferLaunchScan: SaveLaunch пишет то же значение
        g_minGfx = c->mingfx != 0;
        if (g_ini[0]) WritePrivateProfileStringW(L"launch", L"mingfx", g_minGfx ? L"1" : L"0", g_ini);
        g_marksOn = c->marks != 0;
        g_noDup = c->nodup != 0;
        if (g_ini[0]) WritePrivateProfileStringW(L"launch", L"nodup", g_noDup ? L"1" : L"0", g_ini);
        g_requeueFront = c->requeue != 0;
        if (g_ini[0]) WritePrivateProfileStringW(L"launch", L"requeue", g_requeueFront ? L"1" : L"0", g_ini);
        g_expandTop = c->expand != 0;
        if (g_ini[0]) WritePrivateProfileStringW(L"launch", L"expandtop", g_expandTop ? L"1" : L"0", g_ini);
        g_nameMode = (c->nameMode < 0 || c->nameMode > 2) ? 0 : c->nameMode;
        wchar_t nm[2] = { (wchar_t)(L'0' + g_nameMode), 0 };
        if (g_ini[0]) WritePrivateProfileStringW(L"launch", L"namemode", nm, g_ini);
    }
    g_resetMin = resetMin;
    SaveMarksIni();
    ResetCheck();                                       // время сброса или включение функции могли сделать сброс «просроченным»
    wchar_t oldDir[MAX_PATH];
    CopyStr(oldDir, g_dir, MAX_PATH);
    CleanPath(oldDir);
    bool dirChanged = !EqNoCase(oldDir, buf);
    CopyStr(g_dir, buf, MAX_PATH);
    if (dirChanged) g_gfxKnown = 0;               // состояние прежней папки больше не годится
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

static const wchar_t* KillModeLabel(int k) {
    return k == 1 ? L"Переключать на: первое по порядку запуска (самое старое)"
         : k == 2 ? L"Переключать на: последнее по порядку запуска (самое новое)"
                  : L"Переключать на: следующее после закрытого (по порядку запуска)";
}

static const wchar_t* KillModeHint(int k) {
    return k == 1
        ? L"Первое: всегда самое старое из оставшихся окон (запущенное раньше всех, считая и окна, открытые вручную). "
          L"Удобно, если вы обрабатываете окна строго с начала очереди: закрыли одно — сразу перед вами первое из оставшихся."
        : k == 2
        ? L"Последнее: всегда самое новое из оставшихся окон (запущенное позже всех). Удобно, если вы обрабатываете окна "
          L"с конца очереди: закрыли одно — сразу перед вами последнее из оставшихся."
        : L"Следующее после закрытого: идём по порядку запуска окон. Закрыли окно — выходит вперёд то, что запущено сразу "
          L"после него; если закрыто самое последнее, выходит самое первое. Удобно, когда окна обрабатываются по очереди, "
          L"по кругу.";
}

// ---------- редактор настроек графики ----------
// Правит один файл: шаблон «Минимальная» / «Обычная» (вкладки видео, оптимизация, функции) или файл игры (все вкладки).
// Список параметров рисуется прямо в окне (без десятков элементов управления): в памяти только пока окно открыто.
// В файле меняется только тот параметр, который вы трогали; остальные строки остаются как были.
#define IDC_GE_TAB   910     // 910..914 — вкладки по номеру страницы
#define IDC_GE_SB    920
#define IDC_GE_HINT  921
#define IDC_GE_UNDO  922
#define IDC_GE_NOTE  923
static char g_edBuf[INI_CAP], g_edOrig[INI_CAP], g_edDisk[INI_CAP];   // сейчас в окне / при открытии / на диске
static int  g_edN, g_edOrigN, g_edDiskN;
static char g_edNow[INI_CAP];          // свежее чтение файла: не изменился ли он снаружи

struct GeCtx {
    DarkCtx d;                       // первым: общие обработчики темы работают через CtxOf()
    wchar_t path[MAX_PATH];
    int target;                      // 0 «Минимальная», 1 «Обычная», 2 файл игры
    int page, scroll, drag;          // drag — номер параметра, чей ползунок тянут (-1 — нет)
    int rows[GP_COUNT], rowN;
    RECT cv;                         // область списка, пиксели
    int lineH, rowH;
    HFONT font, bold;
};

static bool BufEq(const char* a, int an, const char* b, int bn) {
    if (an != bn) return false;
    for (int i = 0; i < an; ++i) if (a[i] != b[i]) return false;
    return true;
}
static void BufCopy(char* d, int* dn, const char* s, int sn) {
    for (int i = 0; i < sn; ++i) d[i] = s[i];
    *dn = sn;
}

static bool OpenNotepad(HWND owner, const wchar_t* path) {
    wchar_t sys[MAX_PATH], cmd[2 * MAX_PATH + 24];
    const int C = 2 * MAX_PATH + 24;
    const UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    cmd[0] = 0;
    if (n && n < MAX_PATH && GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES &&
        Cat(cmd, C, L"\"") && Cat(cmd, C, sys) && Cat(cmd, C, L"\\notepad.exe\" \"") && Cat(cmd, C, path) && Cat(cmd, C, L"\"")) {
        g_lsi.cb = sizeof(g_lsi);
        if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &g_lsi, &g_lpi)) {
            CloseHandle(g_lpi.hProcess);
            CloseHandle(g_lpi.hThread);
            return true;
        }
    }
    ShowMsg(owner, L"Не удалось открыть файл в Блокноте.", MB_ICONERROR);
    return false;
}

static int GeVisible(const GeCtx* c) {
    const int v = c->rowH > 0 ? (c->cv.bottom - c->cv.top) / c->rowH : 1;
    return v < 1 ? 1 : v;
}

static void GeInvalidate(HWND d, const GeCtx* c) { InvalidateRect(d, &c->cv, FALSE); }

static void GeButtons(HWND d) {
    EnableWindow(GetDlgItem(d, IDOK), !BufEq(g_edBuf, g_edN, g_edDisk, g_edDiskN));
    EnableWindow(GetDlgItem(d, IDC_GE_UNDO), !BufEq(g_edBuf, g_edN, g_edOrig, g_edOrigN) || !BufEq(g_edDisk, g_edDiskN, g_edOrig, g_edOrigN));
}

static void GeScroll(HWND d, GeCtx* c, int to) {
    const int mx = c->rowN - GeVisible(c);
    if (to > mx) to = mx;
    if (to < 0) to = 0;
    c->scroll = to;
    SCROLLINFO si;
    si.cbSize = sizeof(si);
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL;
    si.nMin = 0;
    si.nMax = c->rowN - 1;
    si.nPage = (UINT)GeVisible(c);
    si.nPos = to;
    si.nTrackPos = 0;
    SetScrollInfo(GetDlgItem(d, IDC_GE_SB), SB_CTL, &si, TRUE);
    GeInvalidate(d, c);
}

static const wchar_t* const GE_TABS[GP_PAGES] = { L"Видео", L"Оптимизация", L"Функции", L"Звук", L"Интерфейс" };

static void GeSetPage(HWND d, GeCtx* c, int page) {
    c->page = page;
    c->rowN = GpPage(page, c->rows);
    for (int i = 0; i < GP_PAGES; ++i) {
        wchar_t t[32];
        t[0] = 0;
        if (i == page) Cat(t, 32, L"» ");
        Cat(t, 32, GE_TABS[i]);
        if (i == page) Cat(t, 32, L" «");
        SetDlgItemTextW(d, IDC_GE_TAB + i, t);
        InvalidateRect(GetDlgItem(d, IDC_GE_TAB + i), NULL, TRUE);
    }
    GeScroll(d, c, 0);
}

// Прямоугольник элемента управления строки, начинающейся на высоте y
static RECT GeCtl(const GeCtx* c, int y) {
    RECT r;
    r.right = c->cv.right - 6;
    r.left = r.right - (c->cv.right - c->cv.left) * 2 / 5;
    r.top = y + 3;
    r.bottom = r.top + c->lineH + 4;
    return r;
}
static void GeTrack(const RECT& ctl, int* x0, int* x1) { *x0 = ctl.left + 8; *x1 = ctl.right - 56; }

static void GeBox(HDC dc, const RECT& r, COLORREF fill, COLORREF edge, int round) {
    HBRUSH b = CreateSolidBrush(fill);
    HPEN p = CreatePen(PS_SOLID, 1, edge);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, round, round);
    SelectObject(dc, op);
    SelectObject(dc, ob);
    DeleteObject(p);
    DeleteObject(b);
}

// Текущий размер окна из файла; false — ключей нет
static bool GeRes(const GParam& p, int* w, int* h) {
    return GpGet(p, p.key, g_edBuf, g_edN, w) && GpGet(p, "RenderHei", g_edBuf, g_edN, h);
}

static void GeDrawValue(HDC dc, const GeCtx* c, const GParam& p, const RECT& ctl, COLORREF fg, COLORREF gray) {
    const bool dk = c->d.dark;
    const COLORREF field = dk ? CL_EDIT : GetSysColor(COLOR_WINDOW);
    const COLORREF edge = dk ? CL_EDGE_HOT : RGB(150, 150, 150);
    wchar_t t[64];
    t[0] = 0;
    int v = 0, h = 0;
    const bool have = p.kind == K_RES ? GeRes(p, &v, &h) : GpGet(p, p.key, g_edBuf, g_edN, &v);
    RECT tr = ctl;
    SetTextColor(dc, fg);
    if (p.kind == K_RO) {
        int at, len;
        char a8[64];
        int n = 0;
        if (IniFind(g_edBuf, g_edN, p.sec, p.key, &at, &len)) for (; n < len && n < 63; ++n) a8[n] = g_edBuf[at + n];
        const int w = n ? MultiByteToWideChar(CP_ACP, 0, a8, n, t, 63) : 0;
        t[w] = 0;
        DrawTextW(dc, w ? t : L"нет в файле", -1, &tr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        return;
    }
    if (p.kind == K_SW) {
        RECT b;
        b.left = ctl.left; b.top = (ctl.top + ctl.bottom) / 2 - 7; b.right = b.left + 14; b.bottom = b.top + 14;
        const bool on = have && v != 0;
        GeBox(dc, b, on ? CL_ACCENT : field, on ? CL_ACCENT : edge, 5);
        if (on) {
            HPEN cp = CreatePen(PS_SOLID, 2, RGB(255, 255, 255));
            HGDIOBJ oc = SelectObject(dc, cp);
            MoveToEx(dc, b.left + 3, b.top + 7, NULL);
            LineTo(dc, b.left + 6, b.top + 10);
            LineTo(dc, b.left + 11, b.top + 4);
            SelectObject(dc, oc);
            DeleteObject(cp);
        }
        tr.left = b.right + 8;
        if (!have) SetTextColor(dc, gray);
        DrawTextW(dc, !have ? L"нет в файле" : on ? L"Вкл" : L"Выкл", -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    if (p.kind == K_CH || p.kind == K_RES) {
        GeBox(dc, ctl, field, edge, 6);
        if (!have) CopyStr(t, L"нет в файле", 64);
        else if (p.kind == K_RES) {
            wchar_t n[12];
            UtoW(n, (unsigned)v); Cat(t, 64, n); Cat(t, 64, L" × ");
            UtoW(n, (unsigned)h); Cat(t, 64, n);
        } else if (!GpOpt(p.opts, v, t, 64)) CopyStr(t, L"другое значение", 64);
        tr.left += 16; tr.right -= 16;
        DrawTextW(dc, t, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SetTextColor(dc, gray);
        tr = ctl; tr.left += 6; tr.right -= 6;
        DrawTextW(dc, L"‹", -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        DrawTextW(dc, L"›", -1, &tr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    int x0, x1;                                          // ползунок
    GeTrack(ctl, &x0, &x1);
    const int my = (ctl.top + ctl.bottom) / 2;
    RECT tk;
    tk.left = x0; tk.right = x1; tk.top = my - 2; tk.bottom = my + 2;
    GeBox(dc, tk, field, edge, 2);
    if (have) {
        RECT kn;
        kn.left = x0 + GpKnob(p, v, x1 - x0) - 5; kn.right = kn.left + 11; kn.top = ctl.top + 1; kn.bottom = ctl.bottom - 1;
        GeBox(dc, kn, CL_ACCENT, CL_ACCENT, 5);
        const int show = p.kind == K_SLI ? p.mn + p.mx - v : v;     // перевёрнутый ползунок: больше — лучше
        wchar_t n[12];
        if (show < 0) Cat(t, 64, L"-");
        UtoW(n, (unsigned)(show < 0 ? -show : show)); Cat(t, 64, n);
    } else {
        CopyStr(t, L"нет", 64);
        SetTextColor(dc, gray);
    }
    tr.left = x1 + 8;
    DrawTextW(dc, t, -1, &tr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
}

// Рисует список в памяти и переносит на экран разом (без мерцания при перетаскивании)
static void GePaint(HWND d, const GeCtx* c) {
    PAINTSTRUCT ps;
    HDC out = BeginPaint(d, &ps);
    const int w = c->cv.right - c->cv.left, h = c->cv.bottom - c->cv.top;
    HDC dc = CreateCompatibleDC(out);
    HBITMAP bm = dc ? CreateCompatibleBitmap(out, w, h) : NULL;
    if (bm) {
        HGDIOBJ obm = SelectObject(dc, bm);
        SetViewportOrgEx(dc, -c->cv.left, -c->cv.top, NULL);
        const bool dk = c->d.dark;
        const COLORREF bg = dk ? CL_BG : GetSysColor(COLOR_BTNFACE);
        const COLORREF fg = dk ? CL_TEXT : GetSysColor(COLOR_BTNTEXT);
        const COLORREF gray = dk ? RGB(150, 150, 150) : RGB(95, 95, 95);
        HBRUSH bb = CreateSolidBrush(bg), lb = CreateSolidBrush(dk ? CL_BTN : RGB(200, 200, 200));
        FillRect(dc, &c->cv, bb);
        SetBkMode(dc, TRANSPARENT);
        HGDIOBJ of = SelectObject(dc, c->font);
        const int vis = GeVisible(c);
        for (int i = 0; i < vis && c->scroll + i < c->rowN; ++i) {
            const GParam& p = GPARAMS[c->rows[c->scroll + i]];
            const int y = c->cv.top + i * c->rowH;
            const RECT ctl = GeCtl(c, y);
            wchar_t nm[64];
            CopyStr(nm, p.name, 64);
            if (p.guess) Cat(nm, 64, L" *");
            RECT r;
            r.left = c->cv.left + 6; r.right = ctl.left - 6; r.top = ctl.top; r.bottom = ctl.bottom;
            SelectObject(dc, c->bold ? c->bold : c->font);
            SetTextColor(dc, fg);
            DrawTextW(dc, nm, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
            SelectObject(dc, c->font);
            GeDrawValue(dc, c, p, ctl, fg, gray);
            r.right = c->cv.right - 6; r.top = ctl.bottom + 2; r.bottom = r.top + 2 * c->lineH;
            SetTextColor(dc, gray);
            DrawTextW(dc, p.desc, -1, &r, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
            RECT ln;
            ln.left = c->cv.left; ln.right = c->cv.right; ln.top = y + c->rowH - 2; ln.bottom = ln.top + 1;
            FillRect(dc, &ln, lb);
        }
        SelectObject(dc, of);
        DeleteObject(lb);
        DeleteObject(bb);
        SetViewportOrgEx(dc, 0, 0, NULL);
        BitBlt(out, c->cv.left, c->cv.top, w, h, dc, 0, 0, SRCCOPY);
        SelectObject(dc, obm);
        DeleteObject(bm);
    }
    if (dc) DeleteDC(dc);
    EndPaint(d, &ps);
}

static void GePutSlider(HWND d, GeCtx* c, int param, int x) {
    const GParam& p = GPARAMS[param];
    int x0, x1, cur = 0;
    GeTrack(GeCtl(c, 0), &x0, &x1);
    const int v = GpSlide(p, x - x0, x1 - x0);
    if (GpGet(p, p.key, g_edBuf, g_edN, &cur) && cur == v) return;
    if (GpPut(p, p.key, g_edBuf, &g_edN, INI_CAP, v)) { GeInvalidate(d, c); GeButtons(d); }
}

static void GeClick(HWND d, GeCtx* c, int x, int y) {
    if (x < c->cv.left || x >= c->cv.right || y < c->cv.top || y >= c->cv.bottom || c->rowH <= 0) return;
    const int i = (y - c->cv.top) / c->rowH;
    if (i >= GeVisible(c) || c->scroll + i >= c->rowN) return;
    const int param = c->rows[c->scroll + i];
    const GParam& p = GPARAMS[param];
    const RECT ctl = GeCtl(c, c->cv.top + i * c->rowH);
    if (x < ctl.left || x >= ctl.right || y < ctl.top - 2 || y >= ctl.bottom + 2 || p.kind == K_RO) return;
    SetFocus(GetDlgItem(d, IDC_GE_SB));                 // колесо мыши работает после щелчка по списку
    int v = 0, h = 0;
    if (p.kind == K_SL || p.kind == K_SLI) {
        c->drag = param;
        SetCapture(d);
        GePutSlider(d, c, param, x);
        return;
    }
    const int dir = x < ctl.left + (ctl.right - ctl.left) / 4 ? -1 : 1;    // левая четверть — назад
    if (p.kind == K_SW) {
        v = (GpGet(p, p.key, g_edBuf, g_edN, &v) && v != 0) ? 0 : 1;
        GpPut(p, p.key, g_edBuf, &g_edN, INI_CAP, v);
    } else if (p.kind == K_CH) {
        wchar_t t[64];
        int cnt = 0;
        while (GpOpt(p.opts, cnt, t, 64)) ++cnt;
        if (cnt <= 0) return;
        if (!GpGet(p, p.key, g_edBuf, g_edN, &v) || v < 0 || v >= cnt) v = 0;
        else v = (v + dir + cnt) % cnt;
        GpPut(p, p.key, g_edBuf, &g_edN, INI_CAP, v);
    } else if (p.kind == K_RES) {
        int k = GeRes(p, &v, &h) ? GpResIndex(v, h) : -1;
        k = k < 0 ? 0 : (k + dir + GP_RES_N) % GP_RES_N;
        GpPut(p, p.key, g_edBuf, &g_edN, INI_CAP, GP_RES[k][0]);
        GpPut(p, "RenderHei", g_edBuf, &g_edN, INI_CAP, GP_RES[k][1]);
    }
    GeInvalidate(d, c);
    GeButtons(d);
}

static bool GeSave(HWND d, GeCtx* c) {
    const int n = ReadSmall(c->path, g_edNow);
    if (n >= 0 && !BufEq(g_edNow, n, g_edDisk, g_edDiskN) &&
        !ShowMsgEx(d, L"Файл изменился, пока окно было открыто (Блокнот или игра). Перезаписать его тем, что в этом окне?",
                   MB_ICONQUESTION, true))
        return false;
    if (!WriteAtomic(c->path, g_edBuf, g_edN)) {
        ShowMsg(d, L"Не удалось записать файл (нет доступа или файл занят).", MB_ICONERROR);
        return false;
    }
    BufCopy(g_edDisk, &g_edDiskN, g_edBuf, g_edN);
    SyncTip();
    GeButtons(d);
    return true;
}

static void GeUndo(HWND d, GeCtx* c) {                  // как было при открытии окна, в том числе после сохранения
    if (!BufEq(g_edDisk, g_edDiskN, g_edOrig, g_edOrigN)) {
        if (!WriteAtomic(c->path, g_edOrig, g_edOrigN)) {
            ShowMsg(d, L"Не удалось записать файл (нет доступа или файл занят).", MB_ICONERROR);
            return;
        }
        BufCopy(g_edDisk, &g_edDiskN, g_edOrig, g_edOrigN);
        SyncTip();
    }
    BufCopy(g_edBuf, &g_edN, g_edOrig, g_edOrigN);
    GeInvalidate(d, c);
    SetFocus(GetDlgItem(d, IDC_GE_SB));                 // нажатая кнопка станет недоступной
    GeButtons(d);
}

static INT_PTR CALLBACK GeProc(HWND d, UINT m, WPARAM w, LPARAM l) {
    GeCtx* c = reinterpret_cast<GeCtx*>(CtxOf(d));
    INT_PTR res = 0;
    if (m == WM_INITDIALOG) {
        c = reinterpret_cast<GeCtx*>(l);
        SetWindowLongPtrW(d, GWLP_USERDATA, (LONG_PTR)c);
        if (c->d.dark) {
            DarkInit(d, &c->d);
            SendMessageW(d, DM_SETDEFID, IDOK, 0);
            HMODULE ux = GetModuleHandleW(L"uxtheme.dll");
            SetWindowThemeFn swt = ux ? reinterpret_cast<SetWindowThemeFn>((void*)GetProcAddress(ux, "SetWindowTheme")) : NULL;
            if (swt) swt(GetDlgItem(d, IDC_GE_SB), L"DarkMode_Explorer", NULL);
        }
        RECT r;
        r.left = 8; r.top = 24; r.right = 400; r.bottom = 224;      // единицы диалога: между вкладками и пояснением
        MapDialogRect(d, &r);
        c->cv = r;
        c->font = reinterpret_cast<HFONT>(SendMessageW(d, WM_GETFONT, 0, 0));
        LOGFONTW lf;
        if (c->font && GetObjectW(c->font, sizeof(lf), &lf)) { lf.lfWeight = FW_BOLD; c->bold = CreateFontIndirectW(&lf); }
        c->lineH = 13;
        HDC dc = GetDC(d);
        if (dc) {
            HGDIOBJ of = SelectObject(dc, c->font);
            SIZE sz;
            sz.cx = sz.cy = 0;
            if (GetTextExtentPoint32W(dc, L"Ау", 2, &sz) && sz.cy > 0) c->lineH = (int)sz.cy;
            SelectObject(dc, of);
            ReleaseDC(d, dc);
        }
        c->rowH = 3 * c->lineH + 13;
        for (int i = 0; i < GP_PAGES; ++i)
            ShowWindow(GetDlgItem(d, IDC_GE_TAB + i), (c->target == 2 || i <= GP_FUNC) ? SW_SHOW : SW_HIDE);
        SetDlgItemTextW(d, IDC_GE_HINT, c->target == 2
            ? L"Файл игры. * — по названию ключа, не проверено. Действует на окна, открытые после сохранения; "
              L"уже открытые окна при выходе могут переписать файл."
            : L"Шаблон. * — по названию ключа, не проверено. Звук, интерфейс и видеокарта в шаблон не входят: "
              L"при переключении графики они не меняются.");
        GeSetPage(d, c, GP_VIDEO);
        GeButtons(d);
        return TRUE;
    }
    if (m == WM_CTLCOLORSTATIC && c && GetDlgCtrlID(reinterpret_cast<HWND>(l)) == IDC_GE_HINT) {
        HDC dc = reinterpret_cast<HDC>(w);
        if (c->d.dark) { SetTextColor(dc, RGB(150, 150, 150)); SetBkColor(dc, CL_BG); return (INT_PTR)c->d.bg; }
        SetTextColor(dc, GetSysColor(COLOR_GRAYTEXT));
        SetBkMode(dc, TRANSPARENT);
        return (INT_PTR)GetSysColorBrush(COLOR_BTNFACE);
    }
    if (c && DarkColors(d, m, w, &res)) return res;
    if (!c) return FALSE;
    switch (m) {
    case WM_DRAWITEM:
        if (!c->d.dark) return FALSE;
        DrawDarkItem(reinterpret_cast<const DRAWITEMSTRUCT*>(l), &c->d);
        return TRUE;
    case WM_PAINT:
        GePaint(d, c);
        return TRUE;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        GeClick(d, c, (int)(short)LOWORD(l), (int)(short)HIWORD(l));
        return TRUE;
    case WM_MOUSEMOVE:
        if (c->drag >= 0) GePutSlider(d, c, c->drag, (int)(short)LOWORD(l));
        return TRUE;
    case WM_LBUTTONUP:
        if (c->drag >= 0) { c->drag = -1; ReleaseCapture(); }
        return TRUE;
    case WM_CAPTURECHANGED:
        c->drag = -1;
        return TRUE;
    case WM_MOUSEWHEEL:
        GeScroll(d, c, c->scroll + ((short)HIWORD(w) > 0 ? -1 : 1));
        return TRUE;
    case WM_VSCROLL: {
        int to = c->scroll;
        switch (LOWORD(w)) {
        case SB_LINEUP: --to; break;
        case SB_LINEDOWN: ++to; break;
        case SB_PAGEUP: to -= GeVisible(c); break;
        case SB_PAGEDOWN: to += GeVisible(c); break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION: to = (int)HIWORD(w); break;
        case SB_TOP: to = 0; break;
        case SB_BOTTOM: to = c->rowN; break;
        default: return TRUE;
        }
        GeScroll(d, c, to);
        return TRUE;
    }
    case WM_ACTIVATE:                                   // вернулись из Блокнота: без своих правок перечитываем файл
        if (LOWORD(w) != WA_INACTIVE && c->rowN && BufEq(g_edBuf, g_edN, g_edDisk, g_edDiskN)) {
            const int n = ReadSmall(c->path, g_edNow);
            if (n >= 0 && !BufEq(g_edNow, n, g_edDisk, g_edDiskN)) {
                BufCopy(g_edDisk, &g_edDiskN, g_edNow, n);
                BufCopy(g_edBuf, &g_edN, g_edNow, n);
                GeInvalidate(d, c);
                GeButtons(d);
            }
        }
        return FALSE;
    case WM_DESTROY:
        if (c->bold) { DeleteObject(c->bold); c->bold = NULL; }
        DarkFree(&c->d);
        return FALSE;
    case WM_COMMAND: {
        const int id = LOWORD(w);
        if (id >= IDC_GE_TAB && id < IDC_GE_TAB + GP_PAGES) {
            GeSetPage(d, c, id - IDC_GE_TAB);
            return TRUE;
        }
        switch (id) {
        case IDOK: if (GeSave(d, c)) SetFocus(GetDlgItem(d, IDC_GE_SB)); return TRUE;
        case IDC_GE_UNDO: GeUndo(d, c); return TRUE;
        case IDC_GE_NOTE:
            if (!BufEq(g_edBuf, g_edN, g_edDisk, g_edDiskN) &&
                ShowMsgEx(d, L"Сначала сохранить ваши изменения? «Нет» — Блокнот откроет файл без них.", MB_ICONQUESTION, true) &&
                !GeSave(d, c))
                return TRUE;
            OpenNotepad(d, c->path);
            return TRUE;
        case IDCANCEL:
            if (!BufEq(g_edBuf, g_edN, g_edDisk, g_edDiskN) &&
                ShowMsgEx(d, L"Есть несохранённые изменения. Сохранить их?", MB_ICONQUESTION, true) && !GeSave(d, c))
                return TRUE;
            EndDialog(d, 0);
            return TRUE;
        }
        break;
    }
    }
    return FALSE;
}

static bool GfxFilePath(wchar_t* out, const wchar_t* dir, int target) {
    return MakePath(out, dir, target == 0 ? F_MIN : target == 1 ? F_USUAL : F_CUR);
}

static void OpenGfxEditor(HWND owner, const wchar_t* dir, int target) {
    GeCtx c;
    c.d.dark = IsDarkNow();
    c.d.bg = NULL;
    c.d.edit = NULL;
    c.d.sel = 0;
    c.d.pos = 0;
    c.d.mingfx = 0;
    c.d.marks = 0;
    c.d.expand = 0;
    c.d.text = NULL;
    c.d.icon = 0;
    c.d.ask = 0;
    c.target = target;
    c.page = 0;
    c.scroll = 0;
    c.drag = -1;
    c.rowN = 0;
    c.lineH = 13;
    c.rowH = 52;
    c.font = NULL;
    c.bold = NULL;
    c.cv.left = c.cv.top = c.cv.right = c.cv.bottom = 0;
    g_edN = GfxFilePath(c.path, dir, target) ? ReadSmall(c.path, g_edBuf) : -1;
    if (g_edN < 0) {
        ShowMsg(owner, L"Файл не читается (его нет, он занят или больше 8 КБ).", MB_ICONERROR);
        return;
    }
    BufCopy(g_edOrig, &g_edOrigN, g_edBuf, g_edN);
    BufCopy(g_edDisk, &g_edDiskN, g_edBuf, g_edN);
    const DWORD BTN = WS_CHILD | WS_VISIBLE | WS_TABSTOP | (c.d.dark ? BS_OWNERDRAW : 0);
    alignas(4) WORD buf[700];
    WORD* p = buf;
    PutD(p, DS_MODALFRAME | DS_SETFONT | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU);
    PutD(p, 0);
    PutW(p, 11);                                  // число элементов
    PutW(p, 0); PutW(p, 0); PutW(p, 420); PutW(p, 272);
    PutW(p, 0); PutW(p, 0);
    PutS(p, target == 0 ? L"Шаблон «Минимальная»" : target == 1 ? L"Шаблон «Обычная»" : L"Настройки игры (SystemSettings.ini)");
    PutW(p, 8); PutS(p, L"MS Shell Dlg");
    for (int i = 0; i < GP_PAGES; ++i)
        PutItem(p, buf, BTN, 8 + i * 64, 6, 60, 14, (WORD)(IDC_GE_TAB + i), 0x0080, L"");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | SBS_VERT, 402, 24, 10, 200, IDC_GE_SB, 0x0084, L"");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 8, 228, 404, 20, IDC_GE_HINT, 0x0082, L"");
    PutItem(p, buf, BTN | (c.d.dark ? 0 : BS_DEFPUSHBUTTON), 8, 252, 60, 15, IDOK, 0x0080, L"Сохранить");
    PutItem(p, buf, BTN, 72, 252, 88, 15, IDC_GE_UNDO, 0x0080, L"Отменить изменения");
    PutItem(p, buf, BTN, 164, 252, 56, 15, IDC_GE_NOTE, 0x0080, L"Блокнот");
    PutItem(p, buf, BTN, 358, 252, 54, 15, IDCANCEL, 0x0080, L"Закрыть");
    DialogBoxIndirectParamW(g_hInst, reinterpret_cast<LPCDLGTEMPLATEW>(buf), owner, GeProc, reinterpret_cast<LPARAM>(&c));
    Trim();
}

// ---------- окно «Шаблоны графики» ----------
// Настроить, открыть в Блокноте, взять из игры или сбросить каждый шаблон; отдельно — файл игры (звук, интерфейс и т.д.).
#define IDC_TP_HELP  660
#define IDC_TP_DIR   661
#define IDC_TP_SMIN  662
#define IDC_TP_SUS   663
#define IDC_TP_RMIN  664
#define IDC_TP_RUS   665
#define IDC_TP_RALL  666
#define IDC_TP_NOTE  667
#define IDC_TP_EMIN  680     // «Настроить…», «Блокнот», «Взять из игры»: 680+ — «Минимальная», 690+ — «Обычная», 700+ — файл игры
#define IDC_TP_NMIN  681
#define IDC_TP_GMIN  682
#define IDC_TP_EUS   690
#define IDC_TP_NUS   691
#define IDC_TP_GUS   692
#define IDC_TP_EGAME 700
#define IDC_TP_NGAME 701
#define IDC_TP_SGAME 702
struct TpCtx {
    DarkCtx d;                 // первым: общие обработчики темы работают через CtxOf()
    const wchar_t* dir;        // папка игры из поля окна настроек
};

static void TpRefresh(HWND d, const TpCtx* c) {
    const int mn = TemplateState(c->dir, true), us = TemplateState(c->dir, false);
    SetDlgItemTextW(d, IDC_TP_SMIN, mn == 1 ? L"Минимальная: стандартный шаблон"
                                  : mn == 0 ? L"Минимальная: изменён вами" : L"Минимальная: файл не читается");
    SetDlgItemTextW(d, IDC_TP_SUS,  us == 1 ? L"Обычная: стандартный шаблон"
                                  : us == 0 ? L"Обычная: изменён вами" : L"Обычная: файл не читается");
    EnableWindow(GetDlgItem(d, IDC_TP_RMIN), mn != 1);       // стандартный сбрасывать незачем
    EnableWindow(GetDlgItem(d, IDC_TP_RUS),  us != 1);
    EnableWindow(GetDlgItem(d, IDC_TP_RALL), mn != 1 || us != 1);
}

static void TpReset(HWND d, const TpCtx* c, bool mn, bool us) {
    const wchar_t* q = mn && us ? L"Сбросить оба шаблона на стандартные? Ваши изменения в них пропадут."
                     : mn ? L"Сбросить шаблон «Минимальная» на стандартный? Ваши изменения в нём пропадут."
                          : L"Сбросить шаблон «Обычная» на стандартный? Ваши изменения в нём пропадут.";
    if (!ShowMsgEx(d, q, MB_ICONQUESTION, true)) return;
    const bool badMin = mn && !ResetTemplate(c->dir, true);
    const bool badUs  = us && !ResetTemplate(c->dir, false);
    if (badMin || badUs)
        ShowMsg(d, badMin && badUs ? L"Не удалось сбросить оба шаблона (нет доступа или файлы заняты)."
                 : badMin ? L"Не удалось сбросить шаблон «Минимальная» (нет доступа или файл занят)."
                          : L"Не удалось сбросить шаблон «Обычная» (нет доступа или файл занят).", MB_ICONERROR);
    SyncTip();
    TpRefresh(d, c);
    SetFocus(GetDlgItem(d, IDCANCEL));           // нажатая кнопка могла стать недоступной
}

static void TpFromGame(HWND d, const TpCtx* c, bool mn) {
    if (!ShowMsgEx(d, mn ? L"Записать нынешние настройки игры в шаблон «Минимальная»? Прежний шаблон пропадёт."
                         : L"Записать нынешние настройки игры в шаблон «Обычная»? Прежний шаблон пропадёт.",
                   MB_ICONQUESTION, true))
        return;
    if (!TemplateFromGame(c->dir, mn))
        ShowMsg(d, L"Не удалось: нет файла игры SystemSettings.ini или нет доступа.", MB_ICONERROR);
    SyncTip();
    TpRefresh(d, c);
}

static void TpNotepad(HWND d, const TpCtx* c, int target) {
    wchar_t p[MAX_PATH];
    if (GfxFilePath(p, c->dir, target)) OpenNotepad(d, p);
}

static INT_PTR CALLBACK TpProc(HWND d, UINT m, WPARAM w, LPARAM l) {
    TpCtx* c = reinterpret_cast<TpCtx*>(CtxOf(d));
    INT_PTR res = 0;
    if (m == WM_INITDIALOG) {
        c = reinterpret_cast<TpCtx*>(l);
        SetWindowLongPtrW(d, GWLP_USERDATA, (LONG_PTR)c);
        if (c->d.dark) { DarkInit(d, &c->d); SendMessageW(d, DM_SETDEFID, IDCANCEL, 0); }
        SetDlgItemTextW(d, IDC_TP_DIR, c->dir);
        SetDlgItemTextW(d, IDC_TP_HELP,
            L"F11 переносит в файл игры настройки графики из шаблона: видео, «Оптимизацию» и «Функции». Видеокарта, "
            L"звук и интерфейс остаются как есть и при определении «Минимальная / Обычная» не учитываются.");
        SetDlgItemTextW(d, IDC_TP_NOTE,
            L"«Взять из игры»: настройте графику в игре, закройте окно игры (тогда она запишет файл) и нажмите кнопку. "
            L"Всё действует на окна, открытые после этого.");
        TpRefresh(d, c);
        FitTextCtl(d, IDC_TP_HELP, 30);
        FitTextCtl(d, IDC_TP_NOTE, 24);
        return TRUE;
    }
    if (m == WM_CTLCOLORSTATIC && c) {
        const int id = GetDlgCtrlID(reinterpret_cast<HWND>(l));
        if (id == IDC_TP_NOTE || id == IDC_TP_DIR) {                 // серые пояснения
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
    }
    if (c && DarkColors(d, m, w, &res)) return res;
    switch (m) {
    case WM_DRAWITEM:
        if (!c || !c->d.dark) return FALSE;
        DrawDarkItem(reinterpret_cast<const DRAWITEMSTRUCT*>(l), &c->d);
        return TRUE;
    case WM_ACTIVATE:                                                // вернулись из Блокнота или редактора
        if (c && LOWORD(w) != WA_INACTIVE) { TpRefresh(d, c); SyncTip(); }
        return FALSE;
    case WM_DESTROY:
        if (c) DarkFree(&c->d);
        return FALSE;
    case WM_COMMAND:
        if (!c) break;
        switch (LOWORD(w)) {
        case IDC_TP_EMIN:  OpenGfxEditor(d, c->dir, 0); return TRUE;
        case IDC_TP_EUS:   OpenGfxEditor(d, c->dir, 1); return TRUE;
        case IDC_TP_EGAME: OpenGfxEditor(d, c->dir, 2); return TRUE;
        case IDC_TP_NMIN:  TpNotepad(d, c, 0); return TRUE;
        case IDC_TP_NUS:   TpNotepad(d, c, 1); return TRUE;
        case IDC_TP_NGAME: TpNotepad(d, c, 2); return TRUE;
        case IDC_TP_GMIN:  TpFromGame(d, c, true); return TRUE;
        case IDC_TP_GUS:   TpFromGame(d, c, false); return TRUE;
        case IDC_TP_RMIN: TpReset(d, c, true, false); return TRUE;
        case IDC_TP_RUS:  TpReset(d, c, false, true); return TRUE;
        case IDC_TP_RALL:                                            // оба: только те, что отличаются
            TpReset(d, c, TemplateState(c->dir, true) != 1, TemplateState(c->dir, false) != 1);
            return TRUE;
        case IDCANCEL: EndDialog(d, 0); return TRUE;
        }
        break;
    }
    return FALSE;
}

static void OpenTemplates(HWND owner, const wchar_t* dir) {
    EnsureTemplates(dir);
    TpCtx c;
    c.d.dark = IsDarkNow();
    c.d.bg = NULL;
    c.d.edit = NULL;
    c.d.sel = 0;
    c.d.pos = 0;
    c.d.mingfx = 0;
    c.d.marks = 0;
    c.d.expand = 0;
    c.d.text = NULL;
    c.d.icon = 0;
    c.d.ask = 0;
    c.dir = dir;
    const DWORD BTN = WS_CHILD | WS_VISIBLE | WS_TABSTOP | (c.d.dark ? BS_OWNERDRAW : 0);
    const DWORD LBL = WS_CHILD | WS_VISIBLE | SS_NOPREFIX;
    alignas(4) WORD buf[900];
    WORD* p = buf;
    PutD(p, DS_MODALFRAME | DS_SETFONT | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU);
    PutD(p, 0);
    PutW(p, 18);                                  // число элементов
    PutW(p, 0); PutW(p, 0); PutW(p, 300); PutW(p, 200);
    PutW(p, 0); PutW(p, 0);
    PutS(p, L"Шаблоны графики");
    PutW(p, 8); PutS(p, L"MS Shell Dlg");
    PutItem(p, buf, LBL, 8, 8, 284, 33, IDC_TP_HELP, 0x0082, L"");
    PutItem(p, buf, LBL | SS_PATHELLIPSIS, 8, 45, 284, 10, IDC_TP_DIR, 0x0082, L"");
    PutItem(p, buf, LBL, 8, 60, 284, 10, IDC_TP_SMIN, 0x0082, L"");
    PutItem(p, buf, BTN, 8, 71, 68, 14, IDC_TP_EMIN, 0x0080, L"Настроить...");
    PutItem(p, buf, BTN, 80, 71, 68, 14, IDC_TP_NMIN, 0x0080, L"Блокнот");
    PutItem(p, buf, BTN, 152, 71, 68, 14, IDC_TP_GMIN, 0x0080, L"Взять из игры");
    PutItem(p, buf, BTN, 224, 71, 68, 14, IDC_TP_RMIN, 0x0080, L"Сбросить");
    PutItem(p, buf, LBL, 8, 91, 284, 10, IDC_TP_SUS, 0x0082, L"");
    PutItem(p, buf, BTN, 8, 102, 68, 14, IDC_TP_EUS, 0x0080, L"Настроить...");
    PutItem(p, buf, BTN, 80, 102, 68, 14, IDC_TP_NUS, 0x0080, L"Блокнот");
    PutItem(p, buf, BTN, 152, 102, 68, 14, IDC_TP_GUS, 0x0080, L"Взять из игры");
    PutItem(p, buf, BTN, 224, 102, 68, 14, IDC_TP_RUS, 0x0080, L"Сбросить");
    PutItem(p, buf, LBL, 8, 123, 284, 10, IDC_TP_SGAME, 0x0082, L"Файл игры (все настройки, в том числе звук и интерфейс):");
    PutItem(p, buf, BTN, 8, 134, 68, 14, IDC_TP_EGAME, 0x0080, L"Настроить...");
    PutItem(p, buf, BTN, 80, 134, 68, 14, IDC_TP_NGAME, 0x0080, L"Блокнот");
    PutItem(p, buf, LBL, 8, 153, 284, 24, IDC_TP_NOTE, 0x0082, L"");
    PutItem(p, buf, BTN, 8, 182, 80, 14, IDC_TP_RALL, 0x0080, L"Сбросить оба");
    PutItem(p, buf, BTN, 238, 182, 54, 14, IDCANCEL, 0x0080, L"Закрыть");
    DialogBoxIndirectParamW(g_hInst, reinterpret_cast<LPCDLGTEMPLATEW>(buf), owner, TpProc, reinterpret_cast<LPARAM>(&c));
}

// ---------- окно «Переключение после F12» ----------
// Включение, выбор окна и две настройки проверки фокуса после закрытия окна (число проверок и пауза между ними).
#define IDC_KS_ON    650
#define IDC_KS_MODE  651
#define IDC_KS_N     652
#define IDC_KS_P     653
#define IDC_KS_H1    654
#define IDC_KS_H2    655
#define IDC_KS_H3    656
#define IDC_KS_H4    657
#define IDC_KS_SUM   658
struct KsCtx {
    DarkCtx d;                 // первым: общие обработчики темы работают через CtxOf()
    int on;                    // переключение включено
    int mode;                  // 0 следующее после закрытого, 1 первое, 2 последнее
    int n, p;                  // число проверок и пауза, мс (последние верные значения полей)
    bool sync;                 // поле меняется программой: не реагировать на ввод
};

static bool KsIsHint(int id) { return id >= IDC_KS_H1 && id <= IDC_KS_H4; }

static void KsRefresh(HWND d, KsCtx* c) {
    SetDlgItemTextW(d, IDC_KS_MODE, KillModeLabel(c->mode));
    SetDlgItemTextW(d, IDC_KS_H2, KillModeHint(c->mode));
    const BOOL en = c->on != 0;
    EnableWindow(GetDlgItem(d, IDC_KS_MODE), en);
    EnableWindow(GetDlgItem(d, IDC_KS_N), en);
    EnableWindow(GetDlgItem(d, IDC_KS_P), en);
    wchar_t t[240];
    t[0] = 0;
    if (!c->on) {
        Cat(t, 240, L"Переключение выключено: после F12 окно просто закрывается, дальше выбирает Windows.");
    } else {
        Cat(t, 240, L"Итого: в обычном случае после закрытия окна уходит одна пауза — ");
        AddNum(t, 240, c->n >= 2 ? (unsigned)c->p : 0u);
        Cat(t, 240, L" мс; если Windows перебивает выбор, программа проверяет до ");
        AddNum(t, 240, (unsigned)c->n);
        Cat(t, 240, L" раз и теряет не больше ");
        AddNum(t, 240, (unsigned)((c->n - 1) * c->p));
        Cat(t, 240, L" мс.");
    }
    SetDlgItemTextW(d, IDC_KS_SUM, t);
    InvalidateRect(GetDlgItem(d, IDC_KS_MODE), NULL, TRUE);
    InvalidateRect(GetDlgItem(d, IDC_KS_ON), NULL, TRUE);
}

static void KsReadFields(HWND d, KsCtx* c) {
    c->n = ReadNum(d, IDC_KS_N, 1, KS_CHECKS_MAX, c->n);
    c->p = ReadNum(d, IDC_KS_P, KS_PAUSE_MIN, KS_PAUSE_MAX, c->p);
}

static INT_PTR CALLBACK KsProc(HWND d, UINT m, WPARAM w, LPARAM l) {
    KsCtx* c = reinterpret_cast<KsCtx*>(CtxOf(d));
    INT_PTR res = 0;
    if (m == WM_INITDIALOG) {
        c = reinterpret_cast<KsCtx*>(l);
        SetWindowLongPtrW(d, GWLP_USERDATA, (LONG_PTR)c);
        if (c->d.dark) {
            DarkInit(d, &c->d);
            SendMessageW(d, DM_SETDEFID, IDOK, 0);
        } else {
            CheckDlgButton(d, IDC_KS_ON, c->on ? BST_CHECKED : BST_UNCHECKED);
        }
        c->sync = true;
        SetDlgItemInt(d, IDC_KS_N, (UINT)c->n, FALSE);
        SetDlgItemInt(d, IDC_KS_P, (UINT)c->p, FALSE);
        c->sync = false;
        SendDlgItemMessageW(d, IDC_KS_N, EM_LIMITTEXT, 2, 0);
        SendDlgItemMessageW(d, IDC_KS_P, EM_LIMITTEXT, 3, 0);
        KsRefresh(d, c);
        return TRUE;
    }
    if (m == WM_CTLCOLORSTATIC && c && KsIsHint(GetDlgCtrlID(reinterpret_cast<HWND>(l)))) {   // серые пояснения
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
        if (!c || !c->d.dark) return FALSE;
        if (di->CtlID == IDC_KS_ON) DrawDarkCheck(di, c->on != 0);
        else DrawDarkItem(di, &c->d);
        return TRUE;
    }
    case WM_DESTROY:
        if (c) DarkFree(&c->d);
        return FALSE;
    case WM_COMMAND: {
        if (!c) break;
        switch (LOWORD(w)) {
        case IDC_KS_ON:
            if (HIWORD(w) == BN_CLICKED || HIWORD(w) == BN_DOUBLECLICKED) {
                if (c->d.dark) c->on = !c->on;
                else c->on = IsDlgButtonChecked(d, IDC_KS_ON) == BST_CHECKED;
                KsRefresh(d, c);
            }
            return TRUE;
        case IDC_KS_MODE:
            c->mode = (c->mode + 1) % 3;
            KsRefresh(d, c);
            return TRUE;
        case IDC_KS_N:
        case IDC_KS_P:
            if (HIWORD(w) == EN_CHANGE && !c->sync) { KsReadFields(d, c); KsRefresh(d, c); }
            return TRUE;
        case IDOK: {
            BOOL ok1 = FALSE, ok2 = FALSE;
            UINT n = GetDlgItemInt(d, IDC_KS_N, &ok1, FALSE), p = GetDlgItemInt(d, IDC_KS_P, &ok2, FALSE);
            if (!ok1 || !ok2 || n < 1 || n > (UINT)KS_CHECKS_MAX || p < (UINT)KS_PAUSE_MIN || p > (UINT)KS_PAUSE_MAX) {
                wchar_t t[160];
                t[0] = 0;
                Cat(t, 160, L"Число проверок: от 1 до ");
                AddNum(t, 160, KS_CHECKS_MAX);
                Cat(t, 160, L". Пауза: от ");
                AddNum(t, 160, KS_PAUSE_MIN);
                Cat(t, 160, L" до ");
                AddNum(t, 160, KS_PAUSE_MAX);
                Cat(t, 160, L" мс.");
                ShowMsg(d, t, MB_ICONERROR);
                return TRUE;
            }
            g_killSw = c->on != 0;
            g_killMode = (c->mode < 0 || c->mode > 2) ? 0 : c->mode;
            g_killChecks = (int)n;
            g_killPauseMs = (int)p;
            SaveIni();
            EndDialog(d, 1);
            return TRUE;
        }
        case IDCANCEL:
            EndDialog(d, 0);
            return TRUE;
        }
        break;
    }
    }
    return FALSE;
}

static void OpenKillSwitch(HWND owner) {
    KsCtx c;
    c.d.dark = IsDarkNow();
    c.d.bg = NULL;
    c.d.edit = NULL;
    c.d.sel = 0;
    c.d.pos = 0;
    c.d.mingfx = 0;
    c.d.marks = 0;
    c.d.expand = 0;
    c.d.text = NULL;
    c.d.icon = 0;
    c.d.ask = 0;
    c.on = g_killSw ? 1 : 0;
    c.mode = g_killMode;
    c.n = g_killChecks;
    c.p = g_killPauseMs;
    c.sync = false;
    const bool dk = c.d.dark;
    const DWORD BTN = WS_CHILD | WS_VISIBLE | WS_TABSTOP;
    const DWORD EDT = WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL | ES_NUMBER;
    const DWORD LBL = WS_CHILD | WS_VISIBLE | SS_NOPREFIX;
    alignas(4) WORD buf[2600];
    WORD* p = buf;
    PutD(p, DS_MODALFRAME | DS_SETFONT | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU);
    PutD(p, 0);
    PutW(p, 14);                                  // число элементов
    PutW(p, 0); PutW(p, 0); PutW(p, 312); PutW(p, 322);
    PutW(p, 0); PutW(p, 0);
    PutS(p, L"Переключение после F12");
    PutW(p, 8); PutS(p, L"MS Shell Dlg");
    PutItem(p, buf, BTN | (dk ? BS_OWNERDRAW : BS_AUTOCHECKBOX), 8, 8, 296, 11, IDC_KS_ON, 0x0080,
            L"После F12 переключать на другое окно игры");
    PutItem(p, buf, LBL, 8, 21, 296, 41, IDC_KS_H1, 0x0082,
            L"Выкл: F12 только закрывает окно, а какое окно станет активным, решает сама Windows (обычно то, что было под ним). "
            L"Вкл: сразу после закрытия окна игры программа выводит вперёд другое окно игры, и вы продолжаете работу без "
            L"поиска окна мышью. На закрытие других программ по F12 это не влияет.");
    PutItem(p, buf, LBL, 8, 63, 296, 10, 0xFFFF, 0x0082, L"На какое окно переключать (щелчок меняет вариант):");
    PutItem(p, buf, BTN | (dk ? BS_OWNERDRAW : 0), 8, 75, 296, 15, IDC_KS_MODE, 0x0080, L"");
    PutItem(p, buf, LBL, 8, 93, 296, 40, IDC_KS_H2, 0x0082, L"");
    PutItem(p, buf, LBL, 8, 138, 206, 10, 0xFFFF, 0x0082, L"Проверок фокуса после закрытия окна (1–20):");
    PutItem(p, buf, EDT, 218, 136, 30, 13, IDC_KS_N, 0x0081, L"");
    PutItem(p, buf, LBL, 8, 150, 296, 56, IDC_KS_H3, 0x0082,
            L"Когда закрываемое окно исчезает, Windows сама выбирает, кого активировать, и может перебить выбор программы. "
            L"Программа проверяет, что нужное окно в фокусе (нужно два верных замера подряд), и при необходимости ставит "
            L"фокус заново. Больше проверок — надёжнее при тяжёлом окне, которое долго закрывается; меньше — программа "
            L"быстрее освобождается. 1 — одна проверка без подтверждения. Если фокус иногда «прыгает» на другое окно, "
            L"увеличьте число. По умолчанию 6.");
    PutItem(p, buf, LBL, 8, 209, 206, 10, 0xFFFF, 0x0082, L"Пауза между проверками, мс (5–100):");
    PutItem(p, buf, EDT, 218, 207, 30, 13, IDC_KS_P, 0x0081, L"");
    PutItem(p, buf, LBL, 8, 222, 296, 41, IDC_KS_H4, 0x0082,
            L"Сколько ждать между проверками. Windows перебивает фокус не мгновенно, поэтому слишком короткая пауза может "
            L"не поймать перебивание; длинная — ловит надёжнее, но пока идёт пауза, программа не отвечает на нажатия "
            L"(в том числе на F12). Если фокус прыгает — попробуйте увеличить паузу. По умолчанию 25 мс.");
    PutItem(p, buf, LBL, 8, 264, 296, 33, IDC_KS_SUM, 0x0082, L"");
    PutItem(p, buf, BTN | WS_GROUP | (dk ? BS_OWNERDRAW : BS_DEFPUSHBUTTON), 196, 300, 54, 15, IDOK, 0x0080, L"Сохранить");
    PutItem(p, buf, BTN | (dk ? BS_OWNERDRAW : 0), 254, 300, 54, 15, IDCANCEL, 0x0080, L"Отмена");
    DialogBoxIndirectParamW(g_hInst, reinterpret_cast<LPCDLGTEMPLATEW>(buf), owner, KsProc, reinterpret_cast<LPARAM>(&c));
}

static const wchar_t* NameModeLabel(int k) {
    return k == 1 ? L"Подпись в трее: только логин"
         : k == 2 ? L"Подпись в трее: ник (логин)"
                  : L"Подпись в трее: ник, если нет — логин";
}

static const wchar_t* NameModeHint(int k) {
    return k == 1 ? L"Аккаунты подписаны логином из user: батника, как раньше."
         : k == 2 ? L"Ник и в скобках логин: «Вася (vasya)»; если ника нет — только логин. Ники читаются кнопкой «Найти батники»."
                  : L"Ник из role: батника; если ника нет — логин. Относится к пачкам и отдельным аккаунтам. Ники читаются кнопкой «Найти батники».";
}

static void NmRefresh(HWND d, const DarkCtx* c) {
    SetDlgItemTextW(d, IDC_NMODE, NameModeLabel(c->nameMode));
    SetDlgItemTextW(d, IDC_NMHINT, NameModeHint(c->nameMode));
    InvalidateRect(GetDlgItem(d, IDC_NMODE), NULL, TRUE);
}

static const wchar_t* RequeueLabel(int front) {
    return front ? L"Вылеты и F10: в начало очереди" : L"Вылеты и F10: в конец очереди";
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
        { wchar_t rt[8]; FmtHM(rt, 8, g_resetMin); SetDlgItemTextW(d, IDC_RESET, rt); }
        SendDlgItemMessageW(d, IDC_RESET, EM_LIMITTEXT, 5, 0);
        NmRefresh(d, c);
        SetDlgItemTextW(d, IDC_REQ, RequeueLabel(c->requeue));
        if (c->dark) {
            DarkInit(d, c);
            SendMessageW(d, DM_SETDEFID, IDOK, 0);       // у самодельных кнопок Enter = «Сохранить»
        } else {
            CheckRadioButton(d, IDC_TH_SYS, IDC_TH_LIGHT, IDC_TH_SYS + c->sel);
            CheckDlgButton(d, IDC_MINGFX, c->mingfx ? BST_CHECKED : BST_UNCHECKED);
            CheckDlgButton(d, IDC_MARKS, c->marks ? BST_CHECKED : BST_UNCHECKED);
            CheckDlgButton(d, IDC_EXPAND, c->expand ? BST_CHECKED : BST_UNCHECKED);
            CheckDlgButton(d, IDC_NODUP, c->nodup ? BST_CHECKED : BST_UNCHECKED);
        }
        return TRUE;                              // фокус на поле ввода, текст выделен
    }
    if (m == WM_CTLCOLORSTATIC && c && (GetDlgCtrlID(reinterpret_cast<HWND>(l)) == IDC_EXHINT || GetDlgCtrlID(reinterpret_cast<HWND>(l)) == IDC_NMHINT || GetDlgCtrlID(reinterpret_cast<HWND>(l)) == IDC_AFFN || GetDlgCtrlID(reinterpret_cast<HWND>(l)) == IDC_NDHINT || GetDlgCtrlID(reinterpret_cast<HWND>(l)) == IDC_RQHINT)) {   // серое пояснение
        HDC dc = reinterpret_cast<HDC>(w);
        if (c->dark) {
            SetTextColor(dc, RGB(150, 150, 150));
            SetBkColor(dc, CL_BG);
            return (INT_PTR)c->bg;
        }
        SetTextColor(dc, GetSysColor(COLOR_GRAYTEXT));
        SetBkMode(dc, TRANSPARENT);
        return (INT_PTR)GetSysColorBrush(COLOR_BTNFACE);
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
        case IDC_SET_INFO: OpenInfo(d); return TRUE;
        case IDC_SET_HIST: OpenHistory(d); return TRUE;
        case IDC_MINGFX:                          // у самодельной кнопки быстрый второй щелчок приходит как BN_DOUBLECLICKED
            if (c && (HIWORD(w) == BN_CLICKED || HIWORD(w) == BN_DOUBLECLICKED)) {
                if (c->dark) {
                    c->mingfx = !c->mingfx;
                    InvalidateRect(GetDlgItem(d, IDC_MINGFX), NULL, TRUE);
                } else {
                    c->mingfx = IsDlgButtonChecked(d, IDC_MINGFX) == BST_CHECKED;
                }
            }
            return TRUE;
        case IDC_MARKS:
            if (c && (HIWORD(w) == BN_CLICKED || HIWORD(w) == BN_DOUBLECLICKED)) {
                if (c->dark) {
                    c->marks = !c->marks;
                    InvalidateRect(GetDlgItem(d, IDC_MARKS), NULL, TRUE);
                } else {
                    c->marks = IsDlgButtonChecked(d, IDC_MARKS) == BST_CHECKED;
                }
            }
            return TRUE;
        case IDC_EXPAND:
            if (c && (HIWORD(w) == BN_CLICKED || HIWORD(w) == BN_DOUBLECLICKED)) {
                if (c->dark) {
                    c->expand = !c->expand;
                    InvalidateRect(GetDlgItem(d, IDC_EXPAND), NULL, TRUE);
                } else {
                    c->expand = IsDlgButtonChecked(d, IDC_EXPAND) == BST_CHECKED;
                }
            }
            return TRUE;
        case IDC_NODUP:
            if (c && (HIWORD(w) == BN_CLICKED || HIWORD(w) == BN_DOUBLECLICKED)) {
                if (c->dark) {
                    c->nodup = !c->nodup;
                    InvalidateRect(GetDlgItem(d, IDC_NODUP), NULL, TRUE);
                } else {
                    c->nodup = IsDlgButtonChecked(d, IDC_NODUP) == BST_CHECKED;
                }
            }
            return TRUE;
        case IDC_KSET: OpenKillSwitch(d); return TRUE;
        case IDC_GFXT: {                          // папка берётся из поля: так видно, чьи шаблоны сбрасываются
            wchar_t gd[MAX_PATH], chk[MAX_PATH];
            GetDlgItemTextW(d, IDC_PATH, gd, MAX_PATH);
            CleanPath(gd);
            if (!MakePath(chk, gd, L"userdata") || !IsDir(chk))
                ShowMsg(d, L"В указанной папке нет подпапки userdata. Сначала укажите папку игры.", MB_ICONERROR);
            else
                OpenTemplates(d, gd);
            return TRUE;
        }
        case IDC_NMODE:
            if (c) { c->nameMode = (c->nameMode + 1) % 3; NmRefresh(d, c); }
            return TRUE;
        case IDC_REQ:
            if (c) {
                c->requeue = !c->requeue;
                SetDlgItemTextW(d, IDC_REQ, RequeueLabel(c->requeue));
                InvalidateRect(GetDlgItem(d, IDC_REQ), NULL, TRUE);
            }
            return TRUE;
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

static const wchar_t AFF_WARN[] =
    L"Не используйте «Раскидывание по ядрам» на слабом процессоре. Функция изолированно закрепляет каждый клиент "
    L"Perfect World за отдельным ядром. Эффективность не доказана, на слабом процессоре может замедлять Perfect World.";

static void OpenSettings(HWND owner) {
    if (g_dlgOpen) return;
    g_dlgOpen = true;
    DarkCtx ctx;
    ctx.dark = IsDarkNow();
    ctx.bg = NULL;
    ctx.edit = NULL;
    ctx.sel = g_theme;
    ctx.pos = g_toastPos;
    ctx.mingfx = g_minGfx ? 1 : 0;
    ctx.marks = g_marksOn ? 1 : 0;
    ctx.expand = g_expandTop ? 1 : 0;
    ctx.nodup = g_noDup ? 1 : 0;
    ctx.nameMode = g_nameMode;
    ctx.requeue = g_requeueFront ? 1 : 0;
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
    PutW(p, 31);                                  // число элементов
    PutW(p, 0); PutW(p, 0); PutW(p, 496); PutW(p, 292);   // две колонки; вёрстку проверяет bash run.sh layout
    PutW(p, 0); PutW(p, 0);                       // без меню, стандартный класс окна
    PutS(p, L"Настройки pw_tool");
    PutW(p, 8); PutS(p, L"MS Shell Dlg");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE, 8, 8, 480, 10, 0xFFFF, 0x0082,
            L"Папка с игрой (в ней должна быть папка userdata):");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL,
            8, 22, 424, 13, IDC_PATH, 0x0081, L"");
    PutItem(p, buf, BTN | (dk ? BS_OWNERDRAW : 0), 436, 21, 52, 15, IDC_BROWSE, 0x0080, L"Обзор...");
    // ----- левая колонка -----
    PutItem(p, buf, WS_CHILD | WS_VISIBLE, 8, 44, 98, 10, 0xFFFF, 0x0082, L"Тема оформления:");
    PutItem(p, buf, RAD | (dk ? 0 : (WS_GROUP | WS_TABSTOP)), 14, 56, 92, 11, IDC_TH_SYS,   0x0080, L"Как в системе");
    PutItem(p, buf, RAD,                                       14, 69, 92, 11, IDC_TH_DARK,  0x0080, L"Тёмная");
    PutItem(p, buf, RAD,                                       14, 82, 92, 11, IDC_TH_LIGHT, 0x0080, L"Светлая");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE, 110, 44, 118, 10, 0xFFFF, 0x0082, L"Расположение уведомлений:");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | SS_OWNERDRAW | SS_NOTIFY, 110, 56, 116, 60, IDC_POS, 0x0082, L"");
    PutItem(p, buf, BTN | (dk ? BS_OWNERDRAW : 0), 8, 122, 108, 15, IDC_AUTOSTART, 0x0080, L"Добавить в автозапуск");
    PutItem(p, buf, BTN | (dk ? BS_OWNERDRAW : 0), 120, 122, 108, 15, IDC_LAUNCH, 0x0080, L"Запуск аккаунтов...");
    PutItem(p, buf, BTN | (dk ? BS_OWNERDRAW : 0), 8, 140, 108, 15, IDC_SET_INFO, 0x0080, L"Экранный оверлей (OSD)...");
    PutItem(p, buf, BTN | (dk ? BS_OWNERDRAW : 0), 120, 140, 108, 15, IDC_SET_HIST, 0x0080, L"История запусков...");
    PutItem(p, buf, BTN | (dk ? BS_OWNERDRAW : 0), 8, 158, 108, 15, IDC_KSET, 0x0080, L"Переключение после F12...");
    PutItem(p, buf, BTN | (dk ? BS_OWNERDRAW : 0), 120, 158, 108, 15, IDC_GFXT, 0x0080, L"Шаблоны графики...");
    PutItem(p, buf, BTN | (dk ? BS_OWNERDRAW : BS_AUTOCHECKBOX), 8, 180, 220, 11, IDC_MINGFX, 0x0080,
            L"Минимум графики перед запуском");
    PutItem(p, buf, BTN | (dk ? BS_OWNERDRAW : BS_AUTOCHECKBOX), 8, 195, 220, 11, IDC_MARKS, 0x0080,
            L"Отмечать галочками запущенные и закрытые окна");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE, 8, 212, 82, 10, 0xFFFF, 0x0082, L"Сброс отметок в:");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL, 94, 209, 34, 13, IDC_RESET, 0x0081, L"");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE, 134, 212, 94, 10, 0xFFFF, 0x0082, L"(ЧЧ:ММ, раз в сутки)");
    PutItem(p, buf, BTN | (dk ? BS_OWNERDRAW : BS_AUTOCHECKBOX), 8, 229, 220, 11, IDC_NODUP, 0x0080,
            L"Не запускать уже запущенный аккаунт");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 8, 242, 220, 28, IDC_NDHINT, 0x0082,
            L"Перед каждым запуском проверяется логин (user:) открытых окон. Уже запущенный пропускается; "
            L"одинаковые ники не мешают.");
    // ----- правая колонка -----
    PutItem(p, buf, BTN | (dk ? BS_OWNERDRAW : BS_AUTOCHECKBOX), 236, 44, 252, 11, IDC_EXPAND, 0x0080,
            L"Раскрывать пачки в верхнем меню (выбор одного аккаунта)");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 236, 57, 252, 58, IDC_EXHINT, 0x0082,
            L"Выкл: пачка запускается одним щелчком. Рекомендуется, если вы чаще запускаете пачки целиком. "
            L"Вкл: пачка раскрывается списком («Запустить всю пачку» и аккаунты по одному). Рекомендуется, "
            L"если чаще запускаете отдельные аккаунты. «Начать умный запуск всех пачек» от настройки не зависит.");
    PutItem(p, buf, BTN | (dk ? BS_OWNERDRAW : 0), 236, 122, 252, 15, IDC_NMODE, 0x0080, L"");      // текст по режиму ставит NmRefresh
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 236, 140, 252, 34, IDC_NMHINT, 0x0082, L"");
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 236, 180, 252, 48, IDC_AFFN, 0x0082, AFF_WARN);
    PutItem(p, buf, BTN | (dk ? BS_OWNERDRAW : 0), 236, 232, 252, 15, IDC_REQ, 0x0080, L"");        // текст ставит RequeueLabel
    PutItem(p, buf, WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 236, 250, 252, 19, IDC_RQHINT, 0x0082,
            L"Умный запуск: всё, что закрыто не по F12 (F10, вылет, крестик), без отметки возвращается в очередь.");
    PutItem(p, buf, BTN | WS_GROUP | (dk ? BS_OWNERDRAW : BS_DEFPUSHBUTTON), 380, 272, 52, 15, IDOK, 0x0080, L"Сохранить");
    PutItem(p, buf, BTN | (dk ? BS_OWNERDRAW : 0), 436, 272, 52, 15, IDCANCEL, 0x0080, L"Отмена");
    SetForegroundWindow(owner);
    DialogBoxIndirectParamW(g_hInst, reinterpret_cast<LPCDLGTEMPLATEW>(buf), owner, DlgProc,
                            reinterpret_cast<LPARAM>(&ctx));
    g_dlgOpen = false;
}

// ---------- следующее окно ----------
// По клавише переключает окна игры по кругу в порядке запуска (по времени создания процесса, поэтому учитываются и окна,
// открытые вручную). Список строится только в момент нажатия: в простое нет ни таймеров, ни хранимого списка.
// Следующим считается процесс после активного; если активно не окно игры — возврат на последнее выбранное, иначе первое.

static bool BornBefore(ULONGLONG ta, DWORD pa, ULONGLONG tb, DWORD pb) { return ta < tb || (ta == tb && pa < pb); }

static int FirstIdx(const ULONGLONG* born, const DWORD* pid, int n) {
    int first = -1;
    for (int i = 0; i < n; ++i)
        if (first < 0 || BornBefore(born[i], pid[i], born[first], pid[first])) first = i;
    return first;
}

// Следующий по порядку запуска после (refBorn, refPid): самый ранний из более поздних, иначе первый; -1 — список пуст
static int NextAfter(const ULONGLONG* born, const DWORD* pid, int n, ULONGLONG refBorn, DWORD refPid) {
    int next = -1;
    for (int i = 0; i < n; ++i)
        if (BornBefore(refBorn, refPid, born[i], pid[i]) &&
            (next < 0 || BornBefore(born[i], pid[i], born[next], pid[next]))) next = i;
    return next >= 0 ? next : FirstIdx(born, pid, n);
}

// Индекс окна, на которое переключаться; -1 — окон нет
static int CycleNext(const ULONGLONG* born, const DWORD* pid, int n, DWORD cur, DWORD last) {
    int ci = -1, li = -1;
    for (int i = 0; i < n; ++i) {
        if (pid[i] == cur) ci = i;
        if (pid[i] == last) li = i;
    }
    if (ci < 0) return li >= 0 ? li : FirstIdx(born, pid, n);
    return NextAfter(born, pid, n, born[ci], pid[ci]);
}

struct GameWins { int n; DWORD pid[MAX_CLIENTS]; HWND wnd[MAX_CLIENTS]; };

// Для каждого процесса игры берётся первое (верхнее) видимое окно без владельца
static BOOL CALLBACK GameWinProc(HWND h, LPARAM lp) {
    GameWins* g = reinterpret_cast<GameWins*>(lp);
    if (!IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    for (int i = 0; i < g->n; ++i)
        if (g->pid[i] == pid) { if (!g->wnd[i]) g->wnd[i] = h; break; }
    return TRUE;
}

// Собирает окна игры (без процесса skipPid и без процессов без окна) в g и их время создания в born; возвращает число
static int CollectGames(GameWins& g, ULONGLONG* born, DWORD skipPid) {
    g.n = FindTargets(g.pid);
    for (int i = 0; i < g.n; ++i) g.wnd[i] = NULL;
    if (g.n > 0) EnumWindows(GameWinProc, reinterpret_cast<LPARAM>(&g));
    int m = 0;
    for (int i = 0; i < g.n; ++i) {
        if (!g.wnd[i] || g.pid[i] == skipPid) continue;
        g.pid[m] = g.pid[i];
        g.wnd[m] = g.wnd[i];
        born[m] = 0;                                      // время недоступно: такие окна идут первыми, по PID
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, g.pid[m]);
        if (h) {
            FILETIME cr, ex, kr, us;
            if (GetProcessTimes(h, &cr, &ex, &kr, &us)) born[m] = FtU(cr);
            CloseHandle(h);
        }
        ++m;
    }
    return m;
}

// Вывод окна вперёд. Если Windows отказала (после хука F12 у программы может не быть права), присоединяемся
// к потоку активного окна на время вызова — обычный приём, клавиш в игру не отправляется.
static bool FocusWin(HWND h) {
    if (SetForegroundWindow(h)) return true;
    HWND fg = GetForegroundWindow();
    DWORD ft = fg ? GetWindowThreadProcessId(fg, NULL) : 0, me = GetCurrentThreadId();
    bool at = ft && ft != me && AttachThreadInput(me, ft, TRUE);
    BringWindowToTop(h);
    bool ok = SetForegroundWindow(h) != 0;
    if (at) AttachThreadInput(me, ft, FALSE);
    return ok;
}

static void ActivateGame(HWND h, DWORD pid) {
    g_nextPid = pid;
    if (IsIconic(h)) ShowWindowAsync(h, SW_RESTORE);      // Async: зависшее (грузящееся) окно не блокирует программу
    if (!FocusWin(h)) LogMsg("next window: SetForegroundWindow refused");
}

static void SwitchNextWindow() {
    GameWins g;
    ULONGLONG born[MAX_CLIENTS];
    int m = CollectGames(g, born, 0);
    int k = CycleNext(born, g.pid, m, TargetPid(GetForegroundWindow()), g_nextPid);
    if (k < 0) { ShowToast(L"Окна игры не найдены"); return; }
    ActivateGame(g.wnd[k], g.pid[k]);
}

// Цель переключения после F12 по режиму: 0 — следующее после убитого (refBorn, refPid), 1 — первое по порядку запуска,
// 2 — последнее. Убитый процесс в списке уже исключён. -1 — других окон нет.
static int KillPick(const ULONGLONG* born, const DWORD* pid, int n, ULONGLONG refBorn, DWORD refPid, int mode) {
    if (n <= 0) return -1;
    if (mode == 1) return FirstIdx(born, pid, n);
    if (mode == 2) {
        int last = 0;
        for (int i = 1; i < n; ++i) if (BornBefore(born[last], pid[last], born[i], pid[i])) last = i;
        return last;
    }
    return NextAfter(born, pid, n, refBorn, refPid);
}

// Выбирает окно для переключения ДО убийства (g_kt = false — переключать не нужно: настройка выключена или других окон нет)
static void KillTargetPrepare(DWORD killPid, ULONGLONG killBorn) {
    g_kt = false;
    g_ktWnd = NULL;
    g_ktPid = 0;
    if (!g_killSw) return;
    GameWins g;
    ULONGLONG born[MAX_CLIENTS];
    int m = CollectGames(g, born, killPid);
    int k = KillPick(born, g.pid, m, killBorn, killPid, g_killMode);
    if (k < 0) return;
    g_kt = true;
    g_ktWnd = g.wnd[k];
    g_ktPid = g.pid[k];
}

static void KillTargetFocus() { ActivateGame(g_ktWnd, g_ktPid); }

// После смерти окна Windows сама активирует «следующее» и может перебить наш выбор: проверяем, пока фокус не окажется на цели
// два раза подряд. Число проверок (g_killChecks) и пауза между ними (g_killPauseMs) — настройки; при исправном переключении
// хватает одной паузы, при перебивании фокус ставится заново. После последней проверки пауза не делается.
static void KillTargetVerify() {
    int n = g_killChecks < 1 ? 1 : (g_killChecks > KS_CHECKS_MAX ? KS_CHECKS_MAX : g_killChecks);
    int p = g_killPauseMs < KS_PAUSE_MIN ? KS_PAUSE_MIN : (g_killPauseMs > KS_PAUSE_MAX ? KS_PAUSE_MAX : g_killPauseMs);
    int good = 0;
    for (int i = 0; i < n && good < 2; ++i) {
        if (TargetPid(GetForegroundWindow()) == g_ktPid) ++good;
        else { good = 0; FocusWin(g_ktWnd); }
        if (good < 2 && i + 1 < n) Sleep((DWORD)p);
    }
    g_kt = false;
}

// ---------- «Убить все процессы игры» ----------
// Завершает ВСЕ процессы elementclient.exe из списка процессов, в любом состоянии (зависшие, загружающиеся, без окна, «призраки»):
// окна не нужны. Отказ в доступе -> SeDebugPrivilege (один раз) и повтор. Процессов может быть больше MAX_CLIENTS или появиться
// новые, пока убиваем: список перечитывается, до 3 проходов. Смерть подтверждается одним ожиданием на все процессы (до 1 с).
// Возвращает число убитых; *failed — сколько не удалось (не открылись, TerminateProcess отказал или процесс не умер за 1 с).
static bool PidIn(const DWORD* a, int n, DWORD p) {
    for (int i = 0; i < n; ++i) if (a[i] == p) return true;
    return false;
}

static int KillAllGamePids(int* failed) {
    DWORD dead[3 * MAX_CLIENTS], bad[3 * MAX_CLIENTS];
    int dn = 0, bn = 0;
    const DWORD acc = PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE;
    for (int pass = 0; pass < 3; ++pass) {
        DWORD pid[MAX_CLIENTS];
        int n = FindTargets(pid);
        if (n <= 0) break;
        HANDLE hs[MAX_CLIENTS];
        DWORD hp[MAX_CLIENTS];
        int hn = 0;
        bool fresh = false;
        for (int i = 0; i < n; ++i) {
            if (PidIn(dead, dn, pid[i]) || PidIn(bad, bn, pid[i])) continue;   // уже обработан (мёртвый «зомби» в списке или не поддался)
            fresh = true;
            HANDLE h = OpenProcess(acc, FALSE, pid[i]);
            if (!h && GetLastError() == ERROR_ACCESS_DENIED && !g_dbgTried) { EnableDebugPriv(); h = OpenProcess(acc, FALSE, pid[i]); }
            if (h && !TerminateProcess(h, 1)) { CloseHandle(h); h = NULL; }
            if (!h) { if (bn < 3 * MAX_CLIENTS) bad[bn++] = pid[i]; continue; }
            hs[hn] = h;
            hp[hn] = pid[i];
            ++hn;
        }
        if (!fresh) break;
        if (hn > 0) WaitForMultipleObjects((DWORD)hn, hs, TRUE, 1000);
        for (int j = 0; j < hn; ++j) {
            if (WaitForSingleObject(hs[j], 0) == WAIT_OBJECT_0) { if (dn < 3 * MAX_CLIENTS) dead[dn++] = hp[j]; }
            else if (bn < 3 * MAX_CLIENTS) bad[bn++] = hp[j];
            CloseHandle(hs[j]);
        }
    }
    *failed = bn;
    return dn;
}

static const wchar_t* NextKeyName(int k) {
    return k == 1 ? L"Alt + Ё" : k == 2 ? L"Ctrl + Ё" : k == 3 ? L"Pause" : L"выключено";
}

// Регистрирует вариант k (0 — снять). false — клавиша занята другой программой.
static bool SetNextKey(int k) {
    if (g_nextOn) { UnregisterHotKey(g_hwnd, HK_NEXT); g_nextOn = false; }
    if (k <= 0 || k >= NEXT_KEYS) return true;
    UINT mod = (k == 1) ? MOD_ALT : (k == 2) ? MOD_CONTROL : 0;
    UINT vk = (k == 3) ? VK_PAUSE : VK_OEM_3;              // VK_OEM_3 — клавиша «Ё / ~» под Esc
    g_nextOn = RegisterHotKey(g_hwnd, HK_NEXT, mod | MOD_NOREPEAT, vk) != 0;
    return g_nextOn;
}

static void AddNextMenu(HMENU m) {
    HMENU sub = CreatePopupMenu();
    if (!sub) return;
    const int active = g_nextOn ? g_nextKey : 0;
    for (int k = 0; k < NEXT_KEYS; ++k)
        AppendMenuW(sub, MF_STRING | (k == active ? MF_CHECKED : 0), ID_NEXT + k, k ? NextKeyName(k) : L"Выключено");
    wchar_t t[64];
    t[0] = 0;
    Cat(t, 64, L"Следующее окно: ");
    Cat(t, 64, NextKeyName(active));
    if (!AppendMenuW(m, MF_POPUP | MF_STRING, (UINT_PTR)sub, t)) DestroyMenu(sub);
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

static void AddSingleItem(HMENU m, int i);

// expand = true (подменю «Все пачки и аккаунты»): пачка из нескольких аккаунтов раскрывается — «Запустить всю пачку» и
// каждый её аккаунт отдельным пунктом (с галочкой, если окно уже закрыто). Пачка из одного аккаунта остаётся обычным пунктом.
static void AddBatchItem(HMENU m, int k, int maxW, bool expand = false) {
    int idx[MAX_ACC];
    int n = BatchMembers(k, idx);
    if (n == 0) return;
    wchar_t lab[LA_LBL], pre[64];
    BatchPrefix(k, pre, 64);                        // «Название: » или «Пачка k: », дальше логины, сколько влезет
    FitLogins(lab, LA_LBL, pre, idx, n, maxW, MenuMeasure);
    const UINT chk = (g_marksOn && BatchDone(k)) ? MF_CHECKED : 0;
    HMENU pop = (expand && n > 1) ? CreatePopupMenu() : NULL;
    if (pop) {
        AppendMenuW(pop, MF_STRING | chk, ID_BATCH + k, L"Запустить всю пачку");
        AppendMenuW(pop, MF_SEPARATOR, 0, NULL);
        for (int j = 0; j < n; ++j) AddSingleItem(pop, idx[j]);
        if (AppendMenuW(m, MF_POPUP | MF_STRING | chk, (UINT_PTR)pop, lab)) return;
        DestroyMenu(pop);                           // не вышло: обычный пункт ниже
    }
    AppendMenuW(m, MF_STRING | chk, ID_BATCH + k, lab);
}

static void AddSingleItem(HMENU m, int i) {
    wchar_t lab[LA_LBL];
    lab[0] = 0;
    Cat(lab, LA_LBL, L"Запуск: ");
    EscAcc(lab, LA_LBL, g_acc[i]);
    if (g_inGame[i]) Cat(lab, LA_LBL, L"\tв игре");
    AppendMenuW(m, MF_STRING | ((g_marksOn && AccDone(i)) ? MF_CHECKED : 0), ID_ONE + i, lab);
}

// Кто сейчас «в игре»: логины из командных строк открытых клиентов; читаются только при открытии меню
static void GameScan() {
    for (int i = 0; i < MAX_ACC; ++i) g_inGame[i] = false;
    DWORD pid[MAX_CLIENTS];
    const int n = FindTargets(pid);
    for (int j = 0; j < n; ++j) {
        wchar_t lg[LA_LOGIN_LEN];
        TrkLogin(pid[j], lg);
        MarkInGame(lg);
    }
}

// Верхний уровень: нескрытые пачки, отдельные батники, «Запустить все пачки»; подменю «Все пачки и аккаунты» — всё
static void AddLaunchMenu(HMENU m) {
    if (g_accN <= 0) return;
    GameScan();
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
    if (g_sess == 2 && g_rsN == 0) { g_sess = 0; SessSave(); }   // остаток заменил другой запуск: пауза уже не нужна
    if (g_sess) {
        SessMenu(m);
    } else if (g_lqOn) {
        wchar_t t[96];
        t[0] = 0;
        Cat(t, 96, L"Остановить запуск (осталось ");
        AddNum(t, 96, (unsigned)(g_lqN - g_lqPos));
        if (g_lqHold) Cat(t, 96, L"; пауза");
        else if (g_lqBlocked) Cat(t, 96, L"; ждёт: закройте готовые окна или освободите ОЗУ");
        Cat(t, 96, L")");
        AppendMenuW(m, MF_STRING, ID_STOP, t);
        if (g_launchMode == 1 || g_lqHold) AppendMenuW(m, MF_STRING, ID_QHOLD, g_lqHold ? L"Продолжить очередь" : L"Пауза очереди");
    } else if (g_rsN > 0 && g_rs[0] >= 0 && g_rs[0] < g_accN) {
        wchar_t t[LA_LBL];
        t[0] = 0;
        Cat(t, LA_LBL, L"Продолжить запуск (осталось ");
        AddNum(t, LA_LBL, (unsigned)g_rsN);
        Cat(t, LA_LBL, L", дальше ");
        EscAcc(t, LA_LBL, g_acc[g_rs[0]]);
        Cat(t, LA_LBL, L")");
        AppendMenuW(m, MF_STRING, ID_RESUME, t);
    }
    for (int k = 0; k < bt; ++k) if (!g_bhide[k]) AddBatchItem(m, k, maxW, g_expandTop);
    for (int i = 0; i < g_accN; ++i) if (g_acc[i].single) AddSingleItem(m, i);
    if (bt > 0 && !g_sess) AppendMenuW(m, MF_STRING, ID_ALLB, L"Начать умный запуск всех пачек");
    int allIdx[MAX_ACC];
    int allN = (g_lqOn || g_sess) ? 0 : AllBatchIdx(allIdx);
    if (allN > 1) {                                                // с какого аккаунта начать: дальше «все пачки» до конца списка
        HMENU fs = CreatePopupMenu();
        if (fs) {
            for (int k = 0; k < allN; ++k) {
                wchar_t lab[LA_LBL];
                lab[0] = 0;
                AddNum(lab, LA_LBL, (unsigned)(k + 1));
                Cat(lab, LA_LBL, L". ");
                EscAcc(lab, LA_LBL, g_acc[allIdx[k]]);
                if (g_inGame[allIdx[k]]) Cat(lab, LA_LBL, L"\tв игре");
                AppendMenuW(fs, MF_STRING, ID_FROM + k, lab);
            }
            if (!AppendMenuW(m, MF_POPUP | MF_STRING, (UINT_PTR)fs, L"Запустить начиная с...")) DestroyMenu(fs);
        }
    }
    HMENU sub = CreatePopupMenu();
    if (sub) {
        for (int k = 0; k < bt; ++k) AddBatchItem(sub, k, maxW, true);
        for (int i = 0; i < g_accN; ++i) if (g_acc[i].single) AddSingleItem(sub, i);
        AppendMenuW(m, MF_POPUP | MF_STRING, (UINT_PTR)sub, L"Все пачки и аккаунты");   // подменю уничтожается вместе с меню
    }
    if (g_launchMode == 1) {                                       // режим «очередь»: окно очереди (с числом окон впереди)
        wchar_t t[64];
        t[0] = 0;
        Cat(t, 64, L"Очередь запуска...");
        if (g_lqOn && g_lqN > g_lqPos) { Cat(t, 64, L" (окон: "); AddNum(t, 64, (unsigned)(g_lqN - g_lqPos)); Cat(t, 64, L")"); }
        AppendMenuW(m, MF_STRING, ID_QUEUE, t);
    }
    AppendMenuW(m, MF_STRING, ID_LMODE, g_launchMode == 1 ? L"Режим запуска: очередь (щёлкните — ручной)"
                                                          : L"Режим запуска: ручной (щёлкните — очередь)");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    if (of) SelectObject(g_mdc, of);
    if (mf) DeleteObject(mf);
    if (g_mdc) DeleteDC(g_mdc);
    g_mdc = NULL;
}

// Переключает режим запуска (меню трея); пишется в ini сразу. Идущая очередь продолжается как была.
static void SetLaunchMode(int mode) {
    g_launchMode = mode == 1 ? 1 : 0;
    if (g_ini[0]) WritePrivateProfileStringW(L"launch", L"mode", g_launchMode == 1 ? L"1" : L"0", g_ini);
    ShowToast(g_launchMode == 1
        ? L"Режим запуска: очередь\nВсё, что запускаете, встаёт в конец очереди; смотреть и править её — в меню трея"
        : L"Режим запуска: ручной\nОкна и пачки стартуют сразу по вашей команде", 4000);
}

// «Убить все процессы игры» (пункт трея, без подтверждения). Сначала останавливается очередь запуска (иначе она тут же откроет
// новые окна; остаток запоминается, умный запуск встаёт на паузу), затем убиваются все elementclient.exe в любом состоянии.
// Галочки «проработано» не ставятся (они только за F12); слежение за окнами сбрасывается, чтобы убитые не попали в историю
// как «Пропало само»: пишется одно событие «Убиты все окна игры».
static void KillAllGamesCmd() {
    if (g_sess == 1 && g_lqOn) SessPause();
    else if (g_lqOn) LaunchStop(true);
    int failed = 0;
    const int n = KillAllGamePids(&failed);
    g_trkN = 0;
    g_rcN = 0;
    PendClear();
    if (g_sess != 1) KillTimer(g_hwnd, TIMER_TRK);
    InfoHide();                                       // оверлей держит дескриптор убитого процесса
    InfoRefresh(GetForegroundWindow(), true);         // режимы «всегда» показывают его снова
    LogBuf l;
    l.n = 0;
    LbAdd(l, "kill all: killed=");
    LbAddNum(l, (ULONG_PTR)n, false);
    LbAdd(l, " failed=");
    LbAddNum(l, (ULONG_PTR)failed, false);
    LogOut(l);
    if (n > 0) HistLog(HE_KILL, 2, 0, n, NULL, NULL);
    wchar_t t[96];
    t[0] = 0;
    if (n == 0 && failed == 0) {
        Cat(t, 96, L"Процессов игры не найдено");
    } else {
        Cat(t, 96, L"Убито процессов игры: ");
        AddNum(t, 96, (unsigned)n);
        if (failed) {
            Cat(t, 96, L", не удалось: ");
            AddNum(t, 96, (unsigned)failed);
            Cat(t, 96, L" (см. pw_tool.log)");
        }
    }
    ShowToast(t);
    RearmHook();                                      // ожидание смерти могло задержать ответ хуку
}

static void ShowMenu(HWND h) {
    POINT pt;
    GetCursorPos(&pt);
    ResetCheck();                                 // сброс отметок мог наступить, пока программа спала
    HMENU m = CreatePopupMenu();
    if (!m) return;
    SyncTip();                                    // файл читается заново при каждом открытии меню
    const int gs = g_gfxShown;                    // текущая графика: просто информация, пункт не нажимается
    AppendMenuW(m, MF_STRING | MF_DISABLED | MF_GRAYED, ID_INFO,
                gs == 1 ? L"Графика Perfect World: Минимальная"
              : gs == 2 ? L"Графика Perfect World: Обычная"
              : gs == 3 ? L"Графика Perfect World: Пользовательская"
                        : L"Графика Perfect World: файл настроек не читается");
    SetMenuDefaultItem(m, ID_INFO, FALSE);        // жирным шрифтом, как заголовок
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AddLaunchMenu(m);
    AppendMenuW(m, MF_STRING | (g_affOn  ? MF_CHECKED : 0), ID_AFFINITY, L"Раскидывание по ядрам");
    AppendMenuW(m, MF_STRING | (g_killOn ? MF_CHECKED : 0), ID_KILL,     L"Убийство по F12 и F10");
    AppendMenuW(m, MF_STRING | (g_gfxOn  ? MF_CHECKED : 0), ID_GFX,      L"Переключение графики по F11");
    AddNextMenu(m);
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, ID_HIST,     L"История запусков...");
    AppendMenuW(m, MF_STRING, ID_SETTINGS, L"Настройки...");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, ID_KILLALL,  L"Убить все процессы игры");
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
        bool go = true;
        if (!g_affOn) {                               // включение: сначала предупреждение (выключать можно без вопросов)
            wchar_t q[420];
            CopyStr(q, AFF_WARN, 420);
            Cat(q, 420, L"\n\nВключить всё равно?");
            go = ShowMsgEx(NULL, q, MB_ICONQUESTION, true);
        }
        if (go) { SetAffinityOn(!g_affOn); SaveIni(); }
    } else if (cmd == ID_KILL) {
        SetKillOn(!g_killOn);
        SaveIni();
    } else if (cmd == ID_GFX) {
        SetGfxOn(!g_gfxOn);
        SaveIni();
    } else if (cmd >= ID_NEXT && cmd < ID_NEXT + NEXT_KEYS) {
        g_nextKey = cmd - ID_NEXT;
        if (!SetNextKey(g_nextKey))
            ShowMsg(NULL, L"Эту клавишу уже занимает другая программа. Выберите другую.", MB_ICONERROR);
        SaveIni();
    } else if (cmd == ID_STOP) {
        LaunchStop(true);
    } else if (cmd == ID_SPAUSE) {
        SessPause();
    } else if (cmd == ID_SCANCEL) {
        SessCancel(true);
    } else if (cmd == ID_RESUME) {
        if (g_sess == 2) SessResume(); else LaunchResume();
    } else if (cmd >= ID_FROM && cmd < ID_FROM + MAX_ACC) {
        LaunchFrom(cmd - ID_FROM);
    } else if (cmd == ID_ALLB) {
        SessStart();
    } else if (cmd >= ID_BATCH && cmd < ID_BATCH + MAX_ACC) {
        LaunchBatch(cmd - ID_BATCH);
    } else if (cmd >= ID_ONE && cmd < ID_ONE + MAX_ACC) {
        LaunchOne(cmd - ID_ONE);
    } else if (cmd == ID_LMODE) {
        SetLaunchMode(g_launchMode == 1 ? 0 : 1);
    } else if (cmd == ID_QUEUE) {
        OpenQueue(h);
    } else if (cmd == ID_QHOLD) {
        LaunchHold(!g_lqHold);
    } else if (cmd == ID_KILLALL) {
        KillAllGamesCmd();
    } else if (cmd == ID_HIST) {
        OpenHistory(h);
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
        else if (l == WM_MOUSEMOVE) {                   // наведение на значок: свежая подсказка, не чаще раза в секунду
            static DWORD last;
            const DWORD now = GetTickCount();
            if ((DWORD)(now - last) >= 1000) { last = now; SyncTip(); }
        }
        return 0;
    case WM_KILL:
        if (g_killOn) KillWindow((HWND)w, l == 1);
        Trim();
        return 0;
    case WM_HOTKEY:
        if (w == HK_GFX && g_gfxOn) ToggleGraphics();
        else if (w == HK_NEXT && g_nextOn) SwitchNextWindow();
        else if (w == HK_KILL && g_killOn) { LogMsg("F12 via hotkey fallback (hook was inactive)"); KillWindow(GetForegroundWindow()); }
        Trim();
        return 0;
    case WM_TIMER:
        if (w == TIMER_AFF) {
            if (g_affOn) UpdateAffinity();
        } else if (w == TIMER_LAUNCH) {
            LaunchStep();
        } else if (w == TIMER_OSDCHK) {
            InfoCheckTimer();
            return 0;                                   // без обрезки памяти: частые таймеры
        } else if (w == TIMER_OSDGAME) {
            InfoGameTimer();
            return 0;
        } else if (w == TIMER_TRK) {
            TrkTick();
        } else if (w == TIMER_SND) {
            if (g_sndState == 1) SndFinish();           // «закончил» не пришло — закрываем сами
            else SndUnload();                           // через 3 с после звука выгружаем winmm
        } else if (w == TIMER_TRIM) {
            if (!g_trimLong) {
                g_trimLong = true;                      // после первой обрезки переходим на редкий интервал
                SetTimer(h, TIMER_TRIM, TRIM_EVERY_MS, NULL);
            }
            RearmHook();
            ResetCheck();
            SyncTip();                                  // графика могла измениться без нас (3 маленьких файла раз в 30 с)
            HistTick();                                 // очистка истории по размеру/сроку: только если пора (иначе ничего не читает)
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
    if (g_accN > 0 && g_ini[0] && IsDir(g_dir) && GetPrivateProfileIntW(L"launch", L"nickscan", 0, g_ini) == 0) {
        RefreshNicks();                                 // один раз после обновления: ники подтягиваются из батников сами
        SaveLaunch();
        WritePrivateProfileStringW(L"launch", L"nickscan", L"1", g_ini);
    }
    LoadInfoIni();
    LoadMarksIni();
    LoadHistIni();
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
    if (!SetNextKey(g_nextKey))                         // занята: выбор в ini не меняем, сообщаем без блокирующего окна
        ShowToast(L"Клавиша «Следующее окно» занята: выберите другую в трее");
    InfoApply();                                        // плашка окна (если включена в настройках)
    SessLoad();                                         // пауза умного запуска, оставшаяся с прошлого раза
    ResetCheck();                                       // сброс отметок, пропущенный, пока программа не работала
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
    SetNextKey(0);
    InfoShutdown();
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
