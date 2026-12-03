#include "RenderTargetUpscaler.h"
#include "Settings.h"

#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include <Windows.h>

namespace {
    // BSShaderRenderTargets::Create, the same signature for every target index.
    using CreateTarget = void(void* a_targets, std::uint32_t a_index, RE::BSGraphics::RenderTargetProperties* a_properties);

    std::uint32_t g_mainWidth = 0;
    std::uint32_t g_mainHeight = 0;

    bool HDLocalMapLoaded() {
        static const bool loaded = GetModuleHandleW(L"HDLocalMap.dll") != nullptr;
        return loaded;
    }

    struct CreateMain {
        static void thunk(void* a_targets, std::uint32_t a_index, RE::BSGraphics::RenderTargetProperties* a_properties) {
            g_mainWidth = a_properties->width;
            g_mainHeight = a_properties->height;
            func(a_targets, a_index, a_properties);
        }
        static inline REL::Relocation<CreateTarget> func;
    };

    // Both local map targets must match, SWAP is the ping-pong buffer for the fog blur.
    void Enlarge(RE::BSGraphics::RenderTargetProperties* a_properties, const char* a_name) {
        if (HDLocalMapLoaded() || g_mainWidth <= a_properties->width || g_mainHeight == 0) {
            SKSE::log::info("RenderTargetUpscaler: {} left at {}x{} main={}x{} hdLocalMap={}", a_name,
                a_properties->width, a_properties->height, g_mainWidth, g_mainHeight, HDLocalMapLoaded());
            return;
        }
        SKSE::log::info("RenderTargetUpscaler: {} {}x{} -> {}x{}", a_name,
            a_properties->width, a_properties->height, g_mainWidth, g_mainHeight);
        a_properties->width = g_mainWidth;
        a_properties->height = g_mainHeight;
    }

    struct CreateLocalMap {
        static void thunk(void* a_targets, std::uint32_t a_index, RE::BSGraphics::RenderTargetProperties* a_properties) {
            Enlarge(a_properties, "LOCAL_MAP");
            func(a_targets, a_index, a_properties);
        }
        static inline REL::Relocation<CreateTarget> func;
    };

    struct CreateLocalMapSwap {
        static void thunk(void* a_targets, std::uint32_t a_index, RE::BSGraphics::RenderTargetProperties* a_properties) {
            Enlarge(a_properties, "LOCAL_MAP_SWAP");
            func(a_targets, a_index, a_properties);
        }
        static inline REL::Relocation<CreateTarget> func;
    };

    template <class Hook>
    void HookCall(std::uintptr_t a_callSite) {
        Hook::func = SKSE::GetTrampoline().write_call<5>(a_callSite, Hook::thunk);
    }
}

namespace RenderTargetUpscaler {
    bool OtherUpscalerLoaded() {
        return HDLocalMapLoaded();
    }

    void Install() {
        if (!Settings::GetSingleton()->lookHDImage) {
            SKSE::log::info("RenderTargetUpscaler: HDImage off, local map targets stay at game size");
            return;
        }
        const std::uintptr_t setup = REL::RelocationID(100458, 107175).address();
        HookCall<CreateMain>(setup + REL::Relocate(0x3F0, 0x3F3));
        HookCall<CreateLocalMap>(setup + REL::Relocate(0x57E, 0x57D));
        HookCall<CreateLocalMapSwap>(setup + REL::Relocate(0x594, 0x593));
        SKSE::log::info("RenderTargetUpscaler: target creation hooks installed");
    }
}
