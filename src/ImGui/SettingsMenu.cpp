#include "SettingsMenu.h"
#include "LocalMapLookShader.h"
#include "RenderTargetUpscaler.h"
#include "Settings.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <string>

#pragma warning(push)
#pragma warning(disable: 4099 5054)
#include "SKSEMenuFramework.h"
#pragma warning(pop)

namespace SettingsMenu {
    namespace {
        bool g_registered = false;
        constexpr auto kBannerPath = "Data/Interface/LocalMapEnhanced/Banner.png";
        constexpr float kBannerAspect = 5.0f;

        void DrawBanner() {
            static ImGuiMCP::ImTextureID texture = nullptr;
            static bool tried = false;
            if (!tried) {
                tried = true;
                std::error_code ec;
                if (std::filesystem::exists(kBannerPath, ec)) {
                    texture = SKSEMenuFramework::LoadTexture(kBannerPath);
                }
                logger::info("SettingsMenu: banner {}", texture ? "loaded" : "not found");
            }
            if (texture) {
                const float width = ImGuiMCP::GetContentRegionAvail().x;
                ImGuiMCP::Image(texture, ImGuiMCP::ImVec2(width, width / kBannerAspect));
                ImGuiMCP::Spacing();
            }
        }

        constexpr ImGuiMCP::ImU32 Col32(std::uint8_t a_r, std::uint8_t a_g, std::uint8_t a_b, std::uint8_t a_a) {
            return (static_cast<ImGuiMCP::ImU32>(a_a) << 24) |
                   (static_cast<ImGuiMCP::ImU32>(a_b) << 16) |
                   (static_cast<ImGuiMCP::ImU32>(a_g) << 8) |
                   static_cast<ImGuiMCP::ImU32>(a_r);
        }

        void DrawNoticeBanner(const char* a_text) {
            const float availW = std::max(ImGuiMCP::GetContentRegionAvail().x, 120.0f);
            constexpr float kPadX = 12.0f;
            constexpr float kPadY = 7.0f;
            constexpr float kAccentW = 4.0f;
            const float wrapW = std::max(availW - kPadX * 2.0f - kAccentW, 60.0f);
            const ImGuiMCP::ImVec2 textSize = ImGuiMCP::CalcTextSize(a_text, nullptr, false, wrapW);
            const float height = textSize.y + kPadY * 2.0f;

            const ImGuiMCP::ImVec2 pos = ImGuiMCP::GetCursorScreenPos();
            const ImGuiMCP::ImVec2 max{ pos.x + availW, pos.y + height };
            const ImGuiMCP::ImVec2 accentMax{ pos.x + kAccentW, pos.y + height };

            auto* dl = ImGuiMCP::GetWindowDrawList();
            if (dl) {
                ImGuiMCP::ImDrawListManager::AddRectFilled(dl, pos, max, Col32(48, 36, 18, 220), 4.0f, 0);
                ImGuiMCP::ImDrawListManager::AddRectFilled(dl, pos, accentMax, Col32(224, 168, 64, 255), 0.0f, 0);
                ImGuiMCP::ImDrawListManager::AddRect(dl, pos, max, Col32(180, 134, 54, 180), 4.0f, 0, 1.0f);
            }

            ImGuiMCP::SetCursorScreenPos(ImGuiMCP::ImVec2{ pos.x + kAccentW + kPadX, pos.y + kPadY });
            ImGuiMCP::TextColored(ImGuiMCP::ImVec4{ 0.96f, 0.84f, 0.56f, 1.0f }, "%s", a_text);
            ImGuiMCP::SetCursorScreenPos(pos);
            ImGuiMCP::Dummy(ImGuiMCP::ImVec2{ availW, height + 4.0f });
        }

        void DrawSectionHeader(const char* a_title) {
            ImGuiMCP::TextColored(ImGuiMCP::ImVec4{ 0.88f, 0.84f, 0.72f, 1.0f }, "%s", a_title);
            ImGuiMCP::Separator();
        }

        void __stdcall RenderSettings() {
            auto* settings = Settings::GetSingleton();
            if (!settings) {
                return;
            }

            const bool otherUpscaler = RenderTargetUpscaler::OtherUpscalerLoaded();
            const char* otherColorModName = LocalMapLookShader::DetectedColorModName();
            const bool otherColorMod = otherColorModName != nullptr;

            DrawBanner();

            DrawSectionHeader("Layout & Resolution");
            ImGuiMCP::Indent();
            ImGuiMCP::Checkbox("Full Screen Local Map", &settings->localMapFullScreen);
            if (otherUpscaler) {
                DrawNoticeBanner("HD Local Map detected: HD Render Targets is off.");
            }
            ImGuiMCP::BeginDisabled(otherUpscaler);
            ImGuiMCP::Checkbox("HD Render Targets (restart required)", &settings->lookHDImage);
            ImGuiMCP::EndDisabled();
            ImGuiMCP::Checkbox("Edge Smoothing", &settings->localMapSmoothing);
            ImGuiMCP::Unindent();

            ImGuiMCP::Spacing();
            DrawSectionHeader("Color Shader");
            ImGuiMCP::Indent();
            if (otherColorMod) {
                const std::string banner = std::string(otherColorModName) + " detected: Color Shader is off.";
                DrawNoticeBanner(banner.c_str());
            }

            ImGuiMCP::BeginDisabled(otherColorMod);
            ImGuiMCP::Checkbox("Color Shader", &settings->lookColor);
            ImGuiMCP::EndDisabled();

            const bool shaderDisabled = otherColorMod || !settings->lookColor;
            ImGuiMCP::BeginDisabled(shaderDisabled);
            {
                const char* filterItems[] = { "Color", "Natural", "Parchment" };
                int filter = settings->lookFilter;
                if (ImGuiMCP::Combo("Filter Preset", &filter, filterItems, 3)) {
                    settings->ApplyLookFilter(filter);
                }
            }
            ImGuiMCP::SliderFloat("Color Amount", &settings->lookColorAmount, 0.0f, 2.0f, "%.2f");
            ImGuiMCP::SliderFloat("Warmth", &settings->lookWarmth, -1.0f, 1.0f, "%.2f");
            ImGuiMCP::SliderFloat("Paper Tone", &settings->lookPaperTone, 0.0f, 1.0f, "%.2f");
            ImGuiMCP::SliderFloat("Outline", &settings->lookOutline, 0.0f, 1.0f, "%.2f");
            ImGuiMCP::SliderFloat("Brightness", &settings->lookBrightness, 0.5f, 2.0f, "%.2f");
            ImGuiMCP::Checkbox("3D Shading", &settings->lookRelief);
            ImGuiMCP::EndDisabled();

            const bool reliefDisabled = shaderDisabled || !settings->lookRelief;
            ImGuiMCP::BeginDisabled(reliefDisabled);
            ImGuiMCP::SliderFloat("3D Shading Strength", &settings->lookReliefStrength, 0.0f, 1.0f, "%.2f");
            ImGuiMCP::EndDisabled();
            ImGuiMCP::Unindent();

            ImGuiMCP::Spacing();
            DrawSectionHeader("General");
            ImGuiMCP::Indent();
            ImGuiMCP::Checkbox("Debug Logging", &settings->debugLogging);
            ImGuiMCP::Unindent();

            ImGuiMCP::Spacing();
            if (ImGuiMCP::Button("Save Settings", ImGuiMCP::ImVec2(-1.0f, 0.0f))) {
                settings->Save();
            }
        }
    }

    void RegisterWithMenuFramework() {
        if (g_registered) {
            return;
        }
        auto module = GetMenuFrameworkModule();
        if (!module || !GetProcAddress(module, "AddSectionItem")) {
            return;
        }
        SKSEMenuFramework::SetSection("Local Map Enhanced");
        SKSEMenuFramework::AddSectionItem("Settings", &RenderSettings);
        g_registered = true;
        logger::info("SettingsMenu: registered with SKSE Menu Framework");
    }
}
