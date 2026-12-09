#define WIN32_LEAN_AND_MEAN
#include <windows.h>

/* The launcher uses only Windows DLLs so the rest of the runtime can live in app/. */
int WINAPI WinMain(HINSTANCE instance, HINSTANCE previous, LPSTR args, int show)
{
    static WCHAR executable[32768];
    static WCHAR command[32768];
    const WCHAR suffix[] = L"app\\poachicken.exe";
    DWORD length = GetModuleFileNameW(NULL, executable, ARRAYSIZE(executable));
    if (!length || length >= ARRAYSIZE(executable))
        goto unavailable;
    while (length && executable[length - 1] != L'\\')
        --length;
    if (!length || length + ARRAYSIZE(suffix) > ARRAYSIZE(executable))
        goto unavailable;
    CopyMemory(executable + length, suffix, sizeof(suffix));

    /* Recover the previous runtime if power was lost between directory renames. */
    if (GetFileAttributesW(executable) == INVALID_FILE_ATTRIBUTES) {
        static WCHAR helper[32768];
        const WCHAR recovery[] = L"cache\\updates\\install-poachicken-update.exe";
        if (length + ARRAYSIZE(recovery) > ARRAYSIZE(helper)) goto unavailable;
        CopyMemory(helper, executable, length * sizeof(WCHAR));
        CopyMemory(helper + length, recovery, sizeof(recovery));
        WCHAR arguments[] = L"updater recover";
        STARTUPINFOW si = {0};
        PROCESS_INFORMATION pi = {0};
        si.cb = sizeof(si);
        if (!CreateProcessW(helper, arguments, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) goto unavailable;
        CloseHandle(pi.hThread);
        WaitForSingleObject(pi.hProcess, INFINITE);
        CloseHandle(pi.hProcess);
    }

    /* Keep the original Unicode arguments, quoting and caller's working directory. */
    lstrcpynW(command, GetCommandLineW(), ARRAYSIZE(command));
    STARTUPINFOW startup = {0};
    PROCESS_INFORMATION process = {0};
    startup.cb = sizeof(startup);
    if (!CreateProcessW(executable, command, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &process))
        goto unavailable;
    CloseHandle(process.hThread);
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD result = 1;
    GetExitCodeProcess(process.hProcess, &result);
    CloseHandle(process.hProcess);
    return (int)result;

unavailable:
    MessageBoxW(NULL, L"無法啟動 Poachicken。請將 Windows 完整版解壓到新資料夾，再開啟最外層的 poachicken.exe。",
                L"Poachicken", MB_OK | MB_ICONERROR);
    return 1;
}
