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
    double minTotalPathPixels;
    double minAxisSwingPixels;
    int minCycles;
    DWORD cooldownMinutes;
} MOUSEHOME_CONFIG;

typedef struct {
    BOOL initialized;
    int direction;
    double previous;
    double minimum;
    double maximum;
    double extreme;
    unsigned int reversals;
} AXIS_TRACKER;

static MOUSEHOME_CONFIG g_config = {
    1000,   /* GestureWindowMs */
    1000,   /* LockDurationMs */
    5.0,    /* MinVectorPixels */
    160.0,  /* MinTotalPathPixels */
    30.0,   /* MinAxisSwingPixels */
    2,      /* MinCycles */
    60      /* CooldownMinutes */
};

typedef enum {
    STATE_LISTENING = 0,
    STATE_TAKEOVER,
    STATE_LOCKED,
    STATE_COOLDOWN
} MOUSEHOME_STATE;

static HHOOK g_mouseHook = NULL;
static DWORD g_threadId = 0;
static MOUSEHOME_STATE g_state = STATE_LISTENING;

static ULONGLONG g_unlockAt = 0;
static ULONGLONG g_cooldownUntil = 0;
static UINT_PTR g_timerId = 0;

/* Gesture sampling data. */
static BOOL g_haveAnchor = FALSE;
static POINT g_anchor = {0, 0};
static AXIS_TRACKER g_xAxis = {0};
static AXIS_TRACKER g_yAxis = {0};
static double g_pathLength = 0.0;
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
        "\xEF\xBB\xBF"
        "; MouseHome v0.5.2 配置文件\n"
        "; 修改参数后保存文件，并重新启动 MouseHome。\n"
        "; 超出允许范围的数值将自动使用程序默认值。\n"
        "\n"
        "[Gesture]\n"
        "; 手势识别时间窗口，单位：毫秒（100-10000）。\n"
        "GestureWindowMs=1000\n"
        "\n"
        "; X 轴或 Y 轴至少需要完成的完整往返次数（1-10）。\n"
        "MinCycles=2\n"
        "\n"
        "; 手势期间累计移动路径的最小长度，单位：像素（20-5000）。\n"
        "MinTotalPathPixels=160\n"
        "\n"
        "; 两次有效采样之间至少移动的距离，单位：像素（1-100）。\n"
        "MinVectorPixels=5\n"
        "\n"
        "; 单个坐标轴上一次有效回摆的最小距离，单位：像素（10-300）。\n"
        "MinAxisSwingPixels=30\n"
        "\n"
        "[Behavior]\n"
        "; 鼠标归位成功后暂时锁定移动的时长，单位：毫秒（100-10000）。\n"
        "LockDurationMs=1000\n"
        "\n"
        "; 每次成功归位后的识别冷却时间，单位：分钟（0-1440）。0 表示关闭冷却。\n"
        "; 冷却期间鼠标可正常移动，但不会再次触发自动归位。\n"
        "CooldownMinutes=60\n";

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

    g_config.minCycles = (int)ReadLongSetting(
        configPath, L"Gesture", L"MinCycles",
        L"2", 2, 1, 10);

    g_config.minTotalPathPixels = ReadDoubleSetting(
        configPath, L"Gesture", L"MinTotalPathPixels",
        L"160", 160.0, 20.0, 5000.0);

    g_config.minVectorPixels = ReadDoubleSetting(
        configPath, L"Gesture", L"MinVectorPixels",
        L"5", 5.0, 1.0, 100.0);

    g_config.minAxisSwingPixels = ReadDoubleSetting(
        configPath, L"Gesture", L"MinAxisSwingPixels",
        L"30", 30.0, 10.0, 300.0);

    g_config.lockDurationMs = (DWORD)ReadLongSetting(
        configPath, L"Behavior", L"LockDurationMs",
        L"1000", 1000, 100, 10000);

    g_config.cooldownMinutes = (DWORD)ReadLongSetting(
        configPath, L"Behavior", L"CooldownMinutes",
        L"60", 60, 0, 1440);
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

static void ResetAxisTracker(AXIS_TRACKER *tracker)
{
    ZeroMemory(tracker, sizeof(*tracker));
}


static void ResetGesture(void)
{
    g_haveAnchor = FALSE;
    ResetAxisTracker(&g_xAxis);
    ResetAxisTracker(&g_yAxis);
    g_pathLength = 0.0;
    g_gestureStart = 0;
}


static void UpdateStateIfExpired(void)
{
    ULONGLONG now = GetTickCount64();

    if (g_state == STATE_LOCKED && now >= g_unlockAt) {
        if (g_timerId != 0) {
            KillTimer(NULL, g_timerId);
            g_timerId = 0;
        }

        ResetGesture();

        /* Cooldown begins when centering succeeds; the short lock overlaps it. */
        if (g_config.cooldownMinutes > 0 && now < g_cooldownUntil) {
            g_state = STATE_COOLDOWN;
        } else {
            g_state = STATE_LISTENING;
            g_cooldownUntil = 0;
        }
    }

    if (g_state == STATE_COOLDOWN && now >= g_cooldownUntil) {
        g_state = STATE_LISTENING;
        g_cooldownUntil = 0;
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

/*
   Track one coordinate axis with a hysteresis threshold.

   The first direction is established only after the coordinate has covered
   MinAxisSwingPixels. Thereafter, a reversal is counted only after movement
   away from the current extreme reaches the same threshold.

   Two reversals make one complete out-and-back cycle. The X and Y trackers
   are independent, so either axis may satisfy the gesture on its own.
*/
static int UpdateAxisCycles(AXIS_TRACKER *tracker, double coordinate)
{
    double delta;

    if (!tracker->initialized) {
        tracker->initialized = TRUE;
        tracker->previous = coordinate;
        tracker->minimum = coordinate;
        tracker->maximum = coordinate;
        tracker->extreme = coordinate;
        tracker->direction = 0;
        tracker->reversals = 0;
        return 0;
    }

    delta = coordinate - tracker->previous;

    if (tracker->direction == 0) {
        if (coordinate < tracker->minimum)
            tracker->minimum = coordinate;
        if (coordinate > tracker->maximum)
            tracker->maximum = coordinate;

        /* Wait for a meaningful coordinate range before choosing a direction. */
        if (tracker->maximum - tracker->minimum >=
                g_config.minAxisSwingPixels &&
            delta != 0.0) {
            tracker->direction = (delta > 0.0) ? 1 : -1;
            tracker->extreme = coordinate;
        }
    } else if (tracker->direction > 0) {
        if (coordinate > tracker->extreme) {
            tracker->extreme = coordinate;
        } else if (tracker->extreme - coordinate >=
                   g_config.minAxisSwingPixels) {
            ++tracker->reversals;
            tracker->direction = -1;
            tracker->extreme = coordinate;
        }
    } else {
        if (coordinate < tracker->extreme) {
            tracker->extreme = coordinate;
        } else if (coordinate - tracker->extreme >=
                   g_config.minAxisSwingPixels) {
            ++tracker->reversals;
            tracker->direction = 1;
            tracker->extreme = coordinate;
        }
    }

    tracker->previous = coordinate;

    /* A full cycle consists of two confirmed direction reversals. */
    return (int)(tracker->reversals / 2U);
}


static BOOL ProcessPhysicalMove(int x, int y)
{
    ULONGLONG now = GetTickCount64();
    double dx;
    double dy;
    double length;
    int xCycles;
    int yCycles;

    /* First event establishes the origin and starts the time window. */
    if (!g_haveAnchor) {
        g_anchor.x = x;
        g_anchor.y = y;
        g_haveAnchor = TRUE;
        g_gestureStart = now;
        UpdateAxisCycles(&g_xAxis, (double)x);
        UpdateAxisCycles(&g_yAxis, (double)y);
        return FALSE;
    }

    /* Expired gesture: discard all old measurements and restart here. */
    if (now - g_gestureStart > g_config.gestureWindowMs) {
        ResetGesture();
        g_anchor.x = x;
        g_anchor.y = y;
        g_haveAnchor = TRUE;
        g_gestureStart = now;
        UpdateAxisCycles(&g_xAxis, (double)x);
        UpdateAxisCycles(&g_yAxis, (double)y);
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

    /* Update both axes independently; either one may recognize the gesture. */
    xCycles = UpdateAxisCycles(&g_xAxis, (double)x);
    yCycles = UpdateAxisCycles(&g_yAxis, (double)y);

    if ((xCycles >= g_config.minCycles ||
         yCycles >= g_config.minCycles) &&
        g_pathLength >= g_config.minTotalPathPixels &&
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
        UpdateStateIfExpired();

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

        /* During cooldown, movement passes through but is not gesture-tested. */
        if (g_state == STATE_COOLDOWN) {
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
            TEXT("MouseHome v0.5.2 startup error"),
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
            TEXT("MouseHome v0.5.2 startup error"),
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

                /*
                   Start the movement lock and optional cooldown only after
                   the cursor has been centered successfully.
                */
                {
                    ULONGLONG centeredAt = GetTickCount64();

                    g_unlockAt =
                        centeredAt + (ULONGLONG)g_config.lockDurationMs;

                    if (g_config.cooldownMinutes > 0) {
                        g_cooldownUntil = centeredAt +
                            (ULONGLONG)g_config.cooldownMinutes *
                            60ULL * 1000ULL;
                    } else {
                        g_cooldownUntil = 0;
                    }
                }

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

            UpdateStateIfExpired();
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
