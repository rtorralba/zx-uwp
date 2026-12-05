#include "pch.h"
#include "Config.h"

using namespace winrt;
using namespace winrt::Windows::Data::Json;

namespace zx
{
    namespace
    {
        std::string ToUpperAscii(std::string s)
        {
            for (char& c : s)
            {
                if (c >= 'a' && c <= 'z')
                {
                    c = static_cast<char>(c - 'a' + 'A');
                }
            }
            return s;
        }

        std::string Narrow(hstring const& ws)
        {
            return to_string(ws);
        }

        bool TryGetString(JsonObject const& obj, wchar_t const* key, std::string& outVal)
        {
            if (obj.HasKey(key))
            {
                auto val = obj.GetNamedValue(key);
                if (val.ValueType() == JsonValueType::String)
                {
                    outVal = Narrow(val.GetString());
                    return true;
                }
            }
            return false;
        }

        bool TryGetBool(JsonObject const& obj, wchar_t const* key, bool& outVal)
        {
            if (obj.HasKey(key))
            {
                auto val = obj.GetNamedValue(key);
                if (val.ValueType() == JsonValueType::Boolean)
                {
                    outVal = val.GetBoolean();
                    return true;
                }
            }
            return false;
        }

        bool TryGetInt(JsonObject const& obj, wchar_t const* key, int& outVal)
        {
            if (obj.HasKey(key))
            {
                auto val = obj.GetNamedValue(key);
                if (val.ValueType() == JsonValueType::Number)
                {
                    outVal = static_cast<int>(val.GetNumber());
                    return true;
                }
            }
            return false;
        }
    }

    int ParseZxKeyCode(const std::string& keyName)
    {
        const std::string up = ToUpperAscii(keyName);
        if (up.empty())
        {
            return 0;
        }
        if (up == "SPACE") return ' ';
        if (up == "ENTER" || up == "RETURN") return 0x0D;
        if (up == "LEFT") return 0x08;
        if (up == "RIGHT") return 0x09;
        if (up == "DOWN") return 0x0A;
        if (up == "UP") return 0x0B;
        if (up == "DELETE" || up == "BACKSPACE") return 0x0C;
        if (up == "SYMSHIFT" || up == "SYM") return 0x0F;
        if (up.size() == 1)
        {
            const char c = up[0];
            if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z'))
            {
                // chips/zx.h maps lowercase 'a'-'z' for unshifted letters, '0'-'9' for digits
                if (c >= 'A' && c <= 'Z')
                {
                    return static_cast<int>(c - 'A' + 'a');
                }
                return static_cast<int>(c);
            }
        }
        return 0;
    }

    ControlAction ParseControlAction(const std::string& token)
    {
        const std::string up = ToUpperAscii(token);
        if (up.empty() || up == "NONE")
        {
            return { ActionType::None, 0 };
        }
        if (up == "KEMPSTON_FIRE" || up == "FIRE") return { ActionType::KempstonFire, 0 };
        if (up == "KEMPSTON_UP") return { ActionType::KempstonUp, 0 };
        if (up == "KEMPSTON_DOWN") return { ActionType::KempstonDown, 0 };
        if (up == "KEMPSTON_LEFT") return { ActionType::KempstonLeft, 0 };
        if (up == "KEMPSTON_RIGHT") return { ActionType::KempstonRight, 0 };
        if (up == "OVERLAY" || up == "MENU") return { ActionType::Overlay, 0 };

        if (up.rfind("KEY_", 0) == 0 && up.size() > 4)
        {
            const int code = ParseZxKeyCode(up.substr(4));
            if (code != 0)
            {
                return { ActionType::Key, code };
            }
        }
        return { ActionType::None, 0 };
    }

    GameConfig LoadGameConfig(const std::filesystem::path& jsonPath)
    {
        GameConfig cfg{};

        std::ifstream file(jsonPath, std::ios::binary);
        if (!file)
        {
            return cfg;
        }
        std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        if (content.empty())
        {
            return cfg;
        }

        JsonObject root{ nullptr };
        if (!JsonObject::TryParse(to_hstring(content), root) || !root)
        {
            return cfg;
        }

        TryGetString(root, L"title", cfg.title);
        TryGetString(root, L"file", cfg.file);
        TryGetBool(root, L"border", cfg.border);
        TryGetBool(root, L"bezel", cfg.bezel);
        TryGetBool(root, L"scanlines", cfg.scanlines);

        std::string modelStr;
        if (TryGetString(root, L"model", modelStr))
        {
            const std::string up = ToUpperAscii(modelStr);
            cfg.model128k = (up != "48K" && up != "48");
        }

        if (root.HasKey(L"autoStart") && root.GetNamedValue(L"autoStart").ValueType() == JsonValueType::Object)
        {
            auto autoObj = root.GetNamedObject(L"autoStart");
            TryGetBool(autoObj, L"enabled", cfg.autoStart.enabled);
            TryGetInt(autoObj, L"delayFrames", cfg.autoStart.delayFrames);
            std::string pressKey;
            if (TryGetString(autoObj, L"pressKey", pressKey))
            {
                const int code = ParseZxKeyCode(pressKey);
                if (code != 0)
                {
                    cfg.autoStart.pressKeyCode = code;
                }
            }
        }

        if (root.HasKey(L"controls") && root.GetNamedValue(L"controls").ValueType() == JsonValueType::Object)
        {
            auto ctrl = root.GetNamedObject(L"controls");
            std::string modeStr;
            if (TryGetString(ctrl, L"mode", modeStr))
            {
                const std::string up = ToUpperAscii(modeStr);
                if (up == "SINCLAIR1" || up == "SINCLAIR_1") cfg.controls.mode = JoystickMode::Sinclair1;
                else if (up == "SINCLAIR2" || up == "SINCLAIR_2") cfg.controls.mode = JoystickMode::Sinclair2;
                else if (up == "NONE" || up == "KEYBOARD") cfg.controls.mode = JoystickMode::None;
                else cfg.controls.mode = JoystickMode::Kempston;
            }

            auto parseBtn = [&](wchar_t const* key, ControlAction& target)
            {
                std::string tok;
                if (TryGetString(ctrl, key, tok))
                {
                    target = ParseControlAction(tok);
                }
            };
            parseBtn(L"a", cfg.controls.a);
            parseBtn(L"b", cfg.controls.b);
            parseBtn(L"x", cfg.controls.x);
            parseBtn(L"y", cfg.controls.y);
            parseBtn(L"view", cfg.controls.view);
            parseBtn(L"menu", cfg.controls.menu);
            parseBtn(L"lb", cfg.controls.lb);
            parseBtn(L"rb", cfg.controls.rb);
        }

        return cfg;
    }
}
