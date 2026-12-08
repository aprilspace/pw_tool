#!/bin/bash
# Единый запуск тестов PW Tool. Все файлы проекта лежат в одной папке (без подпапок): main.cpp, test_*.cpp, run.sh, mutate.py.
# Запуск: bash run.sh <набор> [main.cpp]       наборы: launch info hist queue next settings | all
# launch — логика запуска и отметки (самый долгий, ~19 млн проверок); info — плашка окна; hist — история; queue — очередь запуска;
# next — «следующее окно»; settings — окно настроек (нужен test_settings.cpp). Нужны g++ и python3. Служебные *.inc и бинарники — временные.
SUITE=${1:-all}; SRC=${2:-main.cpp}
if [ "$SUITE" = all ]; then
  for s in launch info hist queue next settings; do echo "== $s"; bash "$0" $s "$SRC" || exit 1; done; exit 0
fi
FL="-std=c++17 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined"
case $SUITE in
launch|info|hist|queue|next|settings) ;;
*) echo "набор: launch info hist queue next settings all"; exit 2;;
esac
if [ ! -f "test_$SUITE.cpp" ]; then echo "нет файла test_$SUITE.cpp"; exit 2; fi
python3 - "$SRC" "$SUITE" <<'PY'
import sys, re
s = open(sys.argv[1], encoding='utf-8').read(); k = sys.argv[2]
def w(n, t): open(n, "w", encoding="utf-8").write(t)
def cut(a, b):
    i = s.index(a); return s[i:s.index(b, i)]
if k in ("launch", "info", "hist", "queue"):
    w("logic_extract.inc", cut("// >>> LOGIC", "// <<< LOGIC"))
if k == "queue":
    w("gfx_extract.inc", cut("// 1 — файлы совпадают, 0 — различаются", "// ---------- звук ----------"))
    w("queue_extract.inc", cut("static DWORD g_lqNextAt, g_lqLast;", "// ---------- подбор числа окон и задержки ----------"))
if k == "next":
    w("next_extract.inc", cut("// ---------- следующее окно ----------", "// ---------- меню в трее ----------"))
if k == "settings":
    w("set_draw.inc", cut("// Рисование кнопок и переключателей", "// Схема экрана 16:9"))
    w("set_tpl.inc", cut("static void PutW(WORD*& p", "// Подгоняет высоту окна"))
    w("set_dlg.inc", cut("// ---------- окно настроек ----------", "// ---------- следующее окно ----------"))
    w("set_def.inc", "\n".join(l for l in s.splitlines() if re.match(r'#define (IDC_(PATH|BROWSE|TH_\w+|AUTOSTART|POS|LAUNCH|MINGFX)|TPL_WORDS)\s', l)) + "\n")
PY
case $SUITE in
launch) W="-Wall -Wextra -Wno-unused-function";;
info|hist|queue) W="-Wall -Wextra -Wno-unused-function -Wno-unused-variable";;
next) W="-Wall -Wextra -Wno-unused-parameter";;
settings) W="-w";;
esac
g++ $FL $W -o "t_$SUITE" "test_$SUITE.cpp" && "./t_$SUITE"
