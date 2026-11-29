// Card effects. See docs/RULES.md for how each rule of the Constitution is
// read. Every effect leaves `next` set to whoever plays next.
#include "engine/game.hpp"

namespace hd {

namespace {

bool opens_attack(const CardType& t, bool elimination) {
    using enum Special;
    switch (t.special) {
    case Normal: return t.face == Face::DrawTwo || t.face == Face::WildDrawFour;
    case Backstab: case Harvester: case HotDeath: case DelayedBlast: case TasteTheRainbow:
    case MysteryDraw:
        return true;
    case Quitter: return !elimination;
    default: return false;
    }
}

// "Ending on a special card will not activate", except attacks, and Gold Coin
// is still flipped.
bool activates_as_last_card(const CardType& t) {
    return t.special == Special::Normal || (t.category() == Category::Attack && t.special != Special::Mad) ||
           t.special == Special::GoldCoin;
}

Loc from_loc(int from) { return from >= 0 ? Loc{LocKind::Hand, from} : Loc{LocKind::DrawPile}; }

} // namespace

// ── piles ───────────────────────────────────────────────────────────────────

// Puts a played card on top of the recycle pile if one is open, else the discard pile.
void Game::put_on_pile(int c, int from) {
    if (!recycle_piles.empty())
        recycle_piles.back().pile.push_back(c);
    else
        discard_pile.push_back(c);
    fly(c, from_loc(from), {LocKind::Discard}, anim_ms());
    changed();
    wait_a_bit(2);
}

void Game::note_emptied(int s) {
    Player& p = players[static_cast<std::size_t>(s)];
    if (p.hand.empty() && !p.called_uno) p.emptied_without_uno = true;
}

void Game::choose_color_for(int s) {
    curr_color = choose_color(s);
    show_indicator = true;
    changed();
}

std::vector<int> Game::others(int s) const {
    std::vector<int> out;
    for (const Player& p : players)
        if (p.seat != s && p.active()) out.push_back(p.seat);
    return out;
}

// `forced` (Clone) or the player's choice among the other active players.
int Game::pick(int s, Reason reason, int forced) {
    if (forced >= 0) return forced;
    std::vector<int> options = others(s);
    if (options.empty()) return -1;
    int v = choose_victim(s, reason, options, false);
    return v >= 0 ? v : options[0];
}

// ── playing a card ──────────────────────────────────────────────────────────

// `s` plays `c` on their turn (or as a jump-in).
void Game::play_card(int s, int c, bool jumping) {
    Player& p = players[static_cast<std::size_t>(s)];
    CardType ct = t(c);
    p.remove_card(c);
    note_emptied(s);
    last_skipped.clear();
    if (!jumping) say(Msg::Plays, s, -1, 0, ct);
    CardType prev_top = top_type;
    bool prev_has_top = has_top;
    CardColor prev_color = curr_color;
    bool last = p.hand.empty();
    bool activates = apocalypse || config.elimination || !last || activates_as_last_card(ct);
    bool field = !apocalypse && activates && ct.category() == Category::Field;
    top_type = ct;
    has_top = true;
    if (ct.color != CardColor::Wild) curr_color = ct.color;
    if (!field) put_on_pile(c, s);
    if (p.hand.size() == 1) after_play_uno(s);

    if (apocalypse) {
        base_effect(s, ct);
        return;
    }

    // Attacks: an identical card jumping in replaces this one (the stack restarts at it).
    if (activates && opens_attack(ct, config.elimination)) {
        if (std::optional<JumpResult> j = jump_in(ct, s)) {
            if (is_wild(ct.face)) choose_color_for(s);
            move_to(j->seat);
            play_card(j->seat, j->card, true);
            return;
        }
    }

    if (activates) {
        effect(s, c, ct, prev_top, prev_has_top, prev_color, -1);
    } else {
        if (is_wild(ct.face)) choose_color_for(s);
        next = step(s);
    }
    show_indicator = true;

    // The Plague carrier jumping in puts the Plague on top of their card.
    if (jumping && plague_carrier == s) end_plague(s);

    if (!opens_attack(ct, config.elimination) && !round_complete && !contains(last_skipped, s)) {
        if (std::optional<JumpResult> j = jump_in(ct, s)) {
            move_to(j->seat);
            play_card(j->seat, j->card, true);
        }
    }
}

// The Apocalypse: every card is its base card, original Uno rules.
void Game::base_effect(int s, const CardType& ct) {
    CardType b = ct.base();
    switch (b.face) {
    case Face::Skip: skip(s, 1); break;
    case Face::Reverse:
        reverse_direction();
        next = duel() ? s : step(s);
        break;
    case Face::DrawTwo: {
        int v = step(s);
        say(Msg::TakesAttack, v, -1, 2, b);
        force_draw(v, 2, DrawKind::Attack);
        next = step(v);
        break;
    }
    case Face::Wild:
        choose_color_for(s);
        next = step(s);
        break;
    case Face::WildDrawFour: {
        choose_color_for(s);
        int v = step(s);
        say(Msg::TakesAttack, v, -1, 4, b);
        force_draw(v, 4, DrawKind::Attack);
        next = step(v);
        break;
    }
    default: next = step(s);
    }
    show_indicator = true;
}

Attack Game::draw_attack(int s, const CardType& ct, int amount, StackFamily family, int victim,
                         bool unblockable) const {
    return new_attack(AttackKind::Draw, ct, -1, amount * team_factor(s, ct), family, s, victim, false,
                      unblockable);
}

void Game::color_or_clone(int s, bool cloning, CardColor prev_color) {
    if (cloning && prev_color != CardColor::Wild)
        curr_color = prev_color;
    else
        choose_color_for(s);
}

// The effect of `ct` played by `s`. `c` is the physical card, or -1 when Clone
// repeats an effect; then `forced` is the player it is aimed at.
void Game::effect(int s, int c, CardType ct, CardType prev_top, bool prev_has_top, CardColor prev_color,
                  int forced) {
    using enum Special;
    bool cloning = c < 0;
    next = step(s);
    int target = forced >= 0 ? forced : step(s);
    switch (ct.special) {
    case Normal:
        switch (ct.face) {
        case Face::Skip: skip(s, 1); break;
        case Face::Reverse: reverse_card(s, ct, !cloning, false); break;
        case Face::DrawTwo: {
            Attack a = draw_attack(s, ct, 2, StackFamily::Two, target, false);
            launch(a);
            break;
        }
        case Face::Wild: color_or_clone(s, cloning, prev_color); break;
        case Face::WildDrawFour: {
            color_or_clone(s, cloning, prev_color);
            Attack a = draw_attack(s, ct, 4, StackFamily::Four, target, false);
            launch(a);
            break;
        }
        default: break;
        }
        break;
    case SixtyNine: case Aids: case Dodge: case Ftpip: case Magic5: case PennState: break;
    case HolyDefender: remove_horseman(s); break;
    case FuckYou: reverse_card(s, ct, false, false); break;
    case Backstab: backstab(s, ct, !cloning); break;
    case BlueShield: case Luck: case Conquest: case Yin: case Yang: case Plague:
        if (c >= 0) to_field(s, c, s);
        break;
    case Prophet:
        if (c >= 0) {
            to_field(s, c, s);
            prophet_look(s);
        }
        break;
    case Famine: case War:
        if (c >= 0) to_neutral(c, s);
        break;
    case Death:
        if (c >= 0) {
            int v = pick(s, Reason::Death, forced);
            if (v < 0) {
                prepend(discard_pile, c);
            } else {
                to_field(v, c, s);
                death_flip(v, -1);
            }
        }
        break;
    case Virus:
        if (c >= 0) {
            int v = pick(s, Reason::Virus, forced);
            if (v < 0) {
                prepend(discard_pile, c);
            } else {
                Attack a = new_attack(AttackKind::Virus, ct, c, 0, StackFamily::None, s, v, true, false);
                launch(a);
            }
        }
        break;
    case Clone: clone(s, prev_top, prev_has_top, prev_color); break;
    case Communism: communism(s); break;
    case Cure: cure(s); break;
    case DelayedBlast: {
        color_or_clone(s, cloning, prev_color);
        int v = target;
        if (!duel() && forced < 0) {
            last_skipped.push_back(v);
            say(Msg::Skipped, v);
            v = step(v);
        }
        Attack a = draw_attack(s, ct, 4, StackFamily::Four, v, false);
        launch(a);
        break;
    }
    case DoubleSkip: skip(s, duel() ? 1 : 2); break;
    case Gift: gift(s, forced); break;
    case Glasnost: {
        int v = pick(s, Reason::Glasnost, forced);
        if (v >= 0) {
            Attack a = new_attack(AttackKind::Glasnost, ct, -1, 0, StackFamily::None, s, v, true, false);
            launch(a);
        }
        break;
    }
    case GoldCoin: gold_coin(s, forced); break;
    case Harvester: {
        color_or_clone(s, cloning, prev_color);
        Attack a = draw_attack(s, ct, 4, StackFamily::Four, target, true);
        launch(a);
        break;
    }
    case HotDeath: {
        color_or_clone(s, cloning, prev_color);
        Attack a = draw_attack(s, ct, 8, StackFamily::Four, target, false);
        launch(a);
        break;
    }
    case IDontLikeThese: i_dont_like_these(s); break;
    case Mad: {
        int v = pick(s, Reason::Mad, forced);
        if (v >= 0) {
            remove_player(s, s, Mad);
            remove_player(v, s, Mad);
        }
        break;
    }
    case Martyr: martyr(s, forced); break;
    case MysteryDraw: {
        color_or_clone(s, cloning, prev_color);
        int n = 0;
        if (cloning)
            n = last_mystery_amount;
        else if (prev_has_top)
            n = prev_top.number().value_or(0);
        if (n > 0) {
            if (!cloning) last_mystery_amount = n;
            Attack a = draw_attack(s, ct, n, StackFamily::None, target, false);
            launch(a);
        }
        break;
    }
    case Necromancer: necromancer(s); break;
    case Ping: {
        int v = pick(s, Reason::Ping, forced);
        if (v >= 0) {
            Attack a = new_attack(AttackKind::Ping, ct, -1, 1, StackFamily::None, s, v, true, false);
            launch(a);
        }
        break;
    }
    case Quitter:
        if (config.elimination) {
            remove_player(s, s, Quitter);
        } else {
            Attack a = new_attack(AttackKind::Quit, ct, -1, 0, StackFamily::None, s, target, false, false);
            launch(a);
        }
        break;
    case Recycler:
        if (cloning)
            reverse_direction();
        else
            reverse_card(s, ct, true, false);
        recycle_piles.push_back({s, {}});
        say(Msg::Recycling, s);
        if (!has_attack() && next == s && !duel()) next = step(s);
        break;
    case ReverseSkip:
        if (!reverse_card(s, ct, !cloning, true)) skip(s, 1);
        break;
    case Spreader: spreader(s); break;
    case Swap: {
        int other = forced >= 0 ? forced : before(s);
        swap_hands(s, other);
        reverse_card(s, ct, !cloning, false);
        break;
    }
    case TasteTheRainbow: {
        color_or_clone(s, cloning, prev_color);
        Attack a = new_attack(AttackKind::Rainbow, ct, -1, 0, StackFamily::None, s, target, false, false);
        launch(a);
        break;
    }
    case ChosenOne: chosen_one(s); break;
    case Flood: flood(s); break;
    }
    changed();
}

void Game::skip(int s, int k) {
    int q = s;
    for (int i = 0; i < k; ++i) {
        q = step(q);
        last_skipped.push_back(q);
        say(Msg::Skipped, q);
    }
    next = step(q);
}

// Reverses play. A reverse card also empties an open recycle pile onto the new
// next player. Returns true if that happened (and `next` is set).
bool Game::reverse_card(int s, const CardType& ct, bool is_reverse_card, bool skip_after) {
    reverse_direction();
    say(Msg::Direction);
    if (is_reverse_card && dump_recycle(s, ct, 0, StackFamily::None)) return true;
    if (!skip_after) next = duel() ? s : step(s);
    return false;
}

void Game::backstab(int s, const CardType& ct, bool is_reverse_card) {
    reverse_direction();
    if (is_reverse_card && dump_recycle(s, ct, 2 * team_factor(s, ct), StackFamily::Two)) return;
    Attack a = draw_attack(s, ct, 2, StackFamily::Two, step(s), false);
    launch(a);
}

// Ends the innermost recycle pile: the new next player draws it (plus `extra`).
bool Game::dump_recycle(int s, const CardType& ct, int extra, StackFamily family) {
    if (recycle_piles.empty()) return false;
    RecyclePile rp = std::move(recycle_piles.back());
    recycle_piles.pop_back();
    std::vector<int> cards = std::move(rp.pile);
    // The reverse card itself stays in play, on the pile below.
    if (!cards.empty() && t(cards.back()) == ct) {
        int top = cards.back();
        cards.pop_back();
        if (!recycle_piles.empty())
            recycle_piles.back().pile.push_back(top);
        else
            discard_pile.push_back(top);
    }
    int victim = step(s);
    Attack a = new_attack(AttackKind::Draw, ct, -1, extra, family, rp.owner, victim, false, true);
    a.pile = std::move(cards);
    launch(a);
    return true;
}

void Game::clone(int s, const CardType& prev_top, bool prev_has_top, CardColor prev_color) {
    if (!prev_has_top) return;
    Special sp = prev_top.special;
    if (sp == Special::Clone || sp == Special::Communism || prev_top.category() == Category::Field) return;
    say(Msg::Clone, -1, -1, 0, prev_top);
    if (is_wild(prev_top.face) && prev_color != CardColor::Wild) curr_color = prev_color;
    effect(s, -1, prev_top, CardType{}, false, prev_color, step(s));
}

// ── field cards ─────────────────────────────────────────────────────────────

// Puts `c` in front of `owner`.
void Game::to_field(int owner, int c, int from) {
    Player& op = players[static_cast<std::size_t>(owner)];
    op.remove_card(c);
    op.field.push_back(c);
    fly(c, from_loc(from), {LocKind::Field, owner}, anim_ms());
    say(Msg::FieldActive, owner, -1, 0, t(c));
    wait_a_bit(2);
    switch (t(c).special) {
    case Special::Plague:
        if (plague_carrier < 0) plague_carrier = owner;
        break;
    case Special::Yin:
    case Special::Yang: team_up(owner); break;
    default: break;
    }
    check_apocalypse();
    changed();
}

void Game::to_neutral(int c, int from) {
    neutral.push_back(c);
    fly(c, from_loc(from), {LocKind::Neutral}, anim_ms());
    say(Msg::FieldActive, -1, -1, 0, t(c));
    wait_a_bit(2);
    if (t(c).special == Special::War) war();
    check_apocalypse();
    changed();
}

// Yin, Yang and Plague come into play the moment they are drawn.
bool Game::activate_if_drawn(int s, int c) {
    Special sp = t(c).special;
    if (sp == Special::Normal || apocalypse || !activates_when_drawn(sp)) return false;
    if (sp == Special::Plague && plague_carrier >= 0) return false;
    to_field(s, c, s);
    return true;
}

// Yin and Yang with different players: the one with more cards joins the other.
void Game::team_up(int s) {
    const Player& p = players[static_cast<std::size_t>(s)];
    Special other = has_field(p, Special::Yin) ? Special::Yang : Special::Yin;
    int q = -1;
    for (const Player& x : players) {
        if (x.seat != s && x.active() && has_field(x, other)) {
            q = x.seat;
            break;
        }
    }
    if (q < 0 || p.teammate >= 0 || players[static_cast<std::size_t>(q)].teammate >= 0) return;
    bool q_more = players[static_cast<std::size_t>(q)].hand.size() > p.hand.size();
    int keep = q_more ? s : q;
    int drop = q_more ? q : s;
    Player& dp = players[static_cast<std::size_t>(drop)];
    for (int c : dp.take_all()) prepend(discard_pile, c);
    players[static_cast<std::size_t>(keep)].teammate = drop;
    dp.teammate = keep;
    dp.status = Status::Teamed;
    if (plague_carrier == drop) end_plague(drop);
    say(Msg::TeamUp, keep, drop);
    changed();
}

void Game::check_apocalypse() {
    if (apocalypse) return;
    std::vector<Special> in_play;
    for (const Player& p : players)
        for (int c : active_field(p)) in_play.push_back(t(c).special);
    for (int c : neutral) in_play.push_back(t(c).special);
    for (Special h : {Special::Death, Special::Famine, Special::War, Special::Conquest})
        if (!contains(in_play, h)) return;
    apocalypse = true;
    if (has_top) top_type = top_type.base();
    if (attack) attack->resolved = true;
    say(Msg::Apocalypse);
    changed();
}

// Death's clock is the number on the top card of the draw pile, otherwise 4.
void Game::death_flip(int v, int clock) {
    Player& vp = players[static_cast<std::size_t>(v)];
    if (clock >= 0) {
        vp.death_clock = clock;
    } else {
        int c = draw_from_pile();
        if (c < 0) {
            vp.death_clock = 4;
        } else if (is_horseman(t(c).special)) {
            vp.death_clock = 4;
            to_neutral(c, -1);
        } else if (std::optional<int> n = t(c).number()) {
            vp.death_clock = *n;
            vp.clock_card = c;
            vp.field.push_back(c);
            fly(c, {LocKind::DrawPile}, {LocKind::Field, v}, anim_ms());
        } else {
            vp.death_clock = 4;
            prepend(discard_pile, c);
        }
    }
    say(Msg::DeathClock, v, -1, vp.death_clock);
    changed();
}

// Everyone turns up a card; its color is banned for them.
void Game::war() {
    for (int i = 0; i < 4; ++i) {
        Player& p = players[static_cast<std::size_t>(i)];
        if (!p.active()) continue;
        int c = draw_from_pile();
        if (c < 0) break;
        p.war_card = c;
        p.field.push_back(c);
        fly(c, {LocKind::DrawPile}, {LocKind::Field, i}, anim_ms());
        say(Msg::WarColor, i, -1, 0, t(c));
        wait_a_bit(4);
    }
}

// Holy Defender: its player may take one Horseman out of play.
void Game::remove_horseman(int s) {
    if (apocalypse) return;
    std::vector<int> horsemen;
    for (const Player& p : players)
        for (int c : active_field(p))
            if (is_horseman(t(c).special)) horsemen.push_back(c);
    for (int c : neutral)
        if (is_horseman(t(c).special)) horsemen.push_back(c);
    if (horsemen.empty()) return;
    int c = choose_card(s, Reason::RemoveHorseman, horsemen, true);
    if (c < 0) return;
    int holder = -1;
    for (const Player& p : players)
        if (contains(p.field, c)) holder = p.seat;
    if (holder >= 0)
        remove_from(players[static_cast<std::size_t>(holder)].field, c);
    else
        remove_from(neutral, c);
    prepend(discard_pile, c);
    switch (t(c).special) {
    case Special::Death:
        if (holder >= 0) {
            Player& h = players[static_cast<std::size_t>(holder)];
            h.death_clock = -1;
            if (h.clock_card >= 0) {
                remove_from(h.field, h.clock_card);
                prepend(discard_pile, h.clock_card);
            }
            h.clock_card = -1;
        }
        break;
    case Special::War:
        for (Player& q : players) {
            if (q.war_card >= 0) {
                remove_from(q.field, q.war_card);
                prepend(discard_pile, q.war_card);
            }
            q.war_card = -1;
        }
        break;
    case Special::Conquest:
        if (holder >= 0) {
            Player& h = players[static_cast<std::size_t>(holder)];
            for (int k : h.armies) {
                remove_from(h.field, k);
                prepend(discard_pile, k);
            }
            h.armies.clear();
            h.conquered.clear();
        }
        break;
    default: break;
    }
    say(Msg::FieldRemoved, holder, -1, 0, t(c));
    changed();
}

void Game::cure(int s) {
    Player& p = players[static_cast<std::size_t>(s)];
    int virus = field_card(p, Special::Virus);
    if (virus < 0) return;
    remove_from(p.field, virus);
    prepend(discard_pile, virus);
    say(Msg::Cured, s);
}

void Game::flood(int s) {
    auto washed = [&](Special sp) {
        return sp == Special::Luck || sp == Special::BlueShield || sp == Special::Virus ||
               sp == Special::Prophet || sp == Special::Plague;
    };
    for (Player& q : players) {
        std::vector<int> gone = filter(q.field, [&](int c) { return washed(t(c).special) && !q.is_marker(c); });
        q.field = filter(q.field, [&](int c) { return !contains(gone, c); });
        for (int c : gone) prepend(discard_pile, c);
    }
    if (plague_carrier >= 0) {
        plague_carrier = -1;
        skip_plague_draw = s;
    }
    prophet = -1;
    prophet_target = -1;
    for (int c : filter(neutral, [&](int x) { return t(x).special == Special::Famine; })) {
        remove_from(neutral, c);
        prepend(discard_pile, c);
    }
    say(Msg::Flood);
}

// ── turn start, Plague ──────────────────────────────────────────────────────

// Plague, Death and the Prophet at the start of a turn. True if the turn is used up.
bool Game::turn_start_effects(int s) {
    Player& p = players[static_cast<std::size_t>(s)];
    if (plague_carrier == s) {
        end_plague(s);
        next = step(s);
        return true;
    }
    if (p.death_clock >= 0 && has_field(p, Special::Death)) {
        int left = p.death_clock + luck_count(p) - virus_count(p);
        if (left <= 0) {
            remove_player(s, -1, Special::Death);
            next = step(s);
            return true;
        }
        --p.death_clock;
        say(Msg::DeathClock, s, -1, left - 1);
    }
    if (prophet == s) prophet_look(s);
    return false;
}

// The Plague goes on top of the pile.
void Game::end_plague(int carrier) {
    Player& cp = players[static_cast<std::size_t>(carrier)];
    int plague = field_card(cp, Special::Plague);
    plague_carrier = -1;
    say(Msg::PlagueOver, carrier);
    if (plague >= 0) {
        remove_from(cp.field, plague);
        put_on_pile(plague, carrier);
        top_type = t(plague);
        has_top = true;
        curr_color = t(plague).color;
        show_indicator = true;
    }
}

// While Plague is out, everyone who takes a turn draws after it.
void Game::plague_after_turn(int s) {
    if (apocalypse || plague_carrier < 0 || plague_carrier == s || skip_plague_draw == s) return;
    const Player& p = players[static_cast<std::size_t>(s)];
    if (luck_count(p) > 0) return;
    int n = (virus_count(p) > 0 ? 2 : 1) + (drew_because_stuck ? 1 : 0);
    say(Msg::PlagueDraw, s, -1, n);
    force_draw(s, n, DrawKind::Plain);
}

// ── players leaving ─────────────────────────────────────────────────────────

// `s` leaves the round: removed in normal mode, safely out in elimination mode.
void Game::remove_player(int s, int by, Special cause) {
    Player& p = players[static_cast<std::size_t>(s)];
    if (!p.active()) return;
    CardType cause_t = cause == Special::Normal ? CardType{} : special_type(cause);
    say(Msg::Removed, s, by, 0, cause_t);
    if (plague_carrier == s) end_plague(s);
    for (int c : p.take_all()) prepend(discard_pile, c);
    for (int c : p.field) {
        // Death and Conquest stay in play.
        Special sp = t(c).special;
        if ((sp == Special::Death || sp == Special::Conquest) && !p.is_marker(c))
            neutral.push_back(c);
        else
            prepend(discard_pile, c);
    }
    p.field.clear();
    p.armies.clear();
    p.death_clock = -1;
    p.clock_card = -1;
    p.war_card = -1;
    p.called_uno = false;
    if (prophet == s) {
        prophet = -1;
        prophet_target = -1;
    }
    if (prophet_target == s) prophet_target = -1;
    set_status(s, config.elimination ? Status::Finished : Status::Removed);
    check_round_end();
}

// Glasnost: the hand as it is now goes face up. Holding Quitter gets you caught.
void Game::expose_hand(int s) {
    Player& p = players[static_cast<std::size_t>(s)];
    reveal_current(p);
    say(Msg::FaceUp, s);
    wait_a_bit(2);
    if (hand_has(p, Special::Quitter)) {
        say(Msg::CaughtQuitter, s);
        remove_player(s, -1, Special::Quitter);
    }
}

// ── technical cards ─────────────────────────────────────────────────────────

void Game::spreader(int s) {
    int last_penn = -1;
    std::vector<int> victims;
    for (int q = step(s); q != s && !contains(victims, q); q = step(q)) victims.push_back(q);
    for (int v : victims) {
        Player& vp = players[static_cast<std::size_t>(v)];
        int penn = hand_first(vp, Special::PennState);
        if (penn >= 0) {
            vp.remove_card(penn);
            put_on_pile(penn, v);
            top_type = t(penn);
            has_top = true;
            curr_color = t(penn).color;
            say(Msg::PennState, v);
            force_draw(s, 2, DrawKind::Plain);
            last_penn = v;
        } else {
            force_draw(v, 2, DrawKind::Plain);
        }
    }
    // The Spreader's player goes again, unless Penn State turned it around.
    next = last_penn >= 0 ? step(last_penn) : s;
}

void Game::swap_hands(int a, int b) {
    if (a == b) return;
    Player& pa = players[static_cast<std::size_t>(a)];
    Player& pb = players[static_cast<std::size_t>(b)];
    std::vector<int> ca = pa.take_all();
    std::vector<int> cb = pb.take_all();
    for (int c : cb) {
        add_to_hand(pa, c);
        fly(c, {LocKind::Hand, b}, {LocKind::Hand, a}, anim_ms());
    }
    for (int c : ca) {
        add_to_hand(pb, c);
        fly(c, {LocKind::Hand, a}, {LocKind::Hand, b}, anim_ms());
    }
    pa.called_uno = false;
    pb.called_uno = false;
    say(Msg::Swap, a, b);
    wait_a_bit(2);
}

void Game::gift(int s, int forced) {
    Player& p = players[static_cast<std::size_t>(s)];
    if (p.hand.size() < 2) return;
    int card = choose_card(s, Reason::GiftCard, p.hand, false);
    if (card < 0) return;
    int to = pick(s, Reason::Gift, forced);
    if (to < 0) return;
    p.remove_card(card);
    Player& tp = players[static_cast<std::size_t>(to)];
    add_to_hand(tp, card);
    tp.called_uno = false;
    p.peeked.push_back(card);
    fly(card, {LocKind::Hand, s}, {LocKind::Hand, to}, anim_ms());
    say(Msg::Gift, s, to);
    wait_a_bit(2);
}

void Game::gold_coin(int s, int forced) {
    if (rnd(2) == 0) {
        say(Msg::GoldCoinUp, s);
        for (int i = 0, n = active_count(); i < n; ++i) {
            int to = pick(s, Reason::GoldCoin, forced);
            if (to < 0) return;
            int c = draw_from_pile();
            if (c < 0) return;
            Player& tp = players[static_cast<std::size_t>(to)];
            add_to_hand(tp, c);
            tp.called_uno = false;
            fly(c, {LocKind::DrawPile}, {LocKind::Hand, to}, anim_ms());
            wait_a_bit(4);
        }
    } else {
        say(Msg::GoldCoinDown, s);
        // Went out on it: back in.
        if (players[static_cast<std::size_t>(s)].hand.empty()) draw_one(s);
    }
}

void Game::i_dont_like_these(int s) {
    Player& p = players[static_cast<std::size_t>(s)];
    std::size_t n = p.hand.size();
    for (int c : p.take_all()) prepend(discard_pile, c);
    say(Msg::IDontLikeThese, s);
    for (std::size_t i = 0; i < n; ++i) draw_one(s);
}

void Game::martyr(int s, int forced) {
    int to = pick(s, Reason::Martyr, forced);
    if (to >= 0) {
        Player& p = players[static_cast<std::size_t>(s)];
        Player& tp = players[static_cast<std::size_t>(to)];
        for (int c : p.take_all()) {
            add_to_hand(tp, c);
            fly(c, {LocKind::Hand, s}, {LocKind::Hand, to}, anim_ms());
        }
        tp.called_uno = false;
    }
    remove_player(s, s, Special::Martyr);
}

void Game::chosen_one(int s) {
    Player& p = players[static_cast<std::size_t>(s)];
    std::vector<int> drawn;
    for (int i = 0; i < 5; ++i) {
        int c = draw_from_pile();
        if (c < 0) break;
        add_to_hand(p, c);
        fly(c, {LocKind::DrawPile}, {LocKind::Hand, s}, anim_ms());
        drawn.push_back(c);
    }
    if (drawn.empty()) return;
    say(Msg::ChosenOne, s);
    int keep = choose_card(s, Reason::ChosenOne, drawn, false);
    if (keep < 0) keep = drawn[0];
    // The rest go back on top, the first one drawn on top again.
    for (auto it = drawn.rbegin(); it != drawn.rend(); ++it) {
        if (*it == keep) continue;
        p.remove_card(*it);
        draw_pile.push_back(*it);
    }
    p.called_uno = false;
    activate_if_drawn(s, keep);
    changed();
}

void Game::necromancer(int s) {
    std::vector<int> dead;
    for (const Player& p : players)
        if (p.status == Status::Removed || (config.elimination && p.status == Status::Finished))
            dead.push_back(p.seat);
    if (dead.empty()) return;
    int target = choose_victim(s, Reason::Necromancer, dead, false);
    if (target < 0) target = dead[0];
    // Anyone may stop it with a Fuck You.
    std::map<int, std::vector<int>> blockers;
    for (const Player& q : players)
        if (q.seat != s && q.active())
            blockers[q.seat] = filter(q.hand, [&](int c) { return t(c).special == Special::FuckYou; });
    if (std::optional<JumpResult> block = reaction_window(special_type(Special::FuckYou), blockers)) {
        Player& bp = players[static_cast<std::size_t>(block->seat)];
        bp.remove_card(block->card);
        note_emptied(block->seat);
        put_on_pile(block->card, block->seat);
        top_type = t(block->card);
        has_top = true;
        curr_color = t(block->card).color;
        say(Msg::ReviveBlocked, block->seat, target);
        return;
    }
    Player& tp = players[static_cast<std::size_t>(target)];
    // Anything still in front of them (elimination mode keeps it) leaves play;
    // Death and Conquest stay in play, as when a player is removed.
    for (int c : tp.field) {
        Special sp = t(c).special;
        if ((sp == Special::Death || sp == Special::Conquest) && !tp.is_marker(c))
            neutral.push_back(c);
        else
            prepend(discard_pile, c);
    }
    tp.field.clear();
    tp.armies.clear();
    tp.conquered.clear();
    tp.death_clock = -1;
    tp.clock_card = -1;
    tp.war_card = -1;
    tp.status = Status::Active;
    tp.teammate = -1;
    if (tp.human) {
        // A person is back in: no more fast forward.
        fast_forward = false;
        show_fast_forward = false;
    }
    say(Msg::Revived, target, s);
    for (int i = 0; i < hand_size; ++i) draw_one(target);
    changed();
}

void Game::communism(int s) {
    std::vector<int> order;
    for (int q = step(s); !contains(order, q); q = step(q)) order.push_back(q);
    std::vector<int> pool;
    for (int pl : order) {
        std::vector<int> h = players[static_cast<std::size_t>(pl)].take_all();
        pool.insert(pool.end(), h.begin(), h.end());
    }
    // A recycle pile is shared out too, and recycling ends.
    for (const RecyclePile& rp : recycle_piles) pool.insert(pool.end(), rp.pile.begin(), rp.pile.end());
    recycle_piles.clear();
    shuffle(pool);
    say(Msg::Communism);
    for (std::size_t i = 0; i < pool.size(); ++i) {
        int to = order[i % order.size()];
        add_to_hand(players[static_cast<std::size_t>(to)], pool[i]);
        fly(pool[i], {LocKind::Discard}, {LocKind::Hand, to}, anim_ms() / 2);
    }
    for (int pl : order) {
        players[static_cast<std::size_t>(pl)].called_uno = false;
        players[static_cast<std::size_t>(pl)].peeked.clear();
    }
    wait_a_bit(1);
    // Field cards you are dealt come into play for you.
    for (int pl : order) {
        std::vector<int> fields =
            filter(players[static_cast<std::size_t>(pl)].hand, [&](int c) { return t(c).is_field(); });
        for (int c : fields) {
            switch (t(c).special) {
            case Special::Famine:
            case Special::War:
                players[static_cast<std::size_t>(pl)].remove_card(c);
                to_neutral(c, pl);
                break;
            case Special::Death:
                to_field(pl, c, pl);
                death_flip(pl, 7);
                break;
            case Special::Prophet:
                to_field(pl, c, pl);
                prophet_look(pl);
                break;
            case Special::Plague:
                if (plague_carrier < 0) to_field(pl, c, pl);
                break;
            default: to_field(pl, c, pl);
            }
        }
    }
}

// ── Prophet ─────────────────────────────────────────────────────────────────

// The Prophet looks at a player's hand. Horsemen seen there come into play.
void Game::prophet_look(int s) {
    prophet = s;
    std::vector<int> options = others(s);
    if (options.empty()) return;
    int tgt = choose_victim(s, Reason::Prophet, options, false);
    if (tgt < 0) tgt = options[0];
    prophet_target = tgt;
    Player& pp = players[static_cast<std::size_t>(s)];
    Player& tp = players[static_cast<std::size_t>(tgt)];
    for (int c : tp.hand)
        if (!contains(pp.peeked, c)) pp.peeked.push_back(c);
    say(Msg::ProphetSees, s, tgt);
    for (int c : filter(tp.hand, [&](int x) { return is_horseman(t(x).special); })) {
        switch (t(c).special) {
        case Special::Famine:
        case Special::War:
            tp.remove_card(c);
            to_neutral(c, tgt);
            break;
        case Special::Death:
            to_field(tgt, c, tgt);
            death_flip(tgt, -1);
            break;
        default: to_field(tgt, c, tgt);
        }
    }
    changed();
}

void Game::ask_prophet(int s, const CardType& about) {
    if (prophet < 0 || prophet_target < 0) return;
    int pr = prophet;
    int tgt = prophet_target;
    players[static_cast<std::size_t>(s)].asked_prophet_this_turn = true;
    say(Msg::ProphetQuestion, s, tgt, 0, about);
    wait_a_bit(1);
    const std::vector<int> peeked = players[static_cast<std::size_t>(pr)].peeked;
    bool yes = any_of(players[static_cast<std::size_t>(tgt)].hand, [&](int c) {
        return contains(peeked, c) &&
               (about.special != Special::Normal ? t(c).special == about.special : t(c) == about);
    });
    say(yes ? Msg::ProphetYes : Msg::ProphetNo);
    wait_a_bit(2);
    if (!yes) return;
    switch (about.special) {
    case Special::Quitter:
        say(Msg::CaughtQuitter, tgt);
        remove_player(tgt, s, Special::Quitter);
        break;
    case Special::Mad:
        remove_player(tgt, s, Special::Mad);
        remove_player(pr, s, Special::Mad);
        break;
    default: break;
    }
}

// ── Quitter accusations ─────────────────────────────────────────────────────

void Game::accuse(int s, int tgt) {
    say(Msg::Accuses, s, tgt);
    Player& tp = players[static_cast<std::size_t>(tgt)];
    reveal_current(tp);
    wait_a_bit(1);
    int quitter = hand_first(tp, Special::Quitter);
    if (quitter >= 0) {
        say(Msg::AccusationRight, tgt);
        if (config.elimination) {
            // Elimination mode: the accuser goes out instead and the Quitter is thrown away.
            tp.remove_card(quitter);
            prepend(discard_pile, quitter);
            set_status(s, Status::Finished);
            say(Msg::PlayerOut, s);
        } else {
            remove_player(tgt, s, Special::Quitter);
        }
    } else {
        say(Msg::AccusationWrong, s);
        if (config.elimination)
            force_draw(s, 8, DrawKind::Penalty);
        else
            remove_player(s, -1, Special::Normal);
    }
}

// ── Conquest ────────────────────────────────────────────────────────────────

void Game::invade(int s, int tgt) {
    say(Msg::Invasion, s, tgt);
    next = step(s);
    Player& p = players[static_cast<std::size_t>(s)];
    Player& tp = players[static_cast<std::size_t>(tgt)];
    std::vector<int> def_options = filter(tp.hand, [&](int c) { return t(c).is_number(); });
    if (def_options.empty()) {
        say(Msg::InvasionWon, s, tgt);
        force_draw(tgt, 3, DrawKind::Penalty);
        return;
    }
    std::vector<int> mine = filter(p.hand, [&](int c) { return t(c).is_number(); });
    int a = choose_card(s, Reason::Army, mine, false);
    if (a < 0) a = mine[0];
    int d = choose_card(tgt, Reason::Army, def_options, false);
    if (d < 0) d = def_options[0];
    p.remove_card(a);
    tp.remove_card(d);
    fly(a, {LocKind::Hand, s}, {LocKind::Field, s}, anim_ms());
    fly(d, {LocKind::Hand, tgt}, {LocKind::Field, s}, anim_ms());
    // The armies sit face up on the table while they are compared.
    p.armies.push_back(a);
    p.armies.push_back(d);
    p.field.push_back(a);
    p.field.push_back(d);
    changed();
    wait_a_bit(1);
    auto discard_armies = [&] {
        remove_from(p.armies, a);
        remove_from(p.armies, d);
        remove_from(p.field, a);
        remove_from(p.field, d);
        prepend(discard_pile, a);
        prepend(discard_pile, d);
    };
    if (t(a).special == Special::Quitter || t(d).special == Special::Quitter) {
        discard_armies();
        remove_player(s, -1, Special::Quitter);
        remove_player(tgt, -1, Special::Quitter);
        return;
    }
    int na = t(a).number().value_or(0);
    int nd = t(d).number().value_or(0);
    if (na > nd) {
        p.conquered.push_back(tgt);
        say(Msg::InvasionWon, s, tgt);
        force_draw(tgt, 2, DrawKind::Penalty);
        if (is_conqueror(p)) say(Msg::Conqueror, s);
    } else if (na < nd) {
        discard_armies();
        say(Msg::InvasionWon, tgt, s);
        force_draw(s, 2, DrawKind::Penalty);
    } else {
        discard_armies();
        say(Msg::InvasionTie);
        draw_one(s);
        draw_one(tgt);
    }
    changed();
}

// ── the first card ──────────────────────────────────────────────────────────

namespace {
std::optional<int> start_draw_amount(const CardType& t) {
    if (t.special == Special::Normal && t.face == Face::DrawTwo) return 2;
    if (t.special == Special::Normal && t.face == Face::WildDrawFour) return 4;
    switch (t.special) {
    case Special::Backstab: return 2;
    case Special::Harvester:
    case Special::DelayedBlast: return 4;
    case Special::HotDeath: return 8;
    default: return std::nullopt;
    }
}
} // namespace

// Turns up the first card and applies the Constitution's special start conditions.
void Game::start_card() {
    int d = dealer;
    int c = draw_from_pile();
    if (c < 0) return;
    CardType ct = t(c);
    Special sp = ct.special;
    next = step(d);
    if (is_horseman(sp)) {
        // Horsemen go to neutral play; the top card counts as a Red 4.
        to_neutral(c, -1);
        top_type = red_4;
        has_top = true;
        curr_color = CardColor::Red;
        show_indicator = true;
        move_to(next);
        return;
    }
    discard_pile.push_back(c);
    fly(c, {LocKind::DrawPile}, {LocKind::Discard}, anim_ms());
    wait_a_bit(2);
    top_type = ct;
    has_top = true;
    curr_color = ct.color;
    if (ct.color == CardColor::Wild) choose_color_for(d);
    show_indicator = true;
    changed();

    std::optional<int> draw_amount = start_draw_amount(ct);
    if (ct.category() == Category::Field) {
        remove_from(discard_pile, c);
        to_field(d, c, -1);
        if (sp == Special::Prophet) prophet_look(d);
    } else if (sp == Special::Ping || sp == Special::Glasnost) {
        std::vector<int> options = others(d);
        Reason reason = sp == Special::Ping ? Reason::Ping : Reason::Glasnost;
        int v = choose_victim(d, reason, options, false);
        if (v < 0) v = options[0];
        AttackKind kind = sp == Special::Ping ? AttackKind::Ping : AttackKind::Glasnost;
        Attack a = new_attack(kind, ct, -1, sp == Special::Ping ? 1 : 0, StackFamily::None, d, v, true, false);
        launch(a);
    } else if (sp == Special::Quitter) {
        remove_player(d, -1, Special::Quitter);
    } else if (sp == Special::Spreader) {
        for (int p : active_players()) force_draw(p, 2, DrawKind::Plain);
    } else if (sp == Special::TasteTheRainbow) {
        say(Msg::TakesAttack, d, -1, 0, ct);
        Attack a = new_attack(AttackKind::Rainbow, ct, -1, 0, StackFamily::None, d, d, false, true);
        launch(a);
    } else if (draw_amount) {
        if (sp == Special::Backstab) reverse_direction();
        say(Msg::TakesAttack, d, -1, *draw_amount, ct);
        force_draw(d, *draw_amount, DrawKind::Attack);
    } else if (ct.face == Face::Reverse) {
        reverse_direction();
        if (sp == Special::Recycler) recycle_piles.push_back({d, {}});
    } else if (sp == Special::ReverseSkip) {
        reverse_direction();
        skip(d, 1);
    } else if (sp == Special::DoubleSkip) {
        skip(d, 2);
    } else if (sp == Special::Normal && ct.face == Face::Skip) {
        skip(d, 1);
    }
    int first;
    if (ct.face == Face::Reverse || sp == Special::Backstab || draw_amount || sp == Special::Spreader ||
        sp == Special::Quitter || ct.category() == Category::Field || sp == Special::TasteTheRainbow)
        first = step(d);
    else if (next >= 0)
        first = next;
    else
        first = step(d);
    next = -1;
    move_to(first);
}

} // namespace hd
