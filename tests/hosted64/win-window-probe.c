/* Native GDI regression: the console entry point must show an Inferno window.
 * This deliberately starts the same command as an interactive user. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    DWORD pid;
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
    char cmd[4096];
    int i, n, result = 1;

    if(argc != 3){
        fprintf(stderr, "usage: win-window-probe EMU-WIN.EXE ROOT\n");
        return 2;
    }
    n = snprintf(cmd, sizeof(cmd),
        "\"%s\" -c0 -r \"%s\" /dis/wm/wm.dis wm/logon -u inferno",
        argv[1], argv[2]);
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
    /* Only terminate the child started by this test, never a user's emu. */
    if(WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT){
        TerminateProcess(pi.hProcess, 0);
        WaitForSingleObject(pi.hProcess, 5000);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return result;
}
