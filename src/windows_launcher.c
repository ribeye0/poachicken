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
