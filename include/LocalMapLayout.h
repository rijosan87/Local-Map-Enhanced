#pragma once

#include <cstdint>

namespace LocalMapLayout {
    void Install();
    void OnMapOpened();
    void OnMapClosed();
    void OnLocalMapFrame();
    bool OwnsWheel();
    void RequestWheelZoom(int a_steps);
    bool OnPanKey(std::uint32_t a_scancode, bool a_held);
}
