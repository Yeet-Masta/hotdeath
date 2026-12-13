// Attacks: stacking, defenses, and taking them.
#include "engine/game.hpp"

namespace hd {

namespace {

bool is_answer_defense(Special s) {
    using enum Special;
    return s == HolyDefender || s == FuckYou || s == Ftpip || s == Dodge || s == Aids || s == Magic5;
}

// How much `t` adds to a stack in the attack's family, or nothing if it does not stack there.
std::optional<int> stack_value(const CardType& t, const Attack& a) {
    if (a.family == StackFamily::None || a.kind != AttackKind::Draw) return std::nullopt;
    switch (a.family) {
    case StackFamily::Two:
        if (t.special == Special::Clone) return a.last_contribution;
        if (t.special == Special::Backstab) return 2;
        if (t.special == Special::Normal && t.face == Face::DrawTwo) return 2;
        break;
    case StackFamily::Four:
        switch (t.special) {
        case Special::Clone: return a.last_contribution;
        case Special::HotDeath: return 8;
        case Special::Harvester:
        case Special::DelayedBlast: return 4;
        case Special::Normal:
            if (t.face == Face::WildDrawFour) return 4;
            break;
        default: break;
        }
        break;
    case StackFamily::None: break;
    }
    return std::nullopt;
}

bool stacks(const CardType& t, const Attack& a) { return stack_value(t, a).has_value(); }

bool can_defend(Special s, const Attack& a) {
    bool blockable = !a.unblockable && !a.has_harvester;
    switch (s) {
    case Special::HolyDefender: return blockable && a.kind != AttackKind::Ping;
    case Special::FuckYou: return blockable || (!a.pile.empty() && !a.has_harvester);
    case Special::Ftpip: return blockable;
    case Special::Dodge: return blockable || (!a.pile.empty() && !a.has_harvester);
    case Special::Aids:
        return !a.unblockable && a.pile.empty() &&
               (a.kind == AttackKind::Draw || a.kind == AttackKind::Quit || a.kind == AttackKind::Glasnost);
    case Special::Magic5: return a.kind == AttackKind::Draw && a.hot_deaths > 0;
    default: return false;
    }
}

} // namespace

std::vector<int> Game::answers(const Player& p, const Attack& a) const {
    if (apocalypse || a.victim != p.seat) return {};
    std::vector<int> out;
    for (int c : p.hand) {
        Special s = t(c).special;
        if (is_answer_defense(s)) {
            if (can_defend(s, a)) out.push_back(c);
        } else if (stacks(t(c), a) && !banned(p, c)) {
            out.push_back(c);
        }
    }
    return out;
}

// A team of two (Yin and Yang on different players) doubles its attacks.
int Game::team_factor(int s, const CardType& ct) const {
    if (players[static_cast<std::size_t>(s)].teammate >= 0 && ct.special != Special::Harvester &&
        ct.special != Special::Ping)
        return 2;
    return 1;
}

// Starts `a` and plays it out. When it returns, `next` is set.
void Game::launch(Attack& a) {
    attack = &a;
    changed();
    struct Clear {
        Game& g;
        ~Clear() { g.attack = nullptr; }
    } clear{*this}; // also when the engine thread unwinds
    resolve(a);
    // A blocked Virus is thrown away.
    if (a.physical >= 0 &&
        std::ranges::none_of(players, [&](const Player& p) { return contains(p.field, a.physical); }))
        prepend(discard_pile, a.physical);
    // A recycle pile nobody picked up (immunity, the Apocalypse) goes back under the pile.
    for (int c : a.pile) prepend(discard_pile, c);
    a.pile.clear();
    attack = nullptr;
    changed();
    next = step(a.continue_from);
}

void Game::resolve(Attack& a) {
    while (!a.resolved && !round_complete) {
        int v = a.victim;
        Player& vp = players[static_cast<std::size_t>(v)];
        if (!vp.active()) return;
        move_to(v);

        // Yin and Yang on one player: immune to most attacks.
        if (!apocalypse && has_yin_and_yang(vp) && a.kind != AttackKind::Quit && a.kind != AttackKind::Ping) {
            std::vector<int> opts = filter(answers(vp, a), [&](int c) { return stacks(t(c), a); });
            TurnAction choice = opts.empty() ? act_pass : ask(v);
            if (choice.kind == ActionKind::Play && contains(opts, choice.card)) {
                answer(v, choice.card, a);
                continue;
            }
            if (a.kind == AttackKind::Draw && a.harvester_last) {
                take(v, a);
            } else {
                say(Msg::Immune, v);
                if (!a.directed) a.continue_from = v;
            }
            return;
        }

        std::vector<int> opts = answers(vp, a);
        TurnAction choice = act_pass;
        if (opts.empty()) {
            wait_a_bit(2);
        } else {
            say(Msg::YourAnswer, v, -1, a.amount, a.card, v);
            choice = ask(v);
        }
        if (choice.kind == ActionKind::Play && contains(opts, choice.card)) {
            answer(v, choice.card, a);
        } else {
            take(v, a);
            return;
        }
    }
}

// Asks the victim for an answer, handling free actions along the way.
TurnAction Game::ask(int v) {
    for (;;) {
        std::optional<TurnAction> action = decide(v, Decision::Answer);
        if (!action) return act_pass;
        if (action->is_free()) {
            handle_free(v, *action, false);
            if (!players[static_cast<std::size_t>(v)].active() || round_complete) return act_pass;
            continue;
        }
        return *action;
    }
}

// `v` answers `a` with `c`.
void Game::answer(int v, int c, Attack& a) {
    Player& vp = players[static_cast<std::size_t>(v)];
    CardType ct = t(c);
    vp.remove_card(c);
    note_emptied(v);
    say(Msg::Plays, v, -1, 0, ct);
    top_type = ct;
    has_top = true;
    if (ct.color != CardColor::Wild) curr_color = ct.color;
    put_on_pile(c, v);
    if (vp.hand.size() == 1) after_play_uno(v);
    if (std::optional<int> stack = stack_value(ct, a); stack && !is_answer_defense(ct.special)) {
        if (is_wild(ct.face)) {
            curr_color = choose_color(v);
            show_indicator = true;
        }
        add_to_stack(v, ct, *stack, a);
        // Someone holding the same card may jump in: the stack restarts at their card.
        if (std::optional<JumpResult> j = jump_in(ct, v)) {
            Player& jp = players[static_cast<std::size_t>(j->seat)];
            jp.remove_card(j->card);
            note_emptied(j->seat);
            put_on_pile(j->card, j->seat);
            CardType jt = t(j->card);
            top_type = jt;
            a.amount = 0;
            a.hot_deaths = 0;
            a.has_harvester = false;
            int val = stack_value(jt, a).value_or(2);
            add_to_stack(j->seat, jt, val, a);
        }
        return;
    }

    a.continue_from = v;
    switch (ct.special) {
    case Special::HolyDefender:
        say(Msg::Blocked, v, -1, 0, ct);
        a.resolved = true;
        remove_horseman(v);
        break;
    case Special::FuckYou: {
        reverse_direction();
        int to = a.source != v && players[static_cast<std::size_t>(a.source)].active() ? a.source : a.sender;
        a.sender = v;
        a.victim = to;
        a.continue_from = to;
        say(Msg::SentBack, to);
        shield_breaks_on_redirect(a);
        break;
    }
    case Special::Ftpip: {
        std::vector<int> options = others(v);
        int to = choose_victim(v, Reason::Ftpip, options, false);
        if (to < 0) to = options[0];
        a.sender = v;
        a.victim = to;
        // Play continues after the FTPIP player unless the new victim defends.
        a.continue_from = v;
        say(Msg::Redirected, to, v);
        shield_breaks_on_redirect(a);
        break;
    }
    case Special::Dodge: {
        int to = step(v);
        a.sender = v;
        a.victim = to;
        a.continue_from = a.directed ? a.source : to;
        say(Msg::Dodged, v, to);
        break;
    }
    case Special::Aids: {
        int partner = a.last_adder != v ? a.last_adder : a.sender;
        if (!players[static_cast<std::size_t>(partner)].active()) partner = a.source;
        say(Msg::Split, v, partner, a.amount);
        a.resolved = true;
        switch (a.kind) {
        case AttackKind::Draw: {
            int total = a.amount;
            force_draw(partner, (total + 1) / 2, DrawKind::Attack);
            force_draw(v, total / 2, DrawKind::Attack);
            break;
        }
        case AttackKind::Quit:
            remove_player(v, a.source, Special::Quitter);
            if (partner != v) remove_player(partner, v, Special::Aids);
            break;
        case AttackKind::Glasnost:
            expose_hand(v);
            if (partner != v) expose_hand(partner);
            break;
        default: break;
        }
        if (a.directed) a.continue_from = a.source;
        break;
    }
    case Special::Magic5: {
        int removed = 8 * a.hot_deaths;
        a.amount = std::max(a.amount - removed, 0);
        a.hot_deaths = 0;
        say(Msg::Magic5, v, -1, removed);
        if (a.amount == 0 && a.pile.empty()) a.resolved = true;
        break;
    }
    default: break;
    }
}

void Game::add_to_stack(int s, const CardType& ct, int value, Attack& a) {
    int contribution = value * team_factor(s, ct);
    a.amount += contribution;
    a.last_adder = s;
    a.sender = s;
    a.last_contribution = contribution;
    if (ct.special == Special::HotDeath) ++a.hot_deaths;
    a.harvester_last = ct.special == Special::Harvester;
    if (a.harvester_last) a.has_harvester = true;
    if (ct.special == Special::Backstab) reverse_direction();
    int to = step(s);
    if (ct.special == Special::DelayedBlast && !duel()) {
        last_skipped.push_back(to);
        say(Msg::Skipped, to);
        to = step(to);
    }
    a.victim = to;
    a.continue_from = to;
    say(Msg::Stacked, s, -1, a.amount);
}

// Fuck You / FTPIP aimed at a Blue Shield always break it; only a Harvester
// still gets through.
void Game::shield_breaks_on_redirect(Attack& a) {
    int v = a.victim;
    if (apocalypse || a.kind != AttackKind::Draw) return;
    int shield = field_card(players[static_cast<std::size_t>(v)], Special::BlueShield);
    if (shield < 0) return;
    break_shield(v, shield);
    if (!a.has_harvester) {
        a.resolved = true;
        if (!a.directed) a.continue_from = v;
    }
}

void Game::break_shield(int v, int shield) {
    remove_from(players[static_cast<std::size_t>(v)].field, shield);
    prepend(discard_pile, shield);
    say(Msg::ShieldBreaks, v);
    changed();
}

// `v` takes `a`.
void Game::take(int v, Attack& a) {
    a.resolved = true;
    if (!a.directed) a.continue_from = v;
    Player& vp = players[static_cast<std::size_t>(v)];
    switch (a.kind) {
    case AttackKind::Draw:
    case AttackKind::Rainbow: {
        int shield = apocalypse || !a.pile.empty() ? -1 : field_card(vp, Special::BlueShield);
        if (shield >= 0) {
            if (a.has_harvester) {
                break_shield(v, shield);
            } else if (a.kind == AttackKind::Rainbow || a.amount >= 4) {
                break_shield(v, shield);
                return;
            } else {
                say(Msg::ShieldAbsorbs, v);
                return;
            }
        }
        if (a.kind == AttackKind::Rainbow) {
            taste_the_rainbow(v);
            return;
        }
        int n = a.amount;
        if (vp.teammate >= 0 && !a.has_harvester) n = (n + 1) / 2;
        say(Msg::TakesAttack, v, -1, n + static_cast<int>(a.pile.size()), a.card);
        if (!a.pile.empty()) {
            say(Msg::RecycleDump, v, -1, static_cast<int>(a.pile.size()));
            std::vector<int> pile = std::move(a.pile);
            a.pile.clear();
            for (int c : pile) {
                add_to_hand(vp, c);
                fly(c, {LocKind::Discard}, {LocKind::Hand, v}, anim_ms());
                wait_a_bit(15);
            }
            vp.called_uno = false;
        }
        if (n > 0) force_draw(v, n, DrawKind::Attack);
        break;
    }
    case AttackKind::Ping:
        say(Msg::Ping, a.sender, v);
        force_draw(v, 1, DrawKind::Plain);
        break;
    case AttackKind::Quit: remove_player(v, a.sender, Special::Quitter); break;
    case AttackKind::Glasnost: expose_hand(v); break;
    case AttackKind::Virus:
        if (a.physical >= 0) {
            vp.field.push_back(a.physical);
            fly(a.physical, {LocKind::Discard}, {LocKind::Field, v}, anim_ms());
        }
        say(Msg::Virus, v);
        changed();
        break;
    }
}

// Draw until all four colors or any wild have come up.
void Game::taste_the_rainbow(int v) {
    std::vector<CardColor> seen;
    int n = 0;
    for (;;) {
        int c = draw_one(v);
        if (c < 0) break;
        ++n;
        CardColor col = t(c).color;
        if (col == CardColor::Wild) break;
        if (!contains(seen, col)) seen.push_back(col);
        if (seen.size() == 4) break;
        wait_a_bit(15);
    }
    say(Msg::Drawing, v, -1, n);
}

} // namespace hd
