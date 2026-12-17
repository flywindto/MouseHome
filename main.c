#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <math.h>
#include <stdlib.h>
#include <wchar.h>
#include <wctype.h>
#include <errno.h>
#include <string.h>

/* =========================================
   MouseHome settings
   ========================================= */

#define WM_MOUSEHOME_CENTER (WM_APP + 1)
#define HOTKEY_ID 1

/* A private marker: only MouseHome's own SendInput event bypasses the hook. */
#define MOUSEHOME_INPUT_TAG ((ULONG_PTR)0x4D486F4DUL)

typedef struct {
    DWORD gestureWindowMs;
    DWORD lockDurationMs;
    double minVectorPixels;
    double minPathPixels;
    int minReversals;
    double reversalDotThreshold;
} MOUSEHOME_CONFIG;

static MOUSEHOME_CONFIG g_config = {
    1000,   /* GestureWindowMs */
    1000,   /* LockDurationMs */
    5.0,    /* MinVectorPixels */
    120.0,  /* MinPathPixels */
    4,      /* MinReversals */
    -0.5    /* ReversalThreshold */
};

typedef enum {
    STATE_LISTENING = 0,
    STATE_TAKEOVER,
    STATE_LOCKED
} MOUSEHOME_STATE;

static HHOOK g_mouseHook = NULL;
static DWORD g_threadId = 0;
static MOUSEHOME_STATE g_state = STATE_LISTENING;

static ULONGLONG g_unlockAt = 0;
static UINT_PTR g_timerId = 0;

/* Gesture sampling data. */
static BOOL g_haveAnchor = FALSE;
static POINT g_anchor = {0, 0};
static BOOL g_havePreviousVector = FALSE;
static double g_prevVX = 0.0;
static double g_prevVY = 0.0;
static double g_pathLength = 0.0;
static int g_reversals = 0;
static ULONGLONG g_gestureStart = 0;


/* =========================================
   Configuration file
   MouseHome.ini lives beside the executable.
   Values are read once at startup.
   ========================================= */

static BOOL BuildConfigPath(wchar_t *path, size_t pathCount)
{
    wchar_t exePath[MAX_PATH];
    const wchar_t fileName[] = L"MouseHome.ini";
    DWORD length;
    wchar_t *lastSlash;
    size_t directoryLength;

    length = GetModuleFileNameW(NULL, exePath, MAX_PATH);
    if (length == 0 || length >= MAX_PATH)
        return FALSE;

    lastSlash = wcsrchr(exePath, L'\\');

    if (lastSlash == NULL) {
        if ((sizeof(fileName) / sizeof(fileName[0])) > pathCount)
            return FALSE;

        memcpy(path, fileName, sizeof(fileName));
        return TRUE;
    }

    directoryLength = (size_t)(lastSlash - exePath) + 1;

    if (directoryLength +
        (sizeof(fileName) / sizeof(fileName[0])) > pathCount) {
        return FALSE;
    }

    memcpy(path, exePath, directoryLength * sizeof(wchar_t));
    memcpy(path + directoryLength, fileName, sizeof(fileName));

    return TRUE;
}


static void CreateDefaultConfigFile(const wchar_t *path)
{
    static const char defaultConfig[] =
        "; MouseHome configuration\n"
        "; Edit these values, save the file, then restart MouseHome.\n"
        "; Values outside the documented ranges fall back to built-in defaults.\n"
        "\n"
        "[Gesture]\n"
        "; Gesture recognition window in milliseconds (100-10000).\n"
        "GestureWindowMs=1000\n"
        "\n"
        "; Required clear direction reversals (1-20).\n"
        "MinReversals=4\n"
        "\n"
        "; Minimum accumulated pointer path in pixels (20-5000).\n"
        "MinPathPixels=120\n"
        "\n"
        "; Minimum length of an individual movement vector in pixels (1-100).\n"
        "MinVectorPixels=5\n"
        "\n"
        "; Direction reversal dot-product threshold (-1.0 to 0.0).\n"
        "; More negative values require a sharper reversal.\n"
        "ReversalThreshold=-0.5\n"
        "\n"
        "[Behavior]\n"
        "; Mouse movement lock after successful centering, in milliseconds (100-10000).\n"
        "LockDurationMs=1000\n";

    HANDLE file;
    DWORD bytesToWrite;
    DWORD bytesWritten = 0;
    BOOL writeSucceeded;

    file = CreateFileW(
        path,
        GENERIC_WRITE,
        FILE_SHARE_READ,
        NULL,
        CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL,
        NULL);

    /* CREATE_NEW leaves an existing user-edited configuration untouched. */
    if (file == INVALID_HANDLE_VALUE)
        return;

    bytesToWrite = (DWORD)(sizeof(defaultConfig) - 1);
    writeSucceeded = WriteFile(
        file,
        defaultConfig,
        bytesToWrite,
        &bytesWritten,
        NULL);

    CloseHandle(file);

    if (!writeSucceeded || bytesWritten != bytesToWrite)
        DeleteFileW(path);
}


static long ReadLongSetting(
    const wchar_t *path,
    const wchar_t *section,
    const wchar_t *key,
    const wchar_t *defaultText,
    long defaultValue,
    long minimum,
    long maximum)
{
    wchar_t value[64];
    wchar_t *end;
    long parsed;

    GetPrivateProfileStringW(
        section,
        key,
        defaultText,
        value,
        (DWORD)(sizeof(value) / sizeof(value[0])),
        path);

    errno = 0;
    parsed = wcstol(value, &end, 10);

    if (value == end || errno == ERANGE)
        return defaultValue;

    while (*end != L'\0' && iswspace((wint_t)*end))
        ++end;

    if (*end != L'\0' || parsed < minimum || parsed > maximum)
        return defaultValue;

    return parsed;
}


static double ReadDoubleSetting(
    const wchar_t *path,
    const wchar_t *section,
    const wchar_t *key,
    const wchar_t *defaultText,
    double defaultValue,
    double minimum,
    double maximum)
{
    wchar_t value[64];
    wchar_t *end;
    double parsed;

    GetPrivateProfileStringW(
        section,
        key,
        defaultText,
        value,
        (DWORD)(sizeof(value) / sizeof(value[0])),
        path);

    errno = 0;
    parsed = wcstod(value, &end);

    if (value == end || errno == ERANGE || parsed != parsed)
        return defaultValue;

    while (*end != L'\0' && iswspace((wint_t)*end))
        ++end;

    if (*end != L'\0' || parsed < minimum || parsed > maximum)
        return defaultValue;

    return parsed;
}


static void LoadConfig(void)
{
    wchar_t configPath[MAX_PATH];

    if (!BuildConfigPath(configPath, MAX_PATH)) {
        /* Rare fallback: use the current working directory. */
        lstrcpynW(configPath, L"MouseHome.ini", MAX_PATH);
    }

    /* Create a starter file only when one does not already exist. */
    CreateDefaultConfigFile(configPath);

    g_config.gestureWindowMs = (DWORD)ReadLongSetting(
        configPath, L"Gesture", L"GestureWindowMs",
        L"1000", 1000, 100, 10000);

    g_config.minReversals = (int)ReadLongSetting(
        configPath, L"Gesture", L"MinReversals",
        L"4", 4, 1, 20);

    g_config.minPathPixels = ReadDoubleSetting(
        configPath, L"Gesture", L"MinPathPixels",
        L"120", 120.0, 20.0, 5000.0);

    g_config.minVectorPixels = ReadDoubleSetting(
        configPath, L"Gesture", L"MinVectorPixels",
        L"5", 5.0, 1.0, 100.0);

    g_config.reversalDotThreshold = ReadDoubleSetting(
        configPath, L"Gesture", L"ReversalThreshold",
        L"-0.5", -0.5, -1.0, 0.0);

    g_config.lockDurationMs = (DWORD)ReadLongSetting(
        configPath, L"Behavior", L"LockDurationMs",
        L"1000", 1000, 100, 10000);
}


/* =========================================
   DPI awareness
   Keep cursor, monitor and virtual-desktop coordinates consistent.
   ========================================= */

static void EnablePerMonitorDpiAwareness(void)
{
    typedef BOOL (WINAPI *SetDpiContextFn)(HANDLE);
    HMODULE user32 = GetModuleHandle(TEXT("user32.dll"));
    SetDpiContextFn setDpiContext = NULL;

    if (user32 != NULL) {
        setDpiContext = (SetDpiContextFn)GetProcAddress(
            user32, "SetProcessDpiAwarenessContext");
    }

    /* -4 is DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2. */
    if (setDpiContext != NULL &&
        setDpiContext((HANDLE)(LONG_PTR)-4)) {
        return;
    }

    /* Compatibility fallback for older Windows versions. */
    SetProcessDPIAware();
}


/* =========================================
   Gesture state helpers
   ========================================= */

static void ResetGesture(void)
{
    g_haveAnchor = FALSE;
    g_havePreviousVector = FALSE;
    g_prevVX = 0.0;
    g_prevVY = 0.0;
    g_pathLength = 0.0;
    g_reversals = 0;
    g_gestureStart = 0;
}


static void ReleaseLockIfExpired(void)
{
    if (g_state == STATE_LOCKED &&
        GetTickCount64() >= g_unlockAt) {

        if (g_timerId != 0) {
            KillTimer(NULL, g_timerId);
            g_timerId = 0;
        }

        g_state = STATE_LISTENING;
        ResetGesture();
    }
}


/* =========================================
   Convert a virtual-screen coordinate to
   SendInput's normalized absolute coordinate.
   ========================================= */

static DWORD NormalizeAbsoluteCoordinate(
    LONG coordinate,
    LONG origin,
    LONG extent)
{
    LONGLONG denominator = (LONGLONG)extent - 1;
    LONGLONG numerator =
        ((LONGLONG)coordinate - (LONGLONG)origin) * 65535LL;

    /* Round to the nearest normalized coordinate. */
    return (DWORD)((numerator + denominator / 2) / denominator);
}


/* =========================================
   Move the cursor to the center of the monitor
   that currently contains the pointer.
   ========================================= */

static BOOL MoveCursorToMonitorCenter(void)
{
    POINT cursor;
    HMONITOR monitor;
    MONITORINFO info;
    INPUT input;

    LONG virtualLeft;
    LONG virtualTop;
    LONG virtualWidth;
    LONG virtualHeight;

    LONG targetX;
    LONG targetY;

    if (!GetCursorPos(&cursor))
        return FALSE;

    monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);

    ZeroMemory(&info, sizeof(info));
    info.cbSize = sizeof(info);

    if (!GetMonitorInfo(monitor, &info))
        return FALSE;

    targetX = info.rcMonitor.left +
              (info.rcMonitor.right - info.rcMonitor.left) / 2;
    targetY = info.rcMonitor.top +
              (info.rcMonitor.bottom - info.rcMonitor.top) / 2;

    virtualLeft = GetSystemMetrics(SM_XVIRTUALSCREEN);
    virtualTop = GetSystemMetrics(SM_YVIRTUALSCREEN);
    virtualWidth = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    virtualHeight = GetSystemMetrics(SM_CYVIRTUALSCREEN);

    if (virtualWidth <= 1 || virtualHeight <= 1)
        return FALSE;

    ZeroMemory(&input, sizeof(input));
    input.type = INPUT_MOUSE;

    input.mi.dx = (LONG)NormalizeAbsoluteCoordinate(
        targetX, virtualLeft, virtualWidth);
    input.mi.dy = (LONG)NormalizeAbsoluteCoordinate(
        targetY, virtualTop, virtualHeight);

    input.mi.dwFlags =
        MOUSEEVENTF_MOVE |
        MOUSEEVENTF_ABSOLUTE |
        MOUSEEVENTF_VIRTUALDESK;

    /* Mark the event so the hook recognizes only our own injected move. */
    input.mi.dwExtraInfo = MOUSEHOME_INPUT_TAG;

    return SendInput(1, &input, sizeof(INPUT)) == 1;
}


/* =========================================
   Begin takeover.
   Change state BEFORE posting the centering command.
   ========================================= */

static BOOL BeginTakeover(void)
{
    g_state = STATE_TAKEOVER;
    ResetGesture();

    if (!PostThreadMessage(
            g_threadId,
            WM_MOUSEHOME_CENTER,
            0,
            0)) {

        /* Never leave the user without mouse movement if posting fails. */
        g_state = STATE_LISTENING;
        ResetGesture();
        return FALSE;
    }

    return TRUE;
}


/* =========================================
   Gesture recognition.
   All thresholds are loaded from MouseHome.ini.
   ========================================= */

static BOOL ProcessPhysicalMove(int x, int y)
{
    ULONGLONG now = GetTickCount64();
    double dx;
    double dy;
    double length;

    /* First event establishes the origin and starts the time window. */
    if (!g_haveAnchor) {
        g_anchor.x = x;
        g_anchor.y = y;
        g_haveAnchor = TRUE;
        g_gestureStart = now;
        return FALSE;
    }

    /* Expired gesture: discard all old measurements and restart here. */
    if (now - g_gestureStart > g_config.gestureWindowMs) {
        ResetGesture();
        g_anchor.x = x;
        g_anchor.y = y;
        g_haveAnchor = TRUE;
        g_gestureStart = now;
        return FALSE;
    }

    dx = (double)(x - g_anchor.x);
    dy = (double)(y - g_anchor.y);
    length = sqrt(dx * dx + dy * dy);

    /* Ignore tiny motion; keep the old anchor so tiny moves accumulate. */
    if (length < g_config.minVectorPixels)
        return FALSE;

    g_anchor.x = x;
    g_anchor.y = y;
    g_pathLength += length;

    if (g_havePreviousVector) {
        double dot = dx * g_prevVX + dy * g_prevVY;
        double previousLength =
            sqrt(g_prevVX * g_prevVX + g_prevVY * g_prevVY);

        if (previousLength > 0.0 &&
            dot < g_config.reversalDotThreshold * length * previousLength) {
            ++g_reversals;
        }
    }

    g_prevVX = dx;
    g_prevVY = dy;
    g_havePreviousVector = TRUE;

    if (g_reversals >= g_config.minReversals &&
        g_pathLength >= g_config.minPathPixels &&
        now - g_gestureStart <= g_config.gestureWindowMs) {

        /* Return TRUE only if the takeover message was posted successfully. */
        return BeginTakeover();
    }

    return FALSE;
}


/* =========================================
   Low-level mouse hook
   Only physical/injected mouse movement is blocked during takeover.
   Clicks and wheel events always pass through.
   ========================================= */

static LRESULT CALLBACK LowLevelMouseProc(
    int code,
    WPARAM wParam,
    LPARAM lParam)
{
    if (code == HC_ACTION) {
        const MSLLHOOKSTRUCT *eventInfo =
            (const MSLLHOOKSTRUCT *)lParam;
        BOOL injected =
            (eventInfo->flags & LLMHF_INJECTED) != 0;
        BOOL ourInjectedMove =
            injected &&
            eventInfo->dwExtraInfo == MOUSEHOME_INPUT_TAG;

        /* Check the deadline here as well as WM_TIMER.
           This prevents a busy message queue from extending the lock. */
        ReleaseLockIfExpired();

        /* Our own centering event must pass through the hook. */
        if (ourInjectedMove) {
            return CallNextHookEx(g_mouseHook, code, wParam, lParam);
        }

        /* During takeover/lock, suppress every non-MouseHome move event. */
        if (g_state == STATE_TAKEOVER ||
            g_state == STATE_LOCKED) {
            if (wParam == WM_MOUSEMOVE)
                return 1;

            /* Button clicks and wheel input are not blocked. */
            return CallNextHookEx(g_mouseHook, code, wParam, lParam);
        }

        /* Other software-injected events must not count as user gestures. */
        if (injected) {
            return CallNextHookEx(g_mouseHook, code, wParam, lParam);
        }

        if (wParam == WM_MOUSEMOVE) {
            if (ProcessPhysicalMove(
                    eventInfo->pt.x,
                    eventInfo->pt.y)) {
                /* Also swallow the exact movement that triggered takeover. */
                return 1;
            }
        }
    }

    return CallNextHookEx(g_mouseHook, code, wParam, lParam);
}


/* =========================================
   Application entry point
   ========================================= */

int WINAPI WinMain(
    HINSTANCE instance,
    HINSTANCE previousInstance,
    LPSTR commandLine,
    int showCommand)
{
    MSG message;
    int messageResult;

    (void)instance;
    (void)previousInstance;
    (void)commandLine;
    (void)showCommand;

    LoadConfig();
    EnablePerMonitorDpiAwareness();

    g_threadId = GetCurrentThreadId();

    /* Emergency exit: Ctrl + Alt + F12. */
    if (!RegisterHotKey(
            NULL,
            HOTKEY_ID,
            MOD_CONTROL | MOD_ALT | MOD_NOREPEAT,
            VK_F12)) {

        MessageBox(
            NULL,
            TEXT("Could not register Ctrl + Alt + F12."),
            TEXT("MouseHome startup error"),
            MB_OK | MB_ICONERROR);
        return 1;
    }

    /* Create this thread's message queue before PostThreadMessage is used. */
    PeekMessage(&message, NULL, WM_USER, WM_USER, PM_NOREMOVE);

    g_mouseHook = SetWindowsHookEx(
        WH_MOUSE_LL,
        LowLevelMouseProc,
        GetModuleHandle(NULL),
        0);

    if (g_mouseHook == NULL) {
        DWORD errorCode = GetLastError();
        TCHAR errorText[160];

        wsprintf(
            errorText,
            TEXT("Could not install the mouse hook. Windows error: %lu"),
            (unsigned long)errorCode);

        MessageBox(
            NULL,
            errorText,
            TEXT("MouseHome startup error"),
            MB_OK | MB_ICONERROR);

        UnregisterHotKey(NULL, HOTKEY_ID);
        return 1;
    }

    while ((messageResult = GetMessage(&message, NULL, 0, 0)) > 0) {

        if (message.message == WM_HOTKEY &&
            message.wParam == HOTKEY_ID) {
            break;
        }

        if (message.message == WM_MOUSEHOME_CENTER) {

            /* Ignore stale requests unless takeover is currently active. */
            if (g_state != STATE_TAKEOVER)
                continue;

            if (MoveCursorToMonitorCenter()) {

                /* Start the lock period only after SendInput succeeds. */
                g_unlockAt =
                    GetTickCount64() + (ULONGLONG)g_config.lockDurationMs;
                g_state = STATE_LOCKED;

                /*
                   hWnd == NULL: Windows generates a timer ID.
                   Always store and later kill the ID returned by SetTimer.
                   The hook's deadline check is the fallback if timer creation
                   fails or WM_TIMER is delayed.
                */
                g_timerId = SetTimer(
                    NULL,
                    0,
                    g_config.lockDurationMs,
                    NULL);

            } else {
                /* Centering failed: restore control immediately. */
                g_state = STATE_LISTENING;
                ResetGesture();
            }
        }

        if (message.message == WM_TIMER &&
            g_timerId != 0 &&
            message.wParam == g_timerId) {

            ReleaseLockIfExpired();
        }
    }

    /* Clean shutdown. */
    if (g_timerId != 0)
        KillTimer(NULL, g_timerId);

    if (g_mouseHook != NULL)
        UnhookWindowsHookEx(g_mouseHook);

    UnregisterHotKey(NULL, HOTKEY_ID);

    return (messageResult == -1) ? 1 : 0;
}
