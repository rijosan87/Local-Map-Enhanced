#include "SettingsMenu.h"
#include "LocalMapLookShader.h"
#include "LocalizationManager.h"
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
        std::string g_menuItemLabel;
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

            DrawSectionHeader(LocalizationManager::Get("Settings.LayoutSection").c_str());
            ImGuiMCP::Indent();
            ImGuiMCP::Checkbox(LocalizationManager::Get("Settings.FullScreen").c_str(), &settings->localMapFullScreen);
            if (otherUpscaler) {
                DrawNoticeBanner(LocalizationManager::Get("Settings.HDLocalMapDetected").c_str());
            }
            ImGuiMCP::BeginDisabled(otherUpscaler);
            ImGuiMCP::Checkbox(LocalizationManager::Get("Settings.HDRenderTargets").c_str(), &settings->lookHDImage);
            ImGuiMCP::EndDisabled();
            ImGuiMCP::Checkbox(LocalizationManager::Get("Settings.EdgeSmoothing").c_str(), &settings->localMapSmoothing);
            ImGuiMCP::Unindent();

            ImGuiMCP::Spacing();
            DrawSectionHeader(LocalizationManager::Get("Settings.PanningSection").c_str());
            ImGuiMCP::Indent();
            ImGuiMCP::BeginDisabled(!settings->localMapFullScreen);
            ImGuiMCP::SliderFloat(LocalizationManager::Get("Settings.EdgePanSpeed").c_str(), &settings->edgePanSpeed, 0.1f, 2.0f, "%.2fx");
            ImGuiMCP::SliderFloat(LocalizationManager::Get("Settings.KeyPanSpeed").c_str(), &settings->keyPanSpeed, 0.1f, 2.0f, "%.2fx");
            ImGuiMCP::EndDisabled();
            ImGuiMCP::Unindent();

            ImGuiMCP::Spacing();
            DrawSectionHeader(LocalizationManager::Get("Settings.ColorSection").c_str());
            ImGuiMCP::Indent();
            if (otherColorMod) {
                const std::string banner = LocalizationManager::Format("Settings.ColorModDetected", otherColorModName);
                DrawNoticeBanner(banner.c_str());
            }

            ImGuiMCP::BeginDisabled(otherColorMod);
            ImGuiMCP::Checkbox(LocalizationManager::Get("Settings.ColorShader").c_str(), &settings->lookColor);
            ImGuiMCP::EndDisabled();

            const bool shaderDisabled = otherColorMod || !settings->lookColor;
            ImGuiMCP::BeginDisabled(shaderDisabled);
            {
                const std::string color = LocalizationManager::Get("Filters.Color");
                const std::string natural = LocalizationManager::Get("Filters.Natural");
                const std::string parchment = LocalizationManager::Get("Filters.Parchment");
                const char* filterItems[] = { color.c_str(), natural.c_str(), parchment.c_str() };
                int filter = settings->lookFilter;
                if (ImGuiMCP::Combo(LocalizationManager::Get("Settings.FilterPreset").c_str(), &filter, filterItems, 3)) {
                    settings->ApplyLookFilter(filter);
                }
            }
            ImGuiMCP::SliderFloat(LocalizationManager::Get("Settings.ColorAmount").c_str(), &settings->lookColorAmount, 0.0f, 2.0f, "%.2f");
            ImGuiMCP::SliderFloat(LocalizationManager::Get("Settings.Warmth").c_str(), &settings->lookWarmth, -1.0f, 1.0f, "%.2f");
            ImGuiMCP::SliderFloat(LocalizationManager::Get("Settings.PaperTone").c_str(), &settings->lookPaperTone, 0.0f, 1.0f, "%.2f");
            ImGuiMCP::SliderFloat(LocalizationManager::Get("Settings.Outline").c_str(), &settings->lookOutline, 0.0f, 1.0f, "%.2f");
            ImGuiMCP::SliderFloat(LocalizationManager::Get("Settings.Brightness").c_str(), &settings->lookBrightness, 0.5f, 2.0f, "%.2f");
            ImGuiMCP::Checkbox(LocalizationManager::Get("Settings.Relief").c_str(), &settings->lookRelief);
            ImGuiMCP::EndDisabled();

            const bool reliefDisabled = shaderDisabled || !settings->lookRelief;
            ImGuiMCP::BeginDisabled(reliefDisabled);
            ImGuiMCP::SliderFloat(LocalizationManager::Get("Settings.ReliefStrength").c_str(), &settings->lookReliefStrength, 0.0f, 1.0f, "%.2f");
            ImGuiMCP::EndDisabled();
            ImGuiMCP::Unindent();

            ImGuiMCP::Spacing();
            DrawSectionHeader(LocalizationManager::Get("Settings.GeneralSection").c_str());
            ImGuiMCP::Indent();
            ImGuiMCP::Checkbox(LocalizationManager::Get("Settings.DebugLogging").c_str(), &settings->debugLogging);
            ImGuiMCP::Unindent();

            ImGuiMCP::Spacing();
            if (ImGuiMCP::Button(LocalizationManager::Get("Settings.Save").c_str(), ImGuiMCP::ImVec2(-1.0f, 0.0f))) {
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
        g_menuItemLabel = LocalizationManager::Get("Settings.MenuItem");
        SKSEMenuFramework::SetSection("Local Map Enhanced");
        SKSEMenuFramework::AddSectionItem(g_menuItemLabel.c_str(), &RenderSettings);
        g_registered = true;
        logger::info("SettingsMenu: registered with SKSE Menu Framework");
    }
}
