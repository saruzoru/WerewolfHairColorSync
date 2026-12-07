// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Saruzoru

#pragma once
// Plain C++ (no game code): hair colour -> fur colour, and the per-texel recolour.
// 1.2.0: the fur's average brightness targets the HAIR value (x darkness), not today's fur (1.1: Medium Brown hair =
// today's fur x 0.8, which left every coat near-black in game). Each texture is scaled by its own average fur
// brightness, so any werewolf texture lands on the same target. Hue / saturation as the offline test v3.
#include "Dds.h"

namespace hwc
{
    struct Params
    {
        float darkness = 0.80f;     // fur vs hair brightness (linear)
        float saturation = 0.80f;   // fur saturation = hair saturation x this ...
        float satCap = 0.30f;       // ... at most this (user defaults 2026-12-06, set in game)
        float brightPow = 0.60f;    // hair brighter than Medium Brown: the excess is compressed by this power
        float maxFur = 150.0f;      // brightest average fur (sRGB 0..255)
        bool  warm = true;          // keep fur hues red .. golden (blond tints are yellow-green in Skyrim)
    };

    struct FurColour
    {
        float target = 0.02f;              // wanted average fur luminance, linear 0..1
        float chroma[3] = { 1, 1, 1 };     // linear rgb with luminance 1
        float preview[3] = { 0, 0, 0 };    // sRGB 0..1 of the average fur (for the menu)
    };

    FurColour FurFromHair(const std::uint8_t hair[3], const Params& p);

    // Brightness factor that brings a texture's fur to fur.target: shells by the mean of their strands (alpha > 0.5),
    // painted textures by the median of the fully weighted texels.
    float FurFactor(const Image& img, const FurColour& fur, const Image* weight, bool shell);

    // weight (may be null = 1 everywhere): any size, sampled bilinearly in UV; its red channel 0..255 = 0..1.
    // kFixed > 0: use this brightness factor (1.2.1: a body / head texture takes its own shell's factor, so painted fur
    // and shell fur keep the balance the texture author gave them). Otherwise FurFactor(). Returns the factor used.
    float Recolour(Image& img, bool srgb, const FurColour& fur, const Image* weight, bool shell, float kFixed = 0.0f);

    // stable short hash of everything that decides a generated texture
    std::uint32_t Hash(const void* data, std::size_t size, std::uint32_t seed = 2166136261u);
}
