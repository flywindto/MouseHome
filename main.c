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

typedef enum {
    STATE_LISTENING = 0,
    STATE_CENTER_PENDING,
    STATE_LOCKED
} MOUSEHOME_STATE;

static HHOOK g_mouseHook = NULL;
static DWORD g_threadId = 0;
static MOUSEHOME_STATE g_state = STATE_LISTENING;
static ULONGLONG g_unlockAt = 0;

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

static BOOL IsButtonRelease(WPARAM message)
{
    return message == WM_LBUTTONUP ||
           message == WM_RBUTTONUP ||
           message == WM_MBUTTONUP ||
           message == WM_XBUTTONUP;
}

/* Move the pointer using SendInput. Its injected event is explicitly
   distinguishable from physical mouse input in the low-level hook. */
static BOOL MoveCursorToMonitorCenter(void)
{
    POINT cursor;
    HMONITOR monitor;
    MONITORINFO info;
    INPUT input;
    LONG virtualLeft, virtualTop, virtualWidth, virtualHeight;
    LONG targetX, targetY;
    DWORD absoluteX, absoluteY;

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

    absoluteX = (DWORD)(((targetX - virtualLeft) * 65535LL) /
                        (virtualWidth - 1));
    absoluteY = (DWORD)(((targetY - virtualTop) * 65535LL) /
                        (virtualHeight - 1));

    ZeroMemory(&input, sizeof(input));
    input.type = INPUT_MOUSE;
    input.mi.dx = (LONG)absoluteX;
    input.mi.dy = (LONG)absoluteY;
    input.mi.dwFlags = MOUSEEVENTF_MOVE |
                       MOUSEEVENTF_ABSOLUTE |
                       MOUSEEVENTF_VIRTUALDESK;

    return SendInput(1, &input, sizeof(input)) == 1;
}

static void BeginTakeover(void)
{
    /* State changes FIRST: physical mouse input is blocked immediately. */
    g_state = STATE_CENTER_PENDING;
    ResetGesture();

    /* The message thread performs the programmatic centering operation. */
    if (!PostThreadMessage(g_threadId, WM_MOUSEHOME_CENTER, 0, 0)) {
        /* Fail safe: do not leave the user's mouse permanently locked. */
        g_state = STATE_LISTENING;
        ResetGesture();
    }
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
        double previousLength =
            sqrt(g_prevVX * g_prevVX + g_prevVY * g_prevVY);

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
        BeginTakeover();
    }
}

static LRESULT CALLBACK LowLevelMouseProc(int code, WPARAM wParam,
                                           LPARAM lParam)
{
    if (code == HC_ACTION) {
        const MSLLHOOKSTRUCT *eventInfo =
            (const MSLLHOOKSTRUCT *)lParam;
        ULONGLONG now = GetTickCount64();

        /* Program-generated SendInput event: allow it through the lock. */
        if (eventInfo->flags & LLMHF_INJECTED)
            return CallNextHookEx(g_mouseHook, code, wParam, lParam);

        /* Complete the one-second lock, measured from successful centering. */
        if (g_state == STATE_LOCKED && now >= g_unlockAt) {
            g_state = STATE_LISTENING;
            ResetGesture();
        }

        /* Strict takeover: block physical mouse input while centering
           and throughout the one-second hold. Let button-up events through
           so a button held at trigger time cannot remain logically stuck. */
        if (g_state == STATE_CENTER_PENDING || g_state == STATE_LOCKED) {
            if (IsButtonRelease(wParam))
                return CallNextHookEx(g_mouseHook, code, wParam, lParam);
            return 1;
        }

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

    /* Keyboard emergency exit remains available during mouse takeover. */
    RegisterHotKey(NULL, HOTKEY_ID,
                   MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_F12);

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
            if (MoveCursorToMonitorCenter()) {
                /* Start the one-second timer ONLY after centering succeeds. */
                g_unlockAt = GetTickCount64() + LOCK_DURATION_MS;
                g_state = STATE_LOCKED;
            } else {
                /* Centering failed: immediately return control to the user. */
                g_state = STATE_LISTENING;
                ResetGesture();
            }
        }
    }

    UnhookWindowsHookEx(g_mouseHook);
    UnregisterHotKey(NULL, HOTKEY_ID);
    return 0;
}
