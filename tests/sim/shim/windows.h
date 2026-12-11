#pragma once
// Minimal Win32 shim so Kerosene's source compiles and runs on Linux for simulation.
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <cstdio>
#include <string>
#include <map>
#include <sys/stat.h>
#include <unistd.h>
#define __declspec(x)
#define APIENTRY
#define WINAPI
typedef void* HMODULE; typedef void* HWND; typedef void* LPVOID; typedef void* FARPROC;
typedef uint32_t DWORD; typedef uint16_t WORD; typedef uint8_t BYTE; typedef int BOOL; typedef short SHORT; typedef long LONG;
typedef struct { long left, top, right, bottom; } RECT;
typedef union { struct { uint32_t LowPart; int32_t HighPart; }; long long QuadPart; } LARGE_INTEGER;
#define TRUE 1
#define FALSE 0
#define MAX_PATH 260
#define CP_UTF8 65001
#define ERROR_SUCCESS 0
#define INVALID_FILE_ATTRIBUTES ((DWORD)-1)
#define FILE_ATTRIBUTE_DIRECTORY 0x10
#define MOVEFILE_REPLACE_EXISTING 1
#define DLL_PROCESS_ATTACH 1
#define DLL_PROCESS_DETACH 0
#define VK_BACK 0x08
#define VK_RETURN 0x0D
#define VK_SHIFT 0x10
#define VK_CONTROL 0x11
#define VK_MENU 0x12
#define VK_ESCAPE 0x1B
#define VK_SPACE 0x20
#define VK_LEFT 0x25
#define VK_UP 0x26
#define VK_RIGHT 0x27
#define VK_DOWN 0x28
#define VK_NUMPAD0 0x60
#define VK_NUMPAD2 0x62
#define VK_NUMPAD4 0x64
#define VK_NUMPAD5 0x65
#define VK_NUMPAD6 0x66
#define VK_NUMPAD8 0x68
#define VK_NUMPAD9 0x69
#define VK_SUBTRACT 0x6D
#define VK_DECIMAL 0x6E
#define VK_F7 0x76
#define VK_F8 0x77
#define VK_F9 0x78
#define VK_LSHIFT 0xA0
#define VK_RSHIFT 0xA1
#define VK_OEM_COMMA 0xBC
#define VK_OEM_MINUS 0xBD
#define VK_OEM_PERIOD 0xBE
// Key Bindings (0.11.0): Ctrl / Alt / Shift each side, Tab, Insert (ViceHook's reload), ` (its console), numpad 1 3 7.
#ifndef VK_TAB
#define VK_TAB 0x09
#endif
#ifndef VK_INSERT
#define VK_INSERT 0x2D
#endif
#ifndef VK_OEM_3
#define VK_OEM_3 0xC0
#endif
#ifndef VK_LCONTROL
#define VK_LCONTROL 0xA2
#define VK_RCONTROL 0xA3
#define VK_LMENU 0xA4
#define VK_RMENU 0xA5
#endif
#ifndef VK_NUMPAD1
#define VK_NUMPAD1 0x61
#define VK_NUMPAD3 0x63
#define VK_NUMPAD7 0x67
#endif
extern double g_simTime;
std::string simPath(const wchar_t* w);
inline BOOL QueryPerformanceFrequency(LARGE_INTEGER* f){ f->QuadPart=1000000; return 1; }
inline BOOL QueryPerformanceCounter(LARGE_INTEGER* c){ c->QuadPart=(long long)(g_simTime*1e6); return 1; }
// The window in front: the game's (1, this process) unless a test puts another program's there (2: Discord).
inline int& simOtherInFront() { static int v = 0; return v; }
inline HWND GetForegroundWindow(){ return (HWND)(intptr_t)(simOtherInFront() ? 2 : 1); }
inline DWORD GetCurrentProcessId(){ return 42; }
inline DWORD GetWindowThreadProcessId(HWND h, DWORD* p){ if(p)*p = h == (HWND)2 ? 7 : 42; return 1; }
inline BOOL GetClientRect(HWND, RECT* r){ r->left=0;r->top=0;r->right=1920;r->bottom=1080; return 1; }
// Window checks of the full-screen watch (0.9.2): one game window, no ViceHook overlay window in the simulator.
typedef intptr_t LPARAM; typedef void* HMONITOR;
typedef BOOL (*WNDENUMPROC)(HWND, LPARAM);
inline BOOL EnumWindows(WNDENUMPROC, LPARAM){ return 1; }
inline int GetClassNameW(HWND, wchar_t* b, int n){ if(n>0) b[0]=0; return 0; }
inline BOOL IsWindowVisible(HWND){ return 1; }
inline BOOL GetWindowRect(HWND h, RECT* r){ return GetClientRect(h, r); }
typedef struct { DWORD cbSize; RECT rcMonitor, rcWork; DWORD dwFlags; } MONITORINFO;
#define MONITOR_DEFAULTTONEAREST 2
inline HMONITOR MonitorFromWindow(HWND, DWORD){ return (HMONITOR)1; }
inline BOOL GetMonitorInfoW(HMONITOR, MONITORINFO* m){ m->rcMonitor = {0,0,1920,1080}; return 1; }
#define GW_OWNER 4
inline HWND GetWindow(HWND, unsigned){ return nullptr; }
#define GWL_STYLE (-16)
inline long GetWindowLongW(HWND, int){ return 0; }
DWORD GetModuleFileNameW(HMODULE, wchar_t* b, DWORD);
inline DWORD GetFileAttributesW(const wchar_t* p){ struct stat st; if(stat(simPath(p).c_str(),&st)!=0) return INVALID_FILE_ATTRIBUTES; return S_ISDIR(st.st_mode)?FILE_ATTRIBUTE_DIRECTORY:0; }
inline BOOL CreateDirectoryW(const wchar_t* p, void*){ return mkdir(simPath(p).c_str(),0755)==0; }
inline FILE* _wfopen(const wchar_t* p, const wchar_t* m){ char mm[8]={0}; for(int i=0;m[i]&&i<7;i++) mm[i]=(char)m[i]; return fopen(simPath(p).c_str(),mm); }
inline BOOL MoveFileExW(const wchar_t* a, const wchar_t* b, DWORD){ return rename(simPath(a).c_str(),simPath(b).c_str())==0; }
inline BOOL MoveFileW(const wchar_t* a, const wchar_t* b){ return rename(simPath(a).c_str(),simPath(b).c_str())==0; }
inline BOOL DeleteFileW(const wchar_t* p){ return unlink(simPath(p).c_str())==0; }
inline int WideCharToMultiByte(unsigned, DWORD, const wchar_t* w, int n, char* out, int, const char*, BOOL*){ if(out) for(int i=0;i<n;i++) out[i]=(char)w[i]; return n; }
inline int MultiByteToWideChar(unsigned, DWORD, const char* s, int n, wchar_t* out, int){ if(out) for(int i=0;i<n;i++) out[i]=(unsigned char)s[i]; return n; }
inline DWORD GetTickCount(){ return (DWORD)(g_simTime*1000); }
inline BOOL DisableThreadLibraryCalls(HMODULE){ return 1; }
// ViceHook.dll's getPadState, when a test hands one in (sim.cpp, KEROSENE_SIM_PAD); else no module is found.
inline FARPROC& simGetPadState() { static FARPROC f = nullptr; return f; }
// ViceHook.dll's gameInView (0.11.0), when a test hands one in.
inline FARPROC& simGameInView() { static FARPROC f = nullptr; return f; }
// ViceHook.dll's other exports a test hands in by name (0.11.0: getHookKey, setHookKey, requestPluginReload).
inline std::map<std::string, FARPROC>& simVhExports() { static std::map<std::string, FARPROC> m; return m; }
inline HMODULE GetModuleHandleW(const wchar_t* n){
    static const wchar_t kVh[] = L"ViceHook.dll";
    if (n && (simGetPadState() || !simVhExports().empty())) { int i = 0; while (n[i] && n[i] == kVh[i]) ++i; if (!n[i] && !kVh[i]) return (HMODULE)0x7000; }
    return nullptr; }
inline HMODULE LoadLibraryW(const wchar_t*){ return nullptr; }
inline FARPROC GetProcAddress(HMODULE m, const char* f){
    if (m != (HMODULE)0x7000 || !f) return nullptr;
    if (simVhExports().count(f)) return simVhExports()[f];
    return std::string(f) == "getPadState" ? simGetPadState() : std::string(f) == "gameInView" ? simGameInView() : nullptr; }
// Memory queries: the simulator only hands out real process memory, so any non-null address is "committed".
typedef struct { void* BaseAddress; void* AllocationBase; DWORD AllocationProtect; size_t RegionSize; DWORD State, Protect, Type; } MEMORY_BASIC_INFORMATION;
#define MEM_COMMIT 0x1000
#define PAGE_NOACCESS 0x01
#define PAGE_READWRITE 0x04
#define PAGE_GUARD 0x100
inline size_t VirtualQuery(const void* p, MEMORY_BASIC_INFORMATION* mi, size_t) {
    memset(mi, 0, sizeof(*mi)); mi->BaseAddress = (void*)p; mi->State = MEM_COMMIT; mi->Protect = PAGE_READWRITE; return sizeof(*mi);
}

// Hotkey keys (ui.cpp) and a case-blind wide compare.
#define VK_F1 0x70
#define VK_F2 0x71
#define VK_F3 0x72
#define VK_F4 0x73
#define VK_F5 0x74
#define VK_F6 0x75
#define VK_F10 0x79
#define VK_F11 0x7A
#define VK_F12 0x7B
#define VK_HOME 0x24
#define VK_END 0x23
#define VK_PRIOR 0x21
#define VK_NEXT 0x22
#define VK_DELETE 0x2E
#define VK_MULTIPLY 0x6A
#define VK_ADD 0x6B
#define VK_DIVIDE 0x6F
#define VK_SCROLL 0x91
#define VK_PAUSE 0x13
// Punctuation keys (hotkeys, 0.11.0)
#define VK_OEM_1 0xBA
#define VK_OEM_PLUS 0xBB
#define VK_OEM_2 0xBF
#define VK_OEM_4 0xDB
#define VK_OEM_6 0xDD
#define VK_OEM_7 0xDE
#include <cwctype>
inline int _wcsnicmp(const wchar_t* a, const wchar_t* b, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        const wint_t x = towlower(a[i]), y = towlower(b[i]);
        if (x != y) return x < y ? -1 : 1;
        if (!x) return 0;
    }
    return 0;
}

// ---- theme scanning (ui.cpp): the sim has no themes folder ----
struct FILETIME { DWORD dwLowDateTime = 0, dwHighDateTime = 0; };
struct WIN32_FILE_ATTRIBUTE_DATA { DWORD dwFileAttributes; FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime; DWORD nFileSizeHigh, nFileSizeLow; };
enum GET_FILEEX_INFO_LEVELS { GetFileExInfoStandard };
inline BOOL GetFileAttributesExW(const wchar_t*, GET_FILEEX_INFO_LEVELS, void*) { return 0; }
inline void* GetCurrentProcess(){ return (void*)-1; }
inline BOOL GetProcessTimes(void*, FILETIME* a, FILETIME*, FILETIME*, FILETIME*){ a->dwLowDateTime = 1; return TRUE; }
inline LONG CompareFileTime(const FILETIME* a, const FILETIME* b) { return a->dwLowDateTime == b->dwLowDateTime && a->dwHighDateTime == b->dwHighDateTime ? 0 : 1; }
typedef void* HANDLE;
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
struct WIN32_FIND_DATAW { DWORD dwFileAttributes; wchar_t cFileName[260]; };
inline HANDLE FindFirstFileW(const wchar_t*, WIN32_FIND_DATAW*) { return INVALID_HANDLE_VALUE; }
inline BOOL FindNextFileW(HANDLE, WIN32_FIND_DATAW*) { return 0; }
inline BOOL FindClose(HANDLE) { return 1; }
