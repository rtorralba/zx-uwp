#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace zx
{
    enum class JoystickMode
    {
        Kempston,
        Sinclair1,
        Sinclair2,
        None
    };

    enum class ActionType
    {
        None,
        KempstonUp,
        KempstonDown,
        KempstonLeft,
        KempstonRight,
        KempstonFire,
        Key,
        Overlay
    };

    struct ControlAction
    {
        ActionType type = ActionType::None;
        int keyCode = 0; // chips/zx.h key code when type == ActionType::Key
    };

    struct AutoStartConfig
    {
        bool enabled = false;
        int delayFrames = 150;
        int pressKeyCode = '2';
    };

    struct ControlsConfig
    {
        JoystickMode mode = JoystickMode::Kempston;
        ControlAction a{ ActionType::KempstonUp, 0 };      // KEMPSTON_UP (Jump)
        ControlAction b{ ActionType::Key, 0x0A };          // KEY_DOWN
        ControlAction x{ ActionType::KempstonFire, 0 };    // KEMPSTON_FIRE
        ControlAction y{ ActionType::Key, '2' };           // KEY_2
        ControlAction view{ ActionType::Key, 0x0D };       // KEY_ENTER
        ControlAction menu{ ActionType::Overlay, 0 };      // OVERLAY
        ControlAction lb{ ActionType::Key, '1' };          // KEY_1
        ControlAction rb{ ActionType::Key, '3' };          // KEY_3
    };

    struct GameConfig
    {
        std::string title = "ZX Spectrum";
        bool model128k = true;
        std::string file = "Assets/game.z80";
        bool border = true;
        bool bezel = true;
        bool scanlines = false;
        AutoStartConfig autoStart{};
        ControlsConfig controls{};
    };

    // Parses an action string like "KEMPSTON_FIRE", "OVERLAY", "KEY_SPACE", "KEY_2", "KEY_DOWN".
    ControlAction ParseControlAction(const std::string& token);

    // Parses a single key name like "2", "SPACE", "ENTER", "DOWN" into a chips/zx.h key code.
    int ParseZxKeyCode(const std::string& keyName);

    // Loads Assets/game.json if present; returns defaults for any omitted fields.
    GameConfig LoadGameConfig(const std::filesystem::path& jsonPath);
}
