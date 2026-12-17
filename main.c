#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <math.h>

#define WM_MOUSEHOME_CENTER (WM_APP + 1)
#define HOTKEY_ID 1
#define LOCK_DURATION_MS 1000
#define GESTURE_WINDOW_MS 650
#define MIN_VECTOR_PIXELS 8.0
#define MIN_PATH_PIXELS 240.0
#define MIN_REVERSALS 4
#define REVERSAL_DOT_THRESHOLD -0.65

static HHOOK g_mouseHook = NULL;
static DWORD g_threadId = 0;
static ULONGLONG g_lockUntil = 0;
static BOOL g_centerPending = FALSE;
static int g_centerX = 0, g_centerY = 0;
static ULONGLONG g_centerEventUntil = 0;
static BOOL g_haveAnchor = FALSE;
static POINT g_anchor = {0, 0};
static BOOL g_havePreviousVector = FALSE;
static double g_prevVX = 0.0, g_prevVY = 0.0;
static double g_pathLength = 0.0;
static int g_reversals = 0;
static ULONGLONG g_gestureStart = 0;

static void ResetGesture(void)
{
    g_haveAnchor = FALSE;
    g_havePreviousVector = FALSE;
    g_prevVX = g_prevVY = 0.0;
    g_pathLength = 0.0;
    g_reversals = 0;
    g_gestureStart = 0;
}

static BOOL CenterCursorOnCurrentMonitor(void)
{
    POINT cursor;
    HMONITOR monitor;
    MONITORINFO info;

    if (!GetCursorPos(&cursor))
        return FALSE;

    monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    ZeroMemory(&info, sizeof(info));
    info.cbSize = sizeof(info);

    if (GetMonitorInfo(monitor, &info)) {
        int x = info.rcMonitor.left +
                (info.rcMonitor.right - info.rcMonitor.left) / 2;
        int y = info.rcMonitor.top +
                (info.rcMonitor.bottom - info.rcMonitor.top) / 2;
        if (!SetCursorPos(x, y))
            return FALSE;

        /* Let the matching cursor-position event through even if Windows
           does not mark SetCursorPos as injected on this system. */
        g_centerX = x;
        g_centerY = y;
        g_centerEventUntil = GetTickCount64() + 150;
        return TRUE;
    }
    return FALSE;
}

static void BeginLockAndCenter(void)
{
    /* Do not start the lock until centering has actually succeeded. */
    g_centerPending = TRUE;
    ResetGesture();
    if (!PostThreadMessage(g_threadId, WM_MOUSEHOME_CENTER, 0, 0))
        g_centerPending = FALSE;
}

static void ProcessPhysicalMove(int x, int y)
{
    ULONGLONG now = GetTickCount64();
    double dx, dy, length;

    if (!g_haveAnchor) {
        g_anchor.x = x;
        g_anchor.y = y;
        g_haveAnchor = TRUE;
        return;
    }

    dx = (double)(x - g_anchor.x);
    dy = (double)(y - g_anchor.y);
    length = sqrt(dx * dx + dy * dy);

    if (length < MIN_VECTOR_PIXELS)
        return;

    g_anchor.x = x;
    g_anchor.y = y;

    if (g_gestureStart == 0 || now - g_gestureStart > GESTURE_WINDOW_MS) {
        ResetGesture();
        g_anchor.x = x;
        g_anchor.y = y;
        g_haveAnchor = TRUE;
        g_gestureStart = now;
        g_prevVX = dx;
        g_prevVY = dy;
        g_havePreviousVector = TRUE;
        g_pathLength = length;
        return;
    }

    g_pathLength += length;

    if (g_havePreviousVector) {
        double dot = dx * g_prevVX + dy * g_prevVY;
        double previousLength = sqrt(g_prevVX * g_prevVX + g_prevVY * g_prevVY);

        if (previousLength > 0.0 &&
            dot < REVERSAL_DOT_THRESHOLD * length * previousLength) {
            ++g_reversals;
        }
    }

    g_prevVX = dx;
    g_prevVY = dy;
    g_havePreviousVector = TRUE;

    if (g_reversals >= MIN_REVERSALS &&
        g_pathLength >= MIN_PATH_PIXELS &&
        now - g_gestureStart <= GESTURE_WINDOW_MS) {
        BeginLockAndCenter();
    }
}

static LRESULT CALLBACK LowLevelMouseProc(int code, WPARAM wParam, LPARAM lParam)
{
    if (code == HC_ACTION) {
        const MSLLHOOKSTRUCT *eventInfo = (const MSLLHOOKSTRUCT *)lParam;
        ULONGLONG now = GetTickCount64();
        BOOL injected = (eventInfo->flags & LLMHF_INJECTED) != 0;

        if (injected)
            return CallNextHookEx(g_mouseHook, code, wParam, lParam);

        /* Ignore gesture recognition while the center request is queued. */
        if (g_centerPending)
            return CallNextHookEx(g_mouseHook, code, wParam, lParam);

        /* Let the actual centering event pass, then freeze physical movement. */
        if (wParam == WM_MOUSEMOVE &&
            now <= g_centerEventUntil &&
            eventInfo->pt.x == g_centerX && eventInfo->pt.y == g_centerY)
            return CallNextHookEx(g_mouseHook, code, wParam, lParam);

        /* Freeze physical pointer movement for one second after centering.
           Clicks and wheel input remain available. */
        if (now < g_lockUntil && wParam == WM_MOUSEMOVE)
            return 1;

        if (wParam == WM_MOUSEMOVE) {
            ProcessPhysicalMove(eventInfo->pt.x, eventInfo->pt.y);
        } else if (g_gestureStart != 0 &&
                   now - g_gestureStart > GESTURE_WINDOW_MS) {
            ResetGesture();
        }
    }

    return CallNextHookEx(g_mouseHook, code, wParam, lParam);
}

int WINAPI WinMain(HINSTANCE instance, HINSTANCE previousInstance,
                   LPSTR commandLine, int showCommand)
{
    MSG message;
    (void)instance;
    (void)previousInstance;
    (void)commandLine;
    (void)showCommand;

    g_threadId = GetCurrentThreadId();
    RegisterHotKey(NULL, HOTKEY_ID, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_F12);
    PeekMessage(&message, NULL, WM_USER, WM_USER, PM_NOREMOVE);

    g_mouseHook = SetWindowsHookEx(WH_MOUSE_LL, LowLevelMouseProc,
                                   GetModuleHandle(NULL), 0);
    if (!g_mouseHook) {
        UnregisterHotKey(NULL, HOTKEY_ID);
        return 1;
    }

    while (GetMessage(&message, NULL, 0, 0) > 0) {
        if (message.message == WM_HOTKEY && message.wParam == HOTKEY_ID)
            break;

        if (message.message == WM_MOUSEHOME_CENTER) {
            if (CenterCursorOnCurrentMonitor())
                g_lockUntil = GetTickCount64() + LOCK_DURATION_MS;
            g_centerPending = FALSE;
        }
    }

    UnhookWindowsHookEx(g_mouseHook);
    UnregisterHotKey(NULL, HOTKEY_ID);
    return 0;
}
