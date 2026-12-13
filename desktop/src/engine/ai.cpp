// The computer player.
//
// Every legal play is scored on what it does for this player:
//  - shedding a card, and how many of the cards left can follow it;
//  - keeping wilds and defense cards for when they are needed;
//  - hurting whoever is closest to going out, and protecting itself when it
//    is close (or, in elimination mode, getting out at all);
//  - what each special card is worth in the current situation.
//
// Skill (0 easy .. 2 hard) sets how much noise is added to the scores, how
// often it jumps in, and whether it uses what it has seen of other hands.
#include "engine/game.hpp"

namespace hd {

namespace {

bool ai_defense(Special s) {
    using enum Special;
    return s == HolyDefender || s == FuckYou || s == Ftpip || s == Dodge || s == Aids || s == Magic5 ||
           s == PennState;
}

// Cheapest defense first; Fuck You and FTPIP also send the attack somewhere useful.
constexpr std::array<Special, 5> ai_defense_order{Special::Ftpip, Special::FuckYou, Special::Dodge,
                                                  Special::Aids, Special::HolyDefender};

// Cards that play on anything.
bool ai_anywhere(Special s) { return s == Special::FuckYou || s == Special::Magic5 || s == Special::Clone; }

// Field cards The Flood discards.
bool ai_flooded(Special s) {
    using enum Special;
    return s == Luck || s == BlueShield || s == Prophet || s == Virus || s == Famine || s == Plague;
}

// How close `p` is to going out: 1 with one card, falling off quickly.
float threat(const Player& p) {
    switch (p.hand.size()) {
    case 0: return 0;
    case 1: return 1;
    case 2: return 0.7f;
    case 3: return 0.4f;
    case 4: return 0.2f;
    default: return 0.08f;
    }
}

} // namespace

int Game::skill_of(int s) const { return std::clamp(players[static_cast<std::size_t>(s)].skill, 0, 2); }

// People on the same Yin/Yang team are not attacked.
bool Game::friend_of(int me, int p) const { return p == me || p == players[static_cast<std::size_t>(me)].teammate; }

std::vector<int> Game::opponents(int me) const {
    std::vector<int> out;
    for (const Player& p : players)
        if (p.active() && !friend_of(me, p.seat)) out.push_back(p.seat);
    return out;
}

// The opponent closest to going out (ties broken at random).
int Game::leader(int me, const std::vector<int>& options) {
    std::vector<int> foes = filter(options, [&](int s) { return !friend_of(me, s); });
    if (foes.empty()) foes = options;
    int best = foes[0];
    int best_key = 1 << 30;
    for (int s : foes) {
        int k = static_cast<int>(players[static_cast<std::size_t>(s)].hand.size()) * 100 + rnd(100);
        if (k < best_key) {
            best_key = k;
            best = s;
        }
    }
    return best;
}

bool Game::is_defense(int c) const { return ai_defense(t(c).special); }

// Which stack `c` can join when answering an attack, if any.
StackFamily Game::stack_family(int c) const {
    const CardType& ct = t(c);
    Special sp = ct.special;
    if (sp == Special::Spreader || sp == Special::MysteryDraw || sp == Special::TasteTheRainbow)
        return StackFamily::None;
    if (sp == Special::Backstab || (sp == Special::Normal && ct.face == Face::DrawTwo)) return StackFamily::Two;
    if (sp == Special::HotDeath || sp == Special::Harvester || sp == Special::DelayedBlast ||
        (sp == Special::Normal && ct.face == Face::WildDrawFour))
        return StackFamily::Four;
    return StackFamily::None;
}

// Cards of the hand (without `played`) that could follow a card of color/face.
int Game::followers(const Player& me, int played, CardColor color, Face face) const {
    int n = 0;
    for (int c : me.hand) {
        if (c == played) continue;
        const CardType& ct = t(c);
        if (ct.color == color || ct.face == face || is_wild(ct.face) || ai_anywhere(ct.special)) ++n;
    }
    return n;
}

// The color this player would name: the one it holds the most of, by count and then by value.
CardColor Game::best_color(const Player& me, int without) {
    CardColor ban = banned_color(me).value_or(CardColor::Wild);
    CardColor best = CardColor::Red;
    int best_score = -1;
    for (CardColor col : suits) {
        if (col == ban) continue;
        int count = 0, specials = 0;
        for (int c : me.hand) {
            if (c != without && t(c).color == col) {
                ++count;
                if (t(c).special != Special::Normal) ++specials;
            }
        }
        int sc = count * 10 + specials * 3 + rnd(3);
        if (sc > best_score) {
            best_score = sc;
            best = col;
        }
    }
    return best;
}

// ── turns ───────────────────────────────────────────────────────────────────

TurnAction Game::ai_take_turn(int s) {
    wait_a_bit(1);
    const Player& me = players[static_cast<std::size_t>(s)];
    if (me.drawn_this_turn != -1) {
        // Apocalypse rules: play the drawn card if possible.
        if (me.drawn_this_turn >= 0 && contains(legal_plays(me), me.drawn_this_turn))
            return act_play(me.drawn_this_turn);
        return act_pass;
    }
    if (can_change_color(me)) {
        CardColor best = best_color(me, -1);
        if (best != curr_color && count_color(me, curr_color) < count_color(me, best)) {
            TurnAction a;
            a.kind = ActionKind::ChangeColor;
            a.color = best;
            return a;
        }
    }
    if (std::optional<TurnAction> inv = ai_invasion(s)) return *inv;
    std::vector<int> legal = legal_plays(me);
    if (legal.empty()) return act_draw;
    float noise = skill_of(s) == 0 ? 14.0f : skill_of(s) == 1 ? 4.0f : 0.5f;
    int best = legal[0];
    float best_score = -1e9f;
    for (int c : legal) {
        float sc = ai_score(s, c) + rndf() * noise;
        if (sc > best_score) {
            best_score = sc;
            best = c;
        }
    }
    return act_play(best);
}

// Invade only with an army likely to win.
std::optional<TurnAction> Game::ai_invasion(int s) {
    const Player& me = players[static_cast<std::size_t>(s)];
    std::vector<int> targets = invade_targets(me);
    if (targets.empty()) return std::nullopt;
    int army = -1;
    for (int c : me.hand) {
        const CardType& ct = t(c);
        if (ct.special == Special::Normal || ct.special == Special::SixtyNine)
            if (std::optional<int> n = ct.number(); n && *n > army) army = *n;
    }
    if (army < 0) return std::nullopt;
    float chance = army >= 9 ? 0.8f : army >= 7 ? 0.5f : 0.0f;
    if (rndf() >= chance) return std::nullopt;
    TurnAction a;
    a.kind = ActionKind::Invade;
    a.target = leader(s, targets);
    return a;
}

float Game::ai_score(int s, int c) {
    const Player& me = players[static_cast<std::size_t>(s)];
    const CardType& ct = t(c);
    bool elim = config.elimination;
    int hand_after = static_cast<int>(me.hand.size()) - 1;
    int nxt = step(s);
    float next_threat = friend_of(s, nxt) ? 0.0f : threat(players[static_cast<std::size_t>(nxt)]);
    float max_threat = 0;
    for (int o : opponents(s)) max_threat = std::max(max_threat, threat(players[static_cast<std::size_t>(o)]));
    bool urgent = max_threat >= 0.7f;
    Special sp = ct.special;

    // Shedding is the point of the game; going out wins it.
    float sc = 10;
    if (hand_after == 0) sc += 200;

    // How well the rest of the hand follows this card.
    CardColor color = ct.color == CardColor::Wild ? best_color(me, c) : ct.color;
    int follow = followers(me, c, color, ct.face);
    sc += static_cast<float>(follow) * 2.5f;
    if (ct.color != CardColor::Wild) sc += static_cast<float>(count_color(me, ct.color)) * 1.5f;

    // Keep the last card playable: a wild or a defense is the best card to finish on.
    if (hand_after == 1) {
        for (int x : me.hand) {
            if (x != c) {
                if (is_wild(t(x).face)) sc += 15;
                break;
            }
        }
        if (follow == 0) sc -= 20;
    }

    // Wilds are flexible: spend them early only when the hand is small or someone is close.
    if (is_wild(ct.face) && sp == Special::Normal) sc -= me.hand.size() <= 3 || urgent ? 0.0f : 12.0f;
    if (ct.face == Face::WildDrawFour && sp == Special::Normal) sc += 4 + 30 * next_threat;

    // Plain attacks and turn-stealers: best against a next player who is close to going out.
    if (sp == Special::Normal) {
        switch (ct.face) {
        case Face::DrawTwo: sc += 3 + 25 * next_threat; break;
        case Face::Skip: sc += 2 + 25 * next_threat; break;
        case Face::Reverse: {
            float bt = threat(players[static_cast<std::size_t>(before(s))]);
            sc += 1 + 15 * (next_threat - std::min(bt, 1.0f));
            break;
        }
        default: break;
        }
    }

    // Stackable attacks are also the best answer to an attack: keep one back
    // unless it can hurt someone close to going out.
    StackFamily family = stack_family(c);
    if (family != StackFamily::None && hand_after > 1) {
        bool same = any_of(me.hand, [&](int x) { return x != c && stack_family(x) == family; });
        float reserve = family == StackFamily::Four ? 14.0f : 7.0f;
        if (!same) sc -= reserve * (1 - next_threat);
    }

    // Defenses are worth more in hand than on the pile.
    if (is_defense(c)) {
        auto defenses = std::ranges::count_if(me.hand, [&](int x) { return is_defense(x); });
        sc -= 22 + (defenses <= 1 ? 10.0f : 0.0f);
    }

    if (sp != Special::Normal) sc += ai_special(s, c, sp, next_threat, max_threat, elim);
    return sc;
}

float Game::ai_special(int s, int /*c*/, Special sp, float next_threat, float max_threat, bool elim) {
    using enum Special;
    const Player& me = players[static_cast<std::size_t>(s)];
    float hand = static_cast<float>(me.hand.size());
    int total = 0;
    for (int p : active_players()) total += static_cast<int>(players[static_cast<std::size_t>(p)].hand.size());
    float avg = static_cast<float>(total) / static_cast<float>(std::max(active_count(), 1));
    switch (sp) {
    // Leaving the round: winning in elimination mode, losing otherwise.
    case Mad: return elim ? 80.0f : (max_threat >= 1 && hand > 6) ? 10.0f : -120.0f;
    case Martyr: return elim ? 70.0f : -150.0f;
    case Quitter: return elim ? 90.0f : 20 + 40 * next_threat;
    // Field cards help every turn they stay out.
    case Luck: case BlueShield: case Yin: case Yang: return 30;
    case Prophet: return 22;
    case Conquest: return 18;
    case Death: return 10 + 40 * max_threat;
    case Virus: return 12 + 25 * max_threat;
    case Famine: case War: return hand <= 4 ? 12.0f : -6.0f;
    case Plague: return hand <= 3 ? 8.0f : -4.0f;
    case Cure: return virus_count(me) > 0 ? 45.0f : -6.0f;
    case Glasnost: {
        bool holds = std::ranges::any_of(players, [&](const Player& p) {
            return p.seat != s && p.active() && hand_has(p, Quitter);
        });
        return 8 + (holds ? 30.0f : 0.0f);
    }
    case IDontLikeThese: return hand >= 9 ? 12.0f : -25.0f;
    case Communism: return (hand - avg) * 8 - 4;
    case Swap: {
        int b = before(s);
        return friend_of(s, b) ? -40.0f
                               : (hand - 1 - static_cast<float>(players[static_cast<std::size_t>(b)].hand.size())) * 7;
    }
    case Necromancer:
        if (std::ranges::any_of(players, [](const Player& p) { return p.status == Status::Removed; }))
            return elim ? 15.0f : -35.0f;
        return 0;
    // Spreader hits everyone and you go again.
    case Spreader: return 14 + 20 * max_threat;
    case HotDeath: return 8 + 45 * next_threat;
    case Harvester: return 6 + 40 * next_threat;
    case DelayedBlast: return 6 + 35 * threat(players[static_cast<std::size_t>(step(step(s)))]);
    case Backstab: return 6 + 30 * threat(players[static_cast<std::size_t>(before(s))]);
    case TasteTheRainbow: return 6 + 30 * next_threat;
    case MysteryDraw: {
        int n = has_top ? top_type.number().value_or(0) : 0;
        if ((n >= 1 && n <= 9) || n == 69) return 4 + static_cast<float>(n) * 2 * (0.5f + next_threat);
        return -6;
    }
    case Ping: case GoldCoin: case Gift: return 6 + 10 * max_threat;
    case ChosenOne: return hand <= 4 ? 8.0f : 2.0f;
    case DoubleSkip: case ReverseSkip: return 3 + 25 * next_threat;
    case Recycler: return 2;
    case Flood: {
        auto flooded = [&](const Player& p) {
            return static_cast<int>(std::ranges::count_if(active_field(p), [&](int x) { return ai_flooded(t(x).special); }));
        };
        int mine_lost = flooded(me);
        int theirs = 0;
        for (const Player& p : players)
            if (!friend_of(s, p.seat)) theirs += flooded(p);
        return static_cast<float>(theirs - mine_lost) * 12;
    }
    case Clone: return 4;
    // Defenses: the score already charges for spending them.
    default: return 0;
    }
}

// ── answering attacks ───────────────────────────────────────────────────────

TurnAction Game::ai_answer(int s) {
    wait_a_bit(2);
    if (!attack) return act_pass;
    const Attack& a = *attack;
    const Player& me = players[static_cast<std::size_t>(s)];
    std::vector<int> opts = answers(me, a);
    if (opts.empty()) return act_pass;
    if (a.kind == AttackKind::Quit && config.elimination) return act_pass;
    // Magic 5 against Hot Death costs nothing worth keeping.
    for (int c : opts)
        if (t(c).special == Special::Magic5) return act_play(c);
    float cost = 0;
    switch (a.kind) {
    case AttackKind::Quit: cost = 1000; break;
    case AttackKind::Glasnost: cost = hand_has(me, Special::Quitter) ? 1000.0f : 1.0f; break;
    case AttackKind::Ping: cost = 1.5f; break;
    case AttackKind::Virus: cost = 8; break;
    case AttackKind::Rainbow: cost = 5; break;
    case AttackKind::Draw:
        cost = static_cast<float>(draw_count(me, a.amount, DrawKind::Attack) + static_cast<int>(a.pile.size()));
        break;
    }
    // Each card drawn hurts more the closer we are to going out.
    float pain = cost * (1 + 2 * threat(me));

    // Stacking passes the attack on and sheds a card: always better than taking it.
    std::vector<int> stack = filter(opts, [&](int c) { return !is_defense(c); });
    if (!stack.empty()) {
        int pick_c = stack[0];
        int best = -1;
        for (int c : stack) {
            int k = is_wild(t(c).face) ? 0 : count_color(me, t(c).color);
            if (k > best) {
                best = k;
                pick_c = c;
            }
        }
        return act_play(pick_c);
    }

    // A defense is worth spending when the attack hurts more than the card is worth keeping.
    auto defenses = std::ranges::count_if(me.hand, [&](int x) { return is_defense(x); });
    float keep = defenses >= 2 ? 1.5f : 3.0f;
    if (pain >= keep || cost >= 1000) {
        for (Special sp : ai_defense_order)
            for (int c : opts)
                if (t(c).special == sp) return act_play(c);
    }
    return act_pass;
}

CardColor Game::ai_choose_color(int s) {
    wait_a_bit(2);
    return best_color(players[static_cast<std::size_t>(s)], -1);
}

int Game::ai_choose_victim(int s, Reason reason, const std::vector<int>& options) {
    wait_a_bit(2);
    if (options.empty()) return -1;
    if (reason == Reason::Necromancer) {
        // Bring back whoever helps most.
        int best = options[0];
        int best_k = 1 << 30;
        for (int o : options) {
            int k = static_cast<int>(players[static_cast<std::size_t>(o)].hand.size()) + rnd(3);
            if (k < best_k) {
                best_k = k;
                best = o;
            }
        }
        return best;
    }
    return leader(s, options);
}

int Game::ai_choose_card(int s, Reason reason, const std::vector<int>& options, bool /*optional*/) {
    wait_a_bit(2);
    if (options.empty()) return -1;
    const Player& me = players[static_cast<std::size_t>(s)];
    bool elim = config.elimination;
    switch (reason) {
    case Reason::GiftCard: {
        // Slip someone the Quitter (then accuse them); otherwise the card we can use least.
        for (int c : options)
            if (t(c).special == Special::Quitter) return c;
        int best = -1;
        int best_k = 1 << 30;
        for (int c : options) {
            if (is_defense(c) || is_wild(t(c).face)) continue;
            int k = count_color(me, t(c).color) * 10 + (t(c).special != Special::Normal ? 5 : 0);
            if (k < best_k) {
                best_k = k;
                best = c;
            }
        }
        return best >= 0 ? best : options[0];
    }
    case Reason::Army: {
        if (elim)
            for (int c : options)
                if (t(c).special == Special::Quitter) return c;
        int best = -1;
        int best_n = -1;
        for (int c : options) {
            if (!elim && t(c).special == Special::Quitter) continue;
            int n = t(c).number().value_or(0);
            if (n > best_n) {
                best_n = n;
                best = c;
            }
        }
        return best >= 0 ? best : options[0];
    }
    case Reason::ChosenOne: {
        int best = options[0];
        int best_k = -1;
        for (int c : options) {
            const CardType& ct = t(c);
            int k = (is_defense(c) ? 30 : 0) + (is_wild(ct.face) ? 20 : 0) +
                    (ct.special != Special::Normal ? 10 : 0) + count_color(me, ct.color);
            if (k > best_k) {
                best_k = k;
                best = c;
            }
        }
        return best;
    }
    case Reason::RemoveHorseman:
        for (int c : options)
            if (t(c).special == Special::Death && contains(me.field, c)) return c;
        for (int c : options)
            if (t(c).special == Special::Famine) return c;
        for (int c : options)
            if (t(c).special == Special::Conquest && !contains(me.field, c)) return c;
        for (int c : options)
            if (t(c).special == Special::War) return c;
        return -1;
    default: return options[static_cast<std::size_t>(rnd(static_cast<int>(options.size())))];
    }
}

// After how many ms the computer jumps in with `card`, or nothing for never.
std::optional<int> Game::ai_jump_in_delay(int s, int card, int window_ms) {
    Special sp = t(card).special;
    if (!config.elimination && (sp == Special::Mad || sp == Special::Martyr)) return std::nullopt;
    // Do not throw away a defense just to jump in.
    if (ai_defense(sp) && players[static_cast<std::size_t>(s)].hand.size() > 2) return std::nullopt;
    int sk = skill_of(s);
    float chance = sk == 0 ? 0.35f : sk == 1 ? 0.6f : 0.85f;
    if (rndf() >= chance) return std::nullopt;
    if (window_ms <= 0) return 0;
    // Better players react faster.
    int slowest = sk == 0 ? window_ms : sk == 1 ? window_ms * 3 / 4 : window_ms / 2;
    int span = std::max(slowest - 250, 1);
    return 250 + rnd(span);
}

// Someone this player knows is holding the Quitter.
int Game::ai_accusation(int s) const {
    const Player& me = players[static_cast<std::size_t>(s)];
    for (const Player& q : players) {
        if (q.seat == s || !q.active()) continue;
        for (int c : q.hand)
            if (t(c).special == Special::Quitter && (q.is_visible(c) || contains(me.peeked, c))) return q.seat;
    }
    return -1;
}

// Ask the Prophet about the Quitter now and then; good players ask more.
std::optional<CardType> Game::ai_prophet_question(int s) {
    int sk = skill_of(s);
    float chance = sk == 0 ? 0.15f : sk == 1 ? 0.3f : 0.5f;
    if (rndf() < chance) return special_type(Special::Quitter);
    return std::nullopt;
}

} // namespace hd
