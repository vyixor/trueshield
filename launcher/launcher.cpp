#include <windows.h>
#include <string>
#include <shlwapi.h>

#pragma comment(lib, "shlwapi.lib")

std::wstring GetLauncherDir() {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(NULL, path, MAX_PATH);
    std::wstring fullPath(path);
    size_t lastSlash = fullPath.find_last_of(L"\\/");
    return (lastSlash != std::wstring::npos) ? fullPath.substr(0, lastSlash) : L"";
}

void WaitForShell(DWORD maxWaitMs = 60000) {
    DWORD start = GetTickCount();
    while ((GetTickCount() - start) < maxWaitMs) {
        if (FindWindowW(L"Shell_TrayWnd", NULL) != NULL) {
            return;
        }
        Sleep(1000);
    }
}

int WINAPI WinMain(
    HINSTANCE hInstance,
    HINSTANCE hPrevInstance,
    LPSTR     lpCmdLine,
    int       nCmdShow
) {
    // Wait up to 60 seconds for Windows shell to load
    WaitForShell(60000);
    Sleep(2000);

    std::wstring dir     = GetLauncherDir();
    std::wstring appPath = dir + L"\\trueshield.exe";

    SetCurrentDirectoryW(dir.c_str());

    // Extract command line arguments
    LPCWSTR rawArgs = PathGetArgsW(GetCommandLineW());
    std::wstring args = rawArgs ? rawArgs : L"";

    std::wstring childCmd = L"\"" + appPath + L"\"";
    if (!args.empty()) {
        childCmd += L" " + args;
    }

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};

    BOOL success = FALSE;

    do {
        success = CreateProcessW(
            appPath.c_str(),
            &childCmd[0],
            NULL,
            NULL,
            FALSE,
            DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP,
            NULL,
            dir.c_str(),
            &si,
            &pi
        );

        if (success) {
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
            break;
        } 

        // Prompt user with Retry / Close options if execution fails
        int response = MessageBoxW(
            NULL,
            L"Failed to launch TrueShield Guardian Suite.",
            L"TrueShield Launcher",
            MB_RETRYCANCEL | MB_ICONERROR
        );

        // Exit loop if user chooses Cancel / Close
        if (response != IDRETRY) {
            break;
        }

    } while (!success);

    return 0;
}