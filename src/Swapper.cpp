// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Saruzoru

#include "Swapper.h"

#include "Settings.h"
#include "core/Dds.h"
#include "core/Recolour.h"

// How it works (no hooks, no addresses of our own):
// - A background thread queues Tick() on the game's main thread (SKSE task interface) once a second.
// - Tick: for the player and (1.3.0, bAffectNPCs) every NPC in the high process whose race is WerewolfBeastRace, look
//   at the diffuse texture of every shape in their 3D. Each uses their own hair colour; an NPC without one (wild
//   werewolves) is left alone. Aela (Her Werewolf, werewolf\femaleaela_\) has her own head slots; her mark is kept.
//   Her Werewolf's female textures (werewolf\femalesleek\...) and the vanilla-layout ones directly in the werewolf folder
//   (werewolfbody, werewolfhead and their shells: male werewolf, Fluffworks, Pelage, Project Clarity...)
//   get a recoloured copy for the current hair colour: Data\textures\WerewolfHairColorSync\gen\<slot>_<hash>.dds.
// - Missing copies are made on a worker thread (read the loose DDS, recolour, write RGBA8 + mips); the next Tick
//   swaps them in with po3's texture-set swap (Create / CopyMembers / OnLoadTextureSet / SetMaterial).
// - The swap lives in the loaded 3D only: a reload of her 3D shows the original first, and the next Tick swaps again.

namespace hwc::game
{
    namespace
    {
        constexpr std::uint32_t kVersion = 3;                     // bump when the recolour output changes
        constexpr RE::FormID    kWerewolfBeastRace = 0x000CDD84;   // Skyrim.esm
        constexpr const char*   kGenDir = "textures\\WerewolfHairColorSync\\gen\\";

        enum Slot : int
        {
            kBody,         // Her Werewolf (female, werewolf\femalesleek\)
            kBodyShell,
            kHead,
            kHeadShell,
            kMBody,        // vanilla layout (werewolf\): male werewolf, Fluffworks / Pelage shells, vanilla female
            kMBodyShell,
            kMHead,
            kMHeadShell,
            kAelaHead,     // Her Werewolf's Aela (werewolf\femaleaela_\): 4-tile head with her mark (kept)
            kAelaHeadShell,
            kNone,
            kOurs
        };
        constexpr const char* kSlotName[] = { "body", "bodyshell", "head", "headshell", "mbody", "mbodyshell", "mhead", "mheadshell",
            "aelahead", "aelaheadshell" };

        using Bytes = std::shared_ptr<const std::vector<std::uint8_t>>;

        Status                 g_status;
        std::atomic<RE::TESRace*> g_race{ nullptr };
        std::atomic<bool>      g_tickQueued{ false };
        std::filesystem::path  g_data;

        // main thread only
        std::unordered_map<std::string, std::string>   g_genToSource;   // lower generated path -> original diffuse path
        std::unordered_map<std::string, std::uint32_t> g_stamp;         // lower source path -> stamp (0 = unreadable)
        std::unordered_map<std::string, Bytes>         g_packed;        // lower source path -> bytes read through the game (BSA)
        std::unordered_set<std::string>                g_reported;
        std::uint32_t                                  g_lastHair = 0xFFFFFFFE;
        std::unordered_map<RE::FormID, std::uint32_t>  g_npcLogged;     // NPC -> hair colour last logged

        void SetMessage(std::string s, bool warn = false)
        {
            if (warn) {
                SKSE::log::warn("{}", s);
            } else {
                SKSE::log::info("{}", s);
            }
            std::lock_guard l(g_status.m);
            g_status.message = std::move(s);
        }

        std::string Lower(std::string s)
        {
            for (auto& c : s) {
                c = c == '/' ? '\\' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            return s;
        }

        std::string WithTextures(std::string n)
        {
            n = Lower(std::move(n));
            if (n.starts_with("data\\")) {
                n = n.substr(5);
            }
            return n.starts_with("textures\\") ? n : "textures\\" + n;
        }

        Slot Classify(const std::string& lower)
        {
            if (lower.find("werewolfhaircolorsync\\gen\\") != std::string::npos) {
                return kOurs;
            }
            if (lower.find("werewolf\\femaleaela_\\werewolfhead_shell") != std::string::npos) {
                return kAelaHeadShell;
            }
            if (lower.find("werewolf\\femaleaela_\\werewolfhead") != std::string::npos) {
                return kAelaHead;
            }
            // Her Werewolf 1.1: werewolfbody_shell.dds (standard), werewolfbodyshell_nipples.dds (Nipples). Shells first,
            // or "werewolfbody" below catches them.
            if (lower.find("werewolf\\femalesleek\\werewolfbodyshell") != std::string::npos ||
                lower.find("werewolf\\femalesleek\\werewolfbody_shell") != std::string::npos) {
                return kBodyShell;
            }
            if (lower.find("werewolf\\femalesleek\\werewolfbody") != std::string::npos) {
                return kBody;
            }
            if (lower.find("werewolf\\femalesleek\\werewolfhead_shell") != std::string::npos) {
                return kHeadShell;
            }
            if (lower.find("werewolf\\femalesleek\\werewolfhead") != std::string::npos) {
                return kHead;
            }
            // vanilla layout, only files directly in actors\character\werewolf\ (not Aela's or other subfolders)
            if (lower.ends_with("\\werewolf\\werewolfbody.dds")) {
                return kMBody;
            }
            if (lower.ends_with("\\werewolf\\werewolfbody_shell.dds") || lower.ends_with("\\werewolf\\werewolfbodyshell.dds")) {
                return kMBodyShell;
            }
            if (lower.ends_with("\\werewolf\\werewolfhead.dds")) {
                return kMHead;
            }
            if (lower.ends_with("\\werewolf\\werewolfhead_shell.dds") || lower.ends_with("\\werewolf\\werewolfheadshell.dds")) {
                return kMHeadShell;
            }
            return kNone;
        }

        // a texture packed in a BSA: read it once through the game's own file system (main thread)
        Bytes ReadThroughGame(const std::string& key)
        {
            RE::BSResourceNiBinaryStream s(key);
            if (!s.good()) {
                return nullptr;
            }
            auto                      out = std::make_shared<std::vector<std::uint8_t>>();
            std::vector<std::uint8_t> chunk(1 << 20);
            for (;;) {
                const std::uint32_t before = s.tell();
                s.read(reinterpret_cast<char*>(chunk.data()), static_cast<std::uint32_t>(chunk.size()));
                const std::uint32_t got = s.tell() - before;
                out->insert(out->end(), chunk.begin(), chunk.begin() + got);
                if (got < chunk.size() || out->size() > (256u << 20)) {
                    break;
                }
            }
            return out->size() > 128 ? out : nullptr;
        }

        std::uint32_t SourceStamp(const std::string& source)
        {
            const auto key = WithTextures(source);
            if (const auto it = g_stamp.find(key); it != g_stamp.end()) {
                return it->second;
            }
            std::error_code ec;
            const auto      p = g_data / key;
            std::uint32_t   stamp = 0;
            const auto      size = std::filesystem::file_size(p, ec);
            if (!ec) {
                const auto t = std::filesystem::last_write_time(p, ec).time_since_epoch().count();
                const std::uint64_t v[2] = { size, static_cast<std::uint64_t>(t) };
                stamp = Hash(v, sizeof(v), Hash(key.data(), key.size())) | 1u;
            } else if (auto bytes = ReadThroughGame(key)) {
                stamp = Hash(bytes->data(), bytes->size(), Hash(key.data(), key.size())) | 1u;
                g_packed[key] = std::move(bytes);
                SKSE::log::info("{} is packed (BSA): read through the game", key);
            }
            g_stamp[key] = stamp;
            return stamp;
        }

        Bytes Packed(const std::string& source)
        {
            const auto it = g_packed.find(WithTextures(source));
            return it != g_packed.end() ? it->second : nullptr;
        }

        // pairStamp: stamp of the shell texture whose brightness factor a body / head texture borrows (0 = none)
        std::string GenPath(Slot slot, std::uint32_t stamp, const FurColour& fur, std::uint32_t pairStamp)
        {
            struct
            {
                std::uint32_t version, stamp, pair;
                int           slot;
                float         k, c0, c1, c2;
            } key{ kVersion, stamp, pairStamp, slot, fur.target, fur.chroma[0], fur.chroma[1], fur.chroma[2] };
            return std::format("{}{}_{:08x}.dds", kGenDir, kSlotName[slot], Hash(&key, sizeof(key)));
        }

        // body -> body shell, head -> head shell (the enum keeps each shell right after its texture)
        bool IsShell(Slot s) { return s == kBodyShell || s == kHeadShell || s == kMBodyShell || s == kMHeadShell || s == kAelaHeadShell; }
        Slot ShellOf(Slot s)
        {
            return (s == kBody || s == kHead || s == kMBody || s == kMHead || s == kAelaHead) ? static_cast<Slot>(s + 1) : kNone;
        }

        // ---------- worker ----------
        struct JobItem
        {
            Slot        slot;
            std::string source;
            std::string gen;
            Bytes       packed;       // set when the source is not a loose file
            std::string pairSource;   // the shell this texture takes its brightness factor from (empty = its own)
            Bytes       pairPacked;
            FurColour   fur;          // the colour of the werewolf this is for (player or NPC)
        };

        bool ReadSource(const std::string& source, const Bytes& packed, Image& img, bool& srgb, std::string& why)
        {
            return packed ? ReadDdsMemory(packed->data(), packed->size(), img, srgb, why) :
                            ReadDds((g_data / WithTextures(source)).wstring(), img, srgb, why);
        }

        bool LoadWeight(const wchar_t* name, Image& img)
        {
            bool        srgb;
            std::string why;
            const auto  p = g_data / L"SKSE" / L"Plugins" / L"WerewolfHairColorSync" / name;
            if (!ReadDds(p.wstring(), img, srgb, why)) {
                SKSE::log::error("weight map {} missing or unreadable ({}): reinstall the mod", p.filename().string(), why);
                return false;
            }
            return true;
        }

        void RunJob(std::vector<JobItem> items, std::unordered_set<std::string> keep)
        {
            static Image w[5];
            static bool  weightsOk = LoadWeight(L"body_weight.dds", w[0]) && LoadWeight(L"head_weight.dds", w[1]) &&
                                    LoadWeight(L"male_body_weight.dds", w[2]) && LoadWeight(L"male_head_weight.dds", w[3]) &&
                                    LoadWeight(L"aela_head_weight.dds", w[4]);
            std::string  done;
            if (!weightsOk) {
                SetMessage("Weight maps missing (SKSE\\Plugins\\WerewolfHairColorSync): nothing recoloured. Reinstall the mod.", true);
            } else {
                const auto t0 = std::chrono::steady_clock::now();
                for (const auto& it : items) {
                    std::error_code ec;
                    const auto      out = g_data / it.gen;
                    if (std::filesystem::exists(out, ec)) {
                        continue;
                    }
                    Image       img;
                    bool        srgb = false;
                    std::string why;
                    if (!ReadSource(it.source, it.packed, img, srgb, why)) {
                        SetMessage(std::format("Could not read {} ({}).", WithTextures(it.source), why), true);
                        continue;
                    }
                    const FurColour& fur = it.fur;
                    const Image* wm = it.slot == kBody ? &w[0] : it.slot == kHead ? &w[1] : it.slot == kMBody ? &w[2] :
                                      it.slot == kMHead ? &w[3] : it.slot == kAelaHead ? &w[4] : nullptr;
                    // body / head: the same factor as its shell, so painted fur and shell fur stay matched
                    float kPair = 0.0f;
                    if (!it.pairSource.empty()) {
                        Image pimg;
                        bool  ps = false;
                        if (ReadSource(it.pairSource, it.pairPacked, pimg, ps, why)) {
                            kPair = FurFactor(pimg, fur, nullptr, true);
                        } else {
                            SKSE::log::warn("{}: shell {} unreadable ({}), using the texture's own brightness", kSlotName[it.slot],
                                WithTextures(it.pairSource), why);
                        }
                    }
                    const float k = Recolour(img, srgb, fur, wm, IsShell(it.slot), kPair);
                    SKSE::log::info("{}: brightness x{:.2f}{}", kSlotName[it.slot], k, kPair > 0.0f ? " (from its shell)" : "");
                    std::filesystem::create_directories(out.parent_path(), ec);
                    if (!WriteDdsRgba8(out.wstring(), img, srgb, why)) {
                        SetMessage(std::format("Could not write {} ({}).", it.gen, why), true);
                        continue;
                    }
                    done += std::string(done.empty() ? "" : ", ") + kSlotName[it.slot];
                }
                const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
                if (!done.empty()) {
                    SetMessage(std::format("Made fur textures ({}) in {} ms.", done, ms));
                }
                // keep the folder small: drop generated files no shape uses now
                std::error_code ec;
                for (const auto& e : std::filesystem::directory_iterator(g_data / kGenDir, ec)) {
                    const auto name = Lower(e.path().filename().string());
                    if (e.is_regular_file(ec) && name.ends_with(".dds") && !keep.contains(name)) {
                        std::filesystem::remove(e.path(), ec);
                    }
                }
            }
            g_status.generating = false;
        }

        // ---------- main thread ----------
        bool Swap(RE::BSGeometry* geo, RE::BSLightingShaderProperty* lp, const std::string& newDiffuse)
        {
            auto* mat = lp ? static_cast<RE::BSLightingShaderMaterialBase*>(lp->material) : nullptr;
            const auto oldTs = mat ? mat->textureSet : nullptr;
            if (!mat || !oldTs) {
                return false;
            }
            auto* ts = RE::BSShaderTextureSet::Create();
            if (!ts) {
                return false;
            }
            for (std::uint32_t i = 0; i < RE::BSTextureSet::Texture::kTotal; ++i) {
                const auto t = static_cast<RE::BSTextureSet::Texture>(i);
                const char* p = oldTs->GetTexturePath(t);
                ts->SetTexturePath(t, p ? p : "");
            }
            ts->SetTexturePath(RE::BSTextureSet::Texture::kDiffuse, newDiffuse.c_str());
            auto* nm = static_cast<RE::BSLightingShaderMaterialBase*>(mat->Create());
            if (!nm) {
                return false;
            }
            const auto clamp = mat->textureClampMode;   // 3 = wrap; the head UVs run past 1 and need it (1.0.0 lost it)
            nm->CopyMembers(mat);
            nm->ClearTextures();
            nm->OnLoadTextureSet(0, ts);
            const auto afterLoad = nm->textureClampMode;
            nm->textureClampMode = clamp;
            lp->SetMaterial(nm, true);
            auto* live = static_cast<RE::BSLightingShaderMaterialBase*>(lp->material);
            const auto afterSet = live ? live->textureClampMode : clamp;
            if (live && live->textureClampMode != clamp) {
                live->textureClampMode = clamp;
            }
            lp->SetupGeometry(geo);
            lp->FinishSetupGeometry(geo);
            nm->~BSLightingShaderMaterialBase();
            RE::free(nm);
            static std::atomic<int> logged{ 0 };
            if ((afterLoad != clamp || afterSet != clamp) && logged.fetch_add(1) < 8) {
                SKSE::log::info("texture clamp mode restored to {} (after texture load {}, after SetMaterial {})", clamp, afterLoad, afterSet);
            }
            return true;
        }

        struct Entry
        {
            RE::BSGeometry*               geo;
            RE::BSLightingShaderProperty* lp;
            std::string                   path;
            Slot                          slot;
        };

        // the shapes of an actor's 3D whose diffuse is a werewolf texture we handle, or one of our copies
        std::vector<Entry> Collect(RE::Actor* a, bool firstPersonToo)
        {
            std::vector<Entry>                  entries;
            std::unordered_set<RE::BSGeometry*> seen;
            for (const bool firstPerson : { false, true }) {
                if (firstPerson && !firstPersonToo) {
                    continue;
                }
                auto* root = a->Get3D(firstPerson);
                if (!root) {
                    continue;
                }
                RE::BSVisit::TraverseScenegraphGeometries(root, [&](RE::BSGeometry* g) {
                    if (!g || !seen.insert(g).second) {
                        return RE::BSVisit::BSVisitControl::kContinue;
                    }
                    auto* lp = netimmerse_cast<RE::BSLightingShaderProperty*>(g->GetGeometryRuntimeData().shaderProperty.get());
                    auto* mat = lp ? static_cast<RE::BSLightingShaderMaterialBase*>(lp->material) : nullptr;
                    const auto ts = mat ? mat->textureSet : nullptr;
                    const char* d = ts ? ts->GetTexturePath(RE::BSTextureSet::Texture::kDiffuse) : nullptr;
                    if (d && *d) {
                        const Slot sl = Classify(Lower(d));
                        if (sl != kNone) {
                            entries.push_back({ g, lp, d, sl });
                        }
                    }
                    return RE::BSVisit::BSVisitControl::kContinue;
                });
            }
            return entries;
        }

        // our copies -> the original textures again (mod off, NPCs off, NPC without a hair colour)
        int Restore(const std::vector<Entry>& entries)
        {
            int restored = 0;
            for (const auto& e : entries) {
                if (e.slot != kOurs) {
                    continue;
                }
                if (const auto it = g_genToSource.find(Lower(e.path)); it != g_genToSource.end() && Swap(e.geo, e.lp, it->second)) {
                    ++restored;
                }
            }
            return restored;
        }

        // one werewolf: swap in the copies that exist, queue the missing ones. Returns the shapes now showing ours.
        int Process(const std::vector<Entry>& entries, const FurColour& fur, std::vector<JobItem>& need,
            std::unordered_set<std::string>& keep, int& swapped)
        {
            int ours = 0;
            struct Resolved
            {
                const Entry*  e;
                std::string   source;
                Slot          slot;
                std::uint32_t stamp;
            };
            std::vector<Resolved>                                           resolved;
            std::unordered_map<int, std::pair<std::string, std::uint32_t>> shellOf;   // shell slot -> its source, stamp
            for (const auto& e : entries) {
                std::string source = e.path;
                Slot        slot = e.slot;
                if (slot == kOurs) {
                    const auto it = g_genToSource.find(Lower(e.path));
                    if (it == g_genToSource.end()) {
                        keep.insert(Lower(std::filesystem::path(e.path).filename().string()));
                        ++ours;
                        continue;
                    }
                    source = it->second;
                    slot = Classify(Lower(source));
                    if (slot >= kNone) {
                        continue;
                    }
                }
                const std::uint32_t stamp = SourceStamp(source);
                if (!stamp) {
                    if (g_reported.insert(WithTextures(source)).second) {
                        SetMessage(std::format("{} could not be read (missing?): left as it is.", WithTextures(source)), true);
                    }
                    continue;
                }
                resolved.push_back({ &e, source, slot, stamp });
                if (IsShell(slot)) {
                    shellOf.emplace(static_cast<int>(slot), std::make_pair(source, stamp));
                }
            }
            for (const auto& r : resolved) {
                std::string   pair;
                std::uint32_t pairStamp = 0;
                if (const Slot ps = ShellOf(r.slot); ps != kNone) {
                    if (const auto it = shellOf.find(static_cast<int>(ps)); it != shellOf.end()) {
                        pair = it->second.first;
                        pairStamp = it->second.second;
                    }
                }
                const std::string gen = GenPath(r.slot, r.stamp, fur, pairStamp);
                keep.insert(Lower(std::filesystem::path(gen).filename().string()));
                if (Lower(r.e->path) == Lower(gen)) {
                    ++ours;
                    continue;
                }
                std::error_code ec;
                if (std::filesystem::exists(g_data / gen, ec)) {
                    if (Swap(r.e->geo, r.e->lp, gen)) {
                        g_genToSource[Lower(gen)] = r.source;
                        ++ours;
                        ++swapped;
                    }
                } else if (std::none_of(need.begin(), need.end(), [&](const JobItem& j) { return j.gen == gen; })) {
                    need.push_back({ r.slot, r.source, gen, Packed(r.source), pair, pair.empty() ? nullptr : Packed(pair), fur });
                }
            }
            return ours;
        }

        bool HairOf(RE::Actor* a, std::uint8_t out[3])
        {
            auto* npc = a->GetActorBase();
            auto* hd = npc ? npc->headRelatedData : nullptr;
            auto* hc = hd ? hd->hairColor : nullptr;
            if (!hc) {
                return false;
            }
            out[0] = hc->color.red;
            out[1] = hc->color.green;
            out[2] = hc->color.blue;
            return true;
        }

        void Tick()
        {
            g_tickQueued = false;
            auto*       player = RE::PlayerCharacter::GetSingleton();
            auto* const race = g_race.load();
            if (!player || !race) {
                return;
            }
            // NPC werewolves near the player (high process): Aela, Farkas, Vilkas in beast form, other werewolves
            std::vector<RE::Actor*> npcs;
            if (auto* pl = RE::ProcessLists::GetSingleton()) {
                for (auto& h : pl->highActorHandles) {
                    const auto a = h.get();
                    if (a && a.get() != player && a->GetRace() == race && a->Get3D(false)) {
                        npcs.push_back(a.get());
                    }
                }
            }
            const bool ww = player->GetRace() == race;
            g_status.werewolf = ww;
            if (!ww) {
                g_status.shapesOurs = 0;
            }
            if (!ww && npcs.empty()) {
                g_status.npcs = 0;
                g_status.npcShapes = 0;
                return;
            }
            ReloadIfChanged();
            auto& s = GetSettings();
            Params p;
            p.darkness = s.darkness;
            p.saturation = s.saturation;
            p.satCap = s.satCap;

            std::vector<JobItem>            need;
            std::unordered_set<std::string> keep;
            int                             swapped = 0, restored = 0;

            if (ww) {
                std::uint8_t hair[3] = { 47, 41, 36 };
                bool         fromForm = false;
                if (s.useHairColour) {
                    fromForm = HairOf(player, hair);
                } else {
                    hair[0] = static_cast<std::uint8_t>(s.customR.load());
                    hair[1] = static_cast<std::uint8_t>(s.customG.load());
                    hair[2] = static_cast<std::uint8_t>(s.customB.load());
                }
                const std::uint32_t packed = (hair[0] << 16) | (hair[1] << 8) | hair[2];
                g_status.hairRGB = packed;
                g_status.hairFromForm = fromForm;
                if (packed != g_lastHair) {
                    g_lastHair = packed;
                    SKSE::log::info("color source: {} {},{},{}", s.useHairColour ? (fromForm ? "hair color" : "no hair color form, default") : "custom",
                        hair[0], hair[1], hair[2]);
                }
                const FurColour fur = FurFromHair(hair, p);
                g_status.furRGB = (static_cast<std::uint32_t>(fur.preview[0] * 255.0f + 0.5f) << 16) |
                                  (static_cast<std::uint32_t>(fur.preview[1] * 255.0f + 0.5f) << 8) |
                                  static_cast<std::uint32_t>(fur.preview[2] * 255.0f + 0.5f);
                const auto entries = Collect(player, true);
                if (s.enabled) {
                    g_status.shapesOurs = Process(entries, fur, need, keep, swapped);
                } else {
                    restored += Restore(entries);
                    g_status.shapesOurs = 0;
                }
            }

            int npcCount = 0, npcShapes = 0;
            for (auto* a : npcs) {
                const auto entries = Collect(a, false);
                if (entries.empty()) {
                    continue;
                }
                std::uint8_t hair[3];
                if (!s.enabled || !s.npcs || !HairOf(a, hair)) {   // wild werewolves have no hair colour: left as they are
                    restored += Restore(entries);
                    continue;
                }
                const std::uint32_t packed = (hair[0] << 16) | (hair[1] << 8) | hair[2];
                if (const auto it = g_npcLogged.find(a->GetFormID()); it == g_npcLogged.end() || it->second != packed) {
                    g_npcLogged[a->GetFormID()] = packed;
                    SKSE::log::info("NPC {:08X} {}: hair color {},{},{}", a->GetFormID(), a->GetName(), hair[0], hair[1], hair[2]);
                }
                const int n = Process(entries, FurFromHair(hair, p), need, keep, swapped);
                if (n) {
                    ++npcCount;
                    npcShapes += n;
                }
            }
            g_status.npcs = npcCount;
            g_status.npcShapes = npcShapes;

            if (swapped) {
                SetMessage(std::format("Fur color applied to {} shapes.", swapped));
            }
            if (restored) {
                SetMessage(std::format("Original textures back on {} shapes.", restored));
            }
            if (!need.empty() && !g_status.generating.exchange(true)) {
                std::thread(RunJob, std::move(need), std::move(keep)).detach();
            }
        }
    }

    Status& GetStatus() { return g_status; }

    std::string Message()
    {
        std::lock_guard l(g_status.m);
        return g_status.message;
    }

    void Install()
    {
        std::error_code ec;
        g_data = std::filesystem::current_path(ec) / "Data";
        std::thread([]() {
            for (;;) {
                std::this_thread::sleep_for(1s);
                if (!g_race.load() || g_tickQueued.exchange(true)) {
                    continue;
                }
                if (auto* t = SKSE::GetTaskInterface()) {
                    t->AddTask([]() { Tick(); });
                } else {
                    g_tickQueued = false;
                }
            }
        }).detach();
    }

    void OnDataLoaded()
    {
        auto* race = RE::TESForm::LookupByID<RE::TESRace>(kWerewolfBeastRace);
        g_race = race;
        if (race) {
            SKSE::log::info("WerewolfBeastRace found: watching the player");
        } else {
            SetMessage("WerewolfBeastRace (Skyrim.esm 0CDD84) not found: the plugin does nothing.", true);
        }
    }
}
