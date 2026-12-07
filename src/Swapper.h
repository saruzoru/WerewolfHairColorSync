// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Saruzoru

#pragma once

namespace hwc::game
{
    struct Status
    {
        std::atomic<std::uint32_t> hairRGB{ 0xFFFFFFFF };   // 0xFFFFFFFF = none read yet
        std::atomic<bool>          hairFromForm{ false };
        std::atomic<std::uint32_t> furRGB{ 0 };            // average fur, sRGB as stored
        std::atomic<int>           shapesOurs{ 0 };
        std::atomic<int>           npcs{ 0 };               // NPC werewolves recoloured right now
        std::atomic<int>           npcShapes{ 0 };
        std::atomic<bool>          generating{ false };
        std::atomic<bool>          werewolf{ false };
        std::mutex                 m;
        std::string                message;                 // last notable event, for the F1 page
    };

    Status&     GetStatus();
    std::string Message();
    void        Install();        // SKSEPlugin_Load: starts the 1 s check
    void        OnDataLoaded();   // finds WerewolfBeastRace
}
