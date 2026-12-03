#include "PCH.h"

#include "InputHook.h"
#include "LocalMapLayout.h"

namespace InputHook {
    namespace {
        using ProcessInputQueue_t = void (*)(RE::BSTEventSource<RE::InputEvent*>*, RE::InputEvent**);
        REL::Relocation<ProcessInputQueue_t> g_originalProcessInputQueue;

        void Hook_ProcessInputQueue(RE::BSTEventSource<RE::InputEvent*>* a_source, RE::InputEvent** a_events) {
            if (!a_events || !*a_events) {
                g_originalProcessInputQueue(a_source, a_events);
                return;
            }

            const bool isMapOpen = RE::UI::GetSingleton() &&
                RE::UI::GetSingleton()->IsMenuOpen(RE::MapMenu::MENU_NAME);

            if (isMapOpen) {
                RE::InputEvent* prev = nullptr;
                RE::InputEvent* curr = *a_events;

                while (curr) {
                    bool consume = false;

                    if (curr->eventType == RE::INPUT_EVENT_TYPE::kButton) {
                        if (auto* btn = curr->AsButtonEvent()) {
                            const auto device = btn->GetDevice();
                            const auto idCode = btn->GetIDCode();

                            if (device == RE::INPUT_DEVICE::kKeyboard) {
                                if (LocalMapLayout::OnPanKey(idCode, btn->IsPressed())) {
                                    consume = true;
                                }
                            } else if (device == RE::INPUT_DEVICE::kMouse && (idCode == 8 || idCode == 9)) {
                                if (LocalMapLayout::OwnsWheel()) {
                                    if (btn->IsDown()) {
                                        LocalMapLayout::RequestWheelZoom(idCode == 8 ? -1 : 1);
                                    }
                                    consume = true;
                                }
                            }
                        }
                    }

                    if (consume) {
                        if (prev) prev->next = curr->next;
                        else      *a_events = curr->next;
                        curr = curr->next;
                    } else {
                        prev = curr;
                        curr = curr->next;
                    }
                }
            }

            g_originalProcessInputQueue(a_source, a_events);
        }
    }

    void Install() {
        REL::RelocationID hookLocation(67315, 68617);
        const std::uintptr_t hookAddress = hookLocation.address() + REL::Relocate(0x7B, 0x7B, 0x81);
        g_originalProcessInputQueue = SKSE::GetTrampoline().write_call<5>(hookAddress, Hook_ProcessInputQueue);
        logger::info("InputHook installed at {:X}", hookAddress);
    }
}
