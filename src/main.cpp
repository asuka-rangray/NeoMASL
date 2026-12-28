#include "Window/window.h"
#include "Window/theme.h"
#include "Application/playback.h"
#include "Application/playback_clock.h"
#include "Window/player_menu.h"
#include "Audio/player_volume.h"
#include "Window/window_settings.h"
#include <shellapi.h>

using namespace std;

int WINAPI wWinMain(HINSTANCE h, HINSTANCE, PWSTR args, int)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    root = Path(path).parent_path();
    folder = root.parent_path().parent_path() / L"data";
    if (fs::is_directory(root / L"data"))
        folder = root / L"data";
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    settingsFile = root / L"NeoMASL.ini";
    ui::settings(false);
    manageVolume = true;
    WNDCLASSEXW wc{sizeof(wc)};
    wc.hIcon = LoadIconW(h, MAKEINTRESOURCEW(101));
    wc.hIconSm = (HICON)LoadImageW(h, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                   GetSystemMetrics(SM_CYSMICON), LR_SHARED);
    wc.style = CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = proc;
    wc.hInstance = h;
    wc.lpszClassName = L"NeoMASLPlayer";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassExW(&wc);
    HMENU menu = ui::bar = ui::build();
    UINT dpi = GetDpiForSystem();
    HWND w = CreateWindowW(wc.lpszClassName, L"NeoMASL", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                           MulDiv(980, dpi, 96), MulDiv(680, dpi, 96), nullptr, menu, h, nullptr);
    if (!w)
        return 1;
    theme::title(w);
    showPlayerWindow(w);
    if (ui::full)
    {
        ui::full = false;
        ui::toggleFull(w);
    }
    DragAcceptFiles(w, TRUE);
    int argc = 0;
    auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc > 1)
        openPath(w, argv[1]);
    LocalFree(argv);
    MSG m;
    // Keep WM_TIMER as a fallback during modal loops and on older Windows.
    HANDLE deadline = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                             TIMER_MODIFY_STATE | SYNCHRONIZE);
    for (;;)
    {
        auto event = nextPlaybackEvent(deadline, m);
        if (event == PlaybackEvent::Quit)
            break;
        if (event == PlaybackEvent::Retry)
            continue;
        if (event == PlaybackEvent::Due)
        {
            SendMessageW(w, WM_TIMER, 1, 0);
            UpdateWindow(w);
            continue;
        }
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    if (deadline)
        CloseHandle(deadline);
    return 0;
}
