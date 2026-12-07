// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Saruzoru

#include "Menu.h"

#include "Settings.h"
#include "Swapper.h"

#include <Windows.h>

// SKSE Menu Framework page (F1). Exports are resolved at run time: without the framework the plugin still works from
// the INI. Drawing runs on the render thread; settings are atomics read by the game thread's 1 s check.

namespace hwc::Menu
{
    namespace
    {
        struct ImVec2
        {
            float x, y;
        };

        struct ImGuiApi
        {
            bool (*checkbox)(const char*, bool*) = nullptr;
            bool (*sliderFloat)(const char*, float*, float, float, const char*, int) = nullptr;
            bool (*sliderInt)(const char*, int*, int, int, const char*, int) = nullptr;
            bool (*button)(const char*, ImVec2) = nullptr;
            void (*text)(const char*, const char*) = nullptr;
            void (*separatorText)(const char*) = nullptr;
        } g_ui;

        void Text(const std::string& s) { g_ui.text(s.c_str(), nullptr); }

        void Separator(const char* s)
        {
            if (g_ui.separatorText) {
                g_ui.separatorText(s);
            } else {
                Text(s);
            }
        }

        std::string Rgb(std::uint32_t v) { return std::format("{}, {}, {}", (v >> 16) & 255, (v >> 8) & 255, v & 255); }

        void __stdcall DrawPanel()
        {
            auto& s = GetSettings();
            auto& st = game::GetStatus();

            Separator("Fur color from hair color");
            bool enabled = s.enabled.load();
            if (g_ui.checkbox("Enabled", &enabled)) {
                s.enabled = enabled;
            }
            bool npcs = s.npcs.load();
            if (g_ui.checkbox("NPC werewolves too (their own hair color)", &npcs)) {
                s.npcs = npcs;
            }
            bool useHair = s.useHairColour.load();
            if (g_ui.checkbox("Use my hair color (off = color below)", &useHair)) {
                s.useHairColour = useHair;
            }
            if (!useHair) {
                int r = s.customR, g = s.customG, b = s.customB;
                if (g_ui.sliderInt("Red", &r, 0, 255, "%d", 0)) {
                    s.customR = r;
                }
                if (g_ui.sliderInt("Green", &g, 0, 255, "%d", 0)) {
                    s.customG = g;
                }
                if (g_ui.sliderInt("Blue", &b, 0, 255, "%d", 0)) {
                    s.customB = b;
                }
                Text("Values like a hair color: vanilla brown is 47, 41, 36, platinum blond 92, 88, 80.");
            }
            float d = s.darkness, sat = s.saturation, cap = s.satCap;
            if (g_ui.sliderFloat("Brightness (fur vs hair)", &d, 0.3f, 1.5f, "%.2f", 0)) {
                s.darkness = d;
            }
            if (g_ui.sliderFloat("Saturation (fur vs hair)", &sat, 0.0f, 1.0f, "%.2f", 0)) {
                s.saturation = sat;
            }
            if (g_ui.sliderFloat("Saturation limit", &cap, 0.0f, 0.5f, "%.2f", 0)) {
                s.satCap = cap;
            }
            Text("Changes show about a second after you let go (only while you are a werewolf).");
            if (g_ui.button("Save", ImVec2{ 0.0f, 0.0f })) {
                if (auto* t = SKSE::GetTaskInterface()) {
                    t->AddTask([]() { SaveSettings(); });
                }
            }

            Separator("Status");
            if (!st.werewolf) {
                Text("You are not a werewolf right now.");
            } else {
                const auto h = st.hairRGB.load();
                if (h != 0xFFFFFFFF) {
                    Text(std::format("Color used: {} ({})", Rgb(h),
                        !s.useHairColour ? "custom" : st.hairFromForm ? "your hair color" : "no hair color found, default brown"));
                }
                Text(std::format("Fur average (stored texture value): {}", Rgb(st.furRGB.load())));
                Text(std::format("Recoloured shapes: {}{}", st.shapesOurs.load(), st.generating ? "  (making textures...)" : ""));
            }
            if (s.npcs && st.npcs.load() > 0) {
                Text(std::format("NPC werewolves recoloured: {} ({} shapes)", st.npcs.load(), st.npcShapes.load()));
            }
            const auto msg = game::Message();
            if (!msg.empty()) {
                Text(msg);
            }
        }

        template <class T>
        bool Resolve(HMODULE m, const char* name, T& out)
        {
            out = reinterpret_cast<T>(GetProcAddress(m, name));
            return out != nullptr;
        }
    }

    void Install()
    {
        const HMODULE m = GetModuleHandleW(L"SKSEMenuFramework.dll");
        if (!m) {
            SKSE::log::info("SKSE Menu Framework not found: settings only in WerewolfHairColorSync.ini");
            return;
        }
        using FnAddSectionItem = void (*)(const char*, void(__stdcall*)());
        FnAddSectionItem addSection = nullptr;
        const bool ok = Resolve(m, "AddSectionItem", addSection) && Resolve(m, "igCheckbox", g_ui.checkbox) &&
                        Resolve(m, "igSliderFloat", g_ui.sliderFloat) && Resolve(m, "igSliderInt", g_ui.sliderInt) &&
                        Resolve(m, "igButton", g_ui.button) && Resolve(m, "igTextUnformatted", g_ui.text);
        Resolve(m, "igSeparatorText", g_ui.separatorText);
        if (!ok) {
            SKSE::log::warn("SKSE Menu Framework exports incomplete: settings only in WerewolfHairColorSync.ini");
            return;
        }
        addSection("Werewolf Hair Color Sync/Settings", &DrawPanel);
        SKSE::log::info("Settings page registered with SKSE Menu Framework");
    }
}
