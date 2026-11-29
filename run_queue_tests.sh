#!/bin/bash
# Тест настоящей очереди запуска на заглушках Win32. Запуск: bash run_queue_tests.sh [путь к main.cpp]  (в папке tests)
python3 - "${1:-../main.cpp}" <<'PY'
import sys
s=open(sys.argv[1],encoding='utf-8').read()
a=s.index("static DWORD g_lqNextAt, g_lqLast;"); b=s.index("// ---------- подбор числа окон и задержки ----------")
open("queue_extract.inc","w",encoding="utf-8").write(s[a:b])
l=s.index("// >>> LOGIC"); e=s.index("// <<< LOGIC"); open("logic_extract.inc","w",encoding="utf-8").write(s[l:e])
PY
g++ -std=c++17 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -Wall -Wextra -Wno-unused-function -Wno-unused-variable -o test_queue test_queue.cpp && ./test_queue
