#include "profile.h"
#include "players.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include <game/enhance/graphics.h>
#include <game/enhance/options_ui.hpp>
#include <host/quick_rings.h>
#include <game/hero/inventory.h>
#include <game/ovl/ovl_common.h>
#include <game/sound/sound_slots.h>
#include <runtime/iop/snd989_iop.h>

namespace rac1::mp::profile {
namespace {
using namespace online;
Hero& mine = owner;                // local intent, never restored from a peer
Hero other_local[4], sent;
Hero heroes[5];                    // last confirmed input by simulation hero
AdvancedHostInput mouse[5];
std::array<uint32_t, 8> primary, primary_before;
bool primary_changed = false;
std::vector<uint8_t> saved_buttons, saved_wheel;
int menu_edit = 0, menu_world = 0;
bool tracing() {
    static const bool on = std::getenv("RAC1_NET_PROFILE_TRACE") != nullptr;
    return on;
}
void log(const char* event, int n, const Hero& h) {
    if (!tracing()) return;
    std::printf("[profile] %s hero=%d style=", event, n);
    for (auto v : h.style) std::printf("%02x", v);
    std::printf(" rings=");
    for (auto v : h.rings) std::printf("%02x", v);
    std::printf(" hd=%d vibration=%u triggers=%u fx=%u music=%u stereo=%u subtitles=%u\n", graphics_grid_menus(),
                device.vibration, device.triggers, device.effects, device.music, device.stereo, device.subtitles);
}
void groups(uint32_t fx, uint32_t music) {
    const uint32_t levels[] = {fx * 8 / 10, music, fx * 8 / 10, fx * 7 / 10, fx * 7 / 10, fx};
    for (int i = 0; i < 6; ++i) sound_view().group_volume[i] = levels[i];
}
void mix(bool active) {
    snd989_own_playback(active, !device.stereo);
    // All peers run at reference level, even when the owner of hero one is muted.
    // The mirror still follows the simulation's fades, underwater and scene ducking.
    for (int i = 0; i < 6; ++i)
        snd989_own_volume(i, active ? static_cast<float>(i == 1 ? device.music : device.effects) / 1024.f : 1.f);
}
}  // namespace

void begin() {
    if (coupled) return;
    advanced_prefs_load();
    // Test seeds apply once. A second room must see the actual restored values.
    static bool first = true;
    if (const char* test = std::getenv("RAC1_OWN_CAMERA"); first && test) {
        unsigned v = 0, h = 0, speed = lwu(0x15ede4);
        if (std::sscanf(test, "%u,%u,%u", &v, &h, &speed) >= 2 && v < 2 && h < 2 && speed < 3) {
            sw(0x15eddc, v);
            sw(0x15ede0, h);
            sw(0x15ede4, speed);
        }
    }
    if (const char* test = std::getenv("RAC1_OWN_VOLUME"); first && test) {
        unsigned fx, music;
        if (std::sscanf(test, "%u,%u", &fx, &music) == 2 && fx <= 1024 && music <= 1024) {
            sw(0x15edf0, fx);
            sw(0x15edec, music);
        }
    }
    if (const char* mode = std::getenv("RAC1_OWN_STEREO"); first && tracing() && mode) sw(0x15ede8, *mode == '1');
    if (const char* sub = std::getenv("RAC1_OWN_SUBTITLES"); first && tracing() && sub) sb(0x15ee40, *sub == '1');
    first = false;
    primary_changed = false;
    mine = {read_style(), read_rings()};
    sent = mine;
    device = read_device();
    for (int i = 1; i < 4; ++i) other_local[i] = {local_style(i + 1), mine.rings};
    neutral_device();
    coupled = true;
    in_place = local_hero = 1;
    std::fill_n(heroes, 5, Hero{});
    std::fill_n(mouse, 5, AdvancedHostInput{});
    log("begin", local_hero, mine);
}

void playing(int local, bool snapshot) {
    if (!coupled) return;
    local_hero = std::clamp(local, 1, 4);
    in_place = std::clamp(players_in_place(), 1, 4);
    if (!snapshot) heroes[in_place] = {read_style(), read_rings()};
    // Leave the device preferences entirely outside the canonical sound block.
    neutral_device();
    reference_groups();
    log("playing", local, mine);
}

void reference_groups() {
    if (!coupled) return;
    groups(1024, 1024);
    mix(true);
}
std::array<int32_t, 6> groups_now() {
    std::array<int32_t, 6> v{};
    for (int i = 0; i < 6; ++i) v[i] = sound_view().group_volume[i];
    return v;
}
void groups_put(const std::array<int32_t, 6>& levels) {
    for (int i = 0; i < 6; ++i) sound_view().group_volume[i] = levels[i];
}

void end() {
    if (!coupled) return;
    write_style(mine.style, false);
    write_rings(mine.rings);
    // A disconnect can beat the numbered menu action to the next tick.
    if (primary_changed)
        for (uint32_t i = 0; i < primary.size(); ++i) inventory_view().ring[i] = primary[i];
    write_device(device);
    groups(device.effects, device.music);
    mix(false);
    if (tracing() && read_device() != device) std::fprintf(stderr, "[profile] failed: restoring device settings\n");
    log("restored", local_hero, {read_style(), read_rings()});
    online::tick = -1;
    wheel_pause = false;
    coupled = false;
    in_place = local_hero = 1;
}

void menu_begin(bool opening) {
    if (!coupled) return;
    write_rules(host ? desired : applied);
    // EE RAM is already the menu's private copy. Native ring arrays are not.
    saved_buttons.clear();
    saved_wheel.clear();
    advanced_heroes_state(saved_buttons);
    quick_rings_heroes_state(saved_wheel);
    menu_world = menu_ring(opening ? 0 : menu_edit);
    write_rings(mine.rings);
    if (opening) {
        for (uint32_t i = 0; i < primary.size(); ++i) {
            if (primary_changed) inventory_view().ring[i] = primary[i];
            primary_before[i] = inventory_view().ring[i];
        }
        write_style(mine.style, false);
        write_device(device);
        groups(device.effects, device.music);
    }
}
void menu_end() {
    if (!coupled) return;
    if (static bool edit_rules = tracing() && std::getenv("RAC1_HEADLESS") && std::getenv("RAC1_NET_RULES_EDIT"); edit_rules) {
        edit_rules = false;
        const uint8_t before = read_rules();
        for (int id : {10, 5, 4, 1}) options_ui::setting(id, 1);
        if (!locked(0x15ede8)) sw(0x15ede8, lw(0x15ede8) ? 0 : 1);
        std::printf("[profile] rules edit host=%d locked=%d changed=%u\n", host, rules_locked(), before ^ read_rules());
    }
    if (host && read_rules() != desired) {
        desired = read_rules();
        save_preferences(mine.style, device);
    }
    // Take changes every menu frame. A room can close without a final Back press.
    if (static bool edit = tracing() && std::getenv("RAC1_HEADLESS") && std::getenv("RAC1_NET_PROFILE_EDIT"); edit) {
        edit = false;
        auto s = mine.style;
        s[4] = (s[4] + 1) % 65;
        s[11] ^= 1;
        auto rings = mine.rings;
        rings[0] = 9;
        write_rings(rings);
        write_style(s, false);
        auto d = read_device();
        d.music /= 2;
        d.effects /= 2;
        d.triggers ^= 1;
        d.subtitles ^= 1;
        write_device(d);
    }
    for (uint32_t i = 0; i < primary.size(); ++i) primary[i] = inventory_view().ring[i];
    primary_changed |= primary != primary_before;
    const Hero next{read_style(), read_rings()};
    const Device d = read_device();
    if (valid(next.style) && (mine != next || device != d)) {
        mine = next;
        device = d;
        save_preferences(mine.style, device);
        mix(true);
        log("edit", local_hero, mine);
    }
    menu_edit = menu_ring(menu_world);
    quick_rings_heroes_set_state(saved_wheel.data(), saved_wheel.size());
    advanced_heroes_set_state(saved_buttons.data(), saved_buttons.size());
}

void encode(uint8_t* out, size_t index) {
    const auto& local = index > 0 && index < 4 ? other_local[index] : mine;
    out = std::copy(local.style.begin(), local.style.end(), out);
    std::copy(local.rings.begin(), local.rings.end(), out);
}

bool changed() { return mine != sent; }
void published() { sent = mine; }

bool decode(const uint8_t* data, Hero& next) {
    std::copy_n(data, next.style.size(), next.style.begin());
    std::copy_n(data + next.style.size(), next.rings.size(), next.rings.begin());
    return valid(next.style) && std::none_of(next.rings.begin(), next.rings.end(), [](auto id) { return id >= 0x25; });
}

bool apply(int hero, const uint8_t* data) {
    Hero next;
    if (hero < 1 || hero > 4 || !decode(data, next)) return false;
    if (heroes[hero] != next) log("confirmed", hero, next);
    heroes[hero] = next;
    return true;
}

void input(int hero, const AdvancedHostInput& input) {
    mouse[hero] = input;
    if (hero == in_place) {
        write_style(heroes[hero].style, true);
        write_rings(heroes[hero].rings);
    }
}

// A drop-in may arrive before another hero has a fresh record. Only confirmed
// values travel here. Device preferences and pending edits stay on the owner.
std::vector<uint8_t> confirmed() {
    std::vector<uint8_t> bytes;
    for (int n = 1; n <= 4; ++n) {
        const auto& h = heroes[n];
        bytes.insert(bytes.end(), h.style.begin(), h.style.end());
        bytes.insert(bytes.end(), h.rings.begin(), h.rings.end());
    }
    return bytes;
}

bool restore(const std::vector<uint8_t>& bytes) {
    if (bytes.size() != 4 * kBytes) return false;
    in_place = std::clamp(players_in_place(), 1, 4);
    for (int n = 1; n <= 4; ++n)
        if (!apply(n, bytes.data() + (n - 1) * kBytes)) return false;
    return true;
}

void swap(int hero) {
    // HUD draws and moby updates also exchange contexts. Never sample a device here.
    mouse[in_place] = advanced_host_input_now();
    in_place = in_place == hero ? 1 : hero;
    write_style(heroes[in_place].style, true);
    write_rings(heroes[in_place].rings);
    advanced_host_input(mouse[in_place]);
    if (tracing()) {
        static Hero seen[5];
        const Hero actual{read_style(), read_rings()};
        if (actual != seen[in_place]) log("applied", in_place, actual);
        seen[in_place] = actual;
    }
}

void trace(uint32_t tick) {
    online::tick = tick;
    if (tracing() && tick % 60 == 0) {
        std::printf("[profile] tick=%u level=%d rules=%u locked=%d\n", tick, lw(0x15ed84), read_rules(), rules_locked());
        log("owner", local_hero, mine);
        log("applied", in_place, {read_style(), read_rings()});
    }
}
uint32_t effects() { return device.effects; }
}  // namespace rac1::mp::profile
