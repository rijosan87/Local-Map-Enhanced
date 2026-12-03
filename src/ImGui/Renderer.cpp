#include "ImGui/Renderer.h"
#include "LocalMapLookShader.h"

#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>

namespace ImGuiRenderer {
    namespace {
        bool g_compiled = false;

        struct PresentHook {
            static void thunk(std::uint32_t a_p1) {
                if (!g_compiled && RE::BSGraphics::Renderer::GetSingleton()) {
                    g_compiled = true;
                    LocalMapLookShader::CompileColorShader();
                }
                LocalMapLookShader::SyncGameLocalMap();
                func(a_p1);
            }
            static inline REL::Relocation<decltype(thunk)> func;
        };
    }

    void Install() {
        REL::Relocation<std::uintptr_t> presentTarget{ REL::RelocationID(75461, 77246) };
        PresentHook::func = SKSE::GetTrampoline().write_call<5>(presentTarget.address() + 0x9, PresentHook::thunk);
        SKSE::log::info("ImGuiRenderer: Present hook installed");
    }
}
