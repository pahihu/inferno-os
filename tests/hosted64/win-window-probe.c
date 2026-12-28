/* Native GDI regression: the console entry point must show an Inferno window.
 * This deliberately starts the same command as an interactive user. */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

typedef struct {
    DWORD pid;
    HWND hwnd;
    int visible;
    int hidden;
} Search;

static BOOL CALLBACK
findwindow(HWND hwnd, LPARAM arg)
{
    Search *s = (Search *)arg;
    DWORD pid;
    char name[64];

    GetWindowThreadProcessId(hwnd, &pid);
    if(pid != s->pid || !GetClassNameA(hwnd, name, sizeof(name)) ||
       strcmp(name, "inferno") != 0)
        return TRUE;
    if(IsWindowVisible(hwnd)){
        s->hwnd = hwnd;
        s->visible = 1;
        return FALSE;
    }
    s->hidden = 1;
    return TRUE;
}

int
main(int argc, char **argv)
{
    STARTUPINFOA si = {0};
    PROCESS_INFORMATION pi = {0};
    Search s = {0};
    char cmd[4096], marker[4096], ready[4096];
    int i, n, pointer, wm, x = 32, y = 40, result = 1;
    const char *mode = getenv("INFERNO_WIN_JIT");
    const char *copt;

    if(argc != 3 && (argc != 4 || (strcmp(argv[3], "--pointer") != 0 && strcmp(argv[3], "--wm-pointer") != 0))){
        fprintf(stderr, "usage: win-window-probe EMU-WIN.EXE ROOT [--pointer|--wm-pointer]\n");
        return 2;
    }
    pointer = argc == 4;
    wm = pointer && strcmp(argv[3], "--wm-pointer") == 0;
    if(!mode || strcmp(mode, "default") == 0)
        copt = "";
    else if(strcmp(mode, "0") == 0)
        copt = "-c0";
    else if(strcmp(mode, "1") == 0)
        copt = "-c1";
    else{
        fprintf(stderr, "INFERNO_WIN_JIT must be 0, 1 or default\n");
        return 2;
    }
    printf("HOSTED64-WIN-WINDOW mode %s\n", *copt ? copt : "default");
    fflush(stdout);
    n = snprintf(cmd, sizeof(cmd),
        "\"%s\" %s -r \"%s\" %s", argv[1], copt, argv[2],
        wm ? "/dis/wm/wm.dis /tmp/hosted64-win-wm-pointer-probe.dis" :
        pointer ? "-d /tmp/hosted64-win-pointer-probe.dis" :
                  "/dis/wm/wm.dis wm/logon -u inferno");
    if(pointer){
        int m = snprintf(marker, sizeof(marker),
            "%s/tmp/hosted64-win-pointer-pass", argv[2]);
        if(m < 0 || m >= (int)sizeof(marker) ||
           GetFileAttributesA(marker) != INVALID_FILE_ATTRIBUTES){
            fprintf(stderr, "invalid or stale pointer result path\n");
            return 2;
        }
    }
    if(wm){
        int m = snprintf(ready, sizeof(ready), "%s/tmp/hosted64-win-wm-pointer-ready", argv[2]);
        if(m < 0 || m >= (int)sizeof(ready) ||
           GetFileAttributesA(ready) != INVALID_FILE_ATTRIBUTES){
            fprintf(stderr, "invalid or stale wm ready path\n");
            return 2;
        }
    }
    if(n < 0 || n >= (int)sizeof(cmd)){
        fprintf(stderr, "command too long\n");
        return 2;
    }
    si.cb = sizeof(si);
    if(!CreateProcessA(argv[1], cmd, NULL, NULL, FALSE, 0,
            NULL, NULL, &si, &pi)){
        fprintf(stderr, "CreateProcess failed: %lu\n", (unsigned long)GetLastError());
        return 2;
    }
    s.pid = pi.dwProcessId;
    for(i = 0; i < 300; i++){
        EnumWindows(findwindow, (LPARAM)&s);
        if(s.visible){
            puts("HOSTED64-WIN-WINDOW PASS");
            result = 0;
            break;
        }
        if(WaitForSingleObject(pi.hProcess, 100) != WAIT_TIMEOUT)
            break;
    }
    if(result)
        fprintf(stderr, "HOSTED64-WIN-WINDOW FAIL (%s)\n",
            s.hidden ? "Inferno window remained hidden" : "no Inferno window found");
    if(pointer && !result){
        result = 1;
        if(wm){
            int ok = 0;
            for(i = 0; i < 300; i++){
                FILE *f = fopen(ready, "r");
                if(f != NULL){
                    ok = fscanf(f, "%d %d", &x, &y) == 2;
                    fclose(f);
                    if(ok) break;
                }
                if(WaitForSingleObject(pi.hProcess, 100) != WAIT_TIMEOUT)
                    break;
            }
            if(!ok){
                fprintf(stderr, "HOSTED64-WIN-WM-POINTER FAIL (button not ready)\n");
                goto cleanup;
            }
            printf("HOSTED64-WIN-WM-POINTER READY (%d,%d)\n", x, y);
        }
        /* Post only to this test process's own window. No global input. */
        if(PostMessageA(s.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y)) &&
           PostMessageA(s.hwnd, WM_LBUTTONUP, 0, MAKELPARAM(x, y))){
            for(i = 0; i < 300; i++){
                if(GetFileAttributesA(marker) != INVALID_FILE_ATTRIBUTES){
                    result = 0;
                    break;
                }
                if(WaitForSingleObject(pi.hProcess, 100) != WAIT_TIMEOUT){
                    if(GetFileAttributesA(marker) != INVALID_FILE_ATTRIBUTES)
                        result = 0;
                    break;
                }
            }
        }
        if(result)
            fprintf(stderr, "HOSTED64-WIN-%sPOINTER FAIL (click not delivered)\n", wm ? "WM-" : "");
        else
            printf("HOSTED64-WIN-%sPOINTER INPUT PASS\n", wm ? "WM-" : "");
    }
cleanup:
    /* Only terminate the child started by this test, never a user's emu. */
    if(WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT){
        TerminateProcess(pi.hProcess, 0);
        WaitForSingleObject(pi.hProcess, 5000);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return result;
}
