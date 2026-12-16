#pragma once

#include <cstdint>

namespace shared_engine {

struct Vec2 { float x, y; };
struct Vec3 { float x, y, z; };
struct UnityRect { float x, y, widthPx, heightPx; };

enum class InputKind { Press, Release, Move, Cancel, Leave, Wheel };

struct WindowEvent {
    InputKind type;
    Vec2 position;
    int mouseBtn;
    int buttons;
    int clickCount;
    int modifiers;
    Vec2 wheel{};
    std::uint64_t sequence{};
};

struct UiKeyEvent {
    bool pressed;
    std::uint16_t character;
    int keyCode;
    int modifiers;
};

struct UnityEvent {
    const void* created;
    const void* released;
};

} // namespace shared_engine
