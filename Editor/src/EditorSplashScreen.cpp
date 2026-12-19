#include "EditorSplashScreen.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>

namespace Kite {

#ifdef _WIN32
    namespace {
        constexpr UINT_PTR kSplashTimerId = 1u;
        constexpr UINT kSplashTimerIntervalMs = 30u;
        constexpr UINT kMsgCloseSplash = WM_APP + 101u;
        constexpr int kSplashWidth = 760;
        constexpr int kSplashHeight = 430;

        std::wstring Utf8ToWide(std::string_view text) {
            if (text.empty()) return {};
            const int len = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
            if (len <= 0) return {};
            std::wstring out(static_cast<size_t>(len), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), len);
            return out;
        }

        void FillSolidRectRGB(HDC hdc, const RECT& rc, COLORREF color) {
            HBRUSH brush = CreateSolidBrush(color);
            FillRect(hdc, &rc, brush);
            DeleteObject(brush);
        }

        void DrawRoundedFilledRect(HDC hdc, int x, int y, int w, int h, int radius, COLORREF fill, COLORREF border) {
            HBRUSH brush = CreateSolidBrush(fill);
            HPEN pen = CreatePen(PS_SOLID, 1, border);
            HGDIOBJ oldBrush = SelectObject(hdc, brush);
            HGDIOBJ oldPen = SelectObject(hdc, pen);
            RoundRect(hdc, x, y, x + w, y + h, radius, radius);
            SelectObject(hdc, oldBrush);
            SelectObject(hdc, oldPen);
            DeleteObject(brush);
            DeleteObject(pen);
        }

        struct SplashPaintSnapshot {
            float DisplayedFraction = 0.0f;
            float TargetFraction = 0.0f;
            std::string ProjectLabel;
            std::string BackendLabel;
            std::string StageText;
            std::string DetailText;
            uint64_t CacheHits = 0;
            uint64_t Compiles = 0;
        };

        struct SplashWindowContext {
            EditorSplashScreen* Owner = nullptr;
            std::function<void(SplashPaintSnapshot&)> SnapshotFn;
            std::function<void()> TickAnimationFn;
        };

        void PaintSplash(HDC hdc, const RECT& clientRect, const SplashPaintSnapshot& snap) {
            const int w = clientRect.right - clientRect.left;
            const int h = clientRect.bottom - clientRect.top;

            // Matte Graphite startup surface. Warm amber is reserved for progress and focus.
            FillSolidRectRGB(hdc, clientRect, RGB(12, 12, 12));
            RECT accentLine{ 0, 0, w, 2 };
            FillSolidRectRGB(hdc, accentLine, RGB(216, 154, 60));

            {
                HPEN borderPen = CreatePen(PS_SOLID, 1, RGB(51, 51, 51));
                HGDIOBJ oldBrush = SelectObject(hdc, GetStockObject(NULL_BRUSH));
                HGDIOBJ oldPen = SelectObject(hdc, borderPen);
                Rectangle(hdc, 0, 0, w, h);
                SelectObject(hdc, oldBrush);
                SelectObject(hdc, oldPen);
                DeleteObject(borderPen);
            }

            // Left brand rail
            DrawRoundedFilledRect(hdc, 20, 20, 214, h - 40, 10, RGB(24, 24, 24), RGB(36, 36, 36));

            const int emblemCx = 127;
            const int emblemCy = 76;
            {
                DrawRoundedFilledRect(hdc, emblemCx - 36, emblemCy - 36, 72, 72, 14, RGB(32, 32, 32), RGB(216, 154, 60));

                POINT kiteOuter[4] = {
                    { emblemCx, emblemCy - 24 },
                    { emblemCx + 21, emblemCy - 2 },
                    { emblemCx, emblemCy + 25 },
                    { emblemCx - 21, emblemCy - 2 }
                };
                HBRUSH diamondBrush = CreateSolidBrush(RGB(216, 154, 60));
                HPEN diamondPen = CreatePen(PS_SOLID, 1, RGB(229, 169, 76));
                HGDIOBJ oldBrush = SelectObject(hdc, diamondBrush);
                HGDIOBJ oldPen = SelectObject(hdc, diamondPen);
                Polygon(hdc, kiteOuter, 4);
                SelectObject(hdc, oldBrush);
                SelectObject(hdc, oldPen);
                DeleteObject(diamondBrush);
                DeleteObject(diamondPen);
            }

            SetBkMode(hdc, TRANSPARENT);

            HFONT titleFont = CreateFontW(-25, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
            HFONT brandFont = CreateFontW(-18, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
            HFONT badgeFont = CreateFontW(-11, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
            HFONT subFont = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
            HFONT stageFont = CreateFontW(-14, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
            HFONT pctFont = CreateFontW(-22, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
            HFONT smallFont = CreateFontW(-10, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

            // Brand rail typography
            {
                HGDIOBJ oldFont = SelectObject(hdc, brandFont);
                SetTextColor(hdc, RGB(244, 244, 246));
                RECT titleRc{ 42, 142, 212, 170 };
                DrawTextW(hdc, L"KITE ENGINE", -1, &titleRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                SelectObject(hdc, oldFont);
            }
            {
                HGDIOBJ oldFont = SelectObject(hdc, badgeFont);
                SetTextColor(hdc, RGB(229, 169, 76));
                RECT editorRc{ 42, 171, 212, 194 };
                DrawTextW(hdc, L"EDITOR", -1, &editorRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                SelectObject(hdc, oldFont);
            }
            {
                HGDIOBJ oldFont = SelectObject(hdc, subFont);
                SetTextColor(hdc, RGB(145, 145, 145));
                RECT bodyRc{ 43, 226, 211, 292 };
                DrawTextW(hdc, L"Build, preview, and author\nyour world in one focused\ncreative workspace.", -1, &bodyRc,
                          DT_CENTER | DT_TOP | DT_WORDBREAK);
                SelectObject(hdc, oldFont);
            }
            {
                HGDIOBJ oldFont = SelectObject(hdc, smallFont);
                SetTextColor(hdc, RGB(92, 92, 92));
                RECT railRc{ 42, h - 56, 212, h - 34 };
                DrawTextW(hdc, L"KITE EDITOR  /  01", -1, &railRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                SelectObject(hdc, oldFont);
            }

            const int contentX = 264;
            const int contentW = w - contentX - 30;

            // Main title and project context
            {
                HGDIOBJ oldFont = SelectObject(hdc, titleFont);
                SetTextColor(hdc, RGB(244, 244, 246));
                RECT titleRc{ contentX, 30, w - 160, 64 };
                DrawTextW(hdc, L"Opening your workspace", -1, &titleRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                SelectObject(hdc, oldFont);
            }
            {
                std::string metaLine = "Project  /  " + (snap.ProjectLabel.empty() ? std::string("Untitled") : snap.ProjectLabel);
                const std::wstring wMeta = Utf8ToWide(metaLine);
                HGDIOBJ oldFont = SelectObject(hdc, subFont);
                SetTextColor(hdc, RGB(158, 158, 158));
                RECT metaRc{ contentX, 67, w - 160, 90 };
                DrawTextW(hdc, wMeta.c_str(), -1, &metaRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                SelectObject(hdc, oldFont);
            }

            // Startup context badge
            DrawRoundedFilledRect(hdc, w - 132, 38, 102, 24, 8, RGB(47, 38, 25), RGB(106, 78, 37));
            {
                HGDIOBJ oldFont = SelectObject(hdc, badgeFont);
                SetTextColor(hdc, RGB(229, 169, 76));
                RECT badgeRc{ w - 132, 38, w - 30, 62 };
                DrawTextW(hdc, L"STARTUP", -1, &badgeRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                SelectObject(hdc, oldFont);
            }

            // Progress section
            const float clampedFrac = std::clamp(snap.DisplayedFraction, 0.0f, 1.0f);
            const int pctInt = std::clamp(static_cast<int>(std::lround(clampedFrac * 100.0f)), 0, 100);
            wchar_t pctBuf[16]{};
            std::swprintf(pctBuf, 16, L"%d%%", pctInt);

            {
                HGDIOBJ oldFont = SelectObject(hdc, stageFont);
                SetTextColor(hdc, RGB(228, 228, 228));
                const std::wstring wStage = Utf8ToWide(snap.StageText);
                RECT stageRc{ contentX, 122, w - 130, 151 };
                DrawTextW(hdc, wStage.c_str(), -1, &stageRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                SelectObject(hdc, oldFont);

                oldFont = SelectObject(hdc, pctFont);
                SetTextColor(hdc, RGB(229, 169, 76));
                RECT pctRc{ w - 110, 117, w - 30, 153 };
                DrawTextW(hdc, pctBuf, -1, &pctRc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
                SelectObject(hdc, oldFont);
            }

            const int barX = contentX;
            const int barY = 160;
            const int barW = contentW;
            const int barH = 10;
            DrawRoundedFilledRect(hdc, barX, barY, barW, barH, 5, RGB(24, 24, 24), RGB(51, 51, 51));

            const int fillW = static_cast<int>(std::lround(static_cast<float>(barW - 2) * clampedFrac));
            if (fillW > 3) {
                RECT fill{ barX + 1, barY + 1, barX + 1 + fillW, barY + barH - 1 };
                FillSolidRectRGB(hdc, fill, RGB(216, 154, 60));
            }

            // Pipeline stage rail
            const int stageY = 214;
            const int stageStartX = contentX + 18;
            const int stageEndX = w - 58;
            const int stageGap = (stageEndX - stageStartX) / 4;
            {
                HPEN linePen = CreatePen(PS_SOLID, 2, RGB(51, 51, 51));
                HGDIOBJ oldPen = SelectObject(hdc, linePen);
                MoveToEx(hdc, stageStartX, stageY, nullptr);
                LineTo(hdc, stageEndX, stageY);
                SelectObject(hdc, oldPen);
                DeleteObject(linePen);
            }
            const wchar_t* stageLabels[] = { L"PROJECT", L"GRAPHICS", L"EDITOR UI", L"ASSETS", L"READY" };
            const int activeStage = std::clamp(static_cast<int>(clampedFrac * 5.0f), 0, 4);
            for (int i = 0; i < 5; ++i) {
                const int cx = stageStartX + stageGap * i;
                const bool complete = i < activeStage;
                const bool active = i == activeStage && clampedFrac < 1.0f;
                const COLORREF fill = (complete || active) ? RGB(216, 154, 60) : RGB(36, 36, 36);
                const COLORREF border = (complete || active) ? RGB(229, 169, 76) : RGB(80, 80, 80);
                HBRUSH brush = CreateSolidBrush(fill);
                HPEN pen = CreatePen(PS_SOLID, 1, border);
                HGDIOBJ oldBrush = SelectObject(hdc, brush);
                HGDIOBJ oldPen = SelectObject(hdc, pen);
                Ellipse(hdc, cx - 6, stageY - 6, cx + 6, stageY + 6);
                SelectObject(hdc, oldBrush);
                SelectObject(hdc, oldPen);
                DeleteObject(brush);
                DeleteObject(pen);
                HGDIOBJ oldFont = SelectObject(hdc, smallFont);
                SetTextColor(hdc, (complete || active) ? RGB(211, 211, 211) : RGB(92, 92, 92));
                RECT labelRc{ cx - 42, stageY + 14, cx + 42, stageY + 31 };
                DrawTextW(hdc, stageLabels[i], -1, &labelRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                SelectObject(hdc, oldFont);
            }

            // Current activity card
            DrawRoundedFilledRect(hdc, contentX, 278, contentW, 64, 8, RGB(24, 24, 24), RGB(36, 36, 36));
            {
                HBRUSH dotBrush = CreateSolidBrush(RGB(216, 154, 60));
                HPEN dotPen = CreatePen(PS_SOLID, 1, RGB(229, 169, 76));
                HGDIOBJ oldBrush = SelectObject(hdc, dotBrush);
                HGDIOBJ oldPen = SelectObject(hdc, dotPen);
                Ellipse(hdc, contentX + 18, 306, contentX + 26, 314);
                SelectObject(hdc, oldBrush);
                SelectObject(hdc, oldPen);
                DeleteObject(dotBrush);
                DeleteObject(dotPen);
            }
            {
                HGDIOBJ oldFont = SelectObject(hdc, subFont);
                SetTextColor(hdc, RGB(158, 158, 158));
                const std::wstring wDetail = Utf8ToWide(snap.DetailText);
                RECT detailRc{ contentX + 48, 290, w - 50, 330 };
                DrawTextW(hdc, wDetail.c_str(), -1, &detailRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                SelectObject(hdc, oldFont);
            }

            // Compact cache metrics
            if (snap.CacheHits > 0 || snap.Compiles > 0) {
                char statsBuf[128]{};
                std::snprintf(statsBuf, sizeof(statsBuf),
                              "SHADER CACHE   %llu cached   ·   %llu compiled",
                              static_cast<unsigned long long>(snap.CacheHits),
                              static_cast<unsigned long long>(snap.Compiles));
                const std::wstring wStats = Utf8ToWide(statsBuf);
                HGDIOBJ oldFont = SelectObject(hdc, badgeFont);
                SetTextColor(hdc, RGB(102, 102, 102));
                RECT statsRc{ contentX, 362, w - 30, 382 };
                DrawTextW(hdc, wStats.c_str(), -1, &statsRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                SelectObject(hdc, oldFont);
            }

            {
                HGDIOBJ oldFont = SelectObject(hdc, badgeFont);
                SetTextColor(hdc, RGB(88, 88, 88));
                RECT footerRc{ contentX, h - 28, w - 30, h - 10 };
                DrawTextW(hdc, L"KITE EDITOR  /  WORKSPACE INITIALIZATION", -1,
                          &footerRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                SelectObject(hdc, oldFont);
            }

            DeleteObject(titleFont);
            DeleteObject(brandFont);
            DeleteObject(badgeFont);
            DeleteObject(subFont);
            DeleteObject(stageFont);
            DeleteObject(pctFont);
            DeleteObject(smallFont);
        }

        LRESULT CALLBACK SplashWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
            auto* ctx = reinterpret_cast<SplashWindowContext*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            switch (msg) {
                case WM_CREATE: {
                    auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
                    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
                    return 0;
                }
                case WM_ERASEBKGND:
                    return 1;
                case WM_TIMER:
                    if (wParam == kSplashTimerId && ctx && ctx->TickAnimationFn) {
                        ctx->TickAnimationFn();
                        InvalidateRect(hwnd, nullptr, FALSE);
                    }
                    return 0;
                case kMsgCloseSplash:
                    DestroyWindow(hwnd);
                    return 0;
                case WM_PAINT: {
                    PAINTSTRUCT ps{};
                    HDC hdc = BeginPaint(hwnd, &ps);
                    RECT rc{};
                    GetClientRect(hwnd, &rc);
                    const int cw = rc.right - rc.left;
                    const int ch = rc.bottom - rc.top;
                    if (cw > 0 && ch > 0 && ctx && ctx->SnapshotFn) {
                        SplashPaintSnapshot snap{};
                        ctx->SnapshotFn(snap);
                        HDC memDC = CreateCompatibleDC(hdc);
                        HBITMAP memBmp = CreateCompatibleBitmap(hdc, cw, ch);
                        HGDIOBJ oldBmp = SelectObject(memDC, memBmp);
                        PaintSplash(memDC, rc, snap);
                        BitBlt(hdc, 0, 0, cw, ch, memDC, 0, 0, SRCCOPY);
                        SelectObject(memDC, oldBmp);
                        DeleteObject(memBmp);
                        DeleteDC(memDC);
                    }
                    EndPaint(hwnd, &ps);
                    return 0;
                }
                case WM_DESTROY:
                    KillTimer(hwnd, kSplashTimerId);
                    PostQuitMessage(0);
                    return 0;
                default:
                    return DefWindowProcW(hwnd, msg, wParam, lParam);
            }
        }
    } // namespace
#endif

    EditorSplashScreen::~EditorSplashScreen() {
        Close();
    }

    void EditorSplashScreen::Start(std::string_view projectName, std::string_view backendName) {
        if (m_Started.exchange(true)) {
            return;
        }
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_State = State{};
            m_State.ProjectLabel = std::string(projectName);
            m_State.BackendLabel = std::string(backendName);
            m_State.StageText = "Initializing Kite Editor...";
            m_State.DetailText = "Starting graphics backend & shader cache...";
        }

#ifdef _WIN32
        m_ThreadReady.store(false, std::memory_order_release);
        m_Thread = std::thread(&EditorSplashScreen::ThreadMain, this);

        std::unique_lock<std::mutex> lock(m_Mutex);
        m_ReadyCv.wait_for(lock, std::chrono::milliseconds(1500), [this]() {
            return m_ThreadReady.load(std::memory_order_acquire);
        });
#endif
    }

    void EditorSplashScreen::SetProgress(float fraction, std::string_view stageText, std::string_view detailText) {
        if (!m_Started.load(std::memory_order_acquire)) {
            return;
        }
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            const float clamped = std::clamp(fraction, 0.0f, 1.0f);
            m_State.TargetFraction = std::max(m_State.TargetFraction, clamped);
            if (!stageText.empty()) {
                m_State.StageText = std::string(stageText);
            }
            if (!detailText.empty()) {
                m_State.DetailText = std::string(detailText);
            }
        }
#ifdef _WIN32
        if (HWND hwnd = static_cast<HWND>(m_Hwnd)) {
            InvalidateRect(hwnd, nullptr, FALSE);
        }
#endif
    }

    void EditorSplashScreen::RecordShaderEvent(std::string_view shaderName, std::string_view entryPoint, bool cacheHit) {
        if (!m_Started.load(std::memory_order_acquire)) {
            return;
        }
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (cacheHit) {
            ++m_State.CacheHitCount;
        } else {
            ++m_State.CompiledCount;
        }
        std::string detail = cacheHit ? "Loaded cached shader: " : "Compiled shader: ";
        detail.append(shaderName);
        if (!entryPoint.empty()) {
            detail.append(" (");
            detail.append(entryPoint);
            detail.push_back(')');
        }
        m_State.DetailText = std::move(detail);
    }

    void EditorSplashScreen::Close() {
        if (!m_Started.exchange(false)) {
            return;
        }
#ifdef _WIN32
        HWND hwndToClose = nullptr;
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_State.Closing = true;
            hwndToClose = static_cast<HWND>(m_Hwnd);
        }
        if (hwndToClose) {
            PostMessageW(hwndToClose, kMsgCloseSplash, 0, 0);
        }
        if (m_Thread.joinable()) {
            m_Thread.join();
        }
        m_Hwnd = nullptr;
#endif
    }

    void EditorSplashScreen::ThreadMain() {
#ifdef _WIN32
        const HINSTANCE hInst = GetModuleHandleW(nullptr);
        constexpr const wchar_t* kClassName = L"KiteEditorStartupSplashClass";

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_DROPSHADOW;
        wc.lpfnWndProc = SplashWndProc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorA(nullptr, IDC_APPSTARTING);
        wc.lpszClassName = kClassName;
        RegisterClassExW(&wc);

        SplashWindowContext ctx{};
        ctx.Owner = this;
        ctx.SnapshotFn = [this](SplashPaintSnapshot& outSnap) {
            std::lock_guard<std::mutex> lock(m_Mutex);
            outSnap.DisplayedFraction = m_State.DisplayedFraction;
            outSnap.TargetFraction = m_State.TargetFraction;
            outSnap.ProjectLabel = m_State.ProjectLabel;
            outSnap.BackendLabel = m_State.BackendLabel;
            outSnap.StageText = m_State.StageText;
            outSnap.DetailText = m_State.DetailText;
            outSnap.CacheHits = m_State.CacheHitCount;
            outSnap.Compiles = m_State.CompiledCount;
        };
        ctx.TickAnimationFn = [this]() {
            std::lock_guard<std::mutex> lock(m_Mutex);
            const float diff = m_State.TargetFraction - m_State.DisplayedFraction;
            if (diff > 0.002f) {
                m_State.DisplayedFraction += std::max(0.004f, diff * 0.25f);
                if (m_State.DisplayedFraction > m_State.TargetFraction) {
                    m_State.DisplayedFraction = m_State.TargetFraction;
                }
            } else {
                m_State.DisplayedFraction = m_State.TargetFraction;
            }
        };

        const int screenW = GetSystemMetrics(SM_CXSCREEN);
        const int screenH = GetSystemMetrics(SM_CYSCREEN);
        const int posX = std::max(0, (screenW - kSplashWidth) / 2);
        const int posY = std::max(0, (screenH - kSplashHeight) / 2);

        HWND hwnd = CreateWindowExW(
            WS_EX_APPWINDOW,
            kClassName,
            L"Kite Engine Editor",
            WS_POPUP | WS_VISIBLE,
            posX, posY, kSplashWidth, kSplashHeight,
            nullptr, nullptr, hInst, &ctx);

        if (hwnd) {
            if (HMODULE dwmapi = LoadLibraryA("dwmapi.dll")) {
                using PFN_DwmSetWindowAttribute = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
                auto setAttr = reinterpret_cast<PFN_DwmSetWindowAttribute>(
                    GetProcAddress(dwmapi, "DwmSetWindowAttribute"));
                if (setAttr) {
                    constexpr DWORD kDwmwaWindowCornerPreference = 33;
                    constexpr DWORD kDwmwcpRound = 2;
                    const DWORD pref = kDwmwcpRound;
                    setAttr(hwnd, kDwmwaWindowCornerPreference, &pref, sizeof(pref));
                }
                FreeLibrary(dwmapi);
            }

            {
                std::lock_guard<std::mutex> lock(m_Mutex);
                m_Hwnd = hwnd;
            }
            ShowWindow(hwnd, SW_SHOWNORMAL);
            UpdateWindow(hwnd);
            SetTimer(hwnd, kSplashTimerId, kSplashTimerIntervalMs, nullptr);
        }

        m_ThreadReady.store(true, std::memory_order_release);
        m_ReadyCv.notify_all();

        if (!hwnd) {
            UnregisterClassW(kClassName, hInst);
            return;
        }

        bool alreadyClosing = false;
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            alreadyClosing = m_State.Closing;
        }
        if (alreadyClosing) {
            DestroyWindow(hwnd);
        }

        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_Hwnd = nullptr;
        }
        UnregisterClassW(kClassName, hInst);
#endif
    }

} // namespace Kite
