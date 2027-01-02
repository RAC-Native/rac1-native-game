// Included in mp_page.cpp next to the existing host actions. The game draw
// callback publishes only a page and a row. It never owns a network model.
namespace {
using Screen = MpSurface;
using Ink = ui::Ink;
using Box = ui::Box;
using Field = ui::Keyboard::Field;
enum class Edit { Code, Address, Name, Server, Relay, Room, Chat };
constexpr int Up = 0x1000, Down = 0x4000, Left = 0x8000, Right = 0x2000, Cross = 64, Back = 16, Square = 128, Start = 0x800, R3 = 0x400,
              Select = 0x100, L1 = 4, R1 = 8, L2 = 1, R2 = 2;
constexpr Txt modes[] = {Txt::kHdCoop, Txt::kHdShared, Txt::kHdSeparate};
constexpr Txt phrases[] = {Txt::kLobbyReady, Txt::kHdWait, Txt::kHdFollow, Txt::kHdHelp};
const char *phrase(int i) {
    return i == 4 ? "GG" : txt(phrases[i]);
}
std::string plain_server(std::string s) {
    s.resize(std::min(s.size(), s.find('#')));
    if (s.rfind("https://", 0) == 0) s.erase(0, 8);
    return s;
}
Ink pad_ink(int i) {
    return Ink(int(Ink::kPlayer1) + (i & 3));
}
const char *yes(bool on) {
    return txt(on ? Txt::kHdOn : Txt::kHdOff);
}
int cycle(int row, int delta, int size) {
    return (row + size + delta) % size;
}
struct HdMenu {
    Screen screen = Screen::None;
    int row = 0, focus = 0, mode = 0, held = 0, held_frames = 0, select_ticks = 0, target = -1, quick = -1;
    int click = 0, kick = -1, released = 0;
    bool voting = false;
    bool archive = false, prefs = false, accept = false, joining = false, physical = false, chat_key = false;
    bool invalid = false, was_session = false, pending = false;
    // The chat's own key: a tap writes under the small pane, held it opens the large window. `opening` lasts until it is let go.
    bool large = true, opening = false, typing_was = false;
    uint64_t opened = 0, closed = 0;
    std::vector<uint8_t> eaten;  // keys still down since the editor closed: they reach the game once let go
    std::string server;
    uint32_t last = 0, reply = 0;
    uint64_t banner = 0;
    int paused = 0;
    ui::Browser browser;
    ui::Room room;
    ui::ChatPane chat;
    ui::Toasts toasts;
    std::optional<ui::Keyboard> keys;
    // The chat's second tab, the game chat's menu (Tab, or Select on the pad; mp_screens.h): the editor stays open under it, so what
    // is written is kept and the game goes on, idled, exactly as while a message is written.
    bool menu = false;
    bool menu_last = false;  // the pad's own way in (Select held) opens the tab last used
    int place = -1;      // the member whose window is being placed
    int nav = 0;         // the keyboard's presses in the menu, as pad buttons
    Edit edit = Edit::Code;
    std::string directory;
    Txt server_status = Txt::kCount;
    void keyboard(Edit what);
    void submit();
    void update_chat(bool in);
    void browse();
    void pad(int &buttons, int press);
    void draw();
    bool panel() const { return keys && edit == Edit::Chat && menu; }
    void turn();  // from one tab to the other
    void panel_pad(int press);
    bool small() const { return keys && edit == Edit::Chat && !menu && physical && !large && screen == Screen::None; }
};
HdMenu hd;
HdPainter paint;
std::mutex display_lock;
std::atomic<int> surface{0}, clicked{0};
float hud_shift = 0;
Box cover{};  // the editor or the panel, over the others' screens: the mouse is its own there (under display_lock)
void hd_surface(Screen s, int row, uint32_t owner) {
    surface.store(int(s) * 256 + (row & 255));
    if (s == Screen::None) return;
    std::lock_guard lock(display_lock);
    for (auto [b, a] : paint.targets)
        menu_pointer::button_at(owner, b.x, b.y, b.w, b.h, menu_pointer::kMultiplayer + uint32_t(a));
}
void hd_pointer(uint32_t action) {
    clicked.store(int(action));
}
int hd_mode(int original) {
    (void)original;
    return hd.mode;
}
bool hd_archive() {
    return hd.archive;
}

void HdMenu::keyboard(Edit what) {
    auto &p = lobby();
    edit = what;
    invalid = false;
    large = true;
    opening = menu = false;
    place = -1;
    quick = -1;
    physical = host_input::g_last_device == 2;
    switch (what) {
    case Edit::Code: keys.emplace(Field::kCode, "", kTypedMax); break;
    case Edit::Address: keys.emplace(Field::kAddress, "", kTypedMax); break;
    case Edit::Name: keys.emplace(Field::kName, p.name, sizeof p.name - 1); break;
    case Edit::Server: keys.emplace(Field::kAddress, p.server, sizeof p.server - 1); break;
    case Edit::Relay: keys.emplace(Field::kAddress, p.relay + (p.relay[0] == '@'), sizeof p.relay - 2); break;
    case Edit::Room: keys.emplace(Field::kName, p.game_name, sizeof p.game_name - 1); break;
    case Edit::Chat: keys.emplace(Field::kChat, "", kMaxChatText); break;
    }
    std::printf("[mp] HD keyboard %d\n", int(what));
}
void HdMenu::submit() {
    auto &p = lobby();
    std::string value = keys->text();
    if (edit == Edit::Chat && value.empty() && quick < 0) {  // nothing written: the small line closes, the large window stays
        if (small()) keys.reset();
        return;
    }
    if (edit == Edit::Chat && quick >= 0)
        value = phrase(quick);
    else if (!keys->complete() && !(value.empty() && (edit == Edit::Server || edit == Edit::Relay || edit == Edit::Room))) {
        invalid = true;
        paint.sound(ui::Cue::kError);
        return;
    }
    switch (edit) {
    case Edit::Code:
    case Edit::Address:
        g_join_games = {{false, value, edit == Edit::Code}};
        joining = true;
        break;
    case Edit::Name:
        std::snprintf(p.name, sizeof p.name, "%s", value.c_str());
        prefs_write();
        break;
    case Edit::Room: std::snprintf(p.game_name, sizeof p.game_name, "%s", value.c_str()); break;
    case Edit::Server:
        std::snprintf(p.server, sizeof p.server, "%s", value.c_str());
        p.server_changed();
        prefs_write();
        break;
    case Edit::Relay:
        std::snprintf(p.relay, sizeof p.relay, "%s%s", value.empty() || value[0] == '@' ? "" : "@", value.c_str());
        prefs_write();
        break;
    case Edit::Chat:
        if (!net_play_chat_command(value) && !net_play_chat_say(value)) {
            invalid = true;
            return;
        }
        if (!small()) {  // the large window stays open for the next line: Esc or Triangle closes it
            keys.emplace(Field::kChat, "", kMaxChatText);
            quick = -1;
            chat.scroll(-1 << 20);
            return;
        }
        break;
    }
    keys.reset();
}
void hd_keys(host_input::HostState &devices, bool held, bool may_open) {
    if (held && !hd.chat_key && may_open && !page_typing() && g_chat_was_on && (g_chat_in_play || lobby_page_shown() || hd.screen == Screen::Pause) &&
        !g_open) {
        hd.keyboard(Edit::Chat);
        hd.physical = true;
        hd.large = !g_chat_in_play || hd.screen != Screen::None;
        hd.opening = true;
        hd.opened = now_us();
        std::printf("[mp] HD chat: %s\n", hd.large ? "large" : "small");
    }
    if (!held) hd.opening = false;
    if (hd.opening && hd.small() && now_us() - hd.opened > 400000) {
        hd.large = true;
        std::printf("[mp] HD chat: its key held, large\n");
    }
    hd.chat_key = held;
    if (hd.keys) {
        hd.typing_was = true;
        devices.keys.fill(false);
        if (hd.edit == Edit::Chat && !hd.menu && (devices.wheel_up || devices.wheel_down)) hd.chat.scroll(devices.wheel_up ? 2 : -2);  // the wheel: older, newer
        devices.wheel_up = devices.wheel_down = false;
        return;
    }
    // Escape or Enter closed the editor and is still down: it must not reach the game as Start. The devices may have been read
    // before the key's event, so those keys are kept back for a moment after the close too.
    if (hd.typing_was) {
        hd.typing_was = false;
        hd.closed = now_us();
        hd.eaten.assign(devices.keys.begin(), devices.keys.end());
    }
    if (hd.closed && now_us() - hd.closed < 200000) {
        for (int key : {GLFW_KEY_ESCAPE, GLFW_KEY_ENTER, GLFW_KEY_KP_ENTER})
            if (devices.keys[key]) hd.eaten[key] = 1;
    } else
        hd.closed = 0;
    for (size_t i = 0; i < hd.eaten.size(); ++i) {
        hd.eaten[i] = hd.eaten[i] && devices.keys[i];
        if (hd.eaten[i]) devices.keys[i] = false;
    }
}
void hd_char(uint32_t c, bool repeat) {
    if (hd.opening && repeat) return;  // the chat's key held: not text
    hd.opening = false;
    if (hd.menu) return;
    if (c < 32 || c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff)) return;
    std::string s;
    if (c < 128)
        s += char(c);
    else {
        if (c < 2048)
            s += char(192 | (c >> 6));
        else {
            if (c < 65536)
                s += char(224 | (c >> 12));
            else {
                s += char(240 | (c >> 18));
                s += char(128 | ((c >> 12) & 63));
            }
            s += char(128 | ((c >> 6) & 63));
        }
        s += char(128 | (c & 63));
    }
    hd.physical = true;
    hd.invalid = !hd.keys->insert(s);
}
void hd_key(int key, int mods, const char *(*clipboard)()) {
    hd.physical = true;
    hd.invalid = false;
    if (key == GLFW_KEY_TAB && hd.edit == Edit::Chat) return hd.turn();
    if (hd.panel()) {
        switch (key) {
        case GLFW_KEY_UP: hd.nav |= Up; break;
        case GLFW_KEY_DOWN: hd.nav |= Down; break;
        case GLFW_KEY_LEFT: hd.nav |= Left; break;
        case GLFW_KEY_RIGHT: hd.nav |= Right; break;
        case GLFW_KEY_ENTER:
        case GLFW_KEY_KP_ENTER: hd.nav |= Cross; break;
        case GLFW_KEY_ESCAPE: hd.nav |= Back; break;
        case GLFW_KEY_SPACE:
        case GLFW_KEY_C: hd.nav |= Square; break;
        case GLFW_KEY_PAGE_UP: hd.nav |= R1; break;
        case GLFW_KEY_PAGE_DOWN: hd.nav |= L1; break;
        }
        return;
    }
    if (key == GLFW_KEY_BACKSPACE) hd.keys->erase();
    if (key == GLFW_KEY_LEFT || key == GLFW_KEY_RIGHT) hd.keys->seek(key == GLFW_KEY_LEFT ? -1 : 1);
    if (key == GLFW_KEY_PAGE_UP || key == GLFW_KEY_PAGE_DOWN) hd.chat.scroll(key == GLFW_KEY_PAGE_UP ? 4 : -4);
    if (key == GLFW_KEY_TAB && (hd.edit == Edit::Code || hd.edit == Edit::Address)) hd.keyboard(hd.edit == Edit::Code ? Edit::Address : Edit::Code);
    if (key == GLFW_KEY_V && (mods & (GLFW_MOD_CONTROL | GLFW_MOD_SUPER)))
        if (auto t = clipboard()) hd.invalid = !hd.keys->insert(t);
    if (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER) hd.accept = true;
    if (key == GLFW_KEY_ESCAPE) hd.keys.reset();
}
void HdMenu::browse() {
    auto &p = lobby();
    std::vector<ui::Local> local;
    for (auto &g : p.lobby->lan()) {
        uint32_t tag = 0;
        auto name = lan_game_name(g, &tag);
        local.push_back({g, name, tag ? std::to_string(tag) : ""});
    }
    std::vector<ui::Recent> recent;
    for (auto &r : g_recent)
        recent.push_back({r.what.substr(0, r.what.find('#')), r.what, r.code});
    auto dir = browser.tab() == ui::Tab::kOnline ? p.look() : DirectoryView{};
    directory = dir.name.empty() ? plain_server(p.server_address()) : dir.name;
    browser.refresh(dir, local, recent, 7);
    if (browser.tab() == ui::Tab::kOnline) {
        auto state = browser.state();
        server_status = state == ui::State::kSearching                               ? Txt::kCount
                        : state == ui::State::kError || state == ui::State::kOffline ? Txt::kHdOffline
                                                                                     : Txt::kHdConnected;
    }
}
#if defined(__WIIU__)
// (mp_page.h's page_chat_*: written by the game's thread, read by the one that draws)
struct PadChat {
    std::mutex lock;
    std::deque<ui::Message> messages;  // the last ones
    uint64_t said = 0;                 // how many there were
    std::vector<ChatPlayer> players;
    std::vector<std::string> written;  // on the GamePad, not said yet
    std::atomic<uint32_t> version{0};
    std::atomic<bool> on{false};
    std::atomic<bool> touch{false};    // page_chat_touch
    std::atomic<int> watch{-1};        // page_chat_watch
} pad_chat;
bool pad_chat_touch() { return pad_chat.touch.load(); }
void pad_chat_keep(const ui::Message& m) {
    std::lock_guard lock(pad_chat.lock);
    if (pad_chat.messages.size() == rac::net::kChatKept) pad_chat.messages.pop_front();
    pad_chat.messages.push_back(m);
    ++pad_chat.said;
    pad_chat.version.fetch_add(1);
}
void pad_chat_step(bool in) {
    if (pad_chat.on.exchange(in) != in) {
        std::lock_guard lock(pad_chat.lock);
        if (!in) pad_chat.messages.clear(), pad_chat.players.clear(), pad_chat.written.clear();
        pad_chat.version.fetch_add(1);
    }
    if (!in) return;
    std::vector<ChatPlayer> now;
    {
        const auto shares = [chat = game_chat()](uint8_t member) {
            const auto& tiles = chat->view().tiles;
            return std::any_of(tiles.begin(), tiles.end(), [&](const auto& t) { return !t.who.self && t.who.member == member && t.shares; });
        };
        for (const auto& p : hd.room.players) now.push_back({p.row.name, p.row.member, p.row.slot, !p.couch && shares(p.row.member)});
    }
    std::lock_guard lock(pad_chat.lock);
    if (!std::equal(now.begin(), now.end(), pad_chat.players.begin(), pad_chat.players.end(), [](const ChatPlayer& a, const ChatPlayer& b) {
            return a.member == b.member && a.slot == b.slot && a.name == b.name && a.shares == b.shares;
        })) {
        pad_chat.players = std::move(now);
        pad_chat.version.fetch_add(1);
    }
}
void pad_chat_send() {
    std::vector<std::string> written;
    {
        std::lock_guard lock(pad_chat.lock);
        written.swap(pad_chat.written);
    }
    for (const auto& text : written) chat_send(text);
}
#endif
void HdMenu::update_chat(bool in) {
#if defined(__WIIU__)
    pad_chat_step(in);
#endif
    if (!in) {
        if (was_session) {
            chat = {};
            server.clear();
            last = reply = 0;
            if (keys && edit == Edit::Chat) keys.reset();
        }
        was_session = false;
        return;
    }
    was_session = true;
    chat.open(screen == Screen::Room || screen == Screen::Players || screen == Screen::Pause || (keys && edit == Edit::Chat));
    auto lines = net_play_chat();
    for (auto line : lines) {
        if (line.number <= last) continue;
        last = line.number;
        auto channel = ui::Channel::kPlayer;
        if (line.member == kHostMember && line.text.rfind(kChatArchiveMark, 0) == 0) {
            server = plain_server(line.text.substr(std::strlen(kChatArchiveMark)));
            char buffer[384];
            std::snprintf(buffer, sizeof buffer, txt(Txt::kChatArchiveNotice), server.c_str());
            line.text = buffer;
            channel = ui::Channel::kServer;
        } else if (line.member == kHostMember && line.text == kChatArchiveEndMark) {
            server.clear();
            line.text = txt(Txt::kChatArchiveEnded);
            channel = ui::Channel::kServer;
        }
        if (channel == ui::Channel::kPlayer) game_chat()->say(line.member, line.text, now_us());
        chat.append({line, channel});
#if defined(__WIIU__)
        pad_chat_keep({line, channel});
#endif
    }
    if (!g_chat_hint.empty()) {
        chat.append({{last, kNoMember, "", g_chat_hint, now_us()}, ui::Channel::kSystem});
        g_chat_hint.clear();
    }
    for (auto &r : chat_replies(last))
        if (r.id > reply) {
            reply = r.id;
            chat.append({{last, kNoMember, "", r.text, now_us()}, ui::Channel::kSystem});
#if defined(__WIIU__)
            pad_chat_keep({{last, kNoMember, "", r.text, now_us()}, ui::Channel::kSystem});
#endif
        }
}

constexpr int kTabChat = 500, kTabMenu = 501;
void HdMenu::turn() {
#if defined(__WIIU__)
    return;  // (no tiles on the television: the chat is on the GamePad's screen, wiiu_pad_chat.cpp)
#endif
    opening = false;
    menu = !menu;
    menu_last = menu;
    place = kick = -1;
    nav = 0;
    invalid = false;
    game_chat()->open(menu);
    std::printf("[mp] HD chat: the %s tab\n", menu ? "Multiplayer" : "Chat");
}
// The game chat's menu by the pad, the keyboard or the mouse: what each choice does is the engine's (rac/ui/game_chat.h)
void HdMenu::panel_pad(int press) {
    if (physical && host_input::g_last_device == 2) press = 0;  // (a mouse button is not the pad)
    if (press) physical = false;
    const bool by_pad = !physical;
    press |= nav;
    if (click >= 1000) press |= click - 1000;
    nav = 0;
    ChatItem item;
    const bool clicked = screens_clicked(item);
    if (place >= 0) {
        const auto m = uint8_t(place);
        auto chat = game_chat();
        if (!chat->windows().is_open(m) || (press & (Cross | Back | Start))) {
            place = -1;
            chat->open(true);
            return;
        }
        // the pad moves it while held, the keyboard by its key's repeats
        const int by = by_pad ? held : press;
        const float step = by_pad ? 4.f : 14.f, grow = by_pad ? 3.f : 12.f;
        chat->windows().move(m, step * (!!(by & Right) - !!(by & Left)), step * (!!(by & Down) - !!(by & Up)));
        if (by & (L1 | R1)) chat->windows().grow(m, by & R1 ? grow : -grow);
        if (press & Square) chat->windows().next_corner(m);
        return;
    }
    if (kick >= 0) {
        if ((press & Cross) && room.confirm_kick(uint8_t(kick))) do_kick(uint8_t(kick));
        if ((press & (Cross | Back)) || !room.confirm_kick(uint8_t(kick))) kick = -1;
        return;
    }
    if (press & Back) {
        keys.reset();
        return;
    }
    if (press & Select) return turn();
    if (press & Square) lobby_press(-2);
    std::optional<ChatItem> ours;
    {
        auto chat = game_chat();
        if (!chat->is_open()) chat->open(true);  // (the session was not there yet)
        if (press & (Left | Right)) chat->move(press & Right ? 1 : -1, 0);
        if (press & (Up | Down)) chat->move(0, press & Down ? 1 : -1);
        if (clicked) ours = chat->act(item);
        else if (press & Cross) ours = chat->press();
        else if (press & (L1 | R1)) {  // a value the other way
            const ChatAct a = chat->focus().act;
            if (a == ChatAct::kShareQuality || a == ChatAct::kWatchQuality || a == ChatAct::kQuality || a == ChatAct::kLayout || a == ChatAct::kSide)
                chat->press(press & R1 ? 1 : -1);
        }
        if (ours && ours->act == ChatAct::kPlace) chat->open(false);  // (its window, not its tile)
    }
    if (!ours) return;
    if (ours->act == ChatAct::kText) turn();
    if (ours->act == ChatAct::kPlace) place = ours->member;
    if (ours->act == ChatAct::kRemove) kick = ours->member;
}

// Only forward original page actions. Suppress every button and axis used by
// the private keyboard, including while held across a page transition.
void HdMenu::pad(int &buttons, int press) {
    auto &p = lobby();
    auto &l = *p.lobby;
    int dx = !!(press & Right) - !!(press & Left), dy = !!(press & Down) - !!(press & Up);
    if (click >= 1000) {
        press |= click - 1000;
        buttons |= click - 1000;
    }
    if (keys) {
        buttons = 0;
        if (panel()) return panel_pad(press);
        if (edit == Edit::Chat && ((press & Select) || click == kTabMenu)) return turn();
        // A mouse button is not the pad: it neither types nor swaps the real keyboard for the one on screen.
        if (physical && edit == Edit::Chat && host_input::g_last_device == 2) press = 0;
        if (press) physical = false, invalid = false;
        if (press & Back) {
            keys.reset();
            accept = false;
            return;
        }
        if (press & Square) keys->erase();
        if ((press & Select) && (edit == Edit::Code || edit == Edit::Address)) keyboard(edit == Edit::Code ? Edit::Address : Edit::Code);
        if (press & (L1 | R1)) keys->layer(press & L1 ? -1 : 1);
        if (press & (L2 | R2)) keys->seek(press & L2 ? -1 : 1);
        if (edit == Edit::Chat) {
            if (press & R3) quick = quick < 0 ? 0 : -1;
            if (press & 32) chat.scroll(-1 << 20);  // (Circle: back to the newest)
        }
        if (quick >= 0)
            quick = cycle(quick, dx, 5);
        else
            keys->move(dx, dy);
        if (click >= 300 && click < 400) {
            int k = click - 300;
            keys->move(0, k / 16 - keys->row());
            keys->move(k % 16 - keys->column(), 0);
            press |= Cross;
        }
        if (click >= 400 && click < 405) quick = click - 400, press |= Cross;
        if (accept || (press & Start) || (quick >= 0 && (press & Cross)))
            submit();
        else if (press & Cross)
            invalid = !keys->press();
        accept = false;
        return;
    }
    if (screen == Screen::Browser && joining) {
        buttons = Cross;
        joining = false;
        return;
    }
    if ((screen == Screen::Room || screen == Screen::Pause || screen == Screen::Players) && (press & R3) && was_session) {
        keyboard(Edit::Chat);
        buttons = 0;
        return;
    }
    if (screen == Screen::None) return;
    if (kick >= 0) {
        buttons = 0;
        if ((press & Cross) && room.confirm_kick(uint8_t(kick))) do_kick(uint8_t(kick));
        if (press & (Cross | Back) || !room.confirm_kick(uint8_t(kick))) kick = -1;
        return;
    }
    if (screen == Screen::Players) {
        buttons = press & Back;
        focus = 1 + cycle(focus - 1, dx + dy, 4);
        if (press & Square) lobby_press(-2);
        if (press & (L2 | R2)) chat.scroll(press & L2 ? 3 : -3);
        if (click >= 21 && click <= 24) focus = click - 20, press |= Cross;
        if ((press & Cross) && size_t(focus) <= room.players.size() && room.players[focus - 1].kickable) kick = room.players[focus - 1].row.member;
        return;
    }
    if (screen == Screen::Controllers || screen == Screen::Main || screen == Screen::Online || screen == Screen::Local || screen == Screen::Game ||
        screen == Screen::Split || screen == Screen::Settings || screen == Screen::Pause) {
        if (click > 0 && click < 10) target = click - 1;
        if (screen == Screen::Main && (prefs || focus == 2)) {
            buttons = 0;
            if (prefs) {
                if (press & Back)
                    prefs = false, focus = 2;
                else {
                    focus = cycle(focus, dy + dx, 4);
                    if (target >= 0) focus = target, target = -1, press |= Cross;
                    if ((press & Cross) && focus == 3) set_by_address(!g_by_address), prefs_write();  // (Allow Joining by Address)
                    else if (press & Cross) keyboard(Edit(int(Edit::Name) + focus));
                }
                return;
            }
            if (press & Back) buttons = Back;
            if (dy || dx) {
#if defined(__WIIU__)
                focus = 0;  // (no Local on the console: Online, then Settings)
#else
                focus = dy + dx > 0 ? 0 : 1;
#endif
                if (focus != row) buttons = focus > row ? Down : Up;
            }
            if (press & Cross) prefs = true, focus = 0;
        } else if (screen == Screen::Main) {
            focus = row;
#if defined(__WIIU__)
            if (dy + dx != 0) focus = 2, buttons = 0;
#else
            if ((row == 1 && dy + dx > 0) || (row == 0 && dy + dx < 0)) focus = 2, buttons = 0;
#endif
        }
        if (screen == Screen::Main && target == 2) {
            prefs = true;
            focus = 0;
            target = -1;
            buttons = 0;
            return;
        }
        if (target >= 0) {
            if (row == target) {
                buttons = Cross;
                press |= Cross;
                target = -1;
            } else {
                buttons = pending ? 0 : (target > row ? Down : Up);
                pending = !pending;
            }
        } else if (dx && screen != Screen::Pause && focus != 2)
            buttons = dx > 0 ? Down : Up;
        if (screen == Screen::Settings && (press & Cross) && row != 3) {  // (row 3, Allow Joining by Address: the menu's Cross)
            keyboard(Edit(int(Edit::Name) + std::clamp(row, 0, 2)));
            buttons = 0;
        }
        if (screen == Screen::Pause) {
            if (click >= 21 && click <= 24) focus = click - 20, press |= Cross;
            if (press & Square) lobby_press(-2);
            if (press & (L2 | R2)) chat.scroll(press & L2 ? 3 : -3);
            if (l.is_host() && (press & (L1 | R1))) {
                focus = cycle(focus, press & L1 ? -1 : 1, int(room.players.size()) + 1);
                buttons = 0;
            }
            if (focus && (press & Cross)) {
                if (size_t(focus) <= room.players.size() && room.players[focus - 1].kickable) kick = room.players[focus - 1].row.member;
                buttons = 0;
            }
        }
        return;
    }
    buttons = press & Back;
    if (screen == Screen::Browser) {
        if (press & (L1 | R1) || dx) browser.cycle(dx ? dx : press & L1 ? -1 : 1);
        if (click >= 11 && click <= 13) browser.tab(ui::Tab(click - 11));
        if (press & Square) keyboard(Edit::Code);
        if (press & Start) p.server_changed();
        if (press & 32) keyboard(Edit::Server);
        browse();
        if (dy) browser.move(dy);
        if (click >= 20 && click < 27) {
            browser.select(browser.top() + click - 20);
            press |= Cross;
        }
        if (press & Cross) {
            if (auto g = browser.current()) {
                if (g->block == ui::Block::kNone && !(g->route == ui::Route::kListed && row_other_disc(g->mode, g->build))) {
                    g_join_games = {{browser.tab() == ui::Tab::kLan, g->target, g->route == ui::Route::kCode, g->route == ui::Route::kListed,
                                     g->name, g->route == ui::Route::kListed ? g->build : std::string()}};
                    buttons = Cross;
                }
            } else
                p.server_changed();
        }
    } else if (screen == Screen::Host) {
        focus = cycle(focus, dy, 7);
        if (click >= 11 && click <= 13) focus = 0, mode = click - 11;
        if (click >= 21 && click <= 26) focus = click - 20, press |= Cross;
        if (!focus && dx) mode = cycle(mode, dx, 3);
        if ((press & Cross) || dx) {
            switch (focus) {
            case 0:
            case 6:
                if (press & Cross) buttons = Cross;
                break;
            case 1:
#if !defined(__WIIU__)  // (the console's: the LAN, no choice)
                p.listed = !p.listed;
                prefs_write();
#endif
                break;
            case 2: p.max_players = 2 + cycle(p.max_players - 2, dx ? dx : 1, 3); break;
            case 3:
                if (mode == 0) p.pause = !p.pause;
                break;
            case 4:
                if (press & Cross) keyboard(Edit::Room);
                break;
            case 5:
                if (net_play_chat_archive_offered()) archive = !archive;
                break;
            }
        }
        if (press & Start) buttons = Cross;
    } else if (screen == Screen::Room) {
        g_lobby_seen = g_page_frame;
        if (press & Square) lobby_press(-2);
        if (press & R1) lobby_press(-4);
        if (press & (L2 | R2)) chat.scroll(press & L2 ? 3 : -3);
        if (l.is_host()) focus = cycle(focus, dy, int(room.players.size()) + 1);
        if (click >= 21 && click <= 24) focus = click - 20, press |= Cross;
        if (press & Start) focus = 0;
        if (press & (Cross | Start)) {
            if (!focus)
                buttons = Cross;
            else if (size_t(focus) <= room.players.size() && room.players[focus - 1].kickable)
                kick = room.players[focus - 1].row.member;
        }
    }
}

void button(Box b, int action, std::string_view s, bool selected, float scale = 1) {
    paint.hit(b, action);
    if (selected)
        paint.highlight(b);
    else
        paint.rect(b, 0x523c3021);
    paint.label({b.x + 4, b.y, b.w - 8, b.h}, s, selected ? Ink::kFocus : Ink::kText, scale);
}
void hint(float x, float w, int key, int bit, Txt title) {
    Box b{x, 388, w, 25};
    paint.legend(b, key, txt(title));
    paint.hit(b, 1000 + bit);
}
void heading(std::string_view title) {
    paint.panel({144, 19, 224, 48});
    paint.title({153, 25, 206, 35}, title);
    paint.panel({30, 380, 452, 40});
}
void standard_hints() {
    hint(54, 180, 16, Cross, Txt::kHdSelect);
    hint(306, 151, 18, Back, Txt::kBack);
}
void tiles(Txt title, std::initializer_list<std::pair<Txt, Txt>> entries, int selected, int first) {
    heading(txt(title));
    int i = 0;
    for (auto [name, help] : entries) {
        float y = entries.size() == 2 ? 110 + 118.f * i : 85 + 96.f * i;
        paint.panel({53, y, 406, 83});
        if (selected == i) paint.highlight({60, y + 7, 392, 69});
        paint.hit({53, y, 406, 83}, i + 1);
        auto ink = i == selected ? Ink::kFocus : Ink::kSystem;
#if defined(__WIIU__)
        const int icons[][3] = {{100, 6, 0}, {102, 103, 6}, {102, 107, 0}};
#else
        const int icons[][3] = {{100, 0, 6}, {102, 103, 6}, {102, 107, 0}};
#endif
        paint.icon({83, y + 22, 40, 40}, icons[first][i], ink);
        paint.label({145, y + 12, 293, 33}, txt(name), ink, 1.22f, false);
        if (help != Txt::kCount) paint.text({145, y + 44, 293, 24}, txt(help));
        ++i;
    }
    standard_hints();
}
void settings(int row) {
    heading(txt(Txt::kSettings));
    const auto &p = lobby();
    std::string values[] = {p.name, p.server[0] ? plain_server(p.server) : plain_server(p.server_address()), p.relay, yes(g_by_address)};
    Txt fields[] = {Txt::kYourName, Txt::kServer, Txt::kRelay, Txt::kByAddress};
    for (int i = 0; i < 4; ++i) {  // (the fourth: Allow Joining by Address, Cross changes it; its help under it when chosen)
        float y = 78 + i * 72.f;
        paint.panel({48, y, 416, 66});
        button({55, y + 5, 402, 28}, i + 1, txt(fields[i]), i == row);
        paint.label({62, y + 35, 387, 26}, values[i].empty() ? "-" : values[i], Ink::kSystem, .92f);
    }
    if (row == 3) paint.label({48, 366, 416, 18}, txt(Txt::kByAddressHelp), Ink::kText, .66f);
    standard_hints();
}
void split_tiles(bool layouts, int row) {
    heading(txt(layouts ? Txt::kHdLayout : Txt::kPlayers));
    Txt names[] = {Txt::kHdSide, Txt::kHdStack, Txt::kHdGrid};
    for (int i = 0; i < 3; ++i) {
        float x = 30 + i * 153.f;
        paint.panel({x, 116, 146, 209});
        if (row == i) paint.highlight({x + 7, 123, 132, 195});
        paint.hit({x, 116, 146, 209}, i + 1);
        int n = layouts ? (i == 2 ? 4 : 2) : i + 2;
        int cols = layouts && i == 1 ? 1 : 2;
        int rows = (n + cols - 1) / cols;
        for (int j = 0; j < n; ++j) {
            Box r{x + 18 + (j % cols) * 112.f / cols, 154 + (j / cols) * 94.f / rows, 112.f / cols - 3, 94.f / rows - 3};
            paint.rect(r, 0x80201a16);
            paint.label(r, std::to_string(j + 1), pad_ink(j), 1.4f);
        }
        auto label = layouts ? std::string(txt(names[i])) : std::to_string(n) + " " + txt(Txt::kPlayers);
        paint.label({x + 11, 263, 124, 34}, label, row == i ? Ink::kFocus : Ink::kText, 1.08f);
    }
    standard_hints();
}
#if defined(__WIIU__)
// (a game hosted on the console has no code: the address the home network's players may write)
std::string own_address() {
    char h[64] = {};
    return gethostname(h, sizeof h - 1) == 0 && h[0] ? h : "-";
}
#endif
void host_setup() {
    auto &p = lobby();
    heading(txt(Txt::kHostTitle));
    for (int i = 0; i < 3; ++i) {
        float x = 30 + 153.f * i;
        paint.panel({x, 77, 146, 112});
        paint.hit({x, 77, 146, 112}, 11 + i);
        if (hd.mode == i) paint.highlight({x + 6, 83, 134, 100});
        auto ink = hd.mode == i && !hd.focus ? Ink::kFocus : Ink::kSystem;
        paint.icon({x + 59, 88, 28, 28}, i == 0 ? 101 : i == 1 ? 105 : 106, ink);
        paint.label({x + 9, 117, 128, 24}, txt(modes[i]), ink, 1.05f);
        paint.label({x + 10, 143, 126, 17}, txt(i ? Txt::kHdOwnWorld : Txt::kHdTogetherWorld), Ink::kText, .77f);
        paint.label({x + 10, 159, 126, 17}, txt(i == 2 ? Txt::kHdOwnSave : Txt::kHdSameSave), Ink::kText, .77f);
    }
    paint.panel({30, 196, 452, 177});
    auto field = [&](int i, Txt label, std::string value, bool active = true) {
        float y = 177 + i * 23.f;
        if (hd.focus == i) paint.highlight({39, y, 434, 23});
        paint.hit({39, y, 434, 23}, 20 + i);
        paint.text({49, y, 252, 23}, txt(label), active ? Ink::kText : Ink::kMuted);
        paint.label({305, y, 156, 23}, value, active ? Ink::kFocus : Ink::kMuted, .88f);
    };
#if defined(__WIIU__)
    field(1, Txt::kHdAccess, "LAN");
#else
    field(1, Txt::kHdAccess, txt(p.listed ? Txt::kPublic : Txt::kHdFriends));
#endif
    field(2, Txt::kHdMax, std::to_string(p.max_players));
    field(3, Txt::kHdPause, hd.mode ? "-" : yes(p.pause), !hd.mode);
    field(4, Txt::kHdRoomName, p.game_name[0] ? p.game_name : p.name);
    field(5, Txt::kHdArchive, yes(hd.archive), net_play_chat_archive_offered());
    // (who can get in, said in full before the game is opened: Public is what a new player starts with)
#if defined(__WIIU__)
    paint.label({45, 315, 422, 19}, txt(Txt::kWiiuHostHelp), Ink::kFocus, .82f);
#else
    paint.label({45, 315, 422, 19}, txt(p.listed ? Txt::kPublicHelp : Txt::kFriendsOnlyHelp), p.listed ? Ink::kFocus : Ink::kText, .82f);
#endif
    button({39, 335, 434, 29}, 26, txt(Txt::kHdNext), hd.focus == 6);
    hint(43, 120, 16, Cross, Txt::kHdSelect);
    hint(175, 174, Start, Start, Txt::kHdNext);
    hint(360, 108, 18, Back, Txt::kBack);
}
std::string mode_name(const std::string &mode) {
    if (mode == "coop" || mode == "together") return txt(modes[0]);
    if (mode == "shared" || mode == "free") return txt(modes[1]);
    if (mode == "independent" || mode == "separate") return txt(modes[2]);
    return mode.empty() ? "-" : mode;
}
std::string count(const ui::Game &g) {
    return g.capacity ? std::to_string(g.players) + "/" + std::to_string(g.capacity) : "-";
}
std::string link(const ui::Game &g) {
    if (g.ping_ms) return std::to_string(*g.ping_ms) + " ms";
    return g.relay ? txt(Txt::kRelay) : "-";
}
void browser_page() {
    auto &b = hd.browser;
    heading(txt(Txt::kJoin));
    Txt tabs[] = {Txt::kHdOnline, Txt::kLanGames, Txt::kRecent};

    for (int i = 0; i < 3; ++i) {
        float x = 30 + i * 153.f;
        paint.panel({x, 76, 146, 43});
        paint.hit({x, 76, 146, 43}, 11 + i);
        const bool active = int(b.tab()) == i;
        paint.label({x + 19, 82, 108, 31}, txt(tabs[i]), active ? Ink::kFocus : Ink::kSystem, 1.f);
        if (active) paint.rect({x + 55, 110, 36, 1}, 0x806affff);
    }
#if defined(__WIIU__)
    paint.label({38, 82, 19, 31}, wiiu_buttons::names("L1"), Ink::kText, .77f);
    paint.label({456, 82, 19, 31}, wiiu_buttons::names("R1"), Ink::kText, .77f);
#else
    paint.label({38, 82, 19, 31}, "L1", Ink::kText, .77f);
    paint.label({456, 82, 19, 31}, "R1", Ink::kText, .77f);
#endif

    if (auto game = b.current()) {
        paint.panel({30, 127, 452, 171});
        auto col = [](int j, float y, std::string_view s, Ink ink) {
            constexpr float x[] = {53, 159, 246, 341, 405, 471};
            paint.label({x[j], y, x[j + 1] - x[j] - 5, 19}, s, ink, .96f, j > 0);
        };
        Txt names[] = {Txt::kHdName, Txt::kHdMode, Txt::kHdPlanet, Txt::kPlayers, Txt::kHdPing};
        for (int j = 0; j < 5; ++j)
            col(j, 136, txt(names[j]), Ink::kText);
        paint.rect({42, 156, 428, 1}, 0x80607672);
        for (int i = b.top(); i < int(b.rows().size()) && i < b.top() + 7; ++i) {
            auto &g = b.rows()[i];
            float y = 159 + 18.f * (i - b.top());
            const bool disc = g.route == ui::Route::kListed && g.block == ui::Block::kNone && row_other_disc(g.mode, g.build);
            bool block = g.block != ui::Block::kNone || disc;
            Ink ink = block ? Ink::kMuted : i == b.index() ? Ink::kFocus : Ink::kSystem;
            if (i == b.index()) {
                paint.rect({39, y, 432, 18}, 0x292f3835);
                paint.text({41, y, 10, 19}, ">", Ink::kFocus);
            }
            paint.hit({40, y, 430, 18}, 20 + i - b.top());
            col(0, y, g.name, ink);
            col(1, y, mode_name(g.mode), ink);
            col(2, y, g.map.empty() ? txt(Txt::kLobby) : g.map, ink);
            col(3, y, count(g), ink);
            Txt why = disc ? Txt::kOtherDisc : g.block == ui::Block::kBuild ? Txt::kAnotherVersion : g.block == ui::Block::kFull ? Txt::kFull : Txt::kHdClosed;
            col(4, y, block ? txt(why) : link(g), ink);
        }
        paint.panel({30, 305, 452, 67});
        paint.icon({48, 319, 37, 37}, 100, Ink::kSystem);
        paint.text({97, 314, 178, 23}, game->name, Ink::kFocus);
        paint.text({97, 337, 178, 24}, mode_name(game->mode) + "  " + game->map, Ink::kSystem);
        paint.text({286, 314, 174, 23}, std::string(txt(game->playing ? Txt::kPlaying : Txt::kLobby)) + "   " + link(*game));
        {  // (the version, the disc and the mods, or, for a game this machine cannot join, whose they are against its own)
            std::string about = game->route == ui::Route::kListed ? row_build_text(game->build) : game->build;
            const BuildInfo host = parse_build(game->build), mine = own_build();
            char line[160];
            if (game->route == ui::Route::kListed && row_other_disc(game->mode, game->build))
                std::snprintf(line, sizeof line, txt(Txt::kRowHostYou), host.disc.c_str(), mine.disc.c_str()), about = line;
            else if (game->block == ui::Block::kBuild && host.known && host.version != mine.version)
                std::snprintf(line, sizeof line, txt(Txt::kRowHostYou), host.version.c_str(), mine.version.c_str()), about = line;
            paint.text({286, 337, 174, 24}, about, Ink::kMuted);
        }
        if (game->password) {
            paint.rect({255, 320, 14, 9}, 0x806affff);
            paint.rect({258, 314, 8, 7}, 0x806affff);
            paint.rect({260, 316, 4, 4}, 0x80201a16);
        }
    } else {
        paint.panel({30, 128, 452, 245});
        const auto state = b.state();
        const bool error = state == ui::State::kOffline || state == ui::State::kError;
        Txt id = state == ui::State::kSearching ? Txt::kListSearch
                 : state == ui::State::kEmpty   ? Txt::kOnlineNone
                 : state == ui::State::kOffline ? Txt::kHdOffline
                                                : Txt::kListProblem;
        paint.icon({238, 154, 36, 36}, 103, Ink::kSystem);
        paint.label({54, 203, 404, 33}, txt(id), Ink::kFocus, 1.16f);
        paint.label({57, 240, 398, 27}, error ? hd.directory : txt(Txt::kHdEmpty), Ink::kText, .9f);
        if (error) {
            auto contains = [&](const char *word) { return b.problem.find(word) != std::string::npos; };
            Txt reason = contains("timed out") || contains("timeout")                    ? Txt::kHdTimedOut
                         : contains("certificate") || contains("SSL") || contains("pin") ? Txt::kHdCertificate
                                                                                         : Txt::kHdCannotConnect;
            paint.label({58, 269, 396, 24}, txt(reason), Ink::kMuted, .82f);
            button({64, 304, 182, 34}, 1000 + Start, txt(Txt::kHdRetry), false);
            paint.legend({270, 304, 182, 34}, 17, txt(Txt::kHdChange));
            paint.hit({270, 304, 182, 34}, 1032);
        }
    }
    hint(42, 94, 16, Cross, Txt::kJoin);
    hint(141, 98, 19, Square, Txt::kHdSwitch);
    hint(248, 126, Start, Start, Txt::kHdRefresh);
    hint(378, 94, 18, Back, Txt::kBack);
}
void chat_box(Box b, bool compact) {
    auto &pane = hd.chat;
    int n = int((b.h - 36) / 16);
    auto lines = pane.lines(b.w - 28, 10, n, [](std::string_view s) { return paint.measure(s); });
    paint.panel(b);
    paint.text({b.x + 13, b.y + 6, 110, 21}, txt(Txt::kHdChat), Ink::kSystem);
    if (!compact || hd.keys) {
        const char *controls = !hd.keys ? "L2 / R2" : hd.physical ? "PgUp / PgDn" : "R Stick";
#if defined(__WIIU__)
        paint.label({b.x + b.w - 151, b.y + 6, 138, 21}, wiiu_buttons::names(controls) + "  " + txt(Txt::kHdHistory), Ink::kMuted, .7f);
#else
        paint.label({b.x + b.w - 151, b.y + 6, 138, 21}, std::string(controls) + "  " + txt(Txt::kHdHistory), Ink::kMuted, .7f);
#endif
    }
    paint.rect({b.x + 12, b.y + 27, b.w - 24, 1}, 0x604f7769);
    float y = b.y + 31 + (n - int(lines.size())) * 16 + pane.slide(now_us()) * 10;
    for (auto &line : lines) {
        auto ink = Ink::kSystem;
        if (line.channel == ui::Channel::kPlayer) {
            ink = Ink::kText;
            for (size_t i = 0; i < hd.room.players.size(); ++i)
                if (hd.room.players[i].row.member == line.member) {
                    ink = pad_ink(hd.room.players[i].row.slot);
                    break;
                }
        }
        float dx = line.continuation ? 10.f : 0;
        paint.text({b.x + 13 + dx, y, b.w - 26 - dx, 16}, line.text, ink);
        y += 16;
    }
}
void people(Box box, bool pause) {
    auto &room = hd.room;
    const auto n = room.players.size();
    if (pause) {
        paint.panel(box);
        paint.text({box.x + 14, box.y + 7, 130, 21}, txt(Txt::kPlayers), Ink::kSystem);
        paint.label({box.x + box.w - 65, box.y + 7, 52, 21}, std::to_string(n) + "/" + std::to_string(room.free + n), Ink::kSystem, .85f);
    }
    for (int i = 0; i < 4; ++i) {
        constexpr uint32_t colours[] = {0x80ffb67a, 0x808886ff, 0x808fff97, 0x80ef9aff};
        Box b = pause ? Box{box.x + 8, box.y + 29 + 30.f * i, box.w - 16, 28} : Box{30 + 115.f * i, 137, 107, 82};
        int slot = i < int(n) ? room.players[i].row.slot & 3 : i;
        if (pause) {
            paint.rect(b, 0x56352a22);
            paint.rect({b.x, b.y, 3, b.h}, colours[slot]);
        } else {
            paint.panel(b);
            paint.rect({b.x + 10, b.y + 9, b.w - 20, 2}, colours[slot]);
        }
        if (hd.focus == i + 1) paint.highlight({b.x + 5, b.y + 5, b.w - 10, b.h - 10});
        if (i >= int(n)) {
            paint.label({b.x + 10, b.y, b.w - 20, b.h}, i < int(n) + room.free ? txt(Txt::kHdVacant) : "-", Ink::kMuted, .92f);
            continue;
        }
        auto &player = room.players[i];
        const auto &r = player.row;
        if (player.kickable) paint.hit(b, 21 + i);
        const auto status = txt(r.host ? Txt::kHdHost : r.ready ? Txt::kLobbyReady : Txt::kLobbyNotReady);
        const auto path = txt(player.couch ? Txt::kHdCouch : r.direct ? Txt::kHdDirect : Txt::kRelay);
        auto ping = r.ping_ms ? " " + std::to_string(r.ping_ms) + " ms" : "";
        if (pause) {
            paint.text({b.x + 10, b.y, 106, b.h}, r.name, pad_ink(slot));
            paint.label({b.x + 120, b.y, 68, b.h}, status, Ink::kText, .75f);
        } else {
            paint.label({b.x + 10, b.y + 15, 87, 20}, r.name, pad_ink(slot), 1.01f);
            paint.label({b.x + 9, b.y + 36, 89, 18}, status, Ink::kText, .84f);
            paint.label({b.x + 9, b.y + 54, 89, 18}, path + ping, Ink::kMuted, .77f);
        }
    }
}
void kick_question() {
    paint.targets.clear();
    paint.hit({122, 224, 126, 31}, 1000 + Cross);
    paint.hit({268, 224, 125, 31}, 1000 + Back);
    paint.panel({98, 159, 316, 117});
    for (auto &r : lobby().lobby->rows())
        if (r.member == hd.kick) paint.label({111, 178, 290, 32}, std::string(txt(Txt::kRemove)) + " " + r.name + "?", Ink::kFocus, 1.1f);
    paint.legend({122, 224, 126, 31}, 16, txt(Txt::kHdOK));
    paint.legend({268, 224, 125, 31}, 18, txt(Txt::kBack));
}
void room_page(bool pause) {
    auto &p = lobby();
    auto &l = *p.lobby;
    const bool host = l.is_host();
    GameSettings gs;
    bool known = p.settings(gs);
    int level = host ? p.room_level : gs.level;
    int mode = host ? (p.open_independent ? 2 : p.open_free ? 1 : 0) : gs.independent ? 2 : gs.driver == GameSettings::kHeroes ? 0 : 1;
    const bool players = hd.screen == Screen::Players;
    auto caption = std::string(txt(pause ? Txt::kTitle : players ? Txt::kPlayers : Txt::kLobby));

    heading(caption);
    auto code = l.code();
    if (pause) {
        people({30, 77, 217, 158}, true);
        chat_box({253, 77, 229, 158}, false);
        paint.panel({30, 242, 452, 131});
        bool guest = menu_state() == MpMenuState::kGuest;
        std::vector<Txt> opts = guest ? std::vector<Txt>{Txt::kLeave} : std::vector<Txt>{Txt::kHdOff, Txt::kHdCoop, Txt::kHdShared};
        if (guest && menu_shared()) {
            opts.push_back(Txt::kHdHostOnly);
            opts.push_back(Txt::kHdContinue);
        }
        if (menu_shared() || menu_state() != MpMenuState::kOff) opts.push_back(Txt::kHdReload);  // (as mp_menu.cpp's rows)
        if (menu_state() != MpMenuState::kOff) opts.push_back(Txt::kPlayers);
        if (players_local_count() >= 2) opts.push_back(Txt::kControllers);
        const float h = std::min(40.f, 110.f / opts.size());
        for (int i = 0; i < int(opts.size()); ++i)
            button({41, 308.f + (i - opts.size() * .5f) * h, 217, h - 2}, i + 1, txt(opts[i]), hd.row == i && !hd.focus, .87f);
        paint.rect({266, 256, 1, 102}, 0x80607672);
        auto &peers = hd.room.players;
        auto owner = std::find_if(peers.begin(), peers.end(), [](auto &peer) { return peer.row.host; });
        const auto ps = net_play_status();
        auto mode_text = txt(ps.active ? modes[ps.free_mode ? (ps.independent ? 2 : 1) : 0] : Txt::kHdOffline);
        paint.label({276, 254, 186, 26}, mode_text, Ink::kSystem, 1.f);
        if (owner != peers.end()) {
            const auto &r = owner->row;
            paint.label({276, 281, 186, 23}, std::string(txt(Txt::kHdHost)) + "  " + r.name, Ink::kText, .9f);
            auto connection = std::string(txt(r.direct ? Txt::kHdDirect : Txt::kRelay));
            if (r.ping_ms) connection += "  " + std::to_string(r.ping_ms) + " ms";
#if defined(__WIIU__)
            paint.label({276, 306, 186, 24}, host ? own_address() : connection, Ink::kFocus, .88f);
#else
            paint.label({276, 306, 186, 24}, host ? code : connection, Ink::kFocus, .88f);
#endif
#if defined(__WIIU__)
            paint.label({276, 332, 186, 23}, host ? wiiu_buttons::names("L1 / R1  ") + txt(Txt::kPlayers) : txt_level(lw(0x0015ed84)), Ink::kMuted, .83f);
#else
            paint.label({276, 332, 186, 23}, host ? std::string("L1 / R1  ") + txt(Txt::kPlayers) : txt_level(lw(0x0015ed84)), Ink::kMuted, .83f);
#endif
        } else
            paint.icon({351, 292, 36, 36}, 100, Ink::kSystem);
    } else {
        paint.panel({30, 74, 452, 55});
        const auto state = players         ? std::string(txt(Txt::kPlayers))
                           : known || host ? std::string(txt_level(level)) + "   /   " + txt(modes[mode])
                                           : txt_state(l.state());
#if defined(__WIIU__)
        paint.text({45, 80, 265, 23}, state + (host ? "   /   LAN" : ""));
        paint.label({321, 81, 143, 23}, host ? own_address() : code.empty() ? "-" : code, Ink::kFocus, 1.15f);
#else
        paint.text({45, 80, 265, 23}, state + (host ? "   /   " + std::string(txt(p.listed ? Txt::kPublic : Txt::kHdFriends)) : ""));
        paint.label({321, 81, 143, 23}, code.empty() ? "-" : code, Ink::kFocus, 1.15f);
#endif
        const auto archive = host ? net_play_chat_archive_state() : std::string();
        bool saving = host ? net_play_chat_archive_wanted() : !hd.room.archive_server.empty();
        auto value = saving && !hd.room.archive_server.empty() ? hd.room.archive_server : std::string(yes(saving));
        if (archive.rfind("off:", 0) == 0) value = txt(Txt::kHdOffline);
#if defined(__WIIU__)
        paint.text({45, 102, 418, 19}, wiiu_buttons::names(host && !players ? "R1  " : "") + txt(Txt::kHdArchive) + "  " + value, Ink::kMuted);
#else
        paint.text({45, 102, 418, 19}, std::string(host && !players ? "R1  " : "") + txt(Txt::kHdArchive) + "  " + value, Ink::kMuted);
#endif
        if (host && !players) paint.hit({45, 102, 418, 19}, 1000 + R1);
        people({}, false);
        chat_box({30, 226, 452, 147}, false);
    }
    bool ready = false;
    for (auto &r : l.rows())
        ready |= r.local && r.ready;
    Txt primary = pause ? Txt::kHdSelect : host ? Txt::kLobbyStart : ready ? Txt::kLobbyNotReady : Txt::kLobbyReady;
    const bool remove = hd.focus > 0 && size_t(hd.focus) <= hd.room.players.size() && hd.room.players[hd.focus - 1].kickable;
    if (remove) primary = Txt::kRemove;
    if (remove || (!players && !hd.focus)) hint(41, 109, 16, Cross, primary);
    if (host && !code.empty()) hint(159, 101, 0x13, Square, Txt::kHdCopy);
    hint(269, 90, R3, R3, Txt::kHdChat);
    hint(366, 101, 18, Back, pause || players ? Txt::kBack : Txt::kLeave);
    if (!pause && !players) {
        auto st = l.state();
        const char *reason = st == LobbyState::kEnded ? txt_end(l.end()) : nullptr;
        if (lobby_close_asked())
            reason = txt(Txt::kLobbyClosing);
        else if (p.starting)
            reason = txt(Txt::kLobbyStarting);
        else if (st != LobbyState::kLobby && st != LobbyState::kHosting && !reason)
            reason = txt_state(st);
        char waiting[160];
        if (!reason && host && !l.not_ready().empty()) {
            auto missing = l.not_ready();
            std::snprintf(waiting, sizeof waiting, txt(Txt::kLobbyMissing), missing.front().name.c_str());
            reason = waiting;
        }
        if (!reason && !host && ready) reason = txt(Txt::kLobbyWait);
        if (reason) {
            paint.rect({42, 233, 424, 21}, 0x801a1212);
            paint.label({48, 233, 411, 21}, reason, Ink::kFocus, .88f);
        }
    }
    if (hd.kick >= 0) kick_question();
}
void typed_text(Box b) {
    auto &k = *hd.keys;
    auto prefix = k.text().substr(0, k.caret());
    while (paint.measure(prefix) > b.w - 18) {
        prefix.erase(0, 1);
        while (!prefix.empty() && (prefix[0] & 192) == 128)
            prefix.erase(0, 1);
    }
    auto shown = prefix + k.text().substr(k.caret());
    while (paint.measure(shown) > b.w - 2) {
        auto end = shown.size() - 1;
        while (end && (shown[end] & 192) == 128)
            --end;
        shown.resize(end);
    }
    paint.text(b, shown);
    paint.rect({b.x + paint.measure(prefix), b.y + b.h / 2 - 10, 2, 20}, 0x806affff);
}
void suggest(Box b) {
    const auto &text = hd.keys->text();
    if (text.rfind("/", 0) != 0) return;
    std::string commands;
    for (size_t i = 0; i < chat_command_count(); ++i) {
        auto name = std::string("/") + chat_command_at(i)->name;
        if (name.rfind(text, 0) == 0) commands += name + "    ";
    }
    if (commands.empty()) return;
    paint.rect(b, 0x80291e13);
    paint.text({b.x + 6, b.y, b.w - 16, b.h}, commands, Ink::kFocus);
}
// The line written under the small pane, in the play.
void chat_line() {
    chat_box({19, 265, 281, 117}, true);
    {
        const std::string tab = std::string("Tab  ") + txt(Txt::kTabMultiplayer);
        const float w = paint.measure(tab) * .72f + 16;
        paint.rect({19, 417, w, 15}, 0x50141010);
        paint.label({27, 417, w - 12, 15}, tab, Ink::kSystem, .72f, false);
    }
    paint.panel({19, 385, 281, 30});
    typed_text({31, 387, 257, 26});
    suggest({27, 357, 265, 21});
}
// The two tabs, at the right of the editor's and the panel's first line.
void tabs(Box b, bool menu) {
    const float key = 40, w = (b.w - key) / 2;
#if defined(__WIIU__)
    paint.label({b.x, b.y, key - 4, b.h}, hd.physical ? "Tab" : wiiu_buttons::names("Select"), Ink::kText, .75f);
#else
    paint.label({b.x, b.y, key - 4, b.h}, hd.physical ? "Tab" : "Select", Ink::kText, .75f);
#endif
    for (int i = 0; i < 2; ++i) {
        Box t{b.x + key + w * i, b.y, w - 4, b.h};
        paint.label(t, txt(i ? Txt::kTabMultiplayer : Txt::kHdChat), menu == !!i ? Ink::kFocus : Ink::kMuted, .9f);
        if (menu == !!i) paint.rect({t.x + 6, t.y + t.h, t.w - 12, 1}, 0x806affff);
        paint.hit(t, i ? kTabMenu : kTabChat);
    }
}
// What the game chat's menu says of the game: its mode and planet, and the host's code
ScreensSay panel_say() {
    auto &p = lobby();
    auto &l = *p.lobby;
    ScreensSay say;
    GameSettings gs;
    const bool host = l.is_host(), known = p.settings(gs);
    const auto ps = net_play_status();
    const int mode = ps.active ? (ps.free_mode ? (ps.independent ? 2 : 1) : 0)
                     : host    ? (p.open_independent ? 2 : p.open_free ? 1 : 0)
                               : known && gs.independent ? 2 : known && gs.driver != GameSettings::kHeroes ? 1 : 0;
    const int level = ps.active ? int(lw(0x0015ed84)) : host ? int(p.room_level) : gs.level;
    say.about = txt(modes[mode]);
    if (ps.active || known || host) say.about += std::string("   /   ") + txt_level(level);
    if (host) say.code = l.code();
    say.keyboard = hd.physical;
    say.place = hd.panel() ? hd.place : -1;
    return say;
}
void keyboard_view() {
    auto &k = *hd.keys;
    bool chat = hd.edit == Edit::Chat;
    bool code = hd.edit == Edit::Code || hd.edit == Edit::Address;
    paint.targets.clear();
    float y = hd.physical ? 320 : 115;
    if (chat) chat_box({34, 23, 444, y - 29}, true);
    paint.panel({34, y, 444, hd.physical ? 101.f : 307.f});
    constexpr Txt fields[] = {Txt::kKeysCode, Txt::kHdAddress, Txt::kYourName, Txt::kServer, Txt::kRelay, Txt::kHdRoomName, Txt::kHdChatOpen};
    paint.text({53, y + 8, 236, 23}, txt(hd.invalid ? Txt::kHdInvalid : fields[int(hd.edit)]), Ink::kSystem);
#if defined(__WIIU__)
    if (code) paint.label({300, y + 8, 160, 23}, wiiu_buttons::names(hd.physical ? "Tab  " : "Select  ") + txt(Txt::kHdSwitch), Ink::kFocus, .83f);
#else
    if (code) paint.label({300, y + 8, 160, 23}, std::string(hd.physical ? "Tab  " : "Select  ") + txt(Txt::kHdSwitch), Ink::kFocus, .83f);
#endif
#if !defined(__WIIU__)  // (the console has the chat alone)
    if (chat) tabs({258, y + 8, 206, 22}, false);
#endif
    paint.rect({49, y + 34, 414, 32}, 0x80070403);
    typed_text({56, y + 35, 400, 30});
    if (hd.physical) {
        paint.text({55, y + 68, 402, 26}, std::string("Enter  ") + txt(Txt::kHdOK) + "       Esc  " + txt(Txt::kBack));
    } else {
        float h = 144.f / k.keys().size();
        int j = 0;
        for (auto &keys : k.keys()) {
            float w = std::min(42.f, 414.f / keys.size());
            for (int i = 0; i < int(keys.size()); ++i) {
                Box b{256 - w * keys.size() / 2 + i * w, y + 72 + j * h, w - 3, h - 3};
                button(b, 300 + j * 16 + i, keys[i] == " " ? txt(Txt::kHdSpace) : keys[i], hd.quick < 0 && j == k.row() && i == k.column(), 1.04f);
            }
            ++j;
        }
        if (chat) {
#if defined(__WIIU__)
            paint.text({48, y + 219, 26, 23}, wiiu_buttons::names("R3"), Ink::kSystem);
#else
            paint.text({48, y + 219, 26, 23}, "R3", Ink::kSystem);
#endif
            for (int i = 0; i < 5; ++i)
                button({75 + 78.f * i, y + 219, 75, 23}, 400 + i, phrase(i), hd.quick == i, .72f);
        }
#if defined(__WIIU__)
        paint.label({50, y + 246, 405, 21}, wiiu_buttons::names("L1 / R1  ") + txt(Txt::kHdLayer) + wiiu_buttons::names("       L2 / R2  ") + txt(Txt::kHdCaret), Ink::kSystem,
#else
        paint.label({50, y + 246, 405, 21}, std::string("L1 / R1  ") + txt(Txt::kHdLayer) + "       L2 / R2  " + txt(Txt::kHdCaret), Ink::kSystem,
#endif
                    .81f);
        hint(53, 126, 19, Square, Txt::kHdDelete);
        hint(189, 128, 18, Back, Txt::kBack);
        hint(322, 140, Start, Start, Txt::kHdOK);
    }
    if (chat) suggest({48, y - 37, 416, 24});
}
void HdMenu::draw() {
    cover = !keys || small() || (menu && kick < 0) ? Box{} : Box{34, 23, 444, 399};
    switch (screen) {
    case Screen::Main:
        if (prefs)
            settings(focus);
        else
#if defined(__WIIU__)
            tiles(Txt::kTitle, {{Txt::kHdOnline, Txt::kHdOnlineBlurb}, {Txt::kSettings, Txt::kHdPrefsBlurb}}, focus == 2 ? 1 : 0, 0);
#else
            tiles(Txt::kTitle, {{Txt::kHdOnline, Txt::kHdOnlineBlurb}, {Txt::kHdLocal, Txt::kHdLocalBlurb}, {Txt::kSettings, Txt::kHdPrefsBlurb}},
                  focus, 0);
#endif
        if (!prefs && server_status != Txt::kCount) paint.label({372, 30, 104, 23}, txt(server_status), Ink::kSystem, .78f);
        break;
    case Screen::Online:
        tiles(Txt::kHdOnline, {{Txt::kHostTitle, Txt::kHdHostBlurb}, {Txt::kJoin, Txt::kHdJoinBlurb}, {Txt::kSettings, Txt::kHdPrefsBlurb}}, row,
              1);
        break;
    case Screen::Game: tiles(Txt::kHdNext, {{Txt::kHdNew, Txt::kCount}, {Txt::kHdLoad, Txt::kCount}}, row, 2); break;
    case Screen::Local:
    case Screen::Split: split_tiles(screen == Screen::Split, row); break;
    case Screen::Settings: settings(row); break;
    case Screen::Host: host_setup(); break;
    case Screen::Browser: browser_page(); break;
    case Screen::Room:
    case Screen::Pause:
    case Screen::Players: room_page(screen == Screen::Pause); break;
    case Screen::Controllers:
        heading(txt(Txt::kControllers));
        paint.panel({30, 90, 452, 254});
        for (int i = 0; i < players_local_count() && i < 4; ++i) {
            auto y = 105.f + 55 * i;
            if (row == i) paint.highlight({42, y, 428, 49});
            char who[64], device[128];
            std::snprintf(who, sizeof who, txt(Txt::kPlayerN), i + 1);
            device_name(i + 1, device, sizeof device);
            paint.text({57, y, 138, 49}, who, pad_ink(i));
            paint.text({203, y, 246, 49}, device);
            paint.hit({42, y, 428, 49}, i + 1);
        }
        hint(54, 180, 16, Cross, Txt::kAssign);
        hint(306, 151, 18, Back, Txt::kBack);
        break;
    case Screen::None:
        if (was_session && (g_chat_in_play || lobby_page_shown()) && !keys) {
            paint.opacity = chat.opacity(now_us());
            if (paint.opacity > 0) {
                chat_box({19, 265, 281, 117}, true);
                if (chat.unread()) paint.label({21, 383, 82, 17}, "+ " + std::string(txt(Txt::kHdChat)), Ink::kFocus, .78f);
            }
            paint.opacity = 1;
        }
        break;
    }
    if (small())
        chat_line();
    else if (panel()) {  // (mp_game_chat.cpp draws it, over the whole window)
        paint.targets.clear();
        if (kick >= 0) kick_question();
    }
    else if (keys)
        keyboard_view();
    float y = screen == Screen::None ? 32 : 4;
    for (auto &toast : toasts.visible(now_us())) {
        float w = std::min(425.f, paint.measure(toast.text) + 34);
        paint.rect({256 - w / 2, y, w, 23}, 0x78181312);
        paint.rect({256 - w / 2, y, 3, 23}, 0x80ffc58b);
        paint.label({265 - w / 2, y, w - 18, 23}, toast.text, Ink::kFocus, .84f);
        y += 25;
    }
}

#if defined(__WIIU__)
// page_pad's quiet steps: nothing of these pages on the screen, asked for or waiting for a button to be let go. The pad's buttons are noted
// as a full step does, so that what is held when a page opens is not a press on it
bool hd_quiet(const uint8_t *packet) {
    if (surface.load() / 256 != int(Screen::None) || hd.screen != Screen::None || hd.keys || hd.kick >= 0 || hd.released || hd.select_ticks || hd.voting ||
        clicked.load() != 0 || !g_banners.empty() || !paint.frame.prims.empty() || screens_any())
        return false;
    const int raw = (~packet[0] & 255) * 256 + (~packet[1] & 255);
    hd.held_frames = hd.held == raw ? hd.held_frames + 1 : 0;
    hd.held = raw;
    return true;
}
#endif
void hd_frame(unsigned long long frame, uint8_t *packet, int game_mode) {
    static bool active = false;
    // The Multiplayer pages, the chat and the toasts are these for everyone, whatever HD Menus (Daino, 22/12): that option is the pause menu's and the settings' style only
    const auto ps = net_play_status();
    if (game_mode != -1 && game_mode != 3 && !room_menu_on()) surface = 0;
    // (the title's question - New Game over a card with saves: Yes / No - is drawn without the menu under it: no page over it either, until the menu is back)
    if (game_mode == -1 && lw(OV(0x0015f5c4)) == 4) surface = 0;
    int page = surface.load();
    Screen screen = Screen(page / 256);
    hd.row = page % 256;
    if (screen != hd.screen) {
        if (hd.screen == Screen::Browser || screen == Screen::Browser) lobby().lobby->browse_lan(screen == Screen::Browser);
        hd.screen = screen;
        hd.focus = screen == Screen::Players ? 1 : 0;
        hd.kick = hd.target = -1;
        hd.prefs = hd.pending = hd.joining = false;
        if (hd.edit != Edit::Chat) hd.keys.reset();
        if (screen == Screen::Online) hd.archive = false;
        if (screen != Screen::None) std::printf("[mp] HD page %d frame %llu\n", int(screen), frame);
    }
    bool in = net_play_chat_on();
    const auto notice = save_system::take_local_notice();
    if (notice != save_system::LocalNotice::None) {
        const auto text = txt(notice == save_system::LocalNotice::AutosaveOff ? Txt::kAutosaveOff :
                              notice == save_system::LocalNotice::SaveFailed ? Txt::kLocalSaveFailed : Txt::kLocalRecoveryFailed);
        std::printf("[saves] local notice %s\n", text);
        hd.toasts.push(text, now_us(), 4'000'000);
        active = true;
    }
    if (screen == Screen::None && !in && !hd.was_session && !active && g_banners.empty() && !hd.keys) {
        g_quick_mouse.store(false, std::memory_order_relaxed);
        return;
    }
    active = true;
    hd.update_chat(in);
    auto &l = *lobby().lobby;
    if (screen == Screen::Pause || screen == Screen::Room || screen == Screen::Players || in) {
        auto session = l.session();
        int limit = session ? session->roster().max_players : 0;
        hd.room.refresh(l.rows(), limit ? limit : lobby().max_players, l.is_host(), hd.server);
    }
    {  // the game chat follows the session, and a player who begins to share is said once
        static bool had = false;
        if (in || had) {
            std::vector<ChatPerson> people;
            if (in)
                for (auto &player : hd.room.players) {
                    if (player.couch) continue;
                    const auto &r = player.row;
                    ChatPerson who;
                    who.member = r.member, who.colour = r.slot & 3, who.name = r.name;
                    who.self = r.local, who.host = r.host, who.relay = !r.local && !r.direct, who.removable = player.kickable;
                    if (!r.local && r.ping_ms) who.ping_ms = r.ping_ms;
                    people.push_back(std::move(who));
                }
            {
                auto chat = game_chat();
                if (!hd.panel()) chat->open(false);
                chat->accompany(in && (screen == Screen::Room || screen == Screen::Pause || screen == Screen::Players));
            }
            std::vector<std::string> news;
            screens_update(people, in ? panel_say() : ScreensSay{}, news);
            for (auto &name : news) {
                char text[160];
                std::snprintf(text, sizeof text, txt(Txt::kScreenNews), name.c_str());
                hd.toasts.push(text, now_us(), 5'000'000);
            }
        }
        had = in;
        if (frame % 60 == 0) {  // (its choices and the windows' places are kept for the next time)
            bool moved = false;
            auto layout = screens_layout(moved);
            if (moved) g_screens_layout = layout;
            if (game_chat()->settings_changed() || moved) prefs_write();
        }
    }
    for (auto &b : g_banners)
        if (b.until > hd.banner) {
            hd.toasts.push(b.text, now_us(), 4000000);
            hd.banner = b.until;
        }
    if (hd.paused != ps.paused_by && ps.paused_by && ps.paused_by != ps.my_player) {
        char text[160];
        auto name = net_play_hero_name(ps.paused_by);
        if (!name.empty())
            std::snprintf(text, sizeof text, txt(Txt::kPausedByName), name.c_str());
        else
            std::snprintf(text, sizeof text, txt(Txt::kPausedByPlayer), ps.paused_by);
        hd.toasts.push(text, now_us(), 4000000);
    }
    hd.paused = ps.paused_by;
    int raw = (~packet[0] & 255) * 256 + (~packet[1] & 255);
    if (screen != Screen::None || hd.keys) {
        if (packet[5] < 64) raw |= Up;
        if (packet[5] > 192) raw |= Down;
        if (packet[4] < 64) raw |= Left;
        if (packet[4] > 192) raw |= Right;
    }
    if (hd.keys && hd.edit == Edit::Chat && !hd.menu) {  // the right stick up and down: older and newer messages
        static int stick = 0;
        int dir = packet[3] < 64 ? 1 : packet[3] > 192 ? -1 : 0;
        stick = dir ? stick + 1 : 0;
        if (dir && (stick == 1 || (stick > 15 && stick % 4 == 0))) hd.chat.scroll(dir);
    }
    // A vote or an invitation (a race, a duel) needs the physical Select state. Deferring it to release for
    // chat splits the chord into two unrelated inputs. On completion wait
    // for the chord to be released before passing it to gameplay or chat.
    const bool voting = ps.trip || race::invited(ps.my_player) || duel::rules.asked(ps.my_player);
    if (hd.voting && !voting && (hd.held & Select)) hd.released |= hd.held & (Select | Cross | 0x20);
    hd.voting = voting;
    hd.released &= raw;
    raw &= ~hd.released;
    int buttons = raw;
    if (in && !hd.voting && !hd.keys && screen == Screen::None && game_mode == 0 && !room_menu_on()) {
        if (raw & Select) {
            buttons &= ~Select;
            if (++hd.select_ticks == 25) {
                hd.keyboard(Edit::Chat);
                if (hd.menu_last) hd.turn();
            }
        } else {
            if (hd.select_ticks && hd.select_ticks < 25) buttons |= Select;
            hd.select_ticks = 0;
        }
    } else
        hd.select_ticks = 0;
    int press = raw & ~hd.held;
    hd.held_frames = hd.held == raw ? hd.held_frames + 1 : 0;
    if (hd.held_frames > 22 && hd.held_frames % 6 == 0) press |= raw & (Up | Down | Left | Right | L2 | R2 | Square);
    hd.held = raw;
    hd.click = clicked.exchange(0);
    bool consuming = hd.keys || screen == Screen::Host || screen == Screen::Browser || screen == Screen::Room;
    if (in && !hd.keys && screen == Screen::None && (game_mode == 3 || room_menu_on()) && (press & R3)) {
        hd.keyboard(Edit::Chat);
        press &= ~R3;
        buttons = 0;
        consuming = true;
    }
    bool modal = hd.keys || hd.kick >= 0;
    hd.pad(buttons, press);
    // the mouse is the player's own over the game while the panel is open, or while they write with others' screens open
    g_quick_mouse.store(screen == Screen::None && (hd.panel() || (hd.keys && hd.edit == Edit::Chat && screens_any())), std::memory_order_relaxed);
    if (modal && !hd.keys && hd.kick < 0) hd.released |= raw;
    if ((consuming || hd.keys) && !buttons && (press || hd.click))
        paint.sound(hd.invalid ? ui::Cue::kError : press & Back ? ui::Cue::kBack : press & (Cross | Start) ? ui::Cue::kOpen : ui::Cue::kMove);
    if (consuming || hd.keys) std::fill(packet + 2, packet + 6, 128);
    packet[0] = uint8_t(~(buttons >> 8));
    packet[1] = uint8_t(~buttons);
    std::lock_guard lock(display_lock);
    if (screen == Screen::None && !hd.keys && !in && hd.toasts.visible(now_us()).empty()) {
        paint.frame.prims.clear();
        paint.targets.clear();
        active = false;
        return;
    }
    hud_shift = screen == Screen::None && (!hd.keys || hd.small()) && hd.toasts.visible(now_us()).empty() ? render_view_hud_shift(512) : 0;
    if (paint.prepare())
        hd.draw();
    else {
        static bool logged = false;
        if (!logged) std::fprintf(stderr, "[mp] HD font unavailable on page %d\n", int(screen));
        logged = true;
    }
}
} // namespace

static float g_page_at[4] = {0, 0, 1, 1};  // the pages' 4:3 in the window, 0 .. 1 (under display_lock)
bool page_quick_mouse() { return g_quick_mouse.load(std::memory_order_relaxed); }
bool page_mouse(float x, float y, bool down) {
    static bool was = false;
    const bool pressed = down && !was;
    was = down;
    int over = 0;
    bool covered = false;
    {
        std::lock_guard lock(display_lock);
        const float px = (x - g_page_at[0]) / g_page_at[2] * 512, py = (y - g_page_at[1]) / g_page_at[3] * 448;
        auto in = [&](const Box &b) { return px >= b.x && px < b.x + b.w && py >= b.y && py < b.y + b.h; };
        for (auto &[b, a] : paint.targets)
            if (in(b)) over = a;
        covered = over || in(cover);
    }
    // a page, the panel or the editor is drawn over the others' screens: they have the mouse where they are, unless it holds a window
    if ((!covered || screens_held()) && screens_mouse(x, y, down)) return true;
    if (!page_quick_mouse() || !over || !pressed) return false;
    clicked.store(over);
    return true;
}
bool page_place(float (&view)[4], float &xscale) {
    if (!screens_beside() && screens_page().w == 1 && screens_page().h == 1) return false;
    if (surface.load() / 256 != int(Screen::None)) {  // (a page of ours, 4:3)
        std::lock_guard lock(display_lock);
        std::copy(std::begin(g_page_at), std::end(g_page_at), view);
        xscale = 1;
    } else {
        const ScreensPlace g = screens_game();
        view[0] = g.x, view[1] = g.y, view[2] = g.w, view[3] = g.h;
    }
    return true;
}
#if defined(__WIIU__)
bool page_present_due() {
    std::lock_guard lock(display_lock);
    return !paint.frame.prims.empty();
}
bool page_chat_on() { return pad_chat.on.load(); }
void page_chat_touch(bool there) { pad_chat.touch.store(there); }
void page_chat_watch(int member) { pad_chat.watch.store(member); }
int page_chat_watched() { return pad_chat.watch.load(); }
std::shared_ptr<const rac::net::ScreenPicture> page_chat_picture(int member) {
    return member < 0 ? nullptr : net_play_screen_feed().picture(static_cast<uint8_t>(member));
}
uint32_t page_chat_version() { return pad_chat.version.load(); }
std::vector<ChatPlayer> page_chat_players() {
    std::lock_guard lock(pad_chat.lock);
    return pad_chat.players;
}
std::vector<ui::Message> page_chat_since(uint64_t& said) {
    std::lock_guard lock(pad_chat.lock);
    const uint64_t n = std::min<uint64_t>(pad_chat.said - std::min(said, pad_chat.said), pad_chat.messages.size());
    said = pad_chat.said;
    return {pad_chat.messages.end() - static_cast<long>(n), pad_chat.messages.end()};
}
void page_chat_say(std::string text) {
    std::lock_guard lock(pad_chat.lock);
    if (pad_chat.on.load() && pad_chat.written.size() < 8) pad_chat.written.push_back(std::move(text));
}
#endif
void page_present(int w, int h, int x, int y, int vw, int vh) {
#if !defined(__WIIU__)  // (no tiles nor windows over the console's picture)
    screens_present(w, h, x, y, vw, vh);  // (first: the picture given to others is the game's alone)
#endif
    std::lock_guard lock(display_lock);
    if (paint.frame.prims.empty()) return;
    gs::Viewport vp;
    const int wide = std::min(vw, vh * 4 / 3);
#if defined(__WIIU__)
    const ScreensPlace page;
#else
    const ScreensPlace page = screens_page();
#endif
    if (page.w == 1 && page.h == 1) {
        vp.w = wide, vp.h = vh;
        vp.x = std::max(x, x + (vw - vp.w) / 2 - int(hud_shift * vp.w / 512));
        vp.y = y;
    } else {  // the room the game chat's tiles leave; what is at the picture's left stays at its left
        const float room_w = page.w * w, room_h = page.h * h;
        vp.w = int(std::min(room_w, room_h * 4 / 3)), vp.h = vp.w * 3 / 4;
        const float side = (room_w - vp.w) / 2, shift = vw > wide ? hud_shift * wide / 512 * side / ((vw - wide) / 2.f) : 0;
        vp.x = int(page.x * w + std::max(0.f, side - shift)), vp.y = int(page.y * h + (room_h - vp.h) / 2);
    }
    vp.sprite_clamp = true;
    g_page_at[0] = float(vp.x) / w, g_page_at[1] = float(vp.y) / h, g_page_at[2] = float(vp.w) / w, g_page_at[3] = float(vp.h) / h;
    mrp_2d_draw(paint.frame, w, h, 512, 448, nullptr, &vp);
}
