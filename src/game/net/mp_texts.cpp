// src/game/net/mp_texts.cpp - see mp_texts.h.
#include "mp_texts.h"
#if defined(__WIIU__)
#include <ports/wiiu/game/wiiu_buttons.h>
#endif
#include "net_lobby.h"  // (BuildInfo: the host's version and disc in a refusal)

#include <game/enhance/voice_language.h>
#if defined(__WIIU__)
#include <array>
#include <iterator>
#include <string>
#endif
#include <cstdlib>
#include <cstring>

#include <runtime/kernel/ee_memory.h>

namespace rac1::mp {

using namespace rac::net;

namespace {

constexpr int kLanguages = 5;
const char* const kTable[static_cast<int>(Txt::kCount)][kLanguages] = {
#define RAC1_MP_TXT(id, en, fr, de, es, it) {en, fr, de, es, it},
#include "mp_texts.inc"
#undef RAC1_MP_TXT
};

}  // namespace

int txt_language() {
    static const int forced = [] {
        const char* v = std::getenv("RAC1_MP_LANGUAGE");
        if (v == nullptr) return -1;
        const char* const names[kLanguages] = {"en", "fr", "de", "es", "it"};
        for (int i = 0; i < kLanguages; ++i)
            if (std::strcmp(v, names[i]) == 0) return i;
        return -1;
    }();
    if (forced >= 0) return forced;
    const int own = voice_session_own_language();
    switch (own >= 0 ? own : ee_read<int32_t>(0x0015ed88u)) {  // (the game's text language: 0 English, 2 French, 3 German, 4 Spanish, 5 Italian)
        case 2: return 1;
        case 3: return 2;
        case 4: return 3;
        case 5: return 4;
        default: return 0;
    }
}

const char* txt(Txt id) {
    const int i = static_cast<int>(id);
    if (i < 0 || i >= static_cast<int>(Txt::kCount)) return "";
#if defined(__WIIU__)
    // (the few that name a button: its picture in its name's place, ports/wiiu/game/wiiu_buttons.h)
    static constexpr Txt kNamed[] = {Txt::kSelectClose, Txt::kVendorKeys, Txt::kLobbyPress, Txt::kKeysPad, Txt::kKeysName, Txt::kKeysField, Txt::kCodeSquare, Txt::kChatArchiveOffer, Txt::kChatArchiveOn};
    static const auto kShown = [] {
        std::array<std::array<std::string, kLanguages>, std::size(kNamed)> t;
        for (size_t n = 0; n < std::size(kNamed); ++n)
            for (int l = 0; l < kLanguages; ++l) t[n][l] = wiiu_buttons::names(kTable[static_cast<int>(kNamed[n])][l]);
        return t;
    }();
    for (size_t n = 0; n < std::size(kNamed); ++n)
        if (kNamed[n] == id) return kShown[n][txt_language()].c_str();
#endif
    return kTable[i][txt_language()];
}

const char* txt_level(int32_t level) {
    static const char* const kNames[19] = {"Veldin", "Novalis", "Aridia", "Kerwan", "Eudora", "Rilgar", "Nebula G34",
                                           "Umbris", "Batalia", "Gaspar", "Orxon", "Pokitaru", "Hoven", "Gemlik",
                                           "Oltanis", "Quartu", "Kalebo III", "Drek's Fleet", "Veldin"};
    return level >= 0 && level < 19 ? kNames[level] : txt(Txt::kTitleScreen);
}

const char* txt_state(LobbyState s) {
    switch (s) {
        case LobbyState::kIdle: return txt(Txt::kNotConnected);
        case LobbyState::kOpening: return txt(Txt::kOpening);
        case LobbyState::kHosting: return txt(Txt::kOpenState);
        case LobbyState::kFinding: return txt(Txt::kFinding);
        case LobbyState::kConnecting: return txt(Txt::kConnecting);
        case LobbyState::kLobby: return txt(Txt::kInLobby);
        case LobbyState::kRunning: return txt(Txt::kPlaying);
        case LobbyState::kEnded: return txt(Txt::kEnded);
    }
    return "";
}

const char* txt_end(const LobbyEnd& e) {
    using W = LobbyEnd::Why;
    switch (e.why) {
        case W::kNone:
        case W::kLeft: return nullptr;
        case W::kBadCode: return txt(Txt::kEndBadCode);
        case W::kNewerCode: return txt(Txt::kEndNewerCode);
        case W::kNoRelay: return txt(Txt::kEndNoRelay);
        case W::kRelayUnreachable: return txt(Txt::kEndRelayUnreachable);
        case W::kNoSuchCode: return txt(Txt::kEndNoSuchCode);
        case W::kCannotOpen: return txt(Txt::kEndCannotOpen);
        case W::kSession: break;
    }
    if (e.ask_for_code) return txt(Txt::kEndAskForCode);  // (an address on the internet that did not answer: rac-engine online.md 9.34)
    switch (e.reason) {
        case Reason::kKicked: return txt(Txt::kEndKicked);
        case Reason::kFull:
        case Reason::kSessionFull: return txt(Txt::kEndFull);
        case Reason::kSessionRunning: return txt(Txt::kEndRunning);
        case Reason::kSessionClosed:
        case Reason::kRemoteClose: return txt(Txt::kEndClosed);
        case Reason::kVersion:
        case Reason::kGame:
        case Reason::kCapability:
            // (net_lobby.cpp, join_check_capabilities: what must be the same beside the build)
            if (e.detail.rfind("x.lang:", 0) == 0) return txt(Txt::kEndLanguage);
            if (e.detail.rfind("x.disc:", 0) == 0) {
                // (the host's disc: from the list's row when the game was joined there, else all the handshake tells,
                // the region class this machine's is not)
                static char line[400];
                const BuildInfo host = parse_build(g_joined_build);
                const std::string mine = disc_label();
                const std::string theirs = host.known ? host.disc : disc_class_other(mine) ? "NTSC-U" : txt(Txt::kDiscOtherThanNtscU);
                std::snprintf(line, sizeof line, txt(Txt::kEndRegionOf), theirs.c_str(), mine.c_str());
                return line;
            }
            if (e.detail.rfind("x.mods:", 0) == 0) return txt(Txt::kEndMods);
            {
                static char line[300];
                const BuildInfo host = parse_build(g_joined_build);
                const std::string theirs = host.known ? host.version : g_joined_build.empty() ? std::string() : txt(Txt::kVersionOld);
                if (theirs.empty()) return txt(Txt::kEndVersion);  // (joined by a code or an address: its version not known)
                std::snprintf(line, sizeof line, txt(Txt::kEndVersionOf), theirs.c_str(), own_build().version.c_str());
                return line;
            }
        case Reason::kTimeout: return txt(Txt::kEndTimeout);
        case Reason::kRejected:
            if (e.detail.rfind("x.disc=", 0) == 0) {  // (net_lobby.cpp, disc_vet: "x.disc=<host's disc>/<guest's disc>")
                static char line[400];
                const std::string d = e.detail.substr(7);
                const size_t slash = d.find('/');
                const std::string host = d.substr(0, slash), guest = slash == std::string::npos ? std::string() : d.substr(slash + 1);
                const bool hosting = host == disc_label() && guest != disc_label();
                std::snprintf(line, sizeof line, txt(Txt::kEndRegionOf), host.c_str(), hosting ? guest.c_str() : disc_label().c_str());
                return line;
            }
            [[fallthrough]];
        case Reason::kNotListening: return txt(Txt::kEndUnreachable);
        case Reason::kLocalClose: return nullptr;
        default: return txt(Txt::kEndOther);
    }
}

}  // namespace rac1::mp
