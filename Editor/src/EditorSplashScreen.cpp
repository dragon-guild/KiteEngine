// Copyright 2026 Nguyen Phong (phong-nn) <nguyenphong0210pt@gmail.com>
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include "EditorSplashScreen.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objidl.h>
#include <algorithm>
namespace Gdiplus {
    using std::min;
    using std::max;
}
#include <gdiplus.h>
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdiplus.lib")
#endif

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace Kite {

#ifdef _WIN32
    namespace {
        constexpr UINT_PTR kSplashTimerId = 1u;
        constexpr UINT kSplashTimerIntervalMs = 30u;
        constexpr UINT kMsgCloseSplash = WM_APP + 101u;
        constexpr float kLogicalWidth = 720.0f;
        constexpr float kLogicalHeight = 400.0f;

        std::wstring Utf8ToWide(std::string_view text) {
            if (text.empty()) return {};
            const int len = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
            if (len <= 0) return {};
            std::wstring out(static_cast<size_t>(len), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), len);
            return out;
        }

        std::wstring ToUpperWide(const std::wstring& s) {
            std::wstring out = s;
            for (wchar_t& ch : out) {
                if (ch >= L'a' && ch <= L'z') {
                    ch = static_cast<wchar_t>(ch - L'a' + L'A');
                }
            }
            return out;
        }

        float QuerySystemDpiScale() {
            float dpi = 96.0f;
            if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
                using PFN_GetDpiForSystem = UINT(WINAPI*)();
                auto fn = reinterpret_cast<PFN_GetDpiForSystem>(GetProcAddress(user32, "GetDpiForSystem"));
                if (fn) {
                    const UINT sysDpi = fn();
                    if (sysDpi >= 96u && sysDpi <= 480u) {
                        dpi = static_cast<float>(sysDpi);
                    }
                }
            }
            return std::clamp(dpi / 96.0f, 1.0f, 2.5f);
        }

        std::filesystem::path ResolveSplashBackgroundPath() {
            wchar_t exeBuf[MAX_PATH * 2]{};
            const DWORD len = GetModuleFileNameW(nullptr, exeBuf, static_cast<DWORD>(std::size(exeBuf)));
            std::filesystem::path exeDir;
            if (len > 0 && len < std::size(exeBuf)) {
                exeDir = std::filesystem::path(exeBuf).parent_path();
            }

            std::error_code ec;
            const std::filesystem::path candidates[] = {
                exeDir.empty() ? std::filesystem::path{} : (exeDir / L"Resources" / L"Branding" / L"splash_bg.png"),
                exeDir.empty() ? std::filesystem::path{} : (exeDir / L".." / L".." / L"Editor" / L"Resources" / L"Branding" / L"splash_bg.png"),
                std::filesystem::path(L"Editor") / L"Resources" / L"Branding" / L"splash_bg.png",
            };
            for (const auto& candidate : candidates) {
                if (!candidate.empty() && std::filesystem::is_regular_file(candidate, ec)) {
                    return candidate;
                }
            }
            return {};
        }

        void AddRoundedRectPath(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
            const float d = std::min({ r * 2.0f, w, h });
            if (d <= 0.0f) {
                path.AddRectangle(Gdiplus::RectF(x, y, w, h));
                return;
            }
            path.AddArc(x, y, d, d, 180.0f, 90.0f);
            path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
            path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
            path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
            path.CloseFigure();
        }

        void DrawKiteVectorLogo(Gdiplus::Graphics& g, float originX, float originY, float logoSize) {
            struct KiteQuad {
                float InX, InY;
                float StartX, StartY;
                float CtrlX, CtrlY;
                float EndX, EndY;
                Gdiplus::Color Color;
            };

            // Exact CW-wound normalized coordinates from kite_logo.svg (k = 0.05, gap = 0.024)
            const KiteQuad kQuads[4] = {
                { 0.497070f, 0.383516f, 0.171289f, 0.195430f, 0.428203f, 0.161875f, 0.673359f, 0.078125f, Gdiplus::Color(255, 232, 232, 232) },
                { 0.523555f, 0.398828f, 0.699844f, 0.093398f, 0.749883f, 0.347617f, 0.849297f, 0.586875f, Gdiplus::Color(255, 232, 175,  85) },
                { 0.481758f, 0.410000f, 0.195078f, 0.906602f, 0.207266f, 0.560508f, 0.150703f, 0.218867f, Gdiplus::Color(255, 216, 154,  60) },
                { 0.508242f, 0.425312f, 0.839297f, 0.616445f, 0.515156f, 0.738281f, 0.221562f, 0.921875f, Gdiplus::Color(255, 189, 189, 189) },
            };

            constexpr int kSteps = 12;
            Gdiplus::PointF pts[kSteps + 2];
            for (const KiteQuad& q : kQuads) {
                pts[0] = Gdiplus::PointF(originX + q.InX * logoSize, originY + q.InY * logoSize);
                for (int i = 0; i <= kSteps; ++i) {
                    const float t = static_cast<float>(i) / static_cast<float>(kSteps);
                    const float mt = 1.0f - t;
                    const float x = mt * mt * q.StartX + 2.0f * mt * t * q.CtrlX + t * t * q.EndX;
                    const float y = mt * mt * q.StartY + 2.0f * mt * t * q.CtrlY + t * t * q.EndY;
                    pts[i + 1] = Gdiplus::PointF(originX + x * logoSize, originY + y * logoSize);
                }
                Gdiplus::GraphicsPath quadPath;
                quadPath.AddPolygon(pts, kSteps + 2);
                Gdiplus::SolidBrush brush(q.Color);
                g.FillPath(&brush, &quadPath);
            }
        }

        void DrawProceduralFallbackBackground(Gdiplus::Graphics& g, float w, float h) {
            // Neutral Matte Graphite vertical gradient
            Gdiplus::LinearGradientBrush bgBrush(
                Gdiplus::PointF(0.0f, 0.0f),
                Gdiplus::PointF(w, h),
                Gdiplus::Color(255, 18, 18, 21),
                Gdiplus::Color(255, 9, 9, 11));
            g.FillRectangle(&bgBrush, 0.0f, 0.0f, w, h);

            // Subtle warm amber volumetric glow from upper-right
            Gdiplus::GraphicsPath glowPath;
            glowPath.AddEllipse(w * 0.36f, -h * 0.55f, w * 0.95f, h * 1.45f);
            Gdiplus::PathGradientBrush pgb(&glowPath);
            pgb.SetCenterPoint(Gdiplus::PointF(w * 0.88f, h * 0.14f));
            pgb.SetCenterColor(Gdiplus::Color(72, 229, 169, 76));
            Gdiplus::Color surroundCols[1] = { Gdiplus::Color(0, 14, 14, 16) };
            int count = 1;
            pgb.SetSurroundColors(surroundCols, &count);
            g.FillPath(&pgb, &glowPath);

            // Architectural diagonal light shaft hint
            Gdiplus::PointF shaft[4] = {
                Gdiplus::PointF(w * 0.62f, 0.0f),
                Gdiplus::PointF(w * 0.96f, 0.0f),
                Gdiplus::PointF(w * 0.52f, h),
                Gdiplus::PointF(w * 0.28f, h),
            };
            Gdiplus::LinearGradientBrush shaftBrush(
                Gdiplus::PointF(w * 0.82f, 0.0f),
                Gdiplus::PointF(w * 0.42f, h),
                Gdiplus::Color(26, 229, 169, 76),
                Gdiplus::Color(0, 229, 169, 76));
            g.FillPolygon(&shaftBrush, shaft, 4);
        }

        void DrawHeroBackground(Gdiplus::Graphics& g, Gdiplus::Bitmap* hero, float w, float h) {
            if (!hero || hero->GetLastStatus() != Gdiplus::Ok) {
                DrawProceduralFallbackBackground(g, w, h);
                return;
            }
            const float sw = static_cast<float>(hero->GetWidth());
            const float sh = static_cast<float>(hero->GetHeight());
            if (sw <= 1.0f || sh <= 1.0f) {
                DrawProceduralFallbackBackground(g, w, h);
                return;
            }

            // Aspect-fill crop onto logical canvas
            const float targetRatio = w / h;
            const float srcRatio = sw / sh;
            float srcX = 0.0f, srcY = 0.0f, srcW = sw, srcH = sh;
            if (srcRatio > targetRatio) {
                srcW = sh * targetRatio;
                srcX = (sw - srcW) * 0.5f;
            } else {
                srcH = sw / targetRatio;
                srcY = (sh - srcH) * 0.5f;
            }
            g.DrawImage(hero,
                        Gdiplus::RectF(0.0f, 0.0f, w, h),
                        srcX, srcY, srcW, srcH,
                        Gdiplus::UnitPixel);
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
            std::unique_ptr<Gdiplus::Bitmap> HeroBitmap;
            float DpiScale = 1.0f;
            int FadeAlpha = 88;
            std::function<void(SplashPaintSnapshot&)> SnapshotFn;
            std::function<void()> TickAnimationFn;
        };

        void PaintSplash(HDC hdc, int clientW, int clientH, const SplashWindowContext& ctx, const SplashPaintSnapshot& snap) {
            Gdiplus::Graphics g(hdc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
            g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
            g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);

            const float dpi = ctx.DpiScale > 0.0f ? ctx.DpiScale : 1.0f;
            g.ScaleTransform(dpi, dpi);

            const float w = static_cast<float>(clientW) / dpi;
            const float h = static_cast<float>(clientH) / dpi;

            // 1. Full-bleed hero artwork (or procedural atmospheric fallback)
            DrawHeroBackground(g, ctx.HeroBitmap.get(), w, h);

            // 2. Left vignette scrim for crisp white typography readability
            // Match brush endpoints to FillRectangle and use TileFlipX so DPI rounding
            // never wraps alpha=0 back to alpha=196 (GDI+ LinearGradientBrush ignores Clamp).
            {
                constexpr float kLeftScrimW = 520.0f;
                Gdiplus::LinearGradientBrush leftScrim(
                    Gdiplus::PointF(0.0f, 0.0f),
                    Gdiplus::PointF(kLeftScrimW, 0.0f),
                    Gdiplus::Color(196, 10, 10, 12),
                    Gdiplus::Color(0, 10, 10, 12));
                leftScrim.SetWrapMode(Gdiplus::WrapModeTileFlipX);
                Gdiplus::Color colors[3] = {
                    Gdiplus::Color(196, 10, 10, 12),
                    Gdiplus::Color(105, 10, 10, 12),
                    Gdiplus::Color(0, 10, 10, 12),
                };
                Gdiplus::REAL positions[3] = { 0.0f, 0.48f, 1.0f };
                leftScrim.SetInterpolationColors(colors, positions, 3);
                g.FillRectangle(&leftScrim, 0.0f, 0.0f, kLeftScrimW, h);
            }

            // 3. Bottom editorial scrim for loading footer
            {
                Gdiplus::LinearGradientBrush botScrim(
                    Gdiplus::PointF(0.0f, 168.0f),
                    Gdiplus::PointF(0.0f, h),
                    Gdiplus::Color(0, 9, 9, 11),
                    Gdiplus::Color(250, 9, 9, 11));
                botScrim.SetWrapMode(Gdiplus::WrapModeTileFlipY);
                Gdiplus::Color colors[3] = {
                    Gdiplus::Color(0, 9, 9, 11),
                    Gdiplus::Color(212, 9, 9, 11),
                    Gdiplus::Color(250, 9, 9, 11),
                };
                Gdiplus::REAL positions[3] = { 0.0f, 0.60f, 1.0f };
                botScrim.SetInterpolationColors(colors, positions, 3);
                g.FillRectangle(&botScrim, 0.0f, 168.0f, w, h - 168.0f);
            }

            // Shared typography resources (always HotkeyPrefixNone so '&' never renders as '_')
            Gdiplus::FontFamily segoeFamily(L"Segoe UI");
            const Gdiplus::FontFamily* fam = (segoeFamily.GetLastStatus() == Gdiplus::Ok)
                ? &segoeFamily
                : Gdiplus::FontFamily::GenericSansSerif();

            Gdiplus::Font titleBold(fam, 34.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::Font titleLight(fam, 34.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::Font metaFont(fam, 11.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::Font metaBoldFont(fam, 11.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::Font badgeFont(fam, 10.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::Font stageFont(fam, 13.5f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::Font detailFont(fam, 11.5f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::Font pctFont(fam, 24.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

            Gdiplus::StringFormat fmtTypo(Gdiplus::StringFormat::GenericTypographic());
            fmtTypo.SetHotkeyPrefix(Gdiplus::HotkeyPrefixNone);
            fmtTypo.SetFormatFlags(fmtTypo.GetFormatFlags() | Gdiplus::StringFormatFlagsNoWrap);
            fmtTypo.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);

            Gdiplus::StringFormat fmtCenter;
            fmtCenter.SetHotkeyPrefix(Gdiplus::HotkeyPrefixNone);
            fmtCenter.SetAlignment(Gdiplus::StringAlignmentCenter);
            fmtCenter.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            fmtCenter.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

            Gdiplus::StringFormat fmtRight;
            fmtRight.SetHotkeyPrefix(Gdiplus::HotkeyPrefixNone);
            fmtRight.SetAlignment(Gdiplus::StringAlignmentFar);
            fmtRight.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            fmtRight.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

            // 4. Top-right translucent backend glass pill
            if (!snap.BackendLabel.empty()) {
                const std::wstring backendUpper = ToUpperWide(Utf8ToWide(snap.BackendLabel));
                Gdiplus::RectF measured{};
                g.MeasureString(backendUpper.c_str(), -1, &badgeFont, Gdiplus::PointF(0.0f, 0.0f), &fmtTypo, &measured);
                const float pillW = std::clamp(measured.Width + 40.0f, 102.0f, 180.0f);
                const float pillH = 26.0f;
                const float pillX = w - 28.0f - pillW;
                const float pillY = 24.0f;

                Gdiplus::GraphicsPath pillPath;
                AddRoundedRectPath(pillPath, pillX, pillY, pillW, pillH, pillH * 0.5f);
                Gdiplus::SolidBrush pillFill(Gdiplus::Color(168, 16, 16, 18));
                Gdiplus::Pen pillBorder(Gdiplus::Color(96, 229, 169, 76), 1.0f);
                g.FillPath(&pillFill, &pillPath);
                g.DrawPath(&pillBorder, &pillPath);

                // Amber status dot + soft glow
                const float dotCx = pillX + 15.0f;
                const float dotCy = pillY + pillH * 0.5f;
                Gdiplus::SolidBrush dotHalo(Gdiplus::Color(46, 229, 169, 76));
                Gdiplus::SolidBrush dotCore(Gdiplus::Color(255, 229, 169, 76));
                g.FillEllipse(&dotHalo, dotCx - 6.0f, dotCy - 6.0f, 12.0f, 12.0f);
                g.FillEllipse(&dotCore, dotCx - 3.0f, dotCy - 3.0f, 6.0f, 6.0f);

                Gdiplus::SolidBrush badgeTextBrush(Gdiplus::Color(246, 238, 224, 198));
                Gdiplus::RectF textRc(pillX + 24.0f, pillY, pillW - 34.0f, pillH);
                g.DrawString(backendUpper.c_str(), -1, &badgeFont, textRc, &fmtCenter, &badgeTextBrush);
            }

            // 5. Hero brand lockup (exact concave 4-quadrant vector kite + KiteEngine wordmark)
            DrawKiteVectorLogo(g, 38.0f, 134.0f, 60.0f);

            const float wordX = 114.0f;
            const float wordY = 135.0f;
            Gdiplus::RectF kiteBounds{};
            g.MeasureString(L"Kite", -1, &titleBold, Gdiplus::PointF(0.0f, 0.0f), &fmtTypo, &kiteBounds);

            Gdiplus::SolidBrush whiteBrush(Gdiplus::Color(255, 245, 245, 247));
            Gdiplus::SolidBrush silverBrush(Gdiplus::Color(255, 182, 182, 190));
            g.DrawString(L"Kite", -1, &titleBold, Gdiplus::PointF(wordX, wordY), &fmtTypo, &whiteBrush);
            g.DrawString(L"Engine", -1, &titleLight, Gdiplus::PointF(wordX + kiteBounds.Width + 1.0f, wordY), &fmtTypo, &silverBrush);

            // Subtitle: EDITOR  ·  PROJECT  /  <ProjectName>
            const std::wstring subPrefix = L"EDITOR  \x00B7  PROJECT  /  ";
            const std::wstring projWide = Utf8ToWide(snap.ProjectLabel.empty() ? std::string("Untitled") : snap.ProjectLabel);
            Gdiplus::RectF prefixBounds{};
            g.MeasureString(subPrefix.c_str(), -1, &metaFont, Gdiplus::PointF(0.0f, 0.0f), &fmtTypo, &prefixBounds);

            const float subX = 116.0f;
            const float subY = 181.0f;
            Gdiplus::SolidBrush subMutedBrush(Gdiplus::Color(240, 154, 154, 164));
            Gdiplus::SolidBrush subProjBrush(Gdiplus::Color(250, 228, 228, 234));
            g.DrawString(subPrefix.c_str(), -1, &metaFont, Gdiplus::PointF(subX, subY), &fmtTypo, &subMutedBrush);
            Gdiplus::RectF projRc(subX + prefixBounds.Width, subY, std::max(40.0f, 460.0f - prefixBounds.Width), 20.0f);
            g.DrawString(projWide.c_str(), -1, &metaBoldFont, projRc, &fmtTypo, &subProjBrush);

            // 6. Bottom editorial loading footer (no boxed cards)
            Gdiplus::Pen dividerPen(Gdiplus::Color(24, 255, 255, 255), 1.0f);
            g.DrawLine(&dividerPen, 38.0f, 310.0f, w - 38.0f, 310.0f);

            const float clampedFrac = std::clamp(snap.DisplayedFraction, 0.0f, 1.0f);
            const int pctInt = std::clamp(static_cast<int>(std::lround(clampedFrac * 100.0f)), 0, 100);
            wchar_t pctBuf[16]{};
            std::swprintf(pctBuf, 16, L"%d%%", pctInt);

            Gdiplus::SolidBrush stageBrush(Gdiplus::Color(255, 236, 236, 240));
            const std::wstring wStage = Utf8ToWide(snap.StageText);
            Gdiplus::RectF stageRc(38.0f, 326.0f, w - 160.0f, 24.0f);
            g.DrawString(wStage.c_str(), -1, &stageFont, stageRc, &fmtTypo, &stageBrush);

            std::string detailLine = snap.DetailText;
            const uint64_t totalShaders = snap.CacheHits + snap.Compiles;
            if (snap.TargetFraction < 0.74f && totalShaders > 0 && !detailLine.empty()) {
                detailLine.append("  \xC2\xB7  ");
                detailLine.append(std::to_string(totalShaders));
                detailLine.append(" shaders");
            }
            Gdiplus::SolidBrush detailBrush(Gdiplus::Color(235, 146, 146, 156));
            const std::wstring wDetail = Utf8ToWide(detailLine);
            Gdiplus::RectF detailRc(38.0f, 352.0f, w - 160.0f, 20.0f);
            g.DrawString(wDetail.c_str(), -1, &detailFont, detailRc, &fmtTypo, &detailBrush);

            Gdiplus::SolidBrush pctBrush(Gdiplus::Color(255, 229, 169, 76));
            Gdiplus::RectF pctRc(w - 130.0f, 324.0f, 92.0f, 32.0f);
            g.DrawString(pctBuf, -1, &pctFont, pctRc, &fmtRight, &pctBrush);

            // 7. Full-width bottom-edge glowing amber progress bar
            constexpr float kBarH = 4.0f;
            const float barY = h - kBarH;
            Gdiplus::SolidBrush trackBrush(Gdiplus::Color(28, 255, 255, 255));
            g.FillRectangle(&trackBrush, 0.0f, barY, w, kBarH);

            const float fillW = w * clampedFrac;
            if (fillW > 1.0f) {
                Gdiplus::LinearGradientBrush barBrush(
                    Gdiplus::PointF(0.0f, barY),
                    Gdiplus::PointF(std::max(2.0f, fillW), barY),
                    Gdiplus::Color(255, 158, 100, 24),
                    Gdiplus::Color(255, 247, 209, 136));
                barBrush.SetWrapMode(Gdiplus::WrapModeTileFlipX);
                Gdiplus::Color barCols[3] = {
                    Gdiplus::Color(255, 158, 100, 24),
                    Gdiplus::Color(255, 229, 169, 76),
                    Gdiplus::Color(255, 247, 209, 136),
                };
                Gdiplus::REAL barPos[3] = { 0.0f, 0.65f, 1.0f };
                barBrush.SetInterpolationColors(barCols, barPos, 3);
                g.FillRectangle(&barBrush, 0.0f, barY, fillW, kBarH);

                // Soft upward amber glow behind leading edge
                const float glowW = std::min(120.0f, fillW);
                const float glowX = fillW - glowW;
                Gdiplus::LinearGradientBrush glowVBrush(
                    Gdiplus::PointF(glowX, barY - 10.0f),
                    Gdiplus::PointF(glowX, barY),
                    Gdiplus::Color(0, 229, 169, 76),
                    Gdiplus::Color(68, 229, 169, 76));
                glowVBrush.SetWrapMode(Gdiplus::WrapModeTileFlipY);
                g.FillRectangle(&glowVBrush, glowX, barY - 10.0f, glowW, 10.0f);
            }

            // 8. Subtle 1px outer glass rim
            Gdiplus::Pen rimPen(Gdiplus::Color(28, 255, 255, 255), 1.0f);
            g.DrawRectangle(&rimPen, 0.5f, 0.5f, w - 1.0f, h - 1.0f);
        }

        LRESULT CALLBACK SplashWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
            auto* ctx = reinterpret_cast<SplashWindowContext*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            switch (msg) {
                case WM_NCCREATE: {
                    auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
                    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
                    return TRUE;
                }
                case WM_NCHITTEST:
                    // Allow smooth dragging anywhere on the splash window
                    return HTCAPTION;
                case WM_ERASEBKGND:
                    return 1;
                case WM_TIMER:
                    if (wParam == kSplashTimerId && ctx) {
                        if (ctx->FadeAlpha < 255) {
                            ctx->FadeAlpha = std::min(255, ctx->FadeAlpha + 42);
                            SetLayeredWindowAttributes(hwnd, 0, static_cast<BYTE>(ctx->FadeAlpha), LWA_ALPHA);
                        }
                        if (ctx->TickAnimationFn) {
                            ctx->TickAnimationFn();
                        }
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
                        PaintSplash(memDC, cw, ch, *ctx, snap);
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
#else
        (void)projectName;
        (void)backendName;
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
        Gdiplus::GdiplusStartupInput gdiplusInput{};
        ULONG_PTR gdiplusToken = 0;
        const bool gdiplusOk = (Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusInput, nullptr) == Gdiplus::Ok);

        {
            const HINSTANCE hInst = GetModuleHandleW(nullptr);
            constexpr const wchar_t* kClassName = L"KiteEditorStartupSplashClass";

            WNDCLASSEXW wc{};
            wc.cbSize = sizeof(wc);
            wc.style = CS_HREDRAW | CS_VREDRAW | CS_DROPSHADOW;
            wc.lpfnWndProc = SplashWndProc;
            wc.hInstance = hInst;
            wc.hIcon = static_cast<HICON>(LoadImageW(
                hInst, MAKEINTRESOURCEW(101), IMAGE_ICON,
                GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON),
                LR_SHARED | LR_DEFAULTCOLOR));
            wc.hIconSm = static_cast<HICON>(LoadImageW(
                hInst, MAKEINTRESOURCEW(101), IMAGE_ICON,
                GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                LR_SHARED | LR_DEFAULTCOLOR));
            wc.hCursor = LoadCursorA(nullptr, IDC_APPSTARTING);
            wc.lpszClassName = kClassName;
            RegisterClassExW(&wc);

            SplashWindowContext ctx{};
            ctx.Owner = this;
            ctx.DpiScale = QuerySystemDpiScale();
            if (gdiplusOk) {
                const std::filesystem::path bgPath = ResolveSplashBackgroundPath();
                if (!bgPath.empty()) {
                    auto bmp = std::make_unique<Gdiplus::Bitmap>(bgPath.c_str());
                    if (bmp->GetLastStatus() == Gdiplus::Ok) {
                        ctx.HeroBitmap = std::move(bmp);
                    }
                }
            }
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

            const int winW = static_cast<int>(std::lround(kLogicalWidth * ctx.DpiScale));
            const int winH = static_cast<int>(std::lround(kLogicalHeight * ctx.DpiScale));
            RECT workArea{ 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
            const int posX = workArea.left + std::max(0, (static_cast<int>(workArea.right - workArea.left) - winW) / 2);
            const int posY = workArea.top + std::max(0, (static_cast<int>(workArea.bottom - workArea.top) - winH) / 2);

            HWND hwnd = CreateWindowExW(
                WS_EX_APPWINDOW | WS_EX_LAYERED | WS_EX_TOPMOST,
                kClassName,
                L"Kite Engine Editor",
                WS_POPUP | WS_VISIBLE,
                posX, posY, winW, winH,
                nullptr, nullptr, hInst, &ctx);

            if (hwnd) {
                SetLayeredWindowAttributes(hwnd, 0, static_cast<BYTE>(ctx.FadeAlpha), LWA_ALPHA);
                if (HMODULE dwmapi = LoadLibraryW(L"dwmapi.dll")) {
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
            } else {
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
            }

            // Ensure GDI+ Bitmap is released before GdiplusShutdown
            ctx.HeroBitmap.reset();
        }

        if (gdiplusOk) {
            Gdiplus::GdiplusShutdown(gdiplusToken);
        }
#endif
    }

} // namespace Kite
