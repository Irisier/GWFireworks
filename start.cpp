// loads GWFireworks.dll into Gw.exe
#include <windows.h>
#include <tlhelp32.h>
#include <wchar.h>

static const wchar_t* T = L"GW Fireworks";

static int Say(const wchar_t* t, UINT f)
{
    return MessageBoxW(nullptr, t, T, f | MB_SETFOREGROUND | MB_TOPMOST);
}

static BOOL CALLBACK FindWnd(HWND h, LPARAM lp)
{
    DWORD pid;
    GetWindowThreadProcessId(h, &pid);
    if (pid == ((DWORD*)lp)[0] && IsWindowVisible(h)) {
        ((DWORD*)lp)[1] = 1;
        return FALSE;
    }
    return TRUE;
}

static bool Loaded(DWORD pid, const wchar_t* dll)
{
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    MODULEENTRY32W m = {sizeof m};
    bool hit = false;
    if (s == INVALID_HANDLE_VALUE)
        return false;
    for (BOOL ok = Module32FirstW(s, &m); ok; ok = Module32NextW(s, &m))
        hit |= !_wcsicmp(m.szModule, dll);
    CloseHandle(s);
    return hit;
}

// 0 ok, 1 no access, 2 dll refused, 3 no window
static int Inject(DWORD pid, const wchar_t* dll)
{
    wchar_t en[64];
    wsprintfW(en, L"Local\\GWFireworksOpen_%lu", pid);
    HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, en);
    HANDLE p = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION |
                               PROCESS_VM_WRITE | PROCESS_VM_READ,
                           FALSE, pid);
    if (!p)
        return 1;
    SIZE_T n = (wcslen(dll) + 1) * sizeof(wchar_t);
    int r = 1;
    DWORD code = 0;
    void* mem = VirtualAllocEx(p, nullptr, n, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (mem && WriteProcessMemory(p, mem, dll, n, nullptr)) {
        auto ll =
            (LPTHREAD_START_ROUTINE)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW");
        if (HANDLE t = CreateRemoteThread(p, nullptr, 0, ll, mem, 0, nullptr)) {
            if (WaitForSingleObject(t, 15000) == WAIT_OBJECT_0) {
                GetExitCodeThread(t, &code);
                VirtualFreeEx(p, mem, 0, MEM_RELEASE);
            }
            CloseHandle(t);
            r = code ? 0 : 2;
        }
    }
    CloseHandle(p);
    if (!r && WaitForSingleObject(ev, 12000) != WAIT_OBJECT_0)
        r = 3;
    CloseHandle(ev);
    return r;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int)
{
    wchar_t dll[MAX_PATH];
    GetModuleFileNameW(nullptr, dll, MAX_PATH);
    wcscpy(wcsrchr(dll, L'\\') + 1, L"GWFireworks.dll");
    if (GetFileAttributesW(dll) == INVALID_FILE_ATTRIBUTES) {
        Say(L"GWFireworks.dll is missing. Please put both files into the same folder.", MB_ICONERROR);
        return 1;
    }
    for (;;) {
        int found = 0, done = 0, already = 0, err = 0;
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        PROCESSENTRY32W pe = {sizeof pe};
        for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
            if (_wcsicmp(pe.szExeFile, L"Gw.exe"))
                continue;
            found++;
            DWORD q[2] = {pe.th32ProcessID, 0};
            for (int i = 0; i < 60 && !q[1]; i++) {
                EnumWindows(FindWnd, (LPARAM)q);
                if (!q[1])
                    Sleep(500);
            }
            if (Loaded(pe.th32ProcessID, L"GWFireworks.dll")) {
                already++;
                continue;
            }
            int r = Inject(pe.th32ProcessID, dll);
            if (r)
                err = r;
            else
                done++;
        }
        CloseHandle(snap);
        if (!found) {
            if (Say(L"Guild Wars is not running. Please start the game first, then click Retry.",
                    MB_RETRYCANCEL | MB_ICONINFORMATION) == IDRETRY)
                continue;
            return 1;
        }
        if (err == 1)
            Say(L"No access to Guild Wars. Please run GWFireworks.exe as administrator.", MB_ICONERROR);
        else if (err == 2)
            Say(L"The DLL could not be loaded. Either your antivirus blocks it, or this game version is no longer supported. Nothing was changed in the game.",
                MB_ICONERROR);
        else if (err == 3)
            Say(L"The DLL is loaded, but the window did not open. See GWFireworks.log in this folder.",
                MB_ICONWARNING);
        else if (!done && already)
            Say(L"GWFireworks is already loaded in this game. Press Ctrl+Alt+F to open the window.\n\nAfter updating the tool, please restart Guild Wars once.",
                MB_ICONINFORMATION);
        return err;
    }
}
