// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Saruzoru

#pragma once
// Plain C++ (no game code): read a DDS texture's top mip into RGBA8, write an RGBA8 DDS with a full mip chain.
#include <cstdint>
#include <string>
#include <vector>

namespace hwc
{
    struct Image
    {
        std::uint32_t             width = 0;
        std::uint32_t             height = 0;
        std::vector<std::uint8_t> rgba;   // width * height * 4, values as stored in the file
    };

    // supported: BC1, BC3, BC7 (UNORM and SRGB), R8G8B8A8, B8G8R8A8, R8 (single channel -> r=g=b=a)
    // srgb is set when the file's format is an *_SRGB one
    bool ReadDds(const std::wstring& path, Image& out, bool& srgb, std::string& why);
    bool ReadDdsMemory(const std::uint8_t* data, std::size_t size, Image& out, bool& srgb, std::string& why);

    // writes to path + ".tmp" first, then renames (a reader never sees half a file)
    bool WriteDdsRgba8(const std::wstring& path, const Image& img, bool srgb, std::string& why);

    // block decoders, one 4x4 block -> 16 RGBA texels (row-major)
    void DecodeBC1(const std::uint8_t* block, std::uint8_t out[64], bool punchThrough);
    void DecodeBC3(const std::uint8_t* block, std::uint8_t out[64]);
    void DecodeBC7(const std::uint8_t* block, std::uint8_t out[64]);
}
