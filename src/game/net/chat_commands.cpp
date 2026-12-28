// src/game/net/chat_commands.cpp - the chat's commands (chat_commands.h). Plain C++: no game memory, no game header.
#include "chat_commands.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <deque>
#include <mutex>

namespace rac1::mp {

namespace {

// ---- the commands: one entry each (name, help line, where it runs, its function) ----
Say cmd_help(ChatGame& game, const Call& call);  // (below the table: it lists it)
Say cmd_respawn(ChatGame& game, const Call& call) {
    if (const Say why = game.respawn_check(); why != Say::kNone) return why;
    if (!call.dry) game.respawn(call.who);
    return Say::kNone;
}
Say cmd_reload(ChatGame& game, const Call& call) {
    if (const Say why = game.reload_check(); why != Say::kNone) return why;
    if (!call.dry) game.reload(call.who);
    return Say::kNone;
}

Say cmd_duel(ChatGame& game, const Call& call) {
    if (const Say why = game.duel_check(call.who); why != Say::kNone) return why;
    if (!call.dry) game.duel(call.who);
    return Say::kNone;
}

// (a lockstep command's code is its place + 1: only append)
const Command kCommands[] = {
    {"help", Say::kHelpHelp, Where::kLocal, cmd_help},
    {"respawn", Say::kHelpRespawn, Where::kLockstep, cmd_respawn},
    {"reload", Say::kHelpReload, Where::kLockstep, cmd_reload},
    {"duel", Say::kHelpDuel, Where::kLockstep, cmd_duel},
};
static_assert(sizeof(kCommands) / sizeof(kCommands[0]) <= 31, "a code is five bits of the pad record's flags");

// /help: the commands, one line each ("/name: what it does"), in this machine's pane
Say cmd_help(ChatGame& game, const Call&) {
    game.reply(game.say(Say::kHelpHead));
    for (const Command& c : kCommands) game.reply("/" + std::string(c.name) + ": " + game.say(c.help));
    return Say::kNone;
}

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

}  // namespace

const Command* chat_command_at(size_t i) { return i < chat_command_count() ? &kCommands[i] : nullptr; }
size_t chat_command_count() { return sizeof(kCommands) / sizeof(kCommands[0]); }

const Command* chat_command_find(const std::string& name, uint8_t* code) {
    for (size_t i = 0; i < chat_command_count(); ++i) {
        if (name != kCommands[i].name) continue;
        if (code != nullptr) *code = static_cast<uint8_t>(i + 1);
        return &kCommands[i];
    }
    return nullptr;
}

bool chat_command_parse(const std::string& text, Parsed& out) {
    out = Parsed{};
    if (text.empty() || text[0] != '/') return false;
    size_t i = 1;
    auto word = [&]() {
        std::string w;
        while (i < text.size() && text[i] == ' ') ++i;
        while (i < text.size() && text[i] != ' ') w += text[i++];
        return w;
    };
    // ("/ word" is no command: the name follows the slash at once)
    if (text.size() > 1 && text[1] != ' ') out.name = word();
    for (char& c : out.name) c = lower(c);
    for (std::string w = word(); !w.empty(); w = word()) out.args.words.push_back(std::move(w));
    return true;
}

bool chat_command_typed(ChatGame& game, const std::string& text, const Origin& me) {
    Parsed p;
    if (!chat_command_parse(text, p)) return false;
    uint8_t code = 0;
    const Command* c = p.name.empty() ? nullptr : chat_command_find(p.name, &code);
    if (c == nullptr) {
        game.reply(game.say(Say::kUnknown));
        return true;
    }
    if (c->where == Where::kLocal) {
        if (const Say why = c->run(game, Call{me, p.args, false}); why != Say::kNone) game.reply(game.say(why));
        return true;
    }
    // (the check here is the world's own, the same one every machine makes at the tick: it only spares a useless trip)
    if (const Say why = c->run(game, Call{me, p.args, true}); why != Say::kNone) {
        game.reply(game.say(why));
        return true;
    }
    if (!game.carry(code)) game.reply(game.say(Say::kNoGame));
    return true;
}

void chat_command_apply(ChatGame& game, uint8_t code, const Origin& who) {
    if (code == 0 || code > chat_command_count()) return;
    const Command& c = kCommands[code - 1];
    if (c.where != Where::kLockstep) return;
    const Args none;
    if (const Say why = c.run(game, Call{who, none, false}); why != Say::kNone && who.mine) game.reply(game.say(why));
}

// ---- the local lines ----
namespace {
std::mutex g_replies_mutex;
struct Held {
    LocalLine line;
    bool placed = false;
    std::chrono::steady_clock::time_point at;
};
std::deque<Held> g_replies;  // (under the lock)
uint32_t g_reply_id = 0;
constexpr size_t kMostReplies = 6;
constexpr std::chrono::seconds kReplyLife{40};
}  // namespace

void chat_reply_add(const std::string& text) {
    if (text.empty()) return;
    std::lock_guard<std::mutex> lock(g_replies_mutex);
    Held h;
    h.line.text = text;
    h.line.id = ++g_reply_id;
    h.at = std::chrono::steady_clock::now();
    g_replies.push_back(std::move(h));
    while (g_replies.size() > kMostReplies) g_replies.pop_front();
}

std::vector<LocalLine> chat_replies(uint32_t last_line) {
    std::lock_guard<std::mutex> lock(g_replies_mutex);
    const auto now = std::chrono::steady_clock::now();
    while (!g_replies.empty() && now - g_replies.front().at > kReplyLife) g_replies.pop_front();
    std::vector<LocalLine> out;
    for (Held& h : g_replies) {
        if (!h.placed) h.line.after = last_line, h.placed = true;
        out.push_back(h.line);
    }
    return out;
}

void chat_replies_clear() {
    std::lock_guard<std::mutex> lock(g_replies_mutex);
    g_replies.clear();
}

}  // namespace rac1::mp
