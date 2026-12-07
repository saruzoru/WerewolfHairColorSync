// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Saruzoru

#include "Settings.h"

#include <Windows.h>

namespace hwc
{
    namespace
    {
        Settings g_settings;
        std::filesystem::file_time_type g_iniTime{};
        std::wstring IniPathW();

        std::filesystem::file_time_type IniTime()
        {
            std::error_code ec;
            const auto t = std::filesystem::last_write_time(std::filesystem::path(IniPathW()), ec);
            return ec ? std::filesystem::file_time_type{} : t;
        }

        std::wstring IniPath() { return IniPathW(); }
        std::wstring IniPathW()
        {
            std::error_code ec;
            return (std::filesystem::current_path(ec) / L"Data" / L"SKSE" / L"Plugins" / L"WerewolfHairColorSync.ini").wstring();
        }

        std::wstring ReadStr(const wchar_t* key, const wchar_t* def)
        {
            wchar_t buf[256]{};
            GetPrivateProfileStringW(L"Settings", key, def, buf, static_cast<DWORD>(std::size(buf)), IniPath().c_str());
            return buf;
        }

        bool ReadBool(const wchar_t* key, bool def)
        {
            const auto s = ReadStr(key, def ? L"1" : L"0");
            return !s.empty() && (s[0] == L'1' || s[0] == L't' || s[0] == L'T');
        }

        float ReadFloat(const wchar_t* key, float def)
        {
            try {
                return std::stof(ReadStr(key, std::to_wstring(def).c_str()));
            } catch (...) {
                return def;
            }
        }

        int ReadInt(const wchar_t* key, int def)
        {
            try {
                return std::stoi(ReadStr(key, std::to_wstring(def).c_str()));
            } catch (...) {
                return def;
            }
        }

        void Write(const wchar_t* key, const std::wstring& v) { WritePrivateProfileStringW(L"Settings", key, v.c_str(), IniPath().c_str()); }
    }

    Settings& GetSettings() { return g_settings; }

    void LoadSettings()
    {
        auto& s = g_settings;
        g_iniTime = IniTime();
        s.enabled = ReadBool(L"bEnabled", true);
        s.useHairColour = ReadBool(L"bUseHairColor", true);
        s.npcs = ReadBool(L"bAffectNPCs", true);
        s.customR = std::clamp(ReadInt(L"iCustomRed", 47), 0, 255);
        s.customG = std::clamp(ReadInt(L"iCustomGreen", 41), 0, 255);
        s.customB = std::clamp(ReadInt(L"iCustomBlue", 36), 0, 255);
        s.darkness = std::clamp(ReadFloat(L"fDarkness", 0.80f), 0.3f, 1.5f);
        s.saturation = std::clamp(ReadFloat(L"fSaturation", 0.80f), 0.0f, 1.0f);
        s.satCap = std::clamp(ReadFloat(L"fSaturationCap", 0.30f), 0.0f, 0.5f);
        SKSE::log::info("Settings: enabled={} useHairColour={} npcs={} custom={},{},{} darkness={:.2f} saturation={:.2f} cap={:.2f}", s.enabled.load(),
            s.useHairColour.load(), s.npcs.load(), s.customR.load(), s.customG.load(), s.customB.load(), s.darkness.load(), s.saturation.load(), s.satCap.load());
    }

    bool ReloadIfChanged()
    {
        const auto t = IniTime();
        if (t == g_iniTime) {
            return false;
        }
        LoadSettings();
        return true;
    }

    void SaveSettings()
    {
        auto& s = g_settings;
        Write(L"bEnabled", s.enabled ? L"1" : L"0");
        Write(L"bUseHairColor", s.useHairColour ? L"1" : L"0");
        Write(L"bAffectNPCs", s.npcs ? L"1" : L"0");
        Write(L"iCustomRed", std::to_wstring(s.customR.load()));
        Write(L"iCustomGreen", std::to_wstring(s.customG.load()));
        Write(L"iCustomBlue", std::to_wstring(s.customB.load()));
        wchar_t buf[32];
        swprintf_s(buf, L"%.2f", s.darkness.load());
        Write(L"fDarkness", buf);
        swprintf_s(buf, L"%.2f", s.saturation.load());
        Write(L"fSaturation", buf);
        swprintf_s(buf, L"%.2f", s.satCap.load());
        Write(L"fSaturationCap", buf);
        SKSE::log::info("Settings saved");
    }
}
