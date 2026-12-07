#include "PCH.h"

#include "BuildInfo.h"
#include "ImGui/Renderer.h"
#include "InputHook.h"
#include "LocalizationManager.h"
#include "LocalMapLayout.h"
#include "LocalMapLookShader.h"
#include "LocalMapRefreshHook.h"
#include "LocalMapSmoothing.h"
#include "RenderTargetUpscaler.h"
#include "Settings.h"
#include "SettingsMenu.h"

#include <Windows.h>
#include <ctime>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace {
    class MenuEventSink final : public RE::BSTEventSink<RE::MenuOpenCloseEvent> {
    public:
        static MenuEventSink* GetSingleton() {
            static MenuEventSink instance;
            return &instance;
        }

        RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event,
                                              RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override {
            if (!a_event) {
                return RE::BSEventNotifyControl::kContinue;
            }
            if (a_event->menuName == RE::MapMenu::MENU_NAME) {
                if (a_event->opening) {
                    LocalMapLayout::OnMapOpened();
                } else {
                    LocalMapLayout::OnMapClosed();
                }
            }
            return RE::BSEventNotifyControl::kContinue;
        }

    private:
        MenuEventSink() = default;
    };

    void SKSEMessageListener(SKSE::MessagingInterface::Message* a_msg) {
        if (!a_msg) return;
        if (a_msg->type == SKSE::MessagingInterface::kDataLoaded) {
            if (auto* ui = RE::UI::GetSingleton()) {
                ui->AddEventSink<RE::MenuOpenCloseEvent>(MenuEventSink::GetSingleton());
                logger::info("Registered MenuOpenCloseEvent sink");
            }
            SettingsMenu::RegisterWithMenuFramework();
        }
    }

    void SetupLog() {
        auto logsFolder = SKSE::log::log_directory();
        if (!logsFolder) {
            SKSE::stl::report_and_fail("SKSE log_directory not provided, logs disabled.");
        }
        auto logPath = *logsFolder / "LocalMapEnhanced.log";
        auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(logPath.string(), true);
        auto log = std::make_shared<spdlog::logger>("global log", std::move(sink));
        log->set_level(spdlog::level::info);
        log->flush_on(spdlog::level::info);
        spdlog::set_default_logger(std::move(log));
    }
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse) {
    SKSE::Init(a_skse);
    SetupLog();

    const auto* decl = SKSE::PluginDeclaration::GetSingleton();
    const auto version = decl ? decl->GetVersion().string(".") : std::string{ "unknown" };
    std::string linkTime{ "unknown" };
    {
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(
            reinterpret_cast<const std::byte*>(&__ImageBase) + __ImageBase.e_lfanew);
        const std::time_t stamp = nt->FileHeader.TimeDateStamp;
        std::tm utc{};
        if (gmtime_s(&utc, &stamp) == 0) {
            char buf[32]{};
            if (std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &utc) > 0) {
                linkTime = buf;
            }
        }
    }
    logger::info("LocalMapEnhanced v{} ({}, built {} UTC) loading | Skyrim {}",
                 version, BuildInfo::kGitHash, linkTime, REL::Module::get().version().string("."));

    Settings::GetSingleton()->Load();
    LocalizationManager::GetSingleton()->LoadLanguage(Settings::GetSingleton()->language);

    SKSE::AllocTrampoline(256);

    if (!SKSE::GetMessagingInterface()->RegisterListener("SKSE", SKSEMessageListener)) {
        logger::error("Failed to register SKSE message listener");
        return false;
    }

    LocalMapRefreshHook::Install();
    LocalMapLayout::Install();
    RenderTargetUpscaler::Install();
    LocalMapLookShader::InstallDepthRelief();
    LocalMapSmoothing::Install();
    InputHook::Install();
    ImGuiRenderer::Install();

    logger::info("LocalMapEnhanced loaded");
    return true;
}

extern "C" __declspec(dllexport) void LME_SetRadarSnapshot(bool a_radar) {
    LocalMapLookShader::SetRadarSnapshot(a_radar);
}
