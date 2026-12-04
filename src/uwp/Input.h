#pragma once

#include "pch.h"
#include "Config.h"
#include "Emulator.h"

namespace zx
{
    struct MenuNavEvents
    {
        bool toggleOverlay = false;
        bool up = false;
        bool down = false;
        bool confirm = false;
        bool cancel = false;
    };

    class Input
    {
    public:
        void Configure(const GameConfig& config);
        void ResetAutoStart();

        // Physical keyboard hooks from CoreWindow (for Windows 10/11 testing)
        void OnVirtualKeyDown(winrt::Windows::System::VirtualKey key, bool overlayOpen);
        void OnVirtualKeyUp(winrt::Windows::System::VirtualKey key);

        // Polls Xbox Gamepad + keyboard + autoStart for the current frame.
        // If overlayOpen is true, routes inputs to MenuNavEvents and keeps emulator input neutral.
        MenuNavEvents Poll(Emulator& emulator, bool overlayOpen);

    private:
        struct ButtonSnapshot
        {
            bool up = false;
            bool down = false;
            bool left = false;
            bool right = false;
            bool a = false;
            bool b = false;
            bool x = false;
            bool y = false;
            bool view = false;
            bool menu = false;
            bool lb = false;
            bool rb = false;
            bool rt = false;
        };

        ButtonSnapshot ReadGamepad() const;
        void ApplyAction(const ControlAction& action, bool pressed, bool wasPressed, uint8_t& kempstonMask, std::vector<int>& activeKeys, bool& toggleOverlay);
        void SyncVirtualKeys(Emulator& emulator, const std::vector<int>& desiredKeys);

        GameConfig m_config{};
        ButtonSnapshot m_prevPad{};

        // Physical keyboard state
        uint8_t m_kbKempston = 0;
        std::vector<int> m_kbHeldKeys;
        std::vector<int> m_padHeldKeys;
        MenuNavEvents m_pendingKbNav{};

        // AutoStart state
        int m_autoStartFrame = 0;
        bool m_autoStartActive = false;
    };
}
