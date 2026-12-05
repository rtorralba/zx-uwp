#include "pch.h"
#include "Input.h"

using namespace winrt::Windows::Gaming::Input;
using namespace winrt::Windows::System;

namespace zx
{
    namespace
    {
        constexpr uint8_t kBitRight = (1u << 0);
        constexpr uint8_t kBitLeft  = (1u << 1);
        constexpr uint8_t kBitDown  = (1u << 2);
        constexpr uint8_t kBitUp    = (1u << 3);
        constexpr uint8_t kBitFire  = (1u << 4);

        constexpr double kStickDeadzone = 0.30;
        constexpr double kTriggerThreshold = 0.25;

        int VirtualKeyToZxKey(VirtualKey key)
        {
            const int vk = static_cast<int>(key);
            if (vk >= static_cast<int>(VirtualKey::Number0) && vk <= static_cast<int>(VirtualKey::Number9))
            {
                return '0' + (vk - static_cast<int>(VirtualKey::Number0));
            }
            if (vk >= static_cast<int>(VirtualKey::NumberPad0) && vk <= static_cast<int>(VirtualKey::NumberPad9))
            {
                return '0' + (vk - static_cast<int>(VirtualKey::NumberPad0));
            }
            if (vk >= static_cast<int>(VirtualKey::A) && vk <= static_cast<int>(VirtualKey::Z))
            {
                return 'a' + (vk - static_cast<int>(VirtualKey::A));
            }
            switch (key)
            {
            case VirtualKey::Space: return ' ';
            case VirtualKey::Enter: return 0x0D;
            case VirtualKey::Back:  return 0x0C;
            default: return 0;
            }
        }

        void AddUnique(std::vector<int>& list, int value)
        {
            if (value != 0 && std::find(list.begin(), list.end(), value) == list.end())
            {
                list.push_back(value);
            }
        }
    }

    void Input::Configure(const GameConfig& config)
    {
        m_config = config;
        ResetAutoStart();
    }

    void Input::ResetAutoStart()
    {
        m_autoStartFrame = 0;
        m_autoStartActive = m_config.autoStart.enabled && (m_config.autoStart.pressKeyCode != 0);
    }

    void Input::OnVirtualKeyDown(VirtualKey key, bool overlayOpen)
    {
        if (key == VirtualKey::Escape)
        {
            m_pendingKbNav.toggleOverlay = true;
            return;
        }

        if (overlayOpen)
        {
            switch (key)
            {
            case VirtualKey::Up:
            case VirtualKey::W:
                m_pendingKbNav.up = true;
                break;
            case VirtualKey::Down:
            case VirtualKey::S:
                m_pendingKbNav.down = true;
                break;
            case VirtualKey::Enter:
            case VirtualKey::Space:
                m_pendingKbNav.confirm = true;
                break;
            default:
                break;
            }
            return;
        }

        // Arrow keys + Ctrl act as Kempston Joystick on PC
        switch (key)
        {
        case VirtualKey::Right: m_kbKempston |= kBitRight; return;
        case VirtualKey::Left:  m_kbKempston |= kBitLeft;  return;
        case VirtualKey::Down:  m_kbKempston |= kBitDown;  return;
        case VirtualKey::Up:    m_kbKempston |= kBitUp;    return;
        case VirtualKey::Control:
        case VirtualKey::LeftControl:
        case VirtualKey::RightControl:
            m_kbKempston |= kBitFire;
            return;
        default:
            break;
        }

        const int zxKey = VirtualKeyToZxKey(key);
        if (zxKey != 0)
        {
            AddUnique(m_kbHeldKeys, zxKey);
        }
    }

    void Input::OnVirtualKeyUp(VirtualKey key)
    {
        switch (key)
        {
        case VirtualKey::Right: m_kbKempston &= static_cast<uint8_t>(~kBitRight); return;
        case VirtualKey::Left:  m_kbKempston &= static_cast<uint8_t>(~kBitLeft);  return;
        case VirtualKey::Down:  m_kbKempston &= static_cast<uint8_t>(~kBitDown);  return;
        case VirtualKey::Up:    m_kbKempston &= static_cast<uint8_t>(~kBitUp);    return;
        case VirtualKey::Control:
        case VirtualKey::LeftControl:
        case VirtualKey::RightControl:
            m_kbKempston &= static_cast<uint8_t>(~kBitFire);
            return;
        default:
            break;
        }

        const int zxKey = VirtualKeyToZxKey(key);
        if (zxKey != 0)
        {
            m_kbHeldKeys.erase(
                std::remove(m_kbHeldKeys.begin(), m_kbHeldKeys.end(), zxKey),
                m_kbHeldKeys.end());
        }
    }

    Input::ButtonSnapshot Input::ReadGamepad() const
    {
        ButtonSnapshot s{};
        auto pads = Gamepad::Gamepads();
        const uint32_t count = pads.Size();
        for (uint32_t i = 0; i < count; ++i)
        {
            const GamepadReading r = pads.GetAt(i).GetCurrentReading();
            const auto has = [&](GamepadButtons btn) -> bool
            {
                return (r.Buttons & btn) != GamepadButtons::None;
            };

            s.up    = s.up    || has(GamepadButtons::DPadUp)    || (r.LeftThumbstickY >  kStickDeadzone);
            s.down  = s.down  || has(GamepadButtons::DPadDown)  || (r.LeftThumbstickY < -kStickDeadzone);
            s.left  = s.left  || has(GamepadButtons::DPadLeft)  || (r.LeftThumbstickX < -kStickDeadzone);
            s.right = s.right || has(GamepadButtons::DPadRight) || (r.LeftThumbstickX >  kStickDeadzone);

            s.a    = s.a    || has(GamepadButtons::A);
            s.b    = s.b    || has(GamepadButtons::B);
            s.x    = s.x    || has(GamepadButtons::X);
            s.y    = s.y    || has(GamepadButtons::Y);
            s.view = s.view || has(GamepadButtons::View);
            s.menu = s.menu || has(GamepadButtons::Menu);
            s.lb   = s.lb   || has(GamepadButtons::LeftShoulder);
            s.rb   = s.rb   || has(GamepadButtons::RightShoulder);
            s.rt   = s.rt   || (r.RightTrigger > kTriggerThreshold);
        }

        return s;
    }

    void Input::ApplyAction(
        const ControlAction& action,
        bool pressed,
        bool wasPressed,
        uint8_t& kempstonMask,
        std::vector<int>& activeKeys,
        bool& toggleOverlay)
    {
        switch (action.type)
        {
        case ActionType::KempstonRight:
            if (pressed) kempstonMask |= kBitRight;
            break;
        case ActionType::KempstonLeft:
            if (pressed) kempstonMask |= kBitLeft;
            break;
        case ActionType::KempstonDown:
            if (pressed) kempstonMask |= kBitDown;
            break;
        case ActionType::KempstonUp:
            if (pressed) kempstonMask |= kBitUp;
            break;
        case ActionType::KempstonFire:
            if (pressed) kempstonMask |= kBitFire;
            break;
        case ActionType::Key:
            if (pressed && action.keyCode != 0)
            {
                AddUnique(activeKeys, action.keyCode);
            }
            break;
        case ActionType::Overlay:
            if (pressed && !wasPressed)
            {
                toggleOverlay = true;
            }
            break;
        case ActionType::None:
        default:
            break;
        }
    }

    void Input::SyncVirtualKeys(Emulator& emulator, const std::vector<int>& desiredKeys)
    {
        // Release keys no longer held
        for (int oldKey : m_padHeldKeys)
        {
            if (std::find(desiredKeys.begin(), desiredKeys.end(), oldKey) == desiredKeys.end())
            {
                emulator.KeyUp(oldKey);
            }
        }
        // Press newly held keys
        for (int newKey : desiredKeys)
        {
            if (std::find(m_padHeldKeys.begin(), m_padHeldKeys.end(), newKey) == m_padHeldKeys.end())
            {
                emulator.KeyDown(newKey);
            }
        }
        m_padHeldKeys = desiredKeys;
    }

    MenuNavEvents Input::Poll(Emulator& emulator, bool overlayOpen)
    {
        MenuNavEvents nav = m_pendingKbNav;
        m_pendingKbNav = {};

        const ButtonSnapshot cur = ReadGamepad();
        const ButtonSnapshot prev = m_prevPad;
        m_prevPad = cur;

        if (overlayOpen)
        {
            if (cur.up && !prev.up)       nav.up = true;
            if (cur.down && !prev.down)   nav.down = true;
            if (cur.a && !prev.a)         nav.confirm = true;
            if (cur.b && !prev.b)         nav.cancel = true;
            if (cur.menu && !prev.menu)   nav.toggleOverlay = true;

            // Keep emulator controls neutral while paused
            InputState neutral{};
            emulator.SetInput(neutral);
            SyncVirtualKeys(emulator, {});
            return nav;
        }

        uint8_t kempston = m_kbKempston;
        if (cur.right) kempston |= kBitRight;
        if (cur.left)  kempston |= kBitLeft;
        if (cur.down)  kempston |= kBitDown;
        if (cur.up)    kempston |= kBitUp;
        if (cur.rt)    kempston |= kBitFire;

        std::vector<int> desiredKeys = m_kbHeldKeys;

        ApplyAction(m_config.controls.a,    cur.a,    prev.a,    kempston, desiredKeys, nav.toggleOverlay);
        ApplyAction(m_config.controls.b,    cur.b,    prev.b,    kempston, desiredKeys, nav.toggleOverlay);
        ApplyAction(m_config.controls.x,    cur.x,    prev.x,    kempston, desiredKeys, nav.toggleOverlay);
        ApplyAction(m_config.controls.y,    cur.y,    prev.y,    kempston, desiredKeys, nav.toggleOverlay);
        ApplyAction(m_config.controls.view, cur.view, prev.view, kempston, desiredKeys, nav.toggleOverlay);
        ApplyAction(m_config.controls.menu, cur.menu, prev.menu, kempston, desiredKeys, nav.toggleOverlay);
        ApplyAction(m_config.controls.lb,   cur.lb,   prev.lb,   kempston, desiredKeys, nav.toggleOverlay);
        ApplyAction(m_config.controls.rb,   cur.rb,   prev.rb,   kempston, desiredKeys, nav.toggleOverlay);

        // Optional autoStart key press
        if (m_autoStartActive)
        {
            const int startF = std::max(0, m_config.autoStart.delayFrames);
            constexpr int kHoldFrames = 10;
            if (m_autoStartFrame >= startF && m_autoStartFrame < startF + kHoldFrames)
            {
                AddUnique(desiredKeys, m_config.autoStart.pressKeyCode);
            }
            else if (m_autoStartFrame >= startF + kHoldFrames)
            {
                m_autoStartActive = false;
            }
            ++m_autoStartFrame;
        }

        InputState state{};
        state.kempston = kempston;
        emulator.SetInput(state);
        SyncVirtualKeys(emulator, desiredKeys);

        return nav;
    }
}
