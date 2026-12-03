#include "SettingsMenu.h"
#include "Settings.h"

#pragma warning(push)
#pragma warning(disable: 4099 5054)
#include "SKSEMenuFramework.h"
#pragma warning(pop)

namespace SettingsMenu {
    namespace {
        bool g_registered = false;

        void __stdcall RenderSettings() {
            auto* settings = Settings::GetSingleton();
            if (!settings) {
                return;
            }

            ImGuiMCP::Checkbox("Full Screen Local Map", &settings->localMapFullScreen);
            ImGuiMCP::Checkbox("HD Render Targets (restart required)", &settings->lookHDImage);
            ImGuiMCP::Separator();

            ImGuiMCP::Checkbox("Color Shader", &settings->lookColor);
            ImGuiMCP::BeginDisabled(!settings->lookColor);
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
            ImGuiMCP::Checkbox("Depth Relief", &settings->lookRelief);
            ImGuiMCP::BeginDisabled(!settings->lookRelief);
            ImGuiMCP::SliderFloat("Relief Strength", &settings->lookReliefStrength, 0.0f, 1.0f, "%.2f");
            ImGuiMCP::EndDisabled();
            ImGuiMCP::EndDisabled();

            ImGuiMCP::Separator();
            ImGuiMCP::Checkbox("Debug Logging", &settings->debugLogging);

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
