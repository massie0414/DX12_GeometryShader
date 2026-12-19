// =============================================================================
// main.cpp : エントリーポイントとウィンドウ処理
// =============================================================================
#include <windows.h>
#include <imm.h>      // ImmAssociateContextEx
#include <windowsx.h> // GET_X_LPARAM / GET_Y_LPARAM

#include <cstdlib>
#include <exception>
#include <stdexcept>
#include <string>
#include <string_view>

#if defined(_DEBUG)
#include <dxgi1_3.h>
#include <dxgidebug.h>
#include <wrl/client.h>
#endif

#include "ParticleApp.h"

namespace
{
    constexpr wchar_t kWindowClassName[]   = L"DX12GeometryShaderSample";
    constexpr int     kInitialClientWidth  = 1280;
    constexpr int     kInitialClientHeight = 720;

    void ShowErrorMessage(HWND hwnd, const char* utf8Message)
    {
        // 例外メッセージ（UTF-8）を UTF-16 に変換して表示する
        const int    length = MultiByteToWideChar(CP_UTF8, 0, utf8Message, -1, nullptr, 0);
        std::wstring message(static_cast<size_t>(length > 0 ? length : 1), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, utf8Message, -1, message.data(), length);
        MessageBoxW(hwnd, message.c_str(), L"エラー", MB_OK | MB_ICONERROR);
    }

    LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
    {
        auto* app = reinterpret_cast<ParticleApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

        // ウィンドウプロシージャの外（OS 側）へ例外を投げないよう、ここで受け止める
        try
        {
            switch (message)
            {
            case WM_CREATE:
            {
                // CreateWindowExW の最後の引数で渡した ParticleApp* を覚えておく
                const auto* createStruct = reinterpret_cast<const CREATESTRUCTW*>(lParam);
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(createStruct->lpCreateParams));
                return 0;
            }

            case WM_SIZE:
                if (app)
                {
                    app->OnResize(LOWORD(lParam), HIWORD(lParam));
                }
                return 0;

            case WM_GETMINMAXINFO:
                reinterpret_cast<MINMAXINFO*>(lParam)->ptMinTrackSize = { 320, 240 };
                return 0;

            case WM_KEYDOWN:
                if (wParam == VK_ESCAPE)
                {
                    DestroyWindow(hwnd);
                }
                else if (app)
                {
                    const bool isRepeat = (lParam & (1 << 30)) != 0; // 直前もキーが押されていたか
                    app->OnKeyDown(wParam, isRepeat);
                }
                return 0;

            case WM_LBUTTONDOWN:
                SetCapture(hwnd); // ウィンドウの外までドラッグしてもマウスを追いかける
                if (app)
                {
                    app->OnMouseDown(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
                }
                return 0;

            case WM_LBUTTONUP:
                ReleaseCapture(); // → WM_CAPTURECHANGED でドラッグ終了
                return 0;

            case WM_CAPTURECHANGED:
                if (app)
                {
                    app->OnMouseUp();
                }
                return 0;

            case WM_MOUSEMOVE:
                if (app)
                {
                    app->OnMouseMove(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
                }
                return 0;

            case WM_MOUSEWHEEL:
                if (app)
                {
                    app->OnMouseWheel(GET_WHEEL_DELTA_WPARAM(wParam));
                }
                return 0;

            case WM_DESTROY:
                PostQuitMessage(0);
                return 0;

            default:
                break;
            }
        }
        catch (const std::exception& e)
        {
            ShowErrorMessage(hwnd, e.what());
            PostQuitMessage(EXIT_FAILURE);
            return 0;
        }

        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
} // namespace

int WINAPI wWinMain(_In_ HINSTANCE hInstance, _In_opt_ HINSTANCE, _In_ LPWSTR commandLine, _In_ int showCommand)
{
    // 高 DPI ディスプレイでぼやけないよう、モニターごとの DPI に対応する
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    // 「--warp」を付けて起動すると、GPU の代わりにソフトウェア実装 (WARP) で描画する
    const bool useWarp = std::wstring_view(commandLine).find(L"--warp") != std::wstring_view::npos;

    int exitCode = EXIT_SUCCESS;
    {
        ParticleApp app;
        HWND        hwnd = nullptr;
        try
        {
            WNDCLASSEXW windowClass{};
            windowClass.cbSize        = sizeof(windowClass);
            windowClass.style         = CS_HREDRAW | CS_VREDRAW;
            windowClass.lpfnWndProc   = WindowProc;
            windowClass.hInstance     = hInstance;
            windowClass.hIcon         = LoadIconW(nullptr, IDI_APPLICATION);
            windowClass.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
            windowClass.lpszClassName = kWindowClassName;
            if (!RegisterClassExW(&windowClass))
            {
                throw std::runtime_error("RegisterClassExW に失敗しました");
            }

            // クライアント領域が kInitialClientWidth x kInitialClientHeight になるようにウィンドウサイズを決める
            const DWORD style = WS_OVERLAPPEDWINDOW;
            RECT        rect  = { 0, 0, kInitialClientWidth, kInitialClientHeight };
            AdjustWindowRectExForDpi(&rect, style, FALSE, 0, GetDpiForSystem());

            hwnd = CreateWindowExW(0, kWindowClassName, L"DX12 Geometry Shader", style, CW_USEDEFAULT, CW_USEDEFAULT,
                                   rect.right - rect.left, rect.bottom - rect.top, nullptr, nullptr, hInstance, &app);
            if (!hwnd)
            {
                throw std::runtime_error("CreateWindowExW に失敗しました");
            }

            // 日本語入力 (IME) がオンだと G や W などのキーがアプリに届かないので、このウィンドウでは IME を使わない
            ImmAssociateContextEx(hwnd, nullptr, 0);

            RECT client{};
            GetClientRect(hwnd, &client);
            app.Initialize(hwnd, static_cast<UINT>(client.right - client.left),
                           static_cast<UINT>(client.bottom - client.top), useWarp);

            ShowWindow(hwnd, showCommand);

            // メッセージループ : 処理するメッセージがないときに 1 フレーム描画する
            MSG msg{};
            while (msg.message != WM_QUIT)
            {
                if (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
                {
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
                else
                {
                    app.Tick();
                }
            }
            exitCode = static_cast<int>(msg.wParam);
        }
        catch (const std::exception& e)
        {
            ShowErrorMessage(hwnd, e.what());
            exitCode = EXIT_FAILURE;
        }

        if (hwnd && IsWindow(hwnd))
        {
            DestroyWindow(hwnd);
        }
    } // ここで app のデストラクターが GPU の処理完了を待ってからリソースを解放する

#if defined(_DEBUG)
    // 解放し忘れた DXGI / Direct3D 12 オブジェクトがあれば、出力ウィンドウに一覧が表示される
    Microsoft::WRL::ComPtr<IDXGIDebug1> dxgiDebug;
    if (SUCCEEDED(DXGIGetDebugInterface1(0, IID_PPV_ARGS(&dxgiDebug))))
    {
        dxgiDebug->ReportLiveObjects(
            DXGI_DEBUG_ALL, static_cast<DXGI_DEBUG_RLO_FLAGS>(DXGI_DEBUG_RLO_SUMMARY | DXGI_DEBUG_RLO_IGNORE_INTERNAL));
    }
#endif

    return exitCode;
}
