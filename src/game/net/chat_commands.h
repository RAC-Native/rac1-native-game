#pragma once
// src/game/net/chat_commands.h - the chat's commands: a line that starts with "/" is a command, not said to the others
// (docs/multiplayer.md, "Chat commands", 18 December 2026).
//
// This header and chat_commands.cpp are plain C++, with no access to the game's memory: they are meant to move into the engine
// (rac::net) for the other games. What a command needs of the game it asks through ChatGame, which the game implements
// (rac1: net_play.cpp's ChatGame).
//
// A command is one entry of the registry (chat_commands.cpp): its name, its help line (a Say), where it runs and its function.
//   Where::kLocal    runs on the machine that typed it, at once, and says its answer there only.
//   Where::kLockstep runs on every machine of the sender's world (Co-op: all; Shared: the sender's room; alone: the sender),
//                    at the same tick, from the same data: the sender checks it first (call.dry), asks the game to carry it
//                    (ChatGame::carry, by its code), and every machine then runs the function again (dry false) at the tick.
//                    The function must read nothing but the world's own state, so that every machine decides alike; a refusal
//                    is told to the asker's machine only. A lockstep command carries no argument (the code is all that travels).
// A command's code is its place in the registry plus one (1 .. 31: five bits of the pad record's flags in Co-op): only ever
// append entries, or two machines of different builds would run different commands (the sim id keeps such builds apart anyway).
#include <cstdint>
#include <string>
#include <vector>

namespace rac1::mp {

// every line a command says (the game gives each its text in the player's language: ChatGame::say)
enum class Say : uint8_t {
    kNone = 0,
    kUnknown,      // unknown command, /help
    kHelpHead,     // "Commands:"
    kHelpHelp,     // the help lines: what each command does, short (a chat row is about 30 letters)
    kHelpRespawn,
    kHelpReload,
    kNoGame,       // not in a game with the others (yet): the command cannot be carried
    kNotNow,       // not now: wait for the scene to end
    kReloaded,     // "%s reloaded the planet" (the asker's name), in every pane
    kHelpDuel,
    kNoRival,      // no other player here to duel (or a race on)
    kOldRival,     // a machine here runs a version without duels
};

enum class Where : uint8_t { kLocal, kLockstep };

// who asked: its hero (1..4, 1 outside a game together), its name, and whether it is the one at this machine
struct Origin {
    int hero = 1;
    std::string name;
    bool mine = true;
};

// the words after the command's name
struct Args {
    std::vector<std::string> words;
};

// what a command may ask of the game. Implemented by the game; the functions that change the world (respawn, reload) are called
// at a tick, on every machine of the world alike, never at the sender alone
class ChatGame {
public:
    virtual ~ChatGame() = default;
    virtual std::string say(Say id, const std::string& arg = {}) = 0;  // the text in the player's language (arg for its "%s")
    virtual void reply(const std::string& line) = 0;                  // a line in this machine's chat pane only
    virtual bool carry(uint8_t code) = 0;                             // lockstep: ask for `code` at a tick on every machine of this world (false: no such world now)
    // the world's own check (game memory: the same answer on every machine at a tick) and its effect
    virtual Say respawn_check() = 0;
    virtual void respawn(const Origin& who) = 0;  // `who`'s hero put back in play as after a death
    virtual Say reload_check() = 0;
    virtual void reload(const Origin& who) = 0;   // this planet loaded again, the progress kept
    virtual Say duel_check(const Origin& who) = 0;
    virtual void duel(const Origin& who) = 0;     // `who` asks the others here for a duel, or ends the one he is in
};

struct Call {
    const Origin& who;
    const Args& args;
    bool dry;  // lockstep, at the sender: only the check, nothing changed
};
using CommandFn = Say (*)(ChatGame& game, const Call& call);  // kNone: done (or fine, when dry); else why not

struct Command {
    const char* name;  // lower case
    Say help;
    Where where;
    CommandFn run;
};

// a typed line split: false when it is not a command (no "/" first)
struct Parsed {
    std::string name;  // lower case; empty: the line was "/" alone or "/ words"
    Args args;
};
bool chat_command_parse(const std::string& text, Parsed& out);

// a line typed at this machine. True: it was a command (done or answered here: not to be said to the others)
bool chat_command_typed(ChatGame& game, const std::string& text, const Origin& me);
// a lockstep command at its tick, on every machine of the world (`who`: the machine that asked; code 0 or unknown: nothing)
void chat_command_apply(ChatGame& game, uint8_t code, const Origin& who);
// the registry (for tests and /help)
const Command* chat_command_find(const std::string& name, uint8_t* code = nullptr);
size_t chat_command_count();
const Command* chat_command_at(size_t index);

// ---- the local lines (a command's answers, in this machine's chat pane only; plain C++ too) ----
struct LocalLine {
    std::string text;
    uint32_t after = 0;  // the number of the last chat line when it came: it is shown after that one
    uint32_t id = 0;     // 1.. in the order made
};
void chat_reply_add(const std::string& text);
// the lines still alive, the oldest first; those not placed yet are placed after chat line `last_line`. A line lives 40 s, at most 6 are kept
std::vector<LocalLine> chat_replies(uint32_t last_line);
void chat_replies_clear();

// ---- needed in players.cpp ----
// `number`'s hero (1..4) lost as the death's end loses it (the respawn flag +0x20b1), at a frame boundary, at the same tick
// on every machine. With another hero living the players' own rules put it back (deaths_check / deaths_countdown); alone, or
// with every other hero down, it is the original's restart at the last checkpoint. Not declared in players.h (not mine to edit):
// the body is in the report; net_play.cpp calls it through this declaration
void players_respawn(int number);

}  // namespace rac1::mp
