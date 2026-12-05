#include "PCH.h"

#include "LocalMapLayout.h"
#include "Settings.h"

#include <chrono>
#include <memory>

#include <polyhook2/Detour/x64Detour.hpp>

namespace LocalMapLayout {
    namespace {
        constexpr float kInspectMinWidth = 1000.0f;
        constexpr std::uintptr_t kLocalMapBaseOffset = 0x60;
        constexpr std::uintptr_t kLocalMapCameraOffset = 0x302A0;
        constexpr std::uintptr_t kModeByteOffset = 0x303FC;
        constexpr std::uintptr_t kRectOffset = 0x30;  // left, top, right, bottom floats
        constexpr int kFrameArtDepth = -16384 + 3;
        constexpr const char* kBackdropName = "LME_Backdrop";
        // Sits above the frame art so it also covers frames that cannot be hidden.
        constexpr double kBackdropDepth = -16384.0 + 4;
        constexpr double kBackdropColor = 0x0A0A0A;
        constexpr double kBackdropAlpha = 100.0;

        constexpr float kWheelStep = 1.15f;
        constexpr float kZoomEasePerSecond = 14.0f;
        constexpr float kPanInputPerSecond = 600.0f;
        constexpr float kOwnZoomTolerance = 0.002f;
        constexpr float kEdgeScrollScale = 0.3f;
        constexpr REL::RelocationID kEdgeScrollID{ 52223, 53110 };

        constexpr std::uint32_t kKeyW = 0x11, kKeyA = 0x1E, kKeyS = 0x1F, kKeyD = 0x20;
        constexpr std::uint32_t kKeyUp = 0xC8, kKeyLeft = 0xCB, kKeyRight = 0xCD, kKeyDown = 0xD0;

        RE::MapMenu* g_appliedTo = nullptr;

        struct WheelZoom {
            float areaWidth = 0.0f;
            float targetWidth = 0.0f;
            float shownWidth = 0.0f;
            float writtenZoom = -1.0f;
            int pendingSteps = 0;
        };
        WheelZoom g_zoom;

        struct PanKeys {
            bool up = false, down = false, left = false, right = false;
        };
        PanKeys g_keys;
        std::chrono::steady_clock::time_point g_lastFrame{};

        using EdgeScrollFn = void (*)(RE::MapMenu*, float);
        std::unique_ptr<PLH::x64Detour> g_edgeDetour;
        std::uint64_t g_edgeTrampoline = 0;

        bool DebugLog() { return Settings::GetSingleton()->debugLogging; }

        bool LayoutEnabled() {
            return Settings::GetSingleton()->localMapFullScreen;
        }

        void SetIfPresent(RE::GFxValue& a_obj, const char* a_name, double a_value, std::string& a_found) {
            if (!a_obj.HasMember(a_name)) return;
            a_obj.SetMember(a_name, RE::GFxValue(a_value));
            a_found += a_name;
            a_found += ' ';
        }

        RE::GPtr<RE::MapMenu> OpenMapMenu() {
            auto* ui = RE::UI::GetSingleton();
            if (!ui || !ui->IsMenuOpen(RE::MapMenu::MENU_NAME)) return {};
            return ui->GetMenu<RE::MapMenu>();
        }

        std::uintptr_t LocalMapBase(RE::MapMenu* a_menu) {
            return reinterpret_cast<std::uintptr_t>(a_menu) + kLocalMapBaseOffset;
        }

        bool LocalMapShown(RE::MapMenu* a_menu) {
            return *reinterpret_cast<const std::uint8_t*>(LocalMapBase(a_menu) + kModeByteOffset) == 1;
        }

        void DrawBackdrop(RE::GFxValue& a_clip, double a_width, double a_height, std::string& a_found) {
            RE::GFxValue backdrop;
            const RE::GFxValue createArgs[2]{ RE::GFxValue(kBackdropName), RE::GFxValue(kBackdropDepth) };
            if (!a_clip.Invoke("createEmptyMovieClip", &backdrop, createArgs, 2) || !backdrop.IsDisplayObject()) return;
            const RE::GFxValue fillArgs[2]{ RE::GFxValue(kBackdropColor), RE::GFxValue(kBackdropAlpha) };
            backdrop.Invoke("beginFill", nullptr, fillArgs, 2);
            const double corners[4][2]{ { 0.0, 0.0 }, { a_width, 0.0 }, { a_width, a_height }, { 0.0, a_height } };
            const RE::GFxValue start[2]{ RE::GFxValue(corners[0][0]), RE::GFxValue(corners[0][1]) };
            backdrop.Invoke("moveTo", nullptr, start, 2);
            for (int i = 1; i < 4; ++i) {
                const RE::GFxValue point[2]{ RE::GFxValue(corners[i][0]), RE::GFxValue(corners[i][1]) };
                backdrop.Invoke("lineTo", nullptr, point, 2);
            }
            backdrop.Invoke("endFill", nullptr, nullptr, 0);
            a_found += "backdrop ";
        }

        // Avoid getInstanceAtDepth, it crashes when the frame is a plain shape.
        void HideFrameArt(RE::GFxValue& a_clip, std::string& a_found) {
            RE::GFxValue frame;
            a_clip.VisitMembers([&](const char*, const RE::GFxValue& a_member) {
                if (frame.IsDisplayObject() || !a_member.IsDisplayObject()) return;
                RE::GFxValue depth;
                RE::GFxValue child = a_member;
                if (child.Invoke("getDepth", &depth, nullptr, 0) && depth.IsNumber() &&
                    static_cast<int>(depth.GetNumber()) == kFrameArtDepth) {
                    frame = child;
                }
            });
            if (!frame.IsDisplayObject()) return;
            frame.SetMember("_visible", RE::GFxValue(false));
            a_found += "frame ";
        }

        void ApplyFullScreen() {
            if (!LayoutEnabled()) return;
            auto menu = OpenMapMenu();
            if (!menu || !menu->uiMovie || g_appliedTo == menu.get()) return;
            auto* data = menu->GetRuntimeData();
            if (!data) return;
            auto& clip = data->localMapMenu.GetRuntimeData().localMapMovie;
            if (!clip.IsDisplayObject()) return;

            RE::GFxValue fader;
            if (!clip.GetMember("_parent", &fader) || !fader.IsDisplayObject()) return;
            RE::GFxValue fsx, fsy;
            fader.GetMember("_xscale", &fsx);
            fader.GetMember("_yscale", &fsy);
            const double scaleX = fsx.IsNumber() && fsx.GetNumber() > 0.0 ? fsx.GetNumber() / 100.0 : 1.0;
            const double scaleY = fsy.IsNumber() && fsy.GetNumber() > 0.0 ? fsy.GetNumber() / 100.0 : 1.0;

            const RE::GRectF vis = menu->uiMovie->GetVisibleFrameRect();
            const double newW = (vis.right - vis.left) / scaleX;
            const double newH = (vis.bottom - vis.top) / scaleY;
            if (newW <= 1.0 || newH <= 1.0) return;
            fader.SetMember("_x", RE::GFxValue(static_cast<double>(vis.left)));
            fader.SetMember("_y", RE::GFxValue(static_cast<double>(vis.top)));

            std::string found;
            SetIfPresent(clip, "_TextureWidth", newW, found);
            SetIfPresent(clip, "_textureWidth", newW, found);
            SetIfPresent(clip, "_TextureHeight", newH, found);
            SetIfPresent(clip, "_textureHeight", newH, found);
            for (const char* child : { "TextureHolder", "LocalMapRect" }) {
                RE::GFxValue c;
                if (clip.GetMember(child, &c) && c.IsDisplayObject()) {
                    c.SetMember("_width", RE::GFxValue(newW));
                    c.SetMember("_height", RE::GFxValue(newH));
                    found += child;
                    found += ' ';
                }
            }
            DrawBackdrop(clip, newW, newH, found);
            RE::GFxValue icons;
            if (clip.GetMember("IconDisplay", &icons) && icons.IsObject()) {
                SetIfPresent(icons, "MapWidth", newW, found);
                SetIfPresent(icons, "_mapWidth", newW, found);
                SetIfPresent(icons, "MapHeight", newH, found);
                SetIfPresent(icons, "_mapHeight", newH, found);
            }

            HideFrameArt(clip, found);

            for (const char* child : { "LocationTextClip", "ClearedText" }) {
                RE::GFxValue c;
                if (clip.GetMember(child, &c) && c.IsDisplayObject()) {
                    c.SetMember("_visible", RE::GFxValue(false));
                    found += child;
                    found += ' ';
                }
            }

            clip.Invoke("InitMap", nullptr, nullptr, 0);
            g_appliedTo = menu.get();

            if (DebugLog()) {
                SKSE::log::info("LocalMapLayout: full screen {:.0f}x{:.0f} at ({:.0f},{:.0f}) found: {}",
                                newW, newH, vis.left, vis.top, found);
            }
        }

        void ApplyWideZoom(RE::MapMenu* a_menu) {
            const auto lmBase = LocalMapBase(a_menu);
            const auto* rect = reinterpret_cast<const float*>(lmBase + kRectOffset);
            const float width = rect[2] - rect[0];
            const float height = rect[3] - rect[1];
            if (width <= 1.0f || height <= 1.0f) return;
            auto* camera = reinterpret_cast<RE::LocalMapCamera*>(lmBase + kLocalMapCameraOffset);
            auto* state = camera->defaultState.get();
            if (!state) return;
            const float aspect = width / height;
            state->minFrustumHalfWidth = kInspectMinWidth * 0.5f;
            state->minFrustumHalfHeight = kInspectMinWidth * 0.5f / aspect;
        }

        RE::LocalMapCamera* LocalCamera(RE::MapMenu* a_menu) {
            return reinterpret_cast<RE::LocalMapCamera*>(LocalMapBase(a_menu) + kLocalMapCameraOffset);
        }

        float SecondsSinceLastFrame() {
            const auto now = std::chrono::steady_clock::now();
            const bool first = g_lastFrame.time_since_epoch().count() == 0;
            const float dt = first ? 0.0f : std::chrono::duration<float>(now - g_lastFrame).count();
            g_lastFrame = now;
            return std::min(dt, 0.1f);
        }

        void ApplyWheelZoom(RE::MapMenu* a_menu, float a_dt) {
            auto* camera = LocalCamera(a_menu);
            auto* state = camera->defaultState.get();
            auto* niCam = camera->camera.get();
            if (!state || !niCam) return;
            const auto& frustum = niCam->GetRuntimeData2().viewFrustum;
            const float width = frustum.fRight - frustum.fLeft;
            const float zoom = state->zoom;
            if (width <= 1.0f) return;

            if (zoom < 0.98f) {
                g_zoom.areaWidth = (width - kInspectMinWidth * zoom) / (1.0f - zoom);
            }
            if (g_zoom.areaWidth <= kInspectMinWidth) return;

            const bool ours = std::abs(zoom - g_zoom.writtenZoom) < kOwnZoomTolerance;
            if (!ours) {
                g_zoom.shownWidth = width;
                g_zoom.targetWidth = width;
            }
            if (g_zoom.pendingSteps != 0) {
                const float stepped = g_zoom.targetWidth * std::pow(kWheelStep, static_cast<float>(g_zoom.pendingSteps));
                g_zoom.targetWidth = std::clamp(stepped, kInspectMinWidth, g_zoom.areaWidth);
                g_zoom.pendingSteps = 0;
            }

            const float ease = std::min(1.0f, a_dt * kZoomEasePerSecond);
            g_zoom.shownWidth += (g_zoom.targetWidth - g_zoom.shownWidth) * ease;
            const float newZoom = (g_zoom.areaWidth - g_zoom.shownWidth) / (g_zoom.areaWidth - kInspectMinWidth);
            state->zoom = std::clamp(newZoom, 0.0f, 1.0f);
            g_zoom.writtenZoom = state->zoom;
            camera->zoomInput = 0.0f;
        }

        void ApplyKeyPan(RE::MapMenu* a_menu, float a_dt) {
            const float x = (g_keys.right ? 1.0f : 0.0f) - (g_keys.left ? 1.0f : 0.0f);
            const float y = (g_keys.up ? 1.0f : 0.0f) - (g_keys.down ? 1.0f : 0.0f);
            if (x == 0.0f && y == 0.0f) return;
            auto* camera = LocalCamera(a_menu);
            const float step = kPanInputPerSecond * a_dt;
            camera->translationInput.x += x * step;
            camera->translationInput.y += y * step;
        }

        bool FullScreenActive() {
            if (!LayoutEnabled() || !g_appliedTo) return false;
            auto menu = OpenMapMenu();
            if (!menu || menu.get() != g_appliedTo || !LocalMapShown(menu.get())) return false;
            const auto* rect = reinterpret_cast<const float*>(LocalMapBase(menu.get()) + kRectOffset);
            return rect[2] - rect[0] > 1.0f;
        }

        void HookedEdgeScroll(RE::MapMenu* a_menu, float a_seconds) {
            const bool slow = a_menu == g_appliedTo && FullScreenActive();
            reinterpret_cast<EdgeScrollFn>(g_edgeTrampoline)(a_menu, slow ? a_seconds * kEdgeScrollScale : a_seconds);
        }
    }

    void Install() {
        REL::Relocation<std::uintptr_t> target{ kEdgeScrollID };
        g_edgeDetour = std::make_unique<PLH::x64Detour>(target.address(),
            reinterpret_cast<std::uint64_t>(&HookedEdgeScroll), &g_edgeTrampoline);
        if (!g_edgeDetour->hook()) {
            SKSE::log::error("LocalMapLayout: edge scroll hook failed");
            g_edgeDetour.reset();
            g_edgeTrampoline = 0;
            return;
        }
        SKSE::log::info("LocalMapLayout: edge scroll hook installed at {:X}", target.address());
    }

    void OnMapOpened() {
        auto* tasks = SKSE::GetTaskInterface();
        if (tasks) tasks->AddUITask([]() { ApplyFullScreen(); });
    }

    void OnMapClosed() {
        g_appliedTo = nullptr;
        g_zoom = {};
        g_keys = {};
        g_lastFrame = {};
    }

    void OnLocalMapFrame() {
        if (!LayoutEnabled()) return;
        auto menu = OpenMapMenu();
        if (!menu || !LocalMapShown(menu.get())) return;
        if (g_appliedTo != menu.get()) ApplyFullScreen();
        ApplyWideZoom(menu.get());
        if (!FullScreenActive()) return;
        const float dt = SecondsSinceLastFrame();
        ApplyWheelZoom(menu.get(), dt);
        ApplyKeyPan(menu.get(), dt);
    }

    bool OwnsWheel() {
        return FullScreenActive() && g_zoom.areaWidth > kInspectMinWidth;
    }

    void RequestWheelZoom(int a_steps) {
        g_zoom.pendingSteps += a_steps;
    }

    bool OnPanKey(std::uint32_t a_scancode, bool a_held) {
        bool* key = nullptr;
        switch (a_scancode) {
        case kKeyW: case kKeyUp:    key = &g_keys.up; break;
        case kKeyS: case kKeyDown:  key = &g_keys.down; break;
        case kKeyA: case kKeyLeft:  key = &g_keys.left; break;
        case kKeyD: case kKeyRight: key = &g_keys.right; break;
        default: return false;
        }
        const bool active = FullScreenActive();
        *key = active && a_held;
        return active;
    }
}
