// The game table: drawing the engine's state and turning clicks into engine calls.
// Every read of game state happens with the engine's lock held.
#include "app.hpp"

#include <format>
#include <ranges>

namespace hd::ui {

Layout App::layout() const {
    float w = win_w(), h = win_h();
    float k = std::clamp(h / 700, 0.85f, 1.3f);
    // Full-size art is 103 x 160; your hand and the piles are drawn at 80%.
    float bw = 103 * k, bh = 160 * k;
    float cw = bw * 0.8f, ch = bh * 0.8f;
    float tw = side_open ? w - side_w : w;
    return Layout{
        .w = w, .h = h, .tw = tw, .cw = cw, .ch = ch,
        .sw = bw * 0.55f, .sh = bh * 0.55f, .fw = bw * 0.48f, .fh = bh * 0.48f,
        .cx = tw / 2, .cy = h / 2 - 20 * k, .south_y = h - bar_h - ch - 12,
    };
}

// Places the cards of seat `s`'s hand.
std::vector<Box> App::hand_boxes(const Layout& l, int s, int n) const {
    std::vector<Box> out;
    if (n == 0) return out;
    auto fn = static_cast<float>(n);
    auto fit = [&](float step, float card, float avail) {
        if (n > 1 && step * (fn - 1) + card > avail) step = (avail - card) / (fn - 1);
        return step;
    };
    if (s == seat_south) {
        float step = fit(l.cw * 0.74f, l.cw, l.tw - 120);
        float x0 = (l.tw - (step * (fn - 1) + l.cw)) / 2;
        for (int i = 0; i < n; ++i) out.push_back({x0 + static_cast<float>(i) * step, l.south_y, l.cw, l.ch});
    } else if (s == seat_north) {
        float step = fit(l.sw * 0.6f, l.sw, l.tw - 2 * (l.sh + 60));
        float x0 = (l.tw - (step * (fn - 1) + l.sw)) / 2;
        for (int i = 0; i < n; ++i) out.push_back({x0 + static_cast<float>(i) * step, bar_h + 30, l.sw, l.sh});
    } else {
        float top = bar_h + 60;
        float avail = l.south_y - 40 - top;
        float step = fit(l.sw * 0.55f, l.sw, avail);
        float y0 = top + (avail - (step * (fn - 1) + l.sw)) / 2;
        float x = s == seat_west ? 14 : l.tw - 14 - l.sh;
        for (int i = 0; i < n; ++i) out.push_back({x, y0 + static_cast<float>(i) * step, l.sh, l.sw, true});
    }
    return out;
}

// Where a seat's field cards go.
std::vector<Box> App::field_boxes(const Layout& l, int s, int n) const {
    std::vector<Box> out;
    float gap = l.fw * 0.62f;
    for (int i = 0; i < n; ++i) {
        auto fi = static_cast<float>(i);
        if (s == seat_south)
            out.push_back({l.cx - 4.0f * l.cw + fi * gap, l.south_y - l.fh - 72, l.fw, l.fh});
        else if (s == seat_north)
            out.push_back({l.cx - 4.0f * l.cw + fi * gap, bar_h + 30 + l.sh + 16, l.fw, l.fh});
        else {
            float x = s == seat_west ? 14 + l.sh + 16 : l.tw - 14 - l.sh - 16 - l.fw - 2 * gap;
            float y0 = l.cy - l.fh * 1.4f;
            out.push_back({x + static_cast<float>(i % 3) * gap, y0 + static_cast<float>(i / 3) * l.fh * 0.6f, l.fw, l.fh});
        }
    }
    return out;
}

// Where an animation starts or ends.
Box App::loc_box(const Layout& l, Loc loc) const {
    switch (loc.kind) {
    case LocKind::DrawPile: return l.draw_pile();
    case LocKind::Discard: return l.discard();
    case LocKind::Neutral: return {l.cx + l.cw + 40, l.cy - l.fh / 2, l.fw, l.fh};
    case LocKind::Field: return field_boxes(l, loc.seat, 1)[0];
    case LocKind::Hand:
        switch (loc.seat) {
        case seat_south: return {l.cx - l.cw / 2, l.south_y, l.cw, l.ch};
        case seat_north: return {l.cx - l.sw / 2, bar_h + 30, l.sw, l.sh};
        case seat_west: return {14, l.cy - l.sw / 2, l.sh, l.sw, true};
        default: return {l.tw - 14 - l.sh, l.cy - l.sw / 2, l.sh, l.sw, true};
        }
    }
    return {};
}

void App::card_at(const CardType& t, bool face, const Box& r) {
    if (r.side)
        draw_card(t, face, r.x + r.w / 2 - r.h / 2, r.y + r.h / 2 - r.w / 2, r.h, r.w, 90);
    else
        draw_card(t, face, r.x, r.y, r.w, r.h);
}

// Whether the person at South may see card `c` in `p`'s hand.
bool App::visible_to_me(const Game& g, const Player& p, int c) const {
    if (p.seat == seat_south || p.is_visible(c)) return true;
    return contains(g.players[seat_south].peeked, c);
}

// ── drawing ─────────────────────────────────────────────────────────────────

void App::draw_game() {
    if (!game) {
        screen = Screen::Menu;
        return;
    }
    std::lock_guard lk(game->mu);
    draw_table(*game);
}

void App::draw_table(Game& g) {
    Layout l = layout();
    draw_felt();
    std::int64_t now = now_ms();
    constexpr Color outline{0, 80, 0, 255};

    // Piles.
    Box dp = l.draw_pile();
    if (!g.draw_pile.empty()) {
        int layers = std::min(4, static_cast<int>(g.draw_pile.size()) / 40 + 1);
        for (int i = 0; i < layers; ++i)
            draw_card({}, false, dp.x - static_cast<float>(i) * 2, dp.y - static_cast<float>(i) * 2, dp.w, dp.h);
    } else {
        // Empty pile: an outline, like Solitaire's empty stock.
        rect_lines(dp.x, dp.y, dp.w, dp.h, outline);
    }
    hit(dp.x, dp.y, dp.w, dp.h, Id::DrawPile);
    text_center(dp.x + dp.w / 2, dp.y + dp.h + 6, std::to_string(g.draw_pile.size()), 14, white);

    Box dr = l.discard();
    int top = g.visible_top();
    if (top < 0) {
        rect_lines(dr.x, dr.y, dr.w, dr.h, outline);
    } else {
        if (!g.recycle_piles.empty() && !g.discard_pile.empty())
            // The pile under the recycle pile peeks out.
            draw_card(g.t(g.discard_pile.back()), true, dr.x - 8, dr.y + 6, dr.w, dr.h);
        draw_card(g.t(top), true, dr.x, dr.y, dr.w, dr.h);
        hit(dr.x, dr.y, dr.w, dr.h, Id::See, top);
    }
    if (!g.recycle_piles.empty())
        text_center(dr.x + dr.w / 2, dr.y + dr.h + 6,
                    std::format("Recycle pile: {}", g.recycle_piles.back().pile.size()), 14, white, true);
    // The card that counts for matching when it isn't the pile's top (a field card, a Horseman's Red 4).
    if (g.has_top && (top < 0 || g.t(top) != g.top_type) && g.round_is_active())
        text_center(dr.x + dr.w / 2, dr.y - 22, "Play on: " + g.top_type.name(), 13, white, true);

    // Color and direction.
    if (g.show_indicator && g.round_is_active()) {
        float ix = l.cx, iy = l.cy + l.ch / 2 + 52;
        rect(ix - 20, iy - 20, 40, 40, color_of(g.curr_color));
        frame3d(ix - 22, iy - 22, 44, 44, true);
        text_center(ix, iy - 15, g.direction == Direction::Clockwise ? "↻" : "↺", 24,
                    g.curr_color == CardColor::Yellow ? black : white, true);
    }
    if (g.apocalypse)
        text_center(l.cx, l.cy - l.ch / 2 - 56, "THE APOCALYPSE: original Uno rules", 18, {255, 80, 60, 255}, true);

    // Neutral field cards.
    std::vector<Box> nr = l.neutral(static_cast<int>(g.neutral.size()));
    for (std::size_t i = 0; i < g.neutral.size(); ++i) {
        card_at(g.t(g.neutral[i]), true, nr[i]);
        hit(nr[i].x, nr[i].y, nr[i].w, nr[i].h, Id::See, g.neutral[i]);
    }
    if (!g.neutral.empty()) text(nr[0].x, nr[0].y - 18, "In play", 13, white, true);

    // Players.
    for (int s : {seat_north, seat_west, seat_east, seat_south}) draw_player(g, l, s);

    // Attack in progress.
    if (g.attack) {
        const Attack& a = *g.attack;
        std::string what = a.card.short_name();
        if (a.kind == AttackKind::Draw) {
            what += std::format(": {}", a.amount);
            if (!a.pile.empty()) what += std::format(" + recycle pile ({})", a.pile.size());
        }
        std::string msg = std::format("{}  →  {}", what, g.seat_name(a.victim));
        float tw = text_w(msg, 14, true) + 24;
        bevel(l.cx - tw / 2, l.cy - l.ch / 2 - 58, tw, 26, false);
        text_center(l.cx, l.cy - l.ch / 2 - 53, msg, 14, {160, 0, 0, 255}, true);
    }

    draw_actions(g, l);
    draw_flies(g, l, now);
    if (side_open) draw_sidebar(g, l);
    draw_bars(g, l);

    // Jump-in window.
    if (g.jump_window && g.jump_window->eligible.contains(0)) {
        const JumpWindow& w = *g.jump_window;
        auto left = static_cast<float>(std::max<std::int64_t>(0, w.until - now));
        float bw = 360, bx = l.cx - bw / 2, by = l.south_y - 96;
        bevel(bx, by, bw, 46, false);
        text_center(l.cx, by + 6, "Jump in! Click your " + w.on.short_name(), 14, black, true);
        float frac = std::clamp(left / static_cast<float>(std::max(1, g.config.jump_in_ms)), 0.0f, 1.0f);
        rect(bx + 10, by + 28, bw - 20, 10, white);
        frame3d(bx + 10, by + 28, bw - 20, 10, true);
        rect(bx + 12, by + 30, (bw - 24) * frac, 6, win_navy);
    }

    if (g.round_complete) draw_round_over(g, l);

    // Prompts.
    if (g.prompt_seat == 0 && g.pending_prompt.kind != PromptKind::None)
        draw_prompt(g, l);
    else if (pick != LocalPick::None)
        draw_local_pick(g, l);
}

void App::draw_player(const Game& g, const Layout& l, int s) {
    const Player& p = g.players[static_cast<std::size_t>(s)];
    bool me = s == seat_south;
    std::vector<Box> boxes = hand_boxes(l, s, static_cast<int>(p.hand.size()));
    int hover_i = -1;
    if (me) {
        for (int i = static_cast<int>(boxes.size()) - 1; i >= 0; --i) {
            const Box& r = boxes[static_cast<std::size_t>(i)];
            if (hovered(r.x, r.y, r.w, r.h)) {
                hover_i = i;
                break;
            }
        }
    }
    for (std::size_t i = 0; i < p.hand.size(); ++i) {
        Box r = boxes[i];
        int c = p.hand[i];
        if (me) {
            float lift = (g.can_play_now(0, c) ? 14.0f : 0.0f) + (static_cast<int>(i) == hover_i ? 12.0f : 0.0f);
            r.y -= lift;
            card_at(g.t(c), true, r);
            hit(r.x, r.y, r.w, r.h + lift, Id::Play, c);
        } else {
            bool face = visible_to_me(g, p, c);
            card_at(g.t(c), face, r);
            if (face) hit(r.x, r.y, r.w, r.h, Id::See, c);
        }
    }

    // Field cards.
    std::vector<Box> fr = field_boxes(l, s, static_cast<int>(p.field.size()));
    for (std::size_t i = 0; i < p.field.size(); ++i) {
        card_at(g.t(p.field[i]), true, fr[i]);
        hit(fr[i].x, fr[i].y, fr[i].w, fr[i].h, Id::See, p.field[i]);
    }

    // Name plate.
    std::vector<std::string> tags;
    switch (p.status) {
    case Status::Finished: tags.emplace_back(g.config.elimination ? "SAFE" : "OUT"); break;
    case Status::Removed: tags.emplace_back("REMOVED"); break;
    case Status::Teamed: tags.push_back("TEAMED WITH " + g.seat_name(p.teammate)); break;
    case Status::Active: break;
    }
    if (p.called_uno && (p.hand.size() == 1 || p.hand.size() == 2) && p.active() && g.round_is_active())
        tags.emplace_back("UNO!");
    if (p.death_clock >= 0) tags.push_back(std::format("Death: {}", p.death_clock));
    if (g.prophet == s) tags.emplace_back("Prophet");
    if (g.plague_carrier == s) tags.emplace_back("Plague");
    if (p.teammate >= 0 && p.active()) tags.emplace_back("team");
    if (g.round_winner == s) tags.emplace_back("WINNER");
    if (g.round_loser == s) tags.emplace_back("LOSER");
    std::string label = p.name;
    for (std::size_t i = 0; i < tags.size(); ++i) label += (i == 0 ? "  ·  " : " · ") + tags[i];
    bool current = g.curr == s && g.round_is_active();
    float tw = text_w(label, 14, true) + 12;
    float lx = 0, ly = 0;
    switch (s) {
    case seat_south:
        lx = 12;
        ly = l.south_y - 24;
        if (!boxes.empty() && boxes[0].x - tw - 10 < 12) ly = l.south_y - 46;
        break;
    case seat_north:
        lx = l.cx - tw / 2;
        ly = bar_h + 6;
        break;
    case seat_west:
        lx = 12;
        ly = bar_h + 34;
        break;
    default:
        lx = l.tw - tw - 12;
        ly = bar_h + 34;
    }
    // Whose turn: highlighted like a selected item in Windows.
    if (current) rect(lx, ly, tw, 20, win_navy);
    Color col = !p.active() && !current ? Color{190, 220, 190, 255} : white;
    text(lx + 6, ly + 3, label, 14, col, true);
}

// ── buttons ─────────────────────────────────────────────────────────────────

void App::draw_actions(const Game& g, const Layout& l) {
    const Player& me = g.players[seat_south];
    struct Item {
        std::string_view label;
        Id id;
    };
    std::vector<Item> items;
    if (g.round_is_active() && me.active()) {
        bool my_turn = g.deciding == 0 && g.awaiting == Await::Action;
        if (my_turn && g.decision == Decision::Turn) {
            if (me.drawn_this_turn == -1)
                items.push_back({"Draw (D)", Id::Draw});
            else
                items.push_back({"End turn", Id::Pass});
        }
        if (my_turn && g.decision == Decision::Answer) items.push_back({"Take it (Space)", Id::Pass});
        items.push_back({"UNO! (U)", Id::Uno});
        if (!g.apocalypse) items.push_back({"Accuse...", Id::Accuse});
        if (my_turn && g.decision == Decision::Turn && !g.invade_targets(me).empty())
            items.push_back({"Invade...", Id::Invade});
        if (my_turn && g.can_ask_prophet(me)) items.push_back({"Ask Prophet...", Id::Prophet});
        if (my_turn && g.decision == Decision::Turn && g.can_change_color(me))
            items.push_back({"Change color...", Id::Color});
    }
    if (g.show_fast_forward && !g.fast_forward) items.push_back({"Fast forward (F)", Id::FastForward});
    float x = l.tw - 12;
    float y = l.south_y - 40;
    for (const Item& it : items | std::views::reverse) {
        float bw = text_w(it.label, 14) + 24;
        x -= bw;
        button(x, y, bw, 26, it.label, it.id, 0, it.id == Id::Draw || it.id == Id::Pass);
        x -= 6;
    }
}

void App::draw_round_over(const Game& g, const Layout& l) {
    std::string title = "No winner this round";
    if (g.round_winner >= 0)
        title = g.seat_name(g.round_winner) + " wins the round!";
    else if (g.round_loser >= 0)
        title = g.seat_name(g.round_loser) + " loses the round!";
    float bw = 360, bh = 120;
    float bx = l.cx - bw / 2, by = l.cy - bh / 2;
    dialog(bx, by, bw, bh, "Round over");
    text_center(l.cx, by + 40, title, 16, black, true);
    if (g.awaiting == Await::NextRound) button(l.cx - 55, by + 78, 110, 28, "Next round", Id::NextRound, 0, true);
}

// ── prompts ─────────────────────────────────────────────────────────────────

std::pair<float, float> App::panel(const Layout& l, float w, float h, std::string_view title) {
    float px = l.cx - w / 2, py = l.cy - h / 2;
    dialog(px, py, w, h, title);
    return {px, py};
}

void App::draw_prompt(const Game& g, const Layout& l) {
    const Prompt& p = g.pending_prompt;
    switch (p.kind) {
    case PromptKind::Color: draw_color_choice(l, "Choose a color", Id::PromptColor); break;
    case PromptKind::Victim: {
        auto n = static_cast<float>(p.seats.size() + (p.optional ? 1 : 0));
        auto [px, py] = panel(l, 420, 70 + n * 52, question(p.reason));
        float y = py + 60;
        for (int s : p.seats) {
            std::string label = g.seat_name(s);
            const Player& sp = g.players[static_cast<std::size_t>(s)];
            if (sp.active()) label += std::format("  ({} cards)", sp.hand.size());
            button(px + 40, y, 340, 42, label, Id::Victim, s);
            y += 52;
        }
        if (p.optional) button(px + 40, y, 340, 42, "None", Id::Victim, -1);
        break;
    }
    case PromptKind::Card: {
        int n = static_cast<int>(p.cards.size());
        float cw = l.cw * 0.9f, ch = l.ch * 0.9f;
        int per_row = std::min(n, 7);
        int rows = (n + per_row - 1) / per_row;
        float w = static_cast<float>(per_row) * (cw + 10) + 50;
        float h = static_cast<float>(rows) * (ch + 10) + 90 + (p.optional ? 52.0f : 0.0f);
        auto [px, py] = panel(l, std::max(w, 360.0f), h, question(p.reason));
        float x0 = l.cx - (static_cast<float>(per_row) * (cw + 10) - 10) / 2;
        for (int i = 0; i < n; ++i) {
            float x = x0 + static_cast<float>(i % per_row) * (cw + 10);
            float y = py + 56 + static_cast<float>(i / per_row) * (ch + 10);
            bool over = hovered(x, y, cw, ch);
            int c = p.cards[static_cast<std::size_t>(i)];
            draw_card(g.t(c), true, x, y - (over ? 6.0f : 0.0f), cw, ch);
            hit(x, y, cw, ch, Id::PickCard, c);
        }
        if (p.optional) button(l.cx - 80, py + h - 56, 160, 40, "None", Id::PickCard, -1);
        break;
    }
    case PromptKind::None: break;
    }
}

void App::draw_color_choice(const Layout& l, std::string_view title, Id id) {
    auto [px, py] = panel(l, 420, 150, title);
    for (std::size_t i = 0; i < suits.size(); ++i) {
        float x = px + 26 + static_cast<float>(i) * 94, y = py + 60;
        bool over = hovered(x, y, 80, 70);
        bevel(x - 3, y - 3, 86, 76, over && mouse_down);
        rect(x, y, 80, 70, color_of(suits[i]));
        if (over) rect_lines(x + 3, y + 3, 74, 64, black);
        hit(x, y, 80, 70, id, static_cast<int>(suits[i]));
    }
}

void App::draw_local_pick(const Game& g, const Layout& l) {
    const Player& me = g.players[seat_south];
    switch (pick) {
    case LocalPick::Accuse:
    case LocalPick::Invade: {
        bool accuse = pick == LocalPick::Accuse;
        std::vector<int> options = accuse ? g.others(0) : g.invade_targets(me);
        auto [px, py] = panel(l, 420, 70 + static_cast<float>(options.size() + 1) * 52,
                              accuse ? "Who has the Quitter?" : "Who do you invade?");
        float y = py + 60;
        for (int s : options) {
            button(px + 40, y, 340, 42, g.seat_name(s), accuse ? Id::DoAccuse : Id::DoInvade, s);
            y += 52;
        }
        button(px + 40, y, 340, 42, "Cancel", Id::CancelPick);
        break;
    }
    case LocalPick::Prophet: {
        const std::vector<Special>& specials = all_specials();
        int cols = 4;
        int rows = (static_cast<int>(specials.size()) + cols - 1) / cols;
        float bw = 190;
        float w = static_cast<float>(cols) * (bw + 8) + 40;
        float h = static_cast<float>(rows) * 38 + 130;
        std::string target = g.prophet_target >= 0 ? g.seat_name(g.prophet_target) : "?";
        auto [px, py] = panel(l, w, h, "Ask the Prophet: does " + target + " have...");
        for (std::size_t i = 0; i < specials.size(); ++i) {
            float x = px + 20 + static_cast<float>(static_cast<int>(i) % cols) * (bw + 8);
            float y = py + 56 + static_cast<float>(static_cast<int>(i) / cols) * 38;
            button(x, y, bw, 32, special_name(specials[i]), Id::DoProphet, static_cast<int>(specials[i]));
        }
        button(l.cx - 80, py + h - 52, 160, 38, "Cancel", Id::CancelPick);
        break;
    }
    case LocalPick::Color: draw_color_choice(l, "Change the color to...", Id::DoColor); break;
    case LocalPick::None: break;
    }
}

// ── animations ──────────────────────────────────────────────────────────────

void App::draw_flies(Game& g, const Layout& l, std::int64_t now) {
    for (const Fly& f : g.flies) {
        bool face = false;
        switch (f.to.kind) {
        case LocKind::Discard:
        case LocKind::Field:
        case LocKind::Neutral: face = true; break;
        case LocKind::Hand:
            face = f.to.seat == 0 || visible_to_me(g, g.players[static_cast<std::size_t>(f.to.seat)], f.card);
            break;
        case LocKind::DrawPile: face = false; break;
        }
        flies.push_back({f, now, face});
    }
    g.flies.clear();
    std::erase_if(flies, [&](const ActiveFly& af) { return now - af.start >= std::max(af.f.ms, 120); });
    for (const ActiveFly& af : flies) {
        float t = static_cast<float>(now - af.start) / static_cast<float>(std::max(af.f.ms, 120));
        Box a = loc_box(l, af.f.from);
        Box b = loc_box(l, af.f.to);
        float e = 1 - (1 - t) * (1 - t);
        float x = a.x + (b.x - a.x) * e;
        float y = a.y + (b.y - a.y) * e;
        float aw = a.side ? a.h : a.w, ah = a.side ? a.w : a.h;
        float bw = b.side ? b.h : b.w, bh = b.side ? b.w : b.h;
        // A card coming off the draw pile turns over halfway.
        bool face = af.face && (af.f.from.kind != LocKind::DrawPile || t > 0.5f);
        draw_card(g.t(af.f.card), face, x, y, aw + (bw - aw) * e, ah + (bh - ah) * e);
    }
}

// ── log panel and bars ──────────────────────────────────────────────────────

void App::draw_sidebar(const Game& g, const Layout& l) {
    float x = l.tw;
    bevel(x, bar_h, side_w, l.h - 2 * bar_h, false);
    rect(x + 8, bar_h + 8, side_w - 16, l.h - 2 * bar_h - 16, white);
    frame3d(x + 6, bar_h + 6, side_w - 12, l.h - 2 * bar_h - 12, true);
    float top = bar_h + 14;
    // Newest messages at the bottom; private ones only for me.
    float lh = 18;
    float bottom = l.h - bar_h - 12;
    auto max_lines = static_cast<std::size_t>((bottom - top) / lh);
    std::vector<std::pair<std::string, Color>> lines;
    for (auto it = g.log.rbegin(); it != g.log.rend() && lines.size() < max_lines; ++it) {
        const GameMessage& m = *it;
        if (m.to >= 0 && m.to != 0) continue;
        if (m.kind == Msg::YourPlay || m.kind == Msg::JumpInNow) continue;
        std::vector<std::string> wrapped = wrap(m.text, 13, side_w - 36);
        Color col = m.to == 0 || m.seat == 0 || m.other == 0 ? win_navy : black;
        for (auto& w : wrapped | std::views::reverse) lines.emplace_back(w, col);
    }
    float ly = bottom - lh;
    for (const auto& [line, col] : lines) {
        if (ly < top) break;
        text(x + 14, ly, line, 13, col);
        ly -= lh;
    }
}

// The menu bar on top and the status bar at the bottom.
void App::draw_bars(const Game& g, const Layout& l) {
    rect(0, 0, l.w, bar_h, win_face);
    rect(0, bar_h - 1, l.w, 1, win_shadow);
    float x = 4;
    struct Item {
        std::string_view label;
        Id id;
    };
    const Item menu[] = {
        {"Game", Id::Back}, {"Rules", Id::Rules}, {"Options", Id::Options}, {side_open ? "Hide log" : "Show log", Id::Log}};
    for (const Item& it : menu) {
        float w = text_w(it.label, 13) + 16;
        if (hovered(x, 1, w, bar_h - 2)) {
            rect(x, 1, w, bar_h - 3, win_navy);
            text(x + 8, 4, it.label, 13, white);
        } else {
            text(x + 8, 4, it.label, 13, black);
        }
        hit(x, 1, w, bar_h - 2, it.id);
        x += w;
    }
    // Status bar: the latest event, and the scores.
    float y = l.h - bar_h;
    bevel(0, y, l.w, bar_h, false);
    std::string right = g.config.elimination ? "Losses: " : "Wins: ";
    for (const Player& p : g.players)
        right += std::format("{} {}   ", p.name, g.config.elimination ? p.losses : p.wins);
    right += std::format("·   Round {}", g.round_number);
    float rw = text_w(right, 12) + 16;
    frame3d(l.w - rw - 4, y + 2, rw, bar_h - 4, true);
    text(l.w - rw + 4, y + 5, right, 12, black);
    std::string last;
    for (const GameMessage& m : g.log | std::views::reverse) {
        if ((m.to < 0 || m.to == 0) && m.kind != Msg::JumpInNow) {
            last = m.text;
            break;
        }
    }
    frame3d(4, y + 2, l.w - rw - 12, bar_h - 4, true);
    text(10, y + 5, last, 12, black);
}

// ── input ───────────────────────────────────────────────────────────────────

void App::game_click(const Hit& h) {
    if (!game) return;
    Game& g = *game;
    std::lock_guard lk(g.mu);
    const Player& me = g.players[0];
    switch (h.id) {
    case Id::Play: g.human_play(0, h.arg); break;
    case Id::See:
        info = g.t(h.arg);
        show_info = true;
        break;
    case Id::DrawPile:
    case Id::Draw: g.draw_pile_clicked(0); break;
    case Id::Pass: g.human_pass(0); break;
    case Id::Uno: g.human_action(0, {ActionKind::CallUno}); break;
    case Id::Accuse: pick = LocalPick::Accuse; break;
    case Id::Invade: pick = LocalPick::Invade; break;
    case Id::Prophet: pick = LocalPick::Prophet; break;
    case Id::Color: pick = LocalPick::Color; break;
    case Id::Log: side_open = !side_open; break;
    case Id::Rules:
        screen = Screen::Rules;
        scroll = 0;
        break;
    case Id::Options: screen = Screen::Settings; break;
    case Id::CancelPick: pick = LocalPick::None; break;
    case Id::DoAccuse: {
        pick = LocalPick::None;
        TurnAction a{ActionKind::Accuse};
        a.target = h.arg;
        g.human_action(0, a);
        break;
    }
    case Id::DoInvade:
        pick = LocalPick::None;
        if (g.can_invade(me, h.arg)) {
            TurnAction a{ActionKind::Invade};
            a.target = h.arg;
            g.human_action(0, a);
        }
        break;
    case Id::DoProphet: {
        pick = LocalPick::None;
        TurnAction a{ActionKind::AskProphet};
        a.about = special_type(static_cast<Special>(h.arg));
        g.human_action(0, a);
        break;
    }
    case Id::DoColor: {
        pick = LocalPick::None;
        TurnAction a{ActionKind::ChangeColor};
        a.color = static_cast<CardColor>(h.arg);
        g.human_action(0, a);
        break;
    }
    case Id::NextRound: g.request_next_round(); break;
    case Id::FastForward: g.start_fast_forward(); break;
    case Id::PromptColor: g.submit_color(0, static_cast<CardColor>(h.arg)); break;
    case Id::Victim: g.submit_victim(0, h.arg); break;
    case Id::PickCard: g.submit_card(0, h.arg); break;
    default: break;
    }
}

void App::game_right_click() {
    if (const Hit* h = hit_at(mx, my)) {
        if ((h->id == Id::Play || h->id == Id::See || h->id == Id::PickCard) && h->arg >= 0) {
            info = deck[static_cast<std::size_t>(h->arg)];
            show_info = true;
        }
    }
}

void App::game_key(int k) {
    if (!game) return;
    Game& g = *game;
    std::lock_guard lk(g.mu);
    switch (k) {
    case KEY_D: g.draw_pile_clicked(0); break;
    case KEY_SPACE:
    case KEY_ENTER:
        if (g.awaiting == Await::NextRound)
            g.request_next_round();
        else
            g.human_pass(0);
        break;
    case KEY_U: g.human_action(0, {ActionKind::CallUno}); break;
    case KEY_L:
    case KEY_TAB: side_open = !side_open; break;
    case KEY_F:
        if (g.show_fast_forward) g.start_fast_forward();
        break;
    default: break;
    }
}

} // namespace hd::ui
