#!/bin/bash
# Единый запуск тестов PW Tool. Все файлы проекта лежат в одной папке (без подпапок): main.cpp, test_*.cpp, run.sh, mutate.py.
# Запуск: bash run.sh <набор> [main.cpp]       наборы: layout launch info hist queue next settings | all
# layout — вёрстка всех окон (наложения, обрезка); обязателен при любой правке окон
# launch — логика запуска и отметки (самый долгий, ~19 млн проверок); info — плашка окна; hist — история; queue — очередь запуска;
# next — «следующее окно»; settings — окно настроек (нужен test_settings.cpp). Нужны g++ и python3. Служебные *.inc и бинарники — временные.
SUITE=${1:-all}; SRC=${2:-main.cpp}
if [ "$SUITE" = all ]; then
  for s in layout launch info hist queue next; do echo "== $s"; bash "$0" $s "$SRC" || exit 1; done; exit 0
fi
if [ "$SUITE" = layout ]; then
# Вёрстка всех окон из main.cpp: элементы не наезжают друг на друга, не выходят за окно, счётчик элементов верен,
# постоянные надписи помещаются (оценка по DejaVu Sans, он шире Tahoma; без PIL/шрифта тексты не меряются).
python3 - "$SRC" <<'PY'
import sys, re
s = open(sys.argv[1], encoding='utf-8').read()
try:
    from PIL import ImageFont
    FONT = ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf', 11)
except Exception:
    FONT = None
def split(a):
    out, cur, d, q, i = [], '', 0, False, 0
    while i < len(a):
        c = a[i]
        if q:
            cur += c
            if c == '\\': cur += a[i + 1]; i += 1
            elif c == '"': q = False
        elif c == '"': q = True; cur += c
        elif c in '([{': d += 1; cur += c
        elif c in ')]}': d -= 1; cur += c
        elif c == ',' and d == 0: out.append(cur.strip()); cur = ""
        else: cur += c
        i += 1
    out.append(cur.strip())
    return out
def ev(e, v):
    m = re.match(r'^(.*?)\?(.*):(.*)$', e)
    if m: return ev(m.group(2).strip(), v) if ev(m.group(1).strip(), v) else ev(m.group(3).strip(), v)
    return eval(e.strip().replace('/', '//'), {}, v)
def arr(body, name):
    m = re.search(r'\b%s\[[^\]]*\]\s*=\s*\{([^}]*)\}' % name, body, re.S)
    return [int(x) for x in m.group(1).split(',')]
def lit(t):
    parts = re.findall(r'L"((?:[^"\\]|\\.)*)"', t)
    return "".join(parts).replace('\\"', '"').replace('\\n', '\n') if parts else None
def lines(text, w):
    n = 0
    for par in text.split('\n'):
        cur = ""; n += 1
        for word in par.split(' '):
            t = (cur + ' ' + word).strip()
            if FONT.getlength(t) > w and cur: n += 1; cur = word
            else: cur = t
    return n
bad = 0; wins = 0
for body in re.split(r'(?m)^(?=static [^\n(]*\()', s):
    if 'PutItem(' not in body or 'DS_MODALFRAME' not in body: continue
    name = re.match(r'static [^\n(]*?(\w+)\(', body).group(1)
    size = re.search(r'PutW\((\w), 0\); PutW\(\1, 0\); PutW\(\1, (\d+)\); PutW\(\1, (\d+)\);', body)
    W, H = int(size.group(2)), int(size.group(3))
    title = lit(re.search(r'PutS\(\w, (L"[^\n]*?")\);', body).group(1))
    items = []
    for m in re.finditer(r'PutItem\(', body):
        j, d, q = m.end(), 1, False                      # до парной скобки (строки пропускаются)
        while d:
            c = body[j]
            if q:
                if c == '\\': j += 1
                elif c == '"': q = False
            elif c == '"': q = True
            elif c == '(': d += 1
            elif c == ')': d -= 1
            j += 1
        a = split(body[m.end():j - 1])[2:]
        head = body[:m.start()].rstrip().split('\n')[-1]
        lm = re.search(r'for \(int i = 0; i < (\w+); \+\+i\)', head)
        loop = 0
        if lm: loop = int(lm.group(1)) if lm.group(1).isdigit() else int(re.search(r'#define %s\s+(\d+)' % lm.group(1), s).group(1))
        for i in range(loop or 1):
            v = {'i': i}
            if loop and 'COL[' in a[1]: v.update(COL=arr(body, 'COL'), ROW=arr(body, 'ROW'))
            x, y, cx, cy = (ev(e, v) for e in a[1:5])
            items.append((x, y, cx, cy, a[5], a[0], a[7] if len(a) > 7 else "", a[6]))
    variants = [items]
    if name == 'ShowMsgEx':
        variants = [[t for t in items if t[4] != 'IDOK'], [t for t in items if t[4] not in ('IDYES', 'IDNO')]]
    else:
        cm = re.search(r'PutD\(\w, [^\n]*\);\n\s*PutW\(\w, (\d+)\);', body)
        if cm and int(cm.group(1)) != len(items): print('%s: в шаблоне %s элементов, а описано %d' % (name, cm.group(1), len(items))); bad += 1
    wins += 1
    for items in variants:
        for n, (x, y, cx, cy, idn, st, text, atom) in enumerate(items):
            if x < 0 or y < 0 or x + cx > W or y + cy > H: print('%s «%s»: %s выходит за окно' % (name, title, idn)); bad += 1
            for x2, y2, cx2, cy2, id2, *_ in items[n + 1:]:
                if x < x2 + cx2 and x2 < x + cx and y < y2 + cy2 and y2 < y + cy:
                    print('%s «%s»: НАЛОЖЕНИЕ %s (%d,%d %dx%d) и %s (%d,%d %dx%d)' % (name, title, idn, x, y, cx, cy, id2, x2, y2, cx2, cy2)); bad += 1
            t = lit(text)
            if FONT and t:
                w = cx * 1.5
                if atom == '0x0080':
                    w -= 22 if ('CHK' in st or 'CHECKBOX' in st or 'RAD' in st) else 4
                    if FONT.getlength(t) > w: print('%s «%s»: не помещается %s: «%s» (%d px из %d)' % (name, title, idn, t, FONT.getlength(t), w)); bad += 1
                elif atom == '0x0082':
                    need = lines(t, w) * 13
                    if need > cy * 1.625 + 1: print('%s «%s»: не помещается %s: «%s…» (%d px из %d)' % (name, title, idn, t[:40], need, cy * 1.625)); bad += 1
# описания параметров редактора графики: не длиннее двух строк в списке (ширина списка ~588 px)
if FONT and 'GPARAMS[] = {' in s:
    tab = s[s.index('GPARAMS[] = {'):s.index('#define GP_COUNT')]
    for d in re.findall(r'L"((?:[^"\\]|\\.)*)"\s*\)?\s*[}),]\s*,?\s*$', tab, re.M):
        if d and lines(d, 576) > 2: print('редактор графики: описание не помещается в 2 строки: %s…' % d[:50]); bad += 1
print('layout: windows=%d problems=%d%s' % (wins, bad, "" if FONT else ' (тексты не измерялись: нет PIL/DejaVu)'))
sys.exit(1 if bad else 0)
PY
exit $?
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
    w("gfx_extract.inc", cut("// >>> GFX", "// <<< GFX"))
    w("ini_extract.inc", cut("// >>> INI", "// <<< INI"))
    w("tpl_extract.inc", cut("static const char INI_MIN[]", "// ---------- мелкие помощники"))
    w("dup_extract.inc", cut("// >>> DUP", "// <<< DUP"))
    w("gone_extract.inc", cut("// >>> GONE", "// <<< GONE"))
    w("seen_extract.inc", cut("// >>> SEEN", "// <<< SEEN"))
    w("key2_extract.inc", cut("// >>> KEY2", "// <<< KEY2"))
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
