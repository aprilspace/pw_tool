# Намеренные поломки очереди запуска (LaunchStep/LaunchStart/LaunchStop): тест test_queue.cpp должен падать на каждой
import subprocess
src=open('../main.cpp',encoding='utf-8').read()
muts=[
("if ((int)(now - g_lqNextAt) < 0) return;","if (0) return;"),
("if ((int)(now - g_lqNextAt) < 0) return;","if ((int)(now - g_lqNextAt) <= 0) return;"),
("if (g_lqPos > 0 && (DWORD)(now - g_lqLast) < 3000) ++running;","(void)0;"),
("(DWORD)(now - g_lqLast) < 3000","(DWORD)(now - g_lqLast) < 300"),
("int gate = LaunchGate(g_lqLimit, running, g_perBatch, avail, g_clientMb);","int gate = LaunchGate(false, running, g_perBatch, avail, g_clientMb);"),
("int gate = LaunchGate(g_lqLimit, running, g_perBatch, avail, g_clientMb);","int gate = LaunchGate(g_lqLimit, running, g_perBatch + 1, avail, g_clientMb);"),
("int gate = LaunchGate(g_lqLimit, running, g_perBatch, avail, g_clientMb);","int gate = LaunchGate(g_lqLimit, running, g_perBatch, 0xFFFFFFFFu, g_clientMb);"),
("int gate = LaunchGate(g_lqLimit, running, g_perBatch, avail, g_clientMb);","int gate = LaunchGate(g_lqLimit, running, g_perBatch, avail, 1);"),
("if (!g_lqBlocked) {\n            g_lqBlocked = true;","if (1) {\n            g_lqBlocked = true;"),
("g_lqBlocked = false;\n    int i = g_lq[g_lqPos++];","int i = g_lq[g_lqPos++];"),
("g_lqNextAt = now + (DWORD)g_delay * 1000u;","g_lqNextAt = now;"),
("g_lqNextAt = now + (DWORD)g_delay * 1000u;","g_lqNextAt = now + (DWORD)g_delay * 100u;"),
("if (g_lqPos >= g_lqN) { KillTimer(g_hwnd, TIMER_LAUNCH); g_lqOn = false; g_lqBlocked = false; }","(void)0;"),
("g_lqLimit = limitOpen;","g_lqLimit = false;"),
("    g_lqLimit = false;\n    g_lqBlocked = false;\n    g_lqN = g_lqPos = 0;","    g_lqN = g_lqPos = 0;"),
("    KillTimer(g_hwnd, TIMER_LAUNCH);\n    g_lqOn = false;\n    g_lqLimit","    g_lqOn = false;\n    g_lqLimit"),
("if (g_lqOn) { ShowToast(L\"Запуск уже идёт","if (0) { ShowToast(L\"Запуск уже идёт"),
("    SetTimer(g_hwnd, TIMER_LAUNCH, 1000, NULL);\n    LaunchStep();","    LaunchStep();"),
("    SetTimer(g_hwnd, TIMER_LAUNCH, 1000, NULL);\n    LaunchStep();","    SetTimer(g_hwnd, TIMER_LAUNCH, 1000, NULL);"),
("LaunchStart(idx, BatchMembers(k, idx), false);","LaunchStart(idx, BatchMembers(k, idx), true);"),
("LaunchStart(idx, AllBatchIdx(idx), true);","LaunchStart(idx, AllBatchIdx(idx), false);"),
("if (i >= 0 && i < g_accN) LaunchStart(&i, 1, false);","LaunchStart(&i, 1, false);"),
("if (!LaunchBat(i)) ShowToast(L\"Не удалось запустить батник (см. pw_tool.log)\");","if (!LaunchBat(i)) { LaunchStop(false); return; }"),
("if (n > MAX_ACC) n = MAX_ACC;\n    for (int i = 0; i < n; ++i) g_lq[i] = idx[i];","for (int i = 0; i < n; ++i) g_lq[i] = idx[i];"),
]
bad=0
for i,(a,b) in enumerate(muts):
    if src.count(a)<1: print("MUT %d: pattern not found: %s"%(i,a[:60])); bad+=1; continue
    m=src.replace(a,b,1)
    sa=m.index("static DWORD g_lqNextAt, g_lqLast;"); sb=m.index("// ---------- подбор числа окон и задержки ----------")
    open('queue_extract.inc','w',encoding='utf-8').write(m[sa:sb])
    cc=subprocess.run("g++ -std=c++17 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -w -o test_queue_m test_queue.cpp",shell=True,capture_output=True,text=True)
    if cc.returncode!=0: print("COMPILE ERROR %d: %s"%(i,a[:60].replace('\n',' '))); bad+=1; continue
    c=subprocess.run("timeout 60 ./test_queue_m",shell=True,capture_output=True,text=True)
    if c.returncode==0: print("NOT CAUGHT %d: %s"%(i,a[:70].replace('\n',' '))); bad+=1
print("queue mutations=%d notcaught/missing=%d"%(len(muts),bad))
