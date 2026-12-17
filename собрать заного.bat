@echo off
echo Compiling...
set "PATH=C:\Apps\w64devkit\bin;%PATH%" && g++.exe -Os -s -D_UNICODE -DUNICODE main.cpp icon.o -o pw_tool.exe -mwindows -nostartfiles -Wl,-e,tiny_entry,--gc-sections -ffunction-sections -fdata-sections -fno-exceptions -fno-rtti -fno-stack-protector -fno-ident -fno-tree-loop-distribute-patterns
echo done
pause