// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Saruzoru

#include "Dds.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace hwc
{
    namespace
    {
        // ---------- BC7 ----------
        struct Bc7Mode
        {
            int ns, pb, rb, isb, cb, ab, epb, spb, ib, ib2;
        };
        constexpr Bc7Mode kModes[8] = {
            { 3, 4, 0, 0, 4, 0, 1, 0, 3, 0 },
            { 2, 6, 0, 0, 6, 0, 0, 1, 3, 0 },
            { 3, 6, 0, 0, 5, 0, 0, 0, 2, 0 },
            { 2, 6, 0, 0, 7, 0, 1, 0, 2, 0 },
            { 1, 0, 2, 1, 5, 6, 0, 0, 2, 3 },
            { 1, 0, 2, 0, 7, 8, 0, 0, 2, 2 },
            { 1, 0, 0, 0, 7, 7, 1, 0, 4, 0 },
            { 2, 6, 0, 0, 5, 5, 1, 0, 2, 0 },
        };

        // 2-subset partitions: bit i set = texel i is in subset 1
        constexpr std::uint16_t kP2[64] = {
            0xCCCC, 0x8888, 0xEEEE, 0xECC8, 0xC880, 0xFEEC, 0xFEC8, 0xEC80, 0xC800, 0xFFEC, 0xFE80, 0xE800, 0xFFE8,
            0xFF00, 0xFFF0, 0xF000, 0xF710, 0x008E, 0x7100, 0x08CE, 0x008C, 0x7310, 0x3100, 0x8CCE, 0x088C, 0x3110,
            0x6666, 0x366C, 0x17E8, 0x0FF0, 0x718E, 0x399C, 0xAAAA, 0xF0F0, 0x5A5A, 0x33CC, 0x3C3C, 0x55AA, 0x9696,
            0xA55A, 0x73CE, 0x13C8, 0x324C, 0x3BDC, 0x6996, 0xC33C, 0x9966, 0x0660, 0x0272, 0x04E4, 0x4E40, 0x2720,
            0xC936, 0x936C, 0x39C6, 0x639C, 0x9336, 0x9CC6, 0x817E, 0xE718, 0xCCF0, 0x0FCC, 0x7744, 0xEE22,
        };

        constexpr std::uint8_t kP3[64][16] = {
            { 0, 0, 1, 1, 0, 0, 1, 1, 0, 2, 2, 1, 2, 2, 2, 2 }, { 0, 0, 0, 1, 0, 0, 1, 1, 2, 2, 1, 1, 2, 2, 2, 1 },
            { 0, 0, 0, 0, 2, 0, 0, 1, 2, 2, 1, 1, 2, 2, 1, 1 }, { 0, 2, 2, 2, 0, 0, 2, 2, 0, 0, 1, 1, 0, 1, 1, 1 },
            { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 2, 2, 1, 1, 2, 2 }, { 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 2, 2, 0, 0, 2, 2 },
            { 0, 0, 2, 2, 0, 0, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1 }, { 0, 0, 1, 1, 0, 0, 1, 1, 2, 2, 1, 1, 2, 2, 1, 1 },
            { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2 }, { 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2 },
            { 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2 }, { 0, 0, 1, 2, 0, 0, 1, 2, 0, 0, 1, 2, 0, 0, 1, 2 },
            { 0, 1, 1, 2, 0, 1, 1, 2, 0, 1, 1, 2, 0, 1, 1, 2 }, { 0, 1, 2, 2, 0, 1, 2, 2, 0, 1, 2, 2, 0, 1, 2, 2 },
            { 0, 0, 1, 1, 0, 1, 1, 2, 1, 1, 2, 2, 1, 2, 2, 2 }, { 0, 0, 1, 1, 2, 0, 0, 1, 2, 2, 0, 0, 2, 2, 2, 0 },
            { 0, 0, 0, 1, 0, 0, 1, 1, 0, 1, 1, 2, 1, 1, 2, 2 }, { 0, 1, 1, 1, 0, 0, 1, 1, 2, 0, 0, 1, 2, 2, 0, 0 },
            { 0, 0, 0, 0, 1, 1, 2, 2, 1, 1, 2, 2, 1, 1, 2, 2 }, { 0, 0, 2, 2, 0, 0, 2, 2, 0, 0, 2, 2, 1, 1, 1, 1 },
            { 0, 1, 1, 1, 0, 1, 1, 1, 0, 2, 2, 2, 0, 2, 2, 2 }, { 0, 0, 0, 1, 0, 0, 0, 1, 2, 2, 2, 1, 2, 2, 2, 1 },
            { 0, 0, 0, 0, 0, 0, 1, 1, 0, 1, 2, 2, 0, 1, 2, 2 }, { 0, 0, 0, 0, 1, 1, 0, 0, 2, 2, 1, 0, 2, 2, 1, 0 },
            { 0, 1, 2, 2, 0, 1, 2, 2, 0, 0, 1, 1, 0, 0, 0, 0 }, { 0, 0, 1, 2, 0, 0, 1, 2, 1, 1, 2, 2, 2, 2, 2, 2 },
            { 0, 1, 1, 0, 1, 2, 2, 1, 1, 2, 2, 1, 0, 1, 1, 0 }, { 0, 0, 0, 0, 0, 1, 1, 0, 1, 2, 2, 1, 1, 2, 2, 1 },
            { 0, 0, 2, 2, 1, 1, 0, 2, 1, 1, 0, 2, 0, 0, 2, 2 }, { 0, 1, 1, 0, 0, 1, 1, 0, 2, 0, 0, 2, 2, 2, 2, 2 },
            { 0, 0, 1, 1, 0, 1, 2, 2, 0, 1, 2, 2, 0, 0, 1, 1 }, { 0, 0, 0, 0, 2, 0, 0, 0, 2, 2, 1, 1, 2, 2, 2, 1 },
            { 0, 0, 0, 0, 0, 0, 0, 2, 1, 1, 2, 2, 1, 2, 2, 2 }, { 0, 2, 2, 2, 0, 0, 2, 2, 0, 0, 1, 2, 0, 0, 1, 1 },
            { 0, 0, 1, 1, 0, 0, 1, 2, 0, 0, 2, 2, 0, 2, 2, 2 }, { 0, 1, 2, 0, 0, 1, 2, 0, 0, 1, 2, 0, 0, 1, 2, 0 },
            { 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 0, 0, 0, 0 }, { 0, 1, 2, 0, 1, 2, 0, 1, 2, 0, 1, 2, 0, 1, 2, 0 },
            { 0, 1, 2, 0, 2, 0, 1, 2, 1, 2, 0, 1, 0, 1, 2, 0 }, { 0, 0, 1, 1, 2, 2, 0, 0, 1, 1, 2, 2, 0, 0, 1, 1 },
            { 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 0, 0, 0, 0, 1, 1 }, { 0, 1, 0, 1, 0, 1, 0, 1, 2, 2, 2, 2, 2, 2, 2, 2 },
            { 0, 0, 0, 0, 0, 0, 0, 0, 2, 1, 2, 1, 2, 1, 2, 1 }, { 0, 0, 2, 2, 1, 1, 2, 2, 0, 0, 2, 2, 1, 1, 2, 2 },
            { 0, 0, 2, 2, 0, 0, 1, 1, 0, 0, 2, 2, 0, 0, 1, 1 }, { 0, 2, 2, 0, 1, 2, 2, 1, 0, 2, 2, 0, 1, 2, 2, 1 },
            { 0, 1, 0, 1, 2, 2, 2, 2, 2, 2, 2, 2, 0, 1, 0, 1 }, { 0, 0, 0, 0, 2, 1, 2, 1, 2, 1, 2, 1, 2, 1, 2, 1 },
            { 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 2, 2, 2, 2 }, { 0, 2, 2, 2, 0, 1, 1, 1, 0, 2, 2, 2, 0, 1, 1, 1 },
            { 0, 0, 0, 2, 1, 1, 1, 2, 0, 0, 0, 2, 1, 1, 1, 2 }, { 0, 0, 0, 0, 2, 1, 1, 2, 2, 1, 1, 2, 2, 1, 1, 2 },
            { 0, 2, 2, 2, 0, 1, 1, 1, 0, 1, 1, 1, 0, 2, 2, 2 }, { 0, 0, 0, 2, 1, 1, 1, 2, 1, 1, 1, 2, 0, 0, 0, 2 },
            { 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 2, 2, 2, 2 }, { 0, 0, 0, 0, 0, 0, 0, 0, 2, 1, 1, 2, 2, 1, 1, 2 },
            { 0, 1, 1, 0, 0, 1, 1, 0, 2, 2, 2, 2, 2, 2, 2, 2 }, { 0, 0, 2, 2, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 2, 2 },
            { 0, 0, 2, 2, 1, 1, 2, 2, 1, 1, 2, 2, 0, 0, 2, 2 }, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 1, 1, 2 },
            { 0, 0, 0, 2, 0, 0, 0, 1, 0, 0, 0, 2, 0, 0, 0, 1 }, { 0, 2, 2, 2, 1, 2, 2, 2, 0, 2, 2, 2, 1, 2, 2, 2 },
            { 0, 1, 0, 1, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2 }, { 0, 1, 1, 1, 2, 0, 1, 1, 2, 2, 0, 1, 2, 2, 2, 0 },
        };

        constexpr std::uint8_t kA2[64] = { 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15,
                                           15, 2, 8, 2, 2, 8, 8, 15, 2, 8, 2, 2, 8, 8, 2, 2,
                                           15, 15, 6, 8, 2, 8, 15, 15, 2, 8, 2, 2, 2, 15, 15, 6,
                                           6, 2, 6, 8, 15, 15, 2, 2, 15, 15, 15, 15, 15, 2, 2, 15 };
        constexpr std::uint8_t kA3a[64] = { 3, 3, 15, 15, 8, 3, 15, 15, 8, 8, 6, 6, 6, 5, 3, 3,
                                            3, 3, 8, 15, 3, 3, 6, 10, 5, 8, 8, 6, 8, 5, 15, 15,
                                            8, 15, 3, 5, 6, 10, 8, 15, 15, 3, 15, 5, 15, 15, 15, 15,
                                            3, 15, 5, 5, 5, 8, 5, 10, 5, 10, 8, 13, 15, 12, 3, 3 };
        constexpr std::uint8_t kA3b[64] = { 15, 8, 8, 3, 15, 15, 3, 8, 15, 15, 15, 15, 15, 15, 15, 8,
                                            15, 8, 15, 3, 15, 8, 15, 8, 3, 15, 6, 10, 15, 15, 10, 8,
                                            15, 3, 15, 10, 10, 8, 9, 10, 6, 15, 8, 15, 3, 6, 6, 8,
                                            15, 3, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 3, 15, 15, 8 };

        constexpr std::uint8_t kW2[4] = { 0, 21, 43, 64 };
        constexpr std::uint8_t kW3[8] = { 0, 9, 18, 27, 37, 46, 55, 64 };
        constexpr std::uint8_t kW4[16] = { 0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64 };

        const std::uint8_t* Weights(int bits)
        {
            return bits == 2 ? kW2 : bits == 3 ? kW3 : kW4;
        }

        struct Bits
        {
            const std::uint8_t* d;
            int                 pos = 0;
            std::uint32_t       Read(int n)
            {
                std::uint32_t v = 0;
                for (int i = 0; i < n; ++i, ++pos) {
                    v |= static_cast<std::uint32_t>((d[pos >> 3] >> (pos & 7)) & 1) << i;
                }
                return v;
            }
        };

        int Subset(int ns, int part, int i)
        {
            if (ns == 2) {
                return (kP2[part] >> i) & 1;
            }
            if (ns == 3) {
                return kP3[part][i];
            }
            return 0;
        }

        bool IsAnchor(int ns, int part, int i)
        {
            if (i == 0) {
                return true;
            }
            if (ns == 2) {
                return i == kA2[part];
            }
            if (ns == 3) {
                return i == kA3a[part] || i == kA3b[part];
            }
            return false;
        }

        std::uint8_t Expand(std::uint32_t v, int bits)
        {
            v <<= (8 - bits);
            v |= v >> bits;
            return static_cast<std::uint8_t>(v);
        }

        std::uint8_t Lerp(int a, int b, int w)
        {
            return static_cast<std::uint8_t>(((64 - w) * a + w * b + 32) >> 6);
        }
    }

    void DecodeBC7(const std::uint8_t* block, std::uint8_t out[64])
    {
        int mode = 0;
        while (mode < 8 && !((block[0] >> mode) & 1)) {
            ++mode;
        }
        if (mode == 8) {
            std::memset(out, 0, 64);
            return;
        }
        const Bc7Mode& m = kModes[mode];
        Bits           br{ block, mode + 1 };
        const int      part = static_cast<int>(br.Read(m.pb));
        const int      rot = static_cast<int>(br.Read(m.rb));
        const int      isel = static_cast<int>(br.Read(m.isb));

        std::uint32_t ep[6][4]{};
        const int     ne = m.ns * 2;
        for (int c = 0; c < 3; ++c) {
            for (int i = 0; i < ne; ++i) {
                ep[i][c] = br.Read(m.cb);
            }
        }
        if (m.ab) {
            for (int i = 0; i < ne; ++i) {
                ep[i][3] = br.Read(m.ab);
            }
        }
        std::uint32_t p[6]{};
        if (m.epb) {
            for (int i = 0; i < ne; ++i) {
                p[i] = br.Read(1);
            }
        } else if (m.spb) {
            for (int s = 0; s < m.ns; ++s) {
                p[2 * s] = p[2 * s + 1] = br.Read(1);
            }
        }
        const bool    hasP = m.epb || m.spb;
        std::uint8_t  e8[6][4]{};
        for (int i = 0; i < ne; ++i) {
            for (int c = 0; c < 4; ++c) {
                if (c == 3 && !m.ab) {
                    e8[i][c] = 255;
                    continue;
                }
                int           bits = c == 3 ? m.ab : m.cb;
                std::uint32_t v = ep[i][c];
                if (hasP) {
                    v = (v << 1) | p[i];
                    ++bits;
                }
                e8[i][c] = Expand(v, bits);
            }
        }

        int idx1[16], idx2[16]{};
        for (int i = 0; i < 16; ++i) {
            const int bits = IsAnchor(m.ns, part, i) ? m.ib - 1 : m.ib;
            idx1[i] = static_cast<int>(br.Read(bits));
        }
        if (m.ib2) {
            for (int i = 0; i < 16; ++i) {
                idx2[i] = static_cast<int>(br.Read(i == 0 ? m.ib2 - 1 : m.ib2));
            }
        }

        for (int i = 0; i < 16; ++i) {
            const int s = Subset(m.ns, part, i);
            const std::uint8_t* a = e8[2 * s];
            const std::uint8_t* b = e8[2 * s + 1];
            int cw, aw;
            if (m.ib2) {
                const int* ci = isel ? idx2 : idx1;
                const int* ai = isel ? idx1 : idx2;
                const int  cbits = isel ? m.ib2 : m.ib;
                const int  abits = isel ? m.ib : m.ib2;
                cw = Weights(cbits)[ci[i]];
                aw = Weights(abits)[ai[i]];
            } else {
                cw = aw = Weights(m.ib)[idx1[i]];
            }
            std::uint8_t* o = out + i * 4;
            o[0] = Lerp(a[0], b[0], cw);
            o[1] = Lerp(a[1], b[1], cw);
            o[2] = Lerp(a[2], b[2], cw);
            o[3] = Lerp(a[3], b[3], aw);
            if (rot == 1) {
                std::swap(o[0], o[3]);
            } else if (rot == 2) {
                std::swap(o[1], o[3]);
            } else if (rot == 3) {
                std::swap(o[2], o[3]);
            }
        }
    }

    void DecodeBC1(const std::uint8_t* block, std::uint8_t out[64], bool punchThrough)
    {
        const std::uint16_t c0 = static_cast<std::uint16_t>(block[0] | (block[1] << 8));
        const std::uint16_t c1 = static_cast<std::uint16_t>(block[2] | (block[3] << 8));
        std::uint8_t        pal[4][4];
        auto                unpack = [](std::uint16_t c, std::uint8_t* o) {
            const int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
            o[0] = static_cast<std::uint8_t>((r << 3) | (r >> 2));
            o[1] = static_cast<std::uint8_t>((g << 2) | (g >> 4));
            o[2] = static_cast<std::uint8_t>((b << 3) | (b >> 2));
            o[3] = 255;
        };
        unpack(c0, pal[0]);
        unpack(c1, pal[1]);
        if (c0 > c1 || !punchThrough) {
            for (int c = 0; c < 3; ++c) {
                pal[2][c] = static_cast<std::uint8_t>((2 * pal[0][c] + pal[1][c] + 1) / 3);
                pal[3][c] = static_cast<std::uint8_t>((pal[0][c] + 2 * pal[1][c] + 1) / 3);
            }
            pal[2][3] = pal[3][3] = 255;
        } else {
            for (int c = 0; c < 3; ++c) {
                pal[2][c] = static_cast<std::uint8_t>((pal[0][c] + pal[1][c] + 1) / 2);
                pal[3][c] = 0;
            }
            pal[2][3] = 255;
            pal[3][3] = 0;
        }
        const std::uint32_t idx = block[4] | (block[5] << 8) | (block[6] << 16) | (static_cast<std::uint32_t>(block[7]) << 24);
        for (int i = 0; i < 16; ++i) {
            std::memcpy(out + i * 4, pal[(idx >> (2 * i)) & 3], 4);
        }
    }

    void DecodeBC3(const std::uint8_t* block, std::uint8_t out[64])
    {
        DecodeBC1(block + 8, out, false);
        const int    a0 = block[0], a1 = block[1];
        std::uint8_t pal[8];
        pal[0] = static_cast<std::uint8_t>(a0);
        pal[1] = static_cast<std::uint8_t>(a1);
        if (a0 > a1) {
            for (int i = 1; i < 7; ++i) {
                pal[i + 1] = static_cast<std::uint8_t>(((7 - i) * a0 + i * a1 + 3) / 7);
            }
        } else {
            for (int i = 1; i < 5; ++i) {
                pal[i + 1] = static_cast<std::uint8_t>(((5 - i) * a0 + i * a1 + 2) / 5);
            }
            pal[6] = 0;
            pal[7] = 255;
        }
        std::uint64_t bits = 0;
        for (int i = 0; i < 6; ++i) {
            bits |= static_cast<std::uint64_t>(block[2 + i]) << (8 * i);
        }
        for (int i = 0; i < 16; ++i) {
            out[i * 4 + 3] = pal[(bits >> (3 * i)) & 7];
        }
    }

    namespace
    {
        constexpr std::uint32_t FourCC(char a, char b, char c, char d)
        {
            return static_cast<std::uint32_t>(a) | (static_cast<std::uint32_t>(b) << 8) | (static_cast<std::uint32_t>(c) << 16) |
                   (static_cast<std::uint32_t>(d) << 24);
        }

        enum class Fmt
        {
            kUnknown,
            kBC1,
            kBC3,
            kBC7,
            kRGBA8,
            kBGRA8,
            kR8
        };

        std::uint32_t U32(const std::uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<std::uint32_t>(p[3]) << 24); }
    }

    bool ReadDdsMemory(const std::uint8_t* data, std::size_t size, Image& out, bool& srgb, std::string& why)
    {
        srgb = false;
        if (size < 128 || U32(data) != FourCC('D', 'D', 'S', ' ')) {
            why = "not a DDS file";
            return false;
        }
        const std::uint8_t* h = data + 4;
        const std::uint32_t height = U32(h + 8), width = U32(h + 12);
        const std::uint8_t* pf = h + 72;
        const std::uint32_t pfFlags = U32(pf + 4), four = U32(pf + 8), bitCount = U32(pf + 12);
        const std::uint32_t rMask = U32(pf + 16);
        std::size_t         off = 128;
        Fmt                 fmt = Fmt::kUnknown;
        if ((pfFlags & 0x4) && four == FourCC('D', 'X', '1', '0')) {
            if (size < 148) {
                why = "truncated DX10 header";
                return false;
            }
            const std::uint32_t dxgi = U32(data + 128);
            off = 148;
            switch (dxgi) {
            case 71: fmt = Fmt::kBC1; break;
            case 72: fmt = Fmt::kBC1; srgb = true; break;
            case 77: fmt = Fmt::kBC3; break;
            case 78: fmt = Fmt::kBC3; srgb = true; break;
            case 98: fmt = Fmt::kBC7; break;
            case 99: fmt = Fmt::kBC7; srgb = true; break;
            case 28: fmt = Fmt::kRGBA8; break;
            case 29: fmt = Fmt::kRGBA8; srgb = true; break;
            case 87: fmt = Fmt::kBGRA8; break;
            case 91: fmt = Fmt::kBGRA8; srgb = true; break;
            case 61: fmt = Fmt::kR8; break;
            default:
                why = "unsupported DXGI format " + std::to_string(dxgi);
                return false;
            }
        } else if (pfFlags & 0x4) {
            if (four == FourCC('D', 'X', 'T', '1')) {
                fmt = Fmt::kBC1;
            } else if (four == FourCC('D', 'X', 'T', '5') || four == FourCC('D', 'X', 'T', '4')) {
                fmt = Fmt::kBC3;
            } else {
                why = "unsupported FourCC";
                return false;
            }
        } else if (bitCount == 32) {
            fmt = rMask == 0x000000FF ? Fmt::kRGBA8 : Fmt::kBGRA8;
        } else if (bitCount == 8) {
            fmt = Fmt::kR8;
        } else {
            why = "unsupported uncompressed layout";
            return false;
        }
        if (!width || !height || width > 16384 || height > 16384) {
            why = "bad size";
            return false;
        }
        out.width = width;
        out.height = height;
        out.rgba.assign(static_cast<std::size_t>(width) * height * 4, 0);
        const std::uint8_t* src = data + off;
        const std::size_t   avail = size - off;
        if (fmt == Fmt::kBC1 || fmt == Fmt::kBC3 || fmt == Fmt::kBC7) {
            const std::uint32_t bw = (width + 3) / 4, bh = (height + 3) / 4;
            const std::size_t   bs = fmt == Fmt::kBC1 ? 8 : 16;
            if (avail < static_cast<std::size_t>(bw) * bh * bs) {
                why = "truncated block data";
                return false;
            }
            std::uint8_t px[64];
            for (std::uint32_t by = 0; by < bh; ++by) {
                for (std::uint32_t bx = 0; bx < bw; ++bx) {
                    const std::uint8_t* blk = src + (static_cast<std::size_t>(by) * bw + bx) * bs;
                    if (fmt == Fmt::kBC1) {
                        DecodeBC1(blk, px, true);
                    } else if (fmt == Fmt::kBC3) {
                        DecodeBC3(blk, px);
                    } else {
                        DecodeBC7(blk, px);
                    }
                    for (int y = 0; y < 4; ++y) {
                        const std::uint32_t yy = by * 4 + y;
                        if (yy >= height) {
                            break;
                        }
                        for (int x = 0; x < 4; ++x) {
                            const std::uint32_t xx = bx * 4 + x;
                            if (xx >= width) {
                                break;
                            }
                            std::memcpy(&out.rgba[(static_cast<std::size_t>(yy) * width + xx) * 4], px + (y * 4 + x) * 4, 4);
                        }
                    }
                }
            }
            return true;
        }
        const std::size_t bpp = fmt == Fmt::kR8 ? 1 : 4;
        if (avail < static_cast<std::size_t>(width) * height * bpp) {
            why = "truncated pixel data";
            return false;
        }
        for (std::size_t i = 0, n = static_cast<std::size_t>(width) * height; i < n; ++i) {
            std::uint8_t* o = &out.rgba[i * 4];
            const std::uint8_t* s = src + i * bpp;
            if (fmt == Fmt::kR8) {
                o[0] = o[1] = o[2] = o[3] = s[0];
            } else if (fmt == Fmt::kRGBA8) {
                std::memcpy(o, s, 4);
            } else {
                o[0] = s[2];
                o[1] = s[1];
                o[2] = s[0];
                o[3] = s[3];
            }
        }
        return true;
    }

    bool ReadDds(const std::wstring& path, Image& out, bool& srgb, std::string& why)
    {
        std::ifstream f(std::filesystem::path(path), std::ios::binary);
        if (!f) {
            why = "cannot open";
            return false;
        }
        std::vector<std::uint8_t> data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        return ReadDdsMemory(data.data(), data.size(), out, srgb, why);
    }

    bool WriteDdsRgba8(const std::wstring& path, const Image& img, bool srgb, std::string& why)
    {
        std::uint32_t mips = 1;
        for (std::uint32_t w = img.width, h = img.height; w > 1 || h > 1; w = std::max(1u, w / 2), h = std::max(1u, h / 2)) {
            ++mips;
        }
        std::uint8_t hdr[148]{};
        auto         put = [&](std::size_t o, std::uint32_t v) { std::memcpy(hdr + o, &v, 4); };
        put(0, FourCC('D', 'D', 'S', ' '));
        put(4, 124);
        put(8, 0x1 | 0x2 | 0x4 | 0x1000 | 0x8 | 0x20000);   // caps, height, width, pixelformat, pitch, mipmapcount
        put(12, img.height);
        put(16, img.width);
        put(20, img.width * 4);
        put(28, mips);
        put(76, 32);
        put(80, 0x4);
        put(84, FourCC('D', 'X', '1', '0'));
        put(108, 0x1000 | 0x8 | 0x400000);                   // texture, complex, mipmap
        put(128, srgb ? 29u : 28u);                           // R8G8B8A8_UNORM(_SRGB)
        put(132, 3);                                          // TEXTURE2D
        put(140, 1);                                          // array size

        const std::filesystem::path final(path);
        std::filesystem::path       tmp = final;
        tmp += L".tmp";
        {
            std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
            if (!f) {
                why = "cannot create the output file";
                return false;
            }
            f.write(reinterpret_cast<const char*>(hdr), sizeof(hdr));
            std::vector<std::uint8_t> cur = img.rgba, next;
            std::uint32_t             w = img.width, h = img.height;
            for (std::uint32_t level = 0; level < mips; ++level) {
                f.write(reinterpret_cast<const char*>(cur.data()), static_cast<std::streamsize>(cur.size()));
                if (level + 1 == mips) {
                    break;
                }
                const std::uint32_t nw = std::max(1u, w / 2), nh = std::max(1u, h / 2);
                next.assign(static_cast<std::size_t>(nw) * nh * 4, 0);
                for (std::uint32_t y = 0; y < nh; ++y) {
                    for (std::uint32_t x = 0; x < nw; ++x) {
                        for (int c = 0; c < 4; ++c) {
                            unsigned s = 0;
                            for (std::uint32_t dy = 0; dy < 2; ++dy) {
                                for (std::uint32_t dx = 0; dx < 2; ++dx) {
                                    const std::uint32_t sx = std::min(w - 1, x * 2 + dx), sy = std::min(h - 1, y * 2 + dy);
                                    s += cur[(static_cast<std::size_t>(sy) * w + sx) * 4 + c];
                                }
                            }
                            next[(static_cast<std::size_t>(y) * nw + x) * 4 + c] = static_cast<std::uint8_t>((s + 2) / 4);
                        }
                    }
                }
                cur.swap(next);
                w = nw;
                h = nh;
            }
            if (!f) {
                why = "write failed (disk full?)";
                return false;
            }
        }
        std::error_code ec;
        std::filesystem::rename(tmp, final, ec);
        if (ec) {
            std::filesystem::remove(tmp, ec);
            why = "could not rename the finished file";
            return false;
        }
        return true;
    }
}
