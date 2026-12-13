// Main menu, Options, the card info popup and the Rules screen.
#include "app.hpp"

#include <format>

namespace hd::ui {

namespace {
constexpr std::array<std::string_view, 5> speed_names{"Fastest", "Fast", "Normal", "Slow", "Slowest"};
constexpr std::array<std::string_view, 3> skill_names{"Easy", "Normal", "Hard"};
constexpr std::array<int, 4> jump_options{1000, 1500, 2000, 3000};

std::string_view on_off(bool b) { return b ? "On" : "Off"; }
} // namespace

// ── menu ────────────────────────────────────────────────────────────────────

void App::draw_menu() {
    float w = win_w(), h = win_h();
    rect(0, 0, w, h, black);
    float sw = std::min(w, 1000.0f);
    float sh = sw * 480 / 800;
    draw_image("splash_land", (w - sw) / 2, 0, sw, sh);
    text_center(w / 2, sh * 0.42f, "UNO REDUX v3.1", 30, {90, 190, 255, 255}, true);
    struct Item {
        std::string_view img;
        Id id;
    };
    std::vector<Item> items;
    if (game) items.push_back({"btn_continue", Id::MenuResume});
    items.push_back({"btn_new_game", Id::MenuNew});
    items.push_back({"btn_settings", Id::MenuSettings});
    items.push_back({"btn_help", Id::MenuRules});
    items.push_back({"btn_exit", Id::MenuQuit});
    float bw = 300, bh = 75;
    float y = sh * 0.52f;
    float n = static_cast<float>(items.size());
    if (y + n * (bh + 8) > h - 30) y = h - 30 - n * (bh + 8);
    for (const Item& it : items) {
        float x = (w - bw) / 2;
        bool over = hovered(x, y, bw, bh);
        draw_image(over ? std::string(it.img) + "_outline" : std::string(it.img), x, y, bw, bh);
        hit(x, y, bw, bh, it.id);
        y += bh + 8;
    }
    text(10, h - 24, "F11 fullscreen  ·  F1 rules  ·  L log  ·  Esc menu", 14, {150, 150, 150, 255});
}

// ── settings ────────────────────────────────────────────────────────────────

void App::change_setting(int i) {
    Settings& s = settings;
    switch (i) {
    case 0: s.skill = (s.skill + 1) % 3; break;
    case 1: s.speed = (s.speed + 1) % 5; break;
    case 2: s.elimination = !s.elimination; break;
    case 3: s.face_up = !s.face_up; break;
    case 4: s.auto_uno = !s.auto_uno; break;
    case 5: {
        auto it = std::ranges::find(jump_options, s.jump_ms);
        std::size_t idx = it == jump_options.end() ? 0 : static_cast<std::size_t>(it - jump_options.begin()) + 1;
        s.jump_ms = jump_options[idx % jump_options.size()];
        break;
    }
    case 6:
        ToggleBorderlessWindowed();
        s.fullscreen = !s.fullscreen;
        break;
    default: break;
    }
    s.save();
    // Speed, UNO, skill and the jump-in window apply to a game in progress at once.
    if (game) {
        std::lock_guard lk(game->mu);
        game->config.pause_length = s.speed;
        game->config.auto_uno = s.auto_uno;
        game->config.jump_in_ms = s.jump_ms;
        for (Player& p : game->players)
            if (!p.human) p.skill = s.skill;
    }
}

void App::draw_settings() {
    float w = win_w(), h = win_h();
    draw_felt();
    float pw = 560, ph = 530;
    float px = (w - pw) / 2, py = (h - ph) / 2;
    dialog(px, py, pw, ph, "Options");
    const Settings& s = settings;
    struct Row {
        std::string_view name;
        std::string value;
        std::string_view help;
    };
    const Row rows[] = {
        {"Computer skill", std::string(skill_names[static_cast<std::size_t>(s.skill)]), "How well the computers play"},
        {"Game speed", std::string(speed_names[static_cast<std::size_t>(s.speed)]), "Pause between plays"},
        {"Elimination mode", std::string(on_off(s.elimination)), "Last player holding cards loses (new games)"},
        {"Face-up hands", std::string(on_off(s.face_up)), "See everyone's cards (new games)"},
        {"Call UNO for me", std::string(on_off(s.auto_uno)), "UNO is called automatically for you"},
        {"Jump-in window", std::format("{:.1f} s", static_cast<float>(s.jump_ms) / 1000), "Time you get to jump in"},
        {"Fullscreen", std::string(on_off(s.fullscreen)), "Also F11"},
    };
    float y = py + 44;
    int i = 0;
    for (const Row& r : rows) {
        text(px + 24, y + 4, r.name, 15, black, true);
        text(px + 24, y + 26, r.help, 13, {64, 64, 64, 255});
        button(px + pw - 190, y + 6, 160, 28, r.value, Id::Set, i++);
        y += 62;
    }
    button(px + pw / 2 - 45, py + ph - 46, 90, 28, "OK", Id::Back, 0, true);
}

// ── card info popup ─────────────────────────────────────────────────────────

void App::draw_info() {
    float w = win_w(), h = win_h();
    rect(0, 0, w, h, shade);
    float pw = 620, ph = 400;
    float px = (w - pw) / 2, py = (h - ph) / 2;
    const CardType& t = info;
    dialog(px, py, pw, ph, t.name());
    draw_card(t, true, px + 20, py + 38, 206, 320);
    float tx = px + 246;
    text(tx, py + 40, t.name(), 20, black, true);
    std::string kind;
    switch (t.category()) {
    case Category::Plain: kind = "Plain card"; break;
    case Category::Field: kind = "Field card"; break;
    case Category::Defense: kind = "Defense"; break;
    case Category::Attack: kind = "Attack"; break;
    case Category::Global: kind = "Global"; break;
    case Category::Technical: kind = "Technical"; break;
    }
    if (is_directed(t.special)) kind += " · directed";
    if (t.is_special()) kind += " · replaces a " + t.base().plain_name();
    text(tx, py + 70, kind, 13, win_navy);
    paragraph(tx, py + 100, pw - 270, t.help(), 15, black);
    text(tx, py + ph - 30, "Click anywhere to close", 12, win_shadow);
}

// ── rules ───────────────────────────────────────────────────────────────────

namespace {
struct Section {
    std::string_view title, body;
};
constexpr Section rules_sections[] = {
    {"The goal",
     "Hot Death Uno Redux is Uno with 44 new kinds of card, played by four players with four decks shuffled together: 432 cards. Everyone starts with 8 cards.\n\nNormal mode: be the first to play your last card. The scoreboard counts round wins; there are no points.\n\nElimination mode (Options): the goal is not to be last. Going out, or being removed, takes you out safely; the last player left loses the round."},
    {"On your turn",
     "Play one card that matches the top card by color, number or name. Wild cards play on anything. If you can't play, or don't want to, draw one card instead (click the draw pile or press D); that ends your turn.\n\nStacking: a Draw Two or Backstab can be stacked on another; a Wild Draw Four, Harvester of Sorrows, Hot Death or Delayed Blast can be stacked on another. Twos and fours don't mix. Mystery Draw and Spreader don't stack."},
    {"Attacks",
     "When a card attacks someone, that player answers straight away, even out of turn: stack another attack on it, play a defense card, or take it (Take It button or Space). Taking an attack uses up your turn.\n\nSome attacks name a victim (Virus, Ping, Glasnost and others). Directed attacks can be answered the same way. A few can't be blocked at all; the card list below says which."},
    {"Jumping in",
     "After any card is played, anyone holding an identical card (same color, same number and same name) can jump in and play it at once, unless the card just played skipped them. Click the identical card during the short window after a play. Click a different card in that window and you draw 2.\n\nPlay continues from whoever jumped in. The window length is in Options."},
    {"UNO",
     "Click UNO (or press U) when you have one or two cards left. Otherwise UNO catches the first opponent with one card who hasn't called it; they draw 2. If nobody can be caught it was a false call and you draw 2.\n\nIf you play your last card without having called UNO, you haven't won: you draw 2 instead. \"Call UNO for me\" in Options does it automatically."},
    {"Getting removed",
     "Some cards remove a player from the round (Quitter, M.A.D., Martyr, Death, a wrong accusation). In normal mode a removed player loses; if only one player is left, that player wins. Down to two players, the game becomes a duel: Delayed Blast is a plain Draw Four, and Reverse, Double Skip and Reverse Skip are plain Skips.\n\nAnyone may accuse anyone of holding the Quitter. A right accusation removes the holder; a wrong one removes the accuser (elimination mode: the accuser draws 8)."},
    {"Ending a round",
     "Ending on a special card doesn't use its effect, except attacks, defenses played against an attack, and Gold Coin. In elimination mode a final card always uses its effect.\n\nIf a round drags on past 2000 turns (for example when nobody left can draw), it is called a draw."},
    {"The Apocalypse",
     "When Death, Famine, War and Conquest are all in play at once, every special card becomes its base card and the rest of the round is played by original Uno rules: no stacking, no jump-ins, no field effects. Wild Draw Four only without a card of the current color, and you may play the card you draw."},
    {"Controls",
     "Left-click a card to play it. Right-click any card to read what it does. Cards you can play right now are raised a little.\n\nKeys: D draw · Space take the attack / end turn / next round · U UNO · L show or hide the log · F fast forward · F1 rules · F11 fullscreen · Esc menu."},
};
} // namespace

void App::draw_rules() {
    float w = win_w(), h = win_h();
    rect(0, 0, w, h, white);
    float cw = std::min(w - 80, 900.0f);
    float x = (w - cw) / 2;
    float y = 70 - scroll;
    text(x, y, "How to play", 28, black, true);
    y += 56;
    for (const Section& sec : rules_sections) {
        text(x, y, sec.title, 19, win_navy, true);
        y += 34;
        y += paragraph(x, y, cw, sec.body, 15, black) + 18;
    }
    text(x, y, "The cards", 24, black, true);
    y += 40;
    y += paragraph(x, y, cw,
                   "Plain cards are numbers 0-9, Skip, Reverse, Draw Two, Wild and Wild Draw Four. These special "
                   "cards replace some of them. Click a card for a larger view.",
                   15, black) +
         16;
    struct Group {
        Category cat;
        std::string_view name;
    };
    constexpr Group groups[] = {
        {Category::Attack, "Attacks"},
        {Category::Defense, "Defenses"},
        {Category::Field, "Field cards (stay in play in front of a player)"},
        {Category::Global, "Whole-table cards"},
        {Category::Technical, "Technical cards"},
    };
    for (const Group& gr : groups) {
        text(x, y, gr.name, 18, win_navy, true);
        y += 34;
        std::vector<Special> seen;
        for (std::size_t ti = 0; ti < types.size(); ++ti) {
            const CardType& t = types[ti];
            if (!t.is_special() || t.category() != gr.cat || contains(seen, t.special)) continue;
            seen.push_back(t.special);
            float cardw = 70, cardh = 109;
            if (y + cardh > 0 && y < h) {
                draw_card(t, true, x, y, cardw, cardh);
                hit(x, y, cardw, cardh, Id::RuleCard, static_cast<int>(ti));
            }
            std::string title(special_name(t.special));
            if (is_directed(t.special)) title += " *";
            auto n = std::ranges::count_if(deck, [&](const CardType& d) { return d.special == t.special; });
            title += std::format("   (x{})", n);
            float used = 0;
            if (y + 200 > 0 && y < h) {
                text(x + cardw + 16, y + 4, title, 16, black, true);
                used = paragraph(x + cardw + 16, y + 30, cw - cardw - 16, t.help(), 14, {40, 40, 40, 255});
            } else {
                used = static_cast<float>(wrap(t.help(), 14, cw - cardw - 16).size()) * 14 * 1.35f;
            }
            y += used + 34 > cardh ? used + 44 : cardh + 12;
        }
        y += 10;
    }
    y += 20;
    text(x, y, "* directed: its player picks the target.", 14, win_shadow);
    y += 60;
    float max_scroll = y + scroll - h;
    if (scroll > max_scroll && max_scroll > 0) scroll = max_scroll;
    bevel(0, 0, w, 40, false);
    button(8, 7, 80, 26, "Back", Id::Back, 0, true);
    text(104, 13, "Scroll with the mouse wheel or Page Up / Page Down", 13, black);
}

} // namespace hd::ui
