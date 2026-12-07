// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Saruzoru

#include "Recolour.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace hwc
{
    namespace
    {
        constexpr float kLW[3] = { 0.2126f, 0.7152f, 0.0722f };
        constexpr float kRefHair[3] = { 47.0f, 41.0f, 36.0f };     // HairColor08MediumBrown = today's fur
        constexpr float kWarmMax = 32.0f;                          // degrees

        double ToLin(double c) { return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); }
        double ToSrgb(double c) { return c <= 0.0031308 ? c * 12.92 : 1.055 * std::pow(std::max(c, 0.0), 1.0 / 2.4) - 0.055; }

        double Lum(const double c[3]) { return c[0] * kLW[0] + c[1] * kLW[1] + c[2] * kLW[2]; }

        // colorsys.rgb_to_hsv / hsv_to_rgb
        void RgbToHsv(const double c[3], double& h, double& s, double& v)
        {
            const double mx = std::max({ c[0], c[1], c[2] }), mn = std::min({ c[0], c[1], c[2] });
            v = mx;
            if (mx == mn) {
                h = s = 0.0;
                return;
            }
            s = (mx - mn) / mx;
            const double rc = (mx - c[0]) / (mx - mn), gc = (mx - c[1]) / (mx - mn), bc = (mx - c[2]) / (mx - mn);
            if (c[0] == mx) {
                h = bc - gc;
            } else if (c[1] == mx) {
                h = 2.0 + rc - bc;
            } else {
                h = 4.0 + gc - rc;
            }
            h = h / 6.0;
            h -= std::floor(h);
        }

        void HsvToRgb(double h, double s, double v, double o[3])
        {
            if (s == 0.0) {
                o[0] = o[1] = o[2] = v;
                return;
            }
            int          i = static_cast<int>(h * 6.0);
            const double f = h * 6.0 - i;
            const double p = v * (1.0 - s), q = v * (1.0 - s * f), t = v * (1.0 - s * (1.0 - f));
            switch (((i % 6) + 6) % 6) {
            case 0: o[0] = v; o[1] = t; o[2] = p; break;
            case 1: o[0] = q; o[1] = v; o[2] = p; break;
            case 2: o[0] = p; o[1] = v; o[2] = t; break;
            case 3: o[0] = p; o[1] = q; o[2] = v; break;
            case 4: o[0] = t; o[1] = p; o[2] = v; break;
            default: o[0] = v; o[1] = p; o[2] = q; break;
            }
        }

        struct LinLut
        {
            float v[256];
            LinLut()
            {
                for (int i = 0; i < 256; ++i) {
                    v[i] = static_cast<float>(ToLin(i / 255.0));
                }
            }
        };
        const LinLut& Lut()
        {
            static LinLut l;
            return l;
        }

        float SampleWeight(const Image& w, float u, float v)
        {
            const float x = u * w.width - 0.5f, y = v * w.height - 0.5f;
            const int   x0 = static_cast<int>(std::floor(x)), y0 = static_cast<int>(std::floor(y));
            const float fx = x - x0, fy = y - y0;
            auto at = [&](int xx, int yy) {
                xx = std::clamp(xx, 0, static_cast<int>(w.width) - 1);
                yy = std::clamp(yy, 0, static_cast<int>(w.height) - 1);
                return w.rgba[(static_cast<std::size_t>(yy) * w.width + xx) * 4] / 255.0f;
            };
            const float a = at(x0, y0) + (at(x0 + 1, y0) - at(x0, y0)) * fx;
            const float b = at(x0, y0 + 1) + (at(x0 + 1, y0 + 1) - at(x0, y0 + 1)) * fx;
            return a + (b - a) * fy;
        }
    }

    FurColour FurFromHair(const std::uint8_t hair[3], const Params& p)
    {
        FurColour out;
        double    h[3] = { hair[0] / 255.0, hair[1] / 255.0, hair[2] / 255.0 };
        double    hl[3] = { ToLin(h[0]), ToLin(h[1]), ToLin(h[2]) };
        double    rl[3] = { ToLin(kRefHair[0] / 255.0), ToLin(kRefHair[1] / 255.0), ToLin(kRefHair[2] / 255.0) };
        double    r = Lum(hl) / Lum(rl);   // hair brightness vs Medium Brown
        if (r > 1.0) {
            r = std::pow(r, static_cast<double>(p.brightPow));
        }
        const double maxLin = ToLin(std::clamp(p.maxFur, 10.0f, 255.0f) / 255.0);
        out.target = static_cast<float>(std::clamp(Lum(rl) * r * p.darkness, 0.002, maxLin));

        double hh, ss, vv;
        RgbToHsv(h, hh, ss, vv);
        if (p.warm) {
            double deg = hh * 360.0;
            if (deg > kWarmMax && deg <= 170.0) {
                deg = kWarmMax;
            } else if (deg > 170.0 && deg < 330.0) {
                ss *= 0.35;
            } else if (deg >= 330.0 || deg < 5.0) {
                deg = 5.0;
            }
            hh = deg / 360.0;
        }
        double c[3];
        HsvToRgb(hh, std::min(ss * p.saturation, static_cast<double>(p.satCap)), 1.0, c);
        double cl[3] = { ToLin(c[0]), ToLin(c[1]), ToLin(c[2]) };
        const double l = Lum(cl);
        for (int i = 0; i < 3; ++i) {
            out.chroma[i] = static_cast<float>(cl[i] / l);
        }
        for (int i = 0; i < 3; ++i) {
            out.preview[i] = static_cast<float>(std::clamp(ToSrgb(out.target * out.chroma[i]), 0.0, 1.0));
        }
        return out;
    }

    float FurFactor(const Image& img, const FurColour& fur, const Image* weight, bool shell)
    {
        const auto& lut = Lut();
        // shells: mean over visible strands (alpha > 0.5), they hold nothing but fur.
        // painted textures: median over fully weighted texels. Not the mean: Her Werewolf's body texture has a large
        // pale unused area around its UV islands, which pulled the mean up and left the painted fur dark (1.2.0).
        double      sum = 0.0;
        std::size_t n = 0;
        std::vector<float> vals;
        for (std::uint32_t y = 0; y < img.height; y += 2) {
            const float v = (y + 0.5f) / img.height;
            for (std::uint32_t x = 0; x < img.width; x += 2) {
                const std::uint8_t* px = &img.rgba[(static_cast<std::size_t>(y) * img.width + x) * 4];
                if (shell && px[3] < 128) {
                    continue;
                }
                if (weight && SampleWeight(*weight, (x + 0.5f) / img.width, v) < 0.99f) {
                    continue;
                }
                const float l = lut.v[px[0]] * kLW[0] + lut.v[px[1]] * kLW[1] + lut.v[px[2]] * kLW[2];
                if (shell) {
                    sum += l;
                    ++n;
                } else {
                    vals.push_back(l);
                }
            }
        }
        double avg = 0.0075;
        if (shell && n) {
            avg = sum / n;
        } else if (!shell && !vals.empty()) {
            const auto mid = vals.begin() + vals.size() / 2;
            std::nth_element(vals.begin(), mid, vals.end());
            avg = *mid;
        }
        return static_cast<float>(std::clamp(fur.target / std::max(avg, 1e-4), 0.1, 40.0));
    }

    float Recolour(Image& img, bool /*srgb: stored values are sRGB-encoded either way*/, const FurColour& fur, const Image* weight, bool shell,
        float kFixed)
    {
        const auto& lut = Lut();
        const float k = kFixed > 0.0f ? kFixed : FurFactor(img, fur, weight, shell);
        for (std::uint32_t y = 0; y < img.height; ++y) {
            const float v = (y + 0.5f) / img.height;
            for (std::uint32_t x = 0; x < img.width; ++x) {
                std::uint8_t* px = &img.rgba[(static_cast<std::size_t>(y) * img.width + x) * 4];
                const float   w = weight ? SampleWeight(*weight, (x + 0.5f) / img.width, v) : 1.0f;
                if (w <= 0.0f) {
                    continue;
                }
                const float lin[3] = { lut.v[px[0]], lut.v[px[1]], lut.v[px[2]] };
                const float lum = lin[0] * kLW[0] + lin[1] * kLW[1] + lin[2] * kLW[2];
                for (int c = 0; c < 3; ++c) {
                    const float f = lum * k * fur.chroma[c];
                    const float nv = std::clamp(lin[c] + (f - lin[c]) * w, 0.0f, 1.0f);
                    const double s = ToSrgb(nv) * 255.0 + 0.5;
                    px[c] = static_cast<std::uint8_t>(std::clamp(s, 0.0, 255.0));
                }
            }
        }
        return k;
    }

    std::uint32_t Hash(const void* data, std::size_t size, std::uint32_t seed)
    {
        auto*         p = static_cast<const std::uint8_t*>(data);
        std::uint32_t h = seed;
        for (std::size_t i = 0; i < size; ++i) {
            h ^= p[i];
            h *= 16777619u;
        }
        return h;
    }
}
