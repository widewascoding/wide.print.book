// wide.print.book.exe — top-level launcher.
//
// Two layouts are supported:
//   1. Portable folder: wide.print.book.shell.exe sits next to this launcher, together with
//      the Qt runtime and wide.print.book.cli.exe. Copy the folder anywhere and double-click.
//   2. Source checkout: build\shell\wide.print.book.shell.exe (built by tools\shell\build.ps1),
//      which carries the Qt runtime next to it.
// Every command-line argument (e.g. --book, --theme, --smoke) and the child's exit code are
// forwarded.

#define UNICODE
#define _UNICODE
#include <stdio.h>
#include <windows.h>

#define PATH_CHARS 4096
#define CMD_CHARS 40000

static void fail(const wchar_t *message) {
    MessageBoxW(NULL, message, L"wide.print.book", MB_ICONERROR | MB_OK);
}

int WINAPI WinMain(HINSTANCE instance, HINSTANCE previous, LPSTR commandLine, int showCommand) {
    (void)instance;
    (void)previous;
    (void)commandLine;
    (void)showCommand;

    static wchar_t root[PATH_CHARS];
    DWORD n = GetModuleFileNameW(NULL, root, PATH_CHARS);
    if (n == 0 || n >= PATH_CHARS) {
        fail(L"Cannot determine where wide.print.book.exe is located.");
        return 1;
    }
    wchar_t *slash = wcsrchr(root, L'\\');
    if (!slash) {
        fail(L"Cannot determine where wide.print.book.exe is located.");
        return 1;
    }
    *slash = L'\0';

    static wchar_t target[PATH_CHARS];
    const wchar_t *layouts[] = {
        L"%ls\\wide.print.book.shell.exe",                // portable folder
        L"%ls\\build\\shell\\wide.print.book.shell.exe",  // source checkout
    };
    int found = 0;
    for (int i = 0; i < 2; i++) {
        if (swprintf(target, PATH_CHARS, layouts[i], root) >= 0 &&
            GetFileAttributesW(target) != INVALID_FILE_ATTRIBUTES) {
            found = 1;
            break;
        }
    }
    if (!found) {
        static wchar_t message[PATH_CHARS + 512];
        swprintf(message, PATH_CHARS + 512,
                 L"The app window (wide.print.book.shell.exe) was not found next to wide.print.book.exe\n"
                 L"or in build\\shell\\ below:\n\n%ls\n\n"
                 L"Keep the whole portable folder together, or build from a source checkout with:\n\n"
                 L"    powershell -ExecutionPolicy Bypass -File tools\\shell\\build.ps1",
                 root);
        fail(message);
        return 1;
    }

    // Forward the arguments that follow the launcher's own path.
    const wchar_t *rest = GetCommandLineW();
    if (*rest == L'"') {
        rest++;
        while (*rest && *rest != L'"') rest++;
        if (*rest == L'"') rest++;
    } else {
        while (*rest && *rest != L' ' && *rest != L'\t') rest++;
    }
    while (*rest == L' ' || *rest == L'\t') rest++;

    static wchar_t line[CMD_CHARS];
    int written = swprintf(line, CMD_CHARS, L"\"%ls\" %ls", target, rest);
    if (written < 0 || written >= CMD_CHARS) {
        fail(L"The command line is too long.");
        return 1;
    }

    // Show dialogs relative to the project folder, like double-clicking there.
    SetCurrentDirectoryW(root);

    STARTUPINFOW si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    // Forward redirected stdin/stdout/stderr (e.g. --smoke output captured by a script).
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    HANDLE err = GetStdHandle(STD_ERROR_HANDLE);
    if (out && out != INVALID_HANDLE_VALUE) {
        si.dwFlags |= STARTF_USESTDHANDLES;
        si.hStdInput = in;
        si.hStdOutput = out;
        si.hStdError = err;
    }
    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(pi));

    if (!CreateProcessW(target, line, NULL, NULL, TRUE, 0, NULL, root, &si, &pi)) {
        static wchar_t message[PATH_CHARS + 256];
        swprintf(message, PATH_CHARS + 256, L"Could not start the app window:\n\n%ls\n\n(error %lu)", target, (unsigned long)GetLastError());
        fail(message);
        return 1;
    }

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (int)code;
}
