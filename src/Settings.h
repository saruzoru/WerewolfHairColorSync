// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Saruzoru

#pragma once

namespace hwc
{
    // Written by the F1 page (render thread), read by the game thread: atomics only.
    struct Settings
    {
        std::atomic<bool>  enabled{ true };
        std::atomic<bool>  useHairColour{ true };   // false = customColour (player only)
        std::atomic<bool>  npcs{ true };            // NPC werewolves too, each with their own hair colour
        std::atomic<int>   customR{ 47 }, customG{ 41 }, customB{ 36 };
        std::atomic<float> darkness{ 0.80f };
        std::atomic<float> saturation{ 0.80f };
        std::atomic<float> satCap{ 0.30f };
    };

    Settings& GetSettings();
    void      LoadSettings();
    void      SaveSettings();
    bool      ReloadIfChanged();   // main thread, once a second: re-read the INI when its file time changed
}
