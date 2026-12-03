#include "PCH.h"

#include "LocalMapRefreshHook.h"
#include "LocalMapLayout.h"

#include <memory>
#include <polyhook2/Detour/x64Detour.hpp>

namespace LocalMapRefreshHook {
    namespace {
        constexpr REL::RelocationID kRefreshMarkersID{ 52090, 52980 };

        using RefreshMarkers_t = void (*)(void*);
        std::unique_ptr<PLH::x64Detour> g_detour;
        std::uint64_t g_trampoline = 0;

        void HookedRefreshMarkers(void* a_menu) {
            reinterpret_cast<RefreshMarkers_t>(g_trampoline)(a_menu);
            LocalMapLayout::OnLocalMapFrame();
        }
    }

    void Install() {
        REL::Relocation<std::uintptr_t> target{ kRefreshMarkersID };
        g_detour = std::make_unique<PLH::x64Detour>(
            target.address(),
            reinterpret_cast<std::uint64_t>(&HookedRefreshMarkers),
            &g_trampoline);
        if (!g_detour->hook()) {
            logger::error("LocalMapRefreshHook: RefreshMarkers hook failed");
            g_detour.reset();
            g_trampoline = 0;
            return;
        }
        logger::info("LocalMapRefreshHook: installed at {:X}", target.address());
    }
}
