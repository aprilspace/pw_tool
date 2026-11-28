#!/bin/bash
# Запуск: bash run_tests.sh [путь к main.cpp]  (нужны g++ и python3; в папке tests)
SRC=${1:-../main.cpp}
python3 - "$SRC" <<'PY'
import sys
s=open(sys.argv[1],encoding='utf-8').read()
a=s.index("// >>> LOGIC"); b=s.index("// <<< LOGIC")
open("logic_extract.inc","w",encoding="utf-8").write(s[a:b])
PY
g++ -std=c++17 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -Wall -Wextra -Wno-unused-function -o test_launch test_launch.cpp && ./test_launch
