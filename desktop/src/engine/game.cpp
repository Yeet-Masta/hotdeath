#include "engine/game.hpp"

#include <chrono>
#include <format>
#include <stdexcept>
#include <thread>

namespace hd {

namespace {
// Thrown on the engine thread once the game is abandoned; run() catches it.
struct Abandoned {};
} // namespace

std::int64_t now_ms() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

void Pcg32::seed(std::uint64_t init_state, std::uint64_t seq) {
    state = 0;
    inc = (seq << 1u) | 1u;
    next();
    state += init_state;
    next();
}

std::uint32_t Pcg32::next() {
    std::uint64_t old = state;
    state = old * 6364136223846793005ULL + inc;
    auto xorshifted = static_cast<std::uint32_t>(((old >> 18u) ^ old) >> 27u);
    auto rot = static_cast<std::uint32_t>(old >> 59u);
    return (xorshifted >> rot) | (xorshifted << ((32u - rot) & 31u));
}

// ── Player ──────────────────────────────────────────────────────────────────

void Player::reset_round(bool face_up_) {
    hand.clear();
    revealed.clear();
    face_up = face_up_;
    status = Status::Active;
    field.clear();
    death_clock = -1;
    clock_card = -1;
    armies.clear();
    emptied_without_uno = false;
    war_card = -1;
    conquered.clear();
    teammate = -1;
    called_uno = false;
    peeked.clear();
    drawn_this_turn = -1;
    asked_prophet_this_turn = false;
}

bool Player::remove_card(int c) {
    if (!remove_from(hand, c)) return false;
    remove_from(revealed, c);
    return true;
}

std::vector<int> Player::take_all() {
    std::vector<int> out = std::move(hand);
    hand.clear();
    revealed.clear();
    return out;
}

Attack new_attack(AttackKind kind, CardType card, int physical, int amount, StackFamily family,
                  int source, int victim, bool directed, bool unblockable) {
    Attack a;
    a.kind = kind;
    a.card = card;
    a.physical = physical;
    a.amount = amount;
    a.family = family;
    a.source = source;
    a.victim = victim;
    a.directed = directed;
    a.unblockable = unblockable;
    a.sender = source;
    a.last_adder = source;
    a.last_contribution = amount;
    a.hot_deaths = card.special == Special::HotDeath ? 1 : 0;
    a.has_harvester = card.special == Special::Harvester;
    a.harvester_last = card.special == Special::Harvester;
    a.continue_from = directed ? source : victim;
    return a;
}

bool identical(const CardType& a, const CardType& b) {
    if (a == b) return true;
    if (a.color != b.color) return false;
    if (a.special == Special::SixtyNine && b.special == Special::Normal &&
        (b.face == Face::Six || b.face == Face::Nine))
        return true;
    return b.special == Special::SixtyNine && a.special == Special::Normal &&
           (a.face == Face::Six || a.face == Face::Nine);
}

// ── Game ────────────────────────────────────────────────────────────────────

Game::Game(Config c) : config(std::move(c)), deck(build_deck()) {
    if (config.seed != 0) {
        rng.seed(config.seed, 7);
    } else {
        auto t = static_cast<std::uint64_t>(
            std::chrono::high_resolution_clock::now().time_since_epoch().count());
        rng.seed(t ^ reinterpret_cast<std::uintptr_t>(this), 11);
    }
    for (int i = 0; i < 4; ++i) {
        Player& p = players[static_cast<std::size_t>(i)];
        p.seat = i;
        p.name = std::string(seat_names[static_cast<std::size_t>(i)]);
        p.human = contains(config.human_seats, i);
        p.skill = config.skill;
    }
}

int Game::rnd(int n) {
    if (n <= 1) return 0;
    return static_cast<int>((static_cast<std::uint64_t>(rng.next()) * static_cast<std::uint64_t>(n)) >> 32);
}

float Game::rndf() { return static_cast<float>(rng.next() >> 8) * (1.0f / 16777216.0f); }

void Game::shuffle(std::vector<int>& a) {
    for (int i = static_cast<int>(a.size()) - 1; i > 0; --i) {
        int j = rnd(i + 1);
        std::swap(a[static_cast<std::size_t>(i)], a[static_cast<std::size_t>(j)]);
    }
}

std::vector<int> Game::active_players() const {
    std::vector<int> out;
    for (const Player& p : players)
        if (p.active()) out.push_back(p.seat);
    return out;
}

int Game::active_count() const {
    return static_cast<int>(std::ranges::count_if(players, &Player::active));
}

bool Game::any_human_active() const {
    return std::ranges::any_of(players, [](const Player& p) { return p.human && p.active(); });
}

std::string Game::seat_name(int s) const {
    if (s < 0) return "";
    return players[static_cast<std::size_t>(s)].name;
}

int Game::visible_top() const {
    if (!recycle_piles.empty() && !recycle_piles.back().pile.empty()) return recycle_piles.back().pile.back();
    if (!discard_pile.empty()) return discard_pile.back();
    return -1;
}

std::vector<int> Game::active_field(const Player& p) const {
    return filter(p.field, [&](int c) { return !p.is_marker(c); });
}

bool Game::has_field(const Player& p, Special s) const { return field_card(p, s) >= 0; }

int Game::field_card(const Player& p, Special s) const {
    for (int c : p.field)
        if (t(c).special == s && !p.is_marker(c)) return c;
    return -1;
}

int Game::field_count(const Player& p, Special s) const {
    return static_cast<int>(
        std::ranges::count_if(p.field, [&](int c) { return t(c).special == s && !p.is_marker(c); }));
}

int Game::luck_count(const Player& p) const {
    return static_cast<int>(
        std::ranges::count_if(p.field, [&](int c) { return is_lucky(t(c).special) && !p.is_marker(c); }));
}

bool Game::has_yin_and_yang(const Player& p) const {
    return has_field(p, Special::Yin) && has_field(p, Special::Yang);
}

bool Game::hand_has(const Player& p, Special s) const { return hand_first(p, s) >= 0; }

int Game::hand_first(const Player& p, Special s) const {
    for (int c : p.hand)
        if (t(c).special == s) return c;
    return -1;
}

int Game::count_color(const Player& p, CardColor color) const {
    return static_cast<int>(std::ranges::count_if(p.hand, [&](int c) { return t(c).color == color; }));
}

std::optional<CardColor> Game::banned_color(const Player& p) const {
    if (p.war_card < 0) return std::nullopt;
    CardColor c = t(p.war_card).color;
    if (c == CardColor::Wild) return std::nullopt;
    return c;
}

void Game::add_to_hand(Player& p, int c) {
    p.hand.push_back(c);
    if (p.human || p.face_up) std::ranges::sort(p.hand);
}

std::vector<int> Game::reveal_current(Player& p) {
    std::vector<int> out;
    for (int c : p.hand) {
        if (!contains(p.revealed, c)) {
            p.revealed.push_back(c);
            if (!p.face_up) out.push_back(c);
        }
    }
    return out;
}

// ── main loop ───────────────────────────────────────────────────────────────

void Game::run() {
    std::unique_lock lk(mu);
    held = &lk;
    try {
        for (Player& p : players) {
            p.reset_round(config.face_up);
            p.wins = 0;
            p.losses = 0;
        }
        dealer = rnd(4);
        start_round();
        while (!quit) {
            run_round();
            wait_for_next_round();
            start_round();
        }
    } catch (const Abandoned&) {
    }
    finished_thread = true;
    held = nullptr;
}

void Game::play_rounds(int n) {
    run_as_engine([&] {
        if (round_number == 0) dealer = rnd(4);
        for (int i = 0; i < n; ++i) {
            start_round();
            run_round();
        }
    });
}

void Game::run_as_engine(const std::function<void()>& f) {
    std::unique_lock lk(mu);
    held = &lk;
    struct Release {
        Game& g;
        ~Release() { g.held = nullptr; }
    } release{*this};
    f();
}

void Game::reset_round() {
    direction = Direction::Clockwise;
    draw_pile.resize(deck.size());
    for (std::size_t i = 0; i < deck.size(); ++i) draw_pile[i] = static_cast<int>(i);
    discard_pile.clear();
    recycle_piles.clear();
    neutral.clear();
    round_complete = false;
    round_winner = -1;
    round_loser = -1;
    apocalypse = false;
    plague_carrier = -1;
    prophet = -1;
    prophet_target = -1;
    last_mystery_amount = 0;
    attack = nullptr;
    has_top = false;
    curr_color = CardColor::Wild;
    next = -1;
    show_indicator = false;
    free_queue.clear();
    ++round_number;
    for (Player& p : players) p.reset_round(config.face_up);
    changed();
}

void Game::start_round() {
    show_next_round = false;
    reset_round();
    curr = dealer;
    shuffle(draw_pile);
    wait_a_bit(2);
    deal_hands();
    if (!round_complete) start_card();
    wait_a_bit(1);
}

void Game::run_round() {
    int turns = 0;
    while (!round_complete && !quit) {
        drain_free();
        if (round_complete) break;
        if (++turns > max_turns) {
            // E.g. everyone left holds Luck, so nobody can ever draw: call it a draw.
            finish_round(-1, -1);
            break;
        }
        int p = curr;
        if (config.debug) check_cards();
        play_turn(p);
        if (check_round_end()) break;
        move_to(next >= 0 ? next : step(p));
    }
}

void Game::wait_for_next_round() {
    show_next_round = true;
    say(Msg::TapDrawPile);
    waiting_to_start = true;
    changed();
    wait_reply(Await::NextRound);
    waiting_to_start = false;
    show_next_round = false;
}

// ── dealing ─────────────────────────────────────────────────────────────────

void Game::deal_hands() {
    int d = dealer;
    say(Msg::Dealing, d, -1, hand_size);
    for (int round = 0; round < hand_size; ++round) {
        for (int k = 1; k < 5; ++k) {
            int s = (d + k) % 4;
            // Yin, Yang and Plague go straight into play; deal another card in their place.
            for (;;) {
                int c = draw_from_pile();
                if (c < 0) break;
                add_to_hand(players[static_cast<std::size_t>(s)], c);
                fly(c, {LocKind::DrawPile}, {LocKind::Hand, s}, anim_ms());
                wait_a_bit(60);
                if (!activate_if_drawn(s, c)) break;
            }
        }
    }
    rig_opening_hand();
    if (std::ranges::any_of(players, &Player::human)) wait_a_bit(1);
}

void Game::rig_opening_hand() {
    Player& p = players[0];
    for (std::size_t i = 0; i < config.rig_hand.size() && i < p.hand.size(); ++i) {
        auto it = std::ranges::find_if(draw_pile, [&](int c) { return t(c).key() == config.rig_hand[i]; });
        if (it == draw_pile.end()) continue;
        int c = *it;
        int old = p.hand[i];
        draw_pile.erase(it);
        prepend(draw_pile, old);
        p.hand[i] = c;
    }
    if (p.human) std::ranges::sort(p.hand);
}

// ── turns ───────────────────────────────────────────────────────────────────

void Game::play_turn(int s) {
    Player& p = players[static_cast<std::size_t>(s)];
    next = -1;
    p.drawn_this_turn = -1;
    p.asked_prophet_this_turn = false;
    drew_because_stuck = false;
    skip_plague_draw = -1;

    if (!apocalypse && turn_start_effects(s)) return;
    computer_free_actions(s);
    if (!p.active() || round_complete) return;

    bool played = false;
    while (p.active() && !round_complete && !quit) {
        std::vector<int> legal = legal_plays(p);
        bool famine = famine_active();
        if (famine && legal.empty() && !played) {
            famine_draw(s);
            continue;
        }
        if (played && (legal.empty() || !famine)) break;
        if (p.human) say(Msg::YourPlay, s, -1, 0, {}, s);
        std::optional<TurnAction> action = decide(s, Decision::Turn);
        if (!action) return;
        if (action->is_free()) {
            handle_free(s, *action, true);
            continue;
        }
        bool done = false;
        switch (action->kind) {
        case ActionKind::Play: {
            int c = action->card;
            if (!contains(legal, c)) {
                say(Msg::CardNoGood, s, -1, 0, {}, s);
                continue;
            }
            play_card(s, c, false);
            // Famine: after a plain card that leaves the turn order alone, keep playing.
            if (famine_active() && keeps_turn(c) && curr == s && next == step(s) && p.active() &&
                !p.hand.empty()) {
                played = true;
                continue;
            }
            done = true;
            break;
        }
        case ActionKind::Draw: {
            if (famine && !legal.empty()) {
                say(Msg::CardNoGood, s, -1, 0, {}, s);
                continue;
            }
            if (p.drawn_this_turn >= 0) continue;
            drew_because_stuck = legal.empty();
            int c = draw_for_turn(s);
            // Original Uno (the Apocalypse) lets you play the card you drew.
            if (apocalypse && c >= 0 && contains(legal_plays(p), c)) continue;
            done = true;
            break;
        }
        case ActionKind::Pass:
            if (p.drawn_this_turn >= 0) done = true;
            break;
        case ActionKind::Invade:
            if (!can_invade(p, action->target)) continue;
            invade(s, action->target);
            done = true;
            break;
        default: break;
        }
        if (done) break;
    }
    if (p.active() && !round_complete) plague_after_turn(s);
}

bool Game::keeps_turn(int c) const { return t(c).special == Special::Normal && t(c).is_number(); }

std::optional<TurnAction> Game::decide(int s, Decision kind) {
    if (!players[static_cast<std::size_t>(s)].active()) return std::nullopt;
    deciding = s;
    decision = kind;
    changed();
    TurnAction action;
    if (players[static_cast<std::size_t>(s)].human)
        action = wait_reply(Await::Action).action;
    else if (kind == Decision::Turn)
        action = ai_take_turn(s);
    else
        action = ai_answer(s);
    deciding = -1;
    decision = Decision::None;
    changed();
    return action;
}

void Game::move_to(int s) {
    if (s != curr) {
        curr = s;
        changed();
        wait_a_bit(2);
    }
}

int Game::draw_for_turn(int s) {
    Player& p = players[static_cast<std::size_t>(s)];
    std::size_t before_n = p.hand.size();
    int n = draw_count(p, 1, DrawKind::Turn);
    if (n == 0) say(Msg::Skipped, s);
    for (int i = 0; i < n; ++i) draw_one(s);
    say(Msg::DrawsCard, s);
    int c = -1;
    if (p.hand.size() > before_n) {
        c = p.hand.back();
        // People's hands are sorted: find the newest card another way.
        if (p.human) c = last_drawn;
    }
    p.drawn_this_turn = c >= 0 ? c : !p.hand.empty() ? p.hand[0] : -2;
    return c;
}

void Game::famine_draw(int s) {
    Player& p = players[static_cast<std::size_t>(s)];
    int n = 0;
    while (legal_plays(p).empty()) {
        if (draw_one(s) < 0) break;
        ++n;
    }
    say(Msg::FamineDraw, s, -1, n);
    if (legal_plays(p).empty()) {
        // Nothing left to draw: the turn just ends.
        next = step(s);
        p.drawn_this_turn = !p.hand.empty() ? p.hand[0] : -2;
    }
}

// ── navigation ──────────────────────────────────────────────────────────────

int Game::step_dir(int from, Direction dir) const {
    int p = from;
    for (int i = 0; i < 4; ++i) {
        p = dir == Direction::Clockwise ? (p + 1) % 4 : (p + 3) % 4;
        if (players[static_cast<std::size_t>(p)].active()) return p;
    }
    return from;
}

// ── card checking ───────────────────────────────────────────────────────────

bool Game::famine_active() const {
    return !apocalypse && any_of(neutral, [&](int c) { return t(c).special == Special::Famine; });
}

bool Game::matches(const CardType& c) const {
    if (!has_top) return true;
    const CardType& top = top_type;
    if (apocalypse) {
        CardType b = c.base();
        return is_wild(b.face) || b.color == curr_color || b.face == top.base().face;
    }
    if (is_wild(c.face)) return true;
    if (c.special == Special::FuckYou || c.special == Special::Magic5 || c.special == Special::Clone) return true;
    if (c.color == curr_color) return true;
    if (c.shares_suit(top)) return true;
    return c.special != Special::Normal && c.special == top.special;
}

bool Game::banned(const Player& p, int c) const {
    if (apocalypse) return false;
    std::optional<CardColor> ban = banned_color(p);
    if (!ban) return false;
    const CardType& ct = t(c);
    if (ct.special == Special::FuckYou || ct.special == Special::Magic5) return false;
    return ct.color == *ban;
}

std::vector<int> Game::legal_plays(const Player& p) const {
    std::vector<int> cards = filter(p.hand, [&](int c) { return matches(t(c)) && !banned(p, c); });
    if (!apocalypse) return cards;
    // Original Uno: Wild Draw Four only without a card of the current color.
    bool has_color = any_of(p.hand, [&](int c) { return t(c).base().color == curr_color; });
    return filter(cards, [&](int c) { return !(t(c).base().face == Face::WildDrawFour && has_color); });
}

// ── drawing ─────────────────────────────────────────────────────────────────

int Game::draw_count(const Player& p, int n, DrawKind kind) const {
    if (apocalypse || kind == DrawKind::Plain) return n;
    int k = n - luck_count(p) + virus_count(p);
    if (kind == DrawKind::Attack && plague_carrier >= 0 && luck_count(p) == 0) ++k;
    return k < 0 ? 0 : k;
}

int Game::force_draw(int s, int n, DrawKind kind) {
    int k = draw_count(players[static_cast<std::size_t>(s)], n, kind);
    if (k <= 0) return 0;
    say(Msg::Drawing, s, -1, k);
    int drawn = 0;
    for (int i = 0; i < k; ++i) {
        if (draw_one(s) < 0) break;
        ++drawn;
        wait_a_bit(15);
    }
    wait_a_bit(2);
    return drawn;
}

int Game::draw_one(int s) {
    int c = draw_from_pile();
    if (c < 0) {
        say(Msg::DiscardEmpty);
        return -1;
    }
    Player& p = players[static_cast<std::size_t>(s)];
    add_to_hand(p, c);
    last_drawn = c;
    p.called_uno = false;
    fly(c, {LocKind::DrawPile}, {LocKind::Hand, s}, anim_ms());
    activate_if_drawn(s, c);
    return c;
}

int Game::draw_from_pile() {
    if (draw_pile.empty()) rollover_discard_pile();
    if (draw_pile.empty()) return -1;
    int c = draw_pile.back();
    draw_pile.pop_back();
    return c;
}

void Game::rollover_discard_pile() {
    if (discard_pile.size() <= 1) return;
    int top = discard_pile.back();
    discard_pile.pop_back();
    std::vector<int> rest = std::move(discard_pile);
    discard_pile = {top};
    say(Msg::ShufflingDiscard, -1, -1, static_cast<int>(rest.size()));
    shuffle(rest);
    draw_pile.insert(draw_pile.end(), rest.begin(), rest.end());
    changed();
}

// ── UNO ─────────────────────────────────────────────────────────────────────

void Game::after_play_uno(int s) {
    const Player& p = players[static_cast<std::size_t>(s)];
    if (p.hand.size() != 1 || p.called_uno) return;
    if (p.human && config.auto_uno) {
        call_uno(s);
        return;
    }
    if (!p.human && rndf() < remember_uno_chance(s)) {
        call_uno(s);
        return;
    }
    // Somebody may notice.
    std::vector<int> order{0, 1, 2, 3};
    shuffle(order);
    for (int q : order) {
        const Player& qp = players[static_cast<std::size_t>(q)];
        if (q == s || !qp.active() || qp.human) continue;
        if (rndf() < catch_chance(q)) {
            catch_uno(q, s);
            return;
        }
    }
}

float Game::remember_uno_chance(int s) const {
    switch (players[static_cast<std::size_t>(s)].skill) {
    case 0: return 0.7f;
    case 1: return 0.9f;
    default: return 0.98f;
    }
}

float Game::catch_chance(int s) const {
    switch (players[static_cast<std::size_t>(s)].skill) {
    case 0: return 0.15f;
    case 1: return 0.3f;
    default: return 0.5f;
    }
}

void Game::call_uno(int s) {
    players[static_cast<std::size_t>(s)].called_uno = true;
    say(Msg::CallsUno, s);
}

void Game::catch_uno(int caller, int caught) {
    say(Msg::CaughtNoUno, caught, caller);
    force_draw(caught, 2, DrawKind::Penalty);
}

void Game::uno_button(int s) {
    const Player& p = players[static_cast<std::size_t>(s)];
    if (p.hand.size() <= 2 && !p.called_uno) {
        call_uno(s);
        return;
    }
    for (const Player& q : players) {
        if (q.seat != s && q.active() && q.hand.size() == 1 && !q.called_uno) {
            catch_uno(s, q.seat);
            return;
        }
    }
    if (!(p.hand.size() <= 2 && p.called_uno)) {
        say(Msg::FalseUno, s);
        force_draw(s, 2, DrawKind::Penalty);
    }
}

// ── free actions ────────────────────────────────────────────────────────────

void Game::drain_free() {
    while (!free_queue.empty() && !round_complete) {
        Reply r = free_queue.front();
        free_queue.erase(free_queue.begin());
        if (players[static_cast<std::size_t>(r.seat)].active()) handle_free(r.seat, r.action, false);
    }
}

void Game::handle_free(int s, const TurnAction& a, bool on_turn) {
    const Player& p = players[static_cast<std::size_t>(s)];
    switch (a.kind) {
    case ActionKind::CallUno: uno_button(s); break;
    case ActionKind::Accuse:
        if (can_accuse(p, a.target)) accuse(s, a.target);
        break;
    case ActionKind::AskProphet:
        if (on_turn && can_ask_prophet(p)) ask_prophet(s, a.about);
        break;
    case ActionKind::ChangeColor:
        if (on_turn && can_change_color(p) && a.color != CardColor::Wild) {
            curr_color = a.color;
            say(Msg::ColorChange, s);
            changed();
        }
        break;
    default: break;
    }
    check_round_end();
}

bool Game::can_accuse(const Player& p, int target) const {
    return round_is_active() && !apocalypse && p.active() && target != p.seat && target >= 0 &&
           target < 4 && players[static_cast<std::size_t>(target)].active();
}

bool Game::can_ask_prophet(const Player& p) const {
    if (prophet < 0) return false;
    const Player& pr = players[static_cast<std::size_t>(prophet)];
    return !apocalypse && pr.seat != p.seat && pr.active() && prophet_target >= 0 &&
           prophet_target != p.seat && !p.asked_prophet_this_turn;
}

bool Game::is_conqueror(const Player& p) const {
    if (apocalypse || !has_field(p, Special::Conquest)) return false;
    bool any = false;
    for (const Player& q : players) {
        if (q.seat == p.seat || !q.active()) continue;
        any = true;
        if (!contains(p.conquered, q.seat)) return false;
    }
    return any;
}

bool Game::can_change_color(const Player& p) const { return is_conqueror(p) && p.hand.size() != 1; }

std::vector<int> Game::invade_targets(const Player& p) const {
    if (apocalypse || !has_field(p, Special::Conquest) ||
        !any_of(p.hand, [&](int c) { return t(c).is_number(); }))
        return {};
    std::vector<int> out;
    for (const Player& q : players)
        if (q.seat != p.seat && q.active() && !contains(p.conquered, q.seat)) out.push_back(q.seat);
    return out;
}

bool Game::can_invade(const Player& p, int target) const { return contains(invade_targets(p), target); }

void Game::computer_free_actions(int s) {
    const Player& p = players[static_cast<std::size_t>(s)];
    if (p.human) return;
    if (p.hand.size() == 1 && !p.called_uno && rndf() < remember_uno_chance(s)) call_uno(s);
    for (const Player& q : players) {
        if (q.seat != s && q.active() && q.hand.size() == 1 && !q.called_uno) {
            if (rndf() < catch_chance(s)) catch_uno(s, q.seat);
            break;
        }
    }
    int target = ai_accusation(s);
    if (target >= 0 && can_accuse(p, target)) accuse(s, target);
    if (can_ask_prophet(p)) {
        if (std::optional<CardType> about = ai_prophet_question(s)) ask_prophet(s, *about);
    }
}

// ── jump-ins ────────────────────────────────────────────────────────────────

std::optional<JumpResult> Game::jump_in(const CardType& played, int by) {
    if (apocalypse || round_complete) return std::nullopt;
    std::map<int, std::vector<int>> eligible;
    for (const Player& p : players) {
        if (p.active() && p.seat != by && !contains(last_skipped, p.seat))
            eligible[p.seat] = filter(p.hand, [&](int c) { return identical(t(c), played) && !banned(p, c); });
    }
    std::optional<JumpResult> r = reaction_window(played, eligible);
    if (!r) return std::nullopt;
    say(Msg::JumpedIn, r->seat, -1, 0, t(r->card));
    return r;
}

std::optional<JumpResult> Game::reaction_window(const CardType& on,
                                                const std::map<int, std::vector<int>>& eligible_all) {
    std::map<int, std::vector<int>> eligible;
    for (const auto& [s, cards] : eligible_all)
        if (players[static_cast<std::size_t>(s)].active() && !cards.empty()) eligible[s] = cards;
    if (eligible.empty()) return std::nullopt;
    std::vector<int> humans;
    for (const auto& [s, cards] : eligible)
        if (players[static_cast<std::size_t>(s)].human) humans.push_back(s);
    int window_ms = config.pacing && !humans.empty() && !fast_forward ? config.jump_in_ms : 0;
    int best_seat = -1, best_card = -1, best_delay = 0;
    for (const auto& [s, cards] : eligible) {
        if (players[static_cast<std::size_t>(s)].human) continue;
        std::optional<int> d = ai_jump_in_delay(s, cards[0], window_ms);
        if (!d) continue;
        int dl = std::clamp(*d, 0, window_ms);
        if (best_seat < 0 || dl < best_delay) {
            best_seat = s;
            best_card = cards[0];
            best_delay = dl;
        }
    }
    int rs = best_seat, rc = best_card;
    if (!humans.empty() && window_ms > 0) {
        JumpWindow w;
        w.on = on;
        for (int h : humans) {
            w.eligible[h] = eligible[h];
            say(Msg::JumpInNow, h, -1, 0, on, h);
        }
        int wait = best_seat >= 0 ? best_delay : window_ms;
        w.until = now_ms() + wait;
        jump_window = std::move(w);
        changed();
        std::optional<Reply> reply = wait_reply_timeout(Await::Jump, wait);
        JumpWindow closed = jump_window.value_or(JumpWindow{});
        jump_window.reset();
        changed();
        for (int s : closed.wrong) {
            say(Msg::WrongJumpIn, s);
            force_draw(s, 2, DrawKind::Penalty);
        }
        if (reply) {
            rs = reply->seat;
            rc = reply->card;
        }
    }
    if (rs < 0) return std::nullopt;
    if (!players[static_cast<std::size_t>(rs)].active() || !players[static_cast<std::size_t>(rs)].has(rc))
        return std::nullopt;
    return JumpResult{rs, rc};
}

// ── round end ───────────────────────────────────────────────────────────────

bool Game::check_round_end() {
    if (round_complete) return true;
    // Anyone left with no cards is out.
    for (int i = 0; i < 4; ++i) {
        Player& p = players[static_cast<std::size_t>(i)];
        if (p.active() && p.hand.empty() && !has_attack()) {
            if (p.emptied_without_uno) {
                // You must call UNO or you cannot win.
                p.emptied_without_uno = false;
                say(Msg::CannotWinNoUno, i);
                force_draw(i, 2, DrawKind::Penalty);
                continue;
            }
            if (!config.elimination) {
                finish_round(i, -1);
                return true;
            }
            set_status(i, Status::Finished);
            say(Msg::PlayerOut, i);
        }
    }
    std::vector<int> left = active_players();
    if (left.size() <= 1) {
        int first = left.empty() ? -1 : left[0];
        if (config.elimination)
            finish_round(-1, first);
        else
            finish_round(first, -1);
        return true;
    }
    return false;
}

void Game::set_status(int s, Status st) {
    Player& p = players[static_cast<std::size_t>(s)];
    p.status = st;
    if (p.teammate >= 0 && players[static_cast<std::size_t>(p.teammate)].status == Status::Teamed)
        players[static_cast<std::size_t>(p.teammate)].status = st;
    if (p.human && !any_human_active() && round_is_active()) show_fast_forward = true;
    changed();
}

void Game::finish_round(int winner, int loser) {
    round_complete = true;
    fast_forward = false;
    show_fast_forward = false;
    show_indicator = false;
    if (winner >= 0) {
        Player& w = players[static_cast<std::size_t>(winner)];
        ++w.wins;
        if (w.teammate >= 0) ++players[static_cast<std::size_t>(w.teammate)].wins;
        round_winner = winner;
        dealer = winner;
        say(Msg::RoundWinner, winner);
    } else if (loser >= 0) {
        Player& l = players[static_cast<std::size_t>(loser)];
        ++l.losses;
        if (l.teammate >= 0) ++players[static_cast<std::size_t>(l.teammate)].losses;
        round_loser = loser;
        dealer = loser;
        say(Msg::RoundLoser, loser);
    } else {
        say(Msg::RoundNoWinner);
    }
    for (Player& p : players) {
        p.face_up = true;
        std::ranges::sort(p.hand);
    }
    changed();
}

// ── pacing ──────────────────────────────────────────────────────────────────

int Game::delay_ms() const {
    if (fast_forward) return 0;
    if (!any_human_active()) return 250;
    switch (config.pause_length) {
    case 0: return 500;
    case 1: return 900;
    case 2: return 1400;
    case 3: return 2200;
    default: return 3200;
    }
}

void Game::wait_a_bit(int div) {
    if (!config.pacing) return;
    sleep_ms(delay_ms() / div);
}

void Game::sleep_ms(int ms) {
    if (ms <= 0 || quit || !held) {
        check_quit();
        return;
    }
    held->unlock();
    int left = ms;
    while (left > 0 && !quit && !fast_forward) {
        int st = left < 20 ? left : 20;
        std::this_thread::sleep_for(std::chrono::milliseconds(st));
        left -= st;
    }
    held->lock();
    check_quit();
}

void Game::check_quit() {
    if (quit && held) throw Abandoned{};
}

Reply Game::wait_reply(Await kind) {
    awaiting = kind;
    changed();
    if (!held) throw std::logic_error("wait_reply outside the engine thread");
    for (;;) {
        inbox_cv.wait(*held, [&] { return !inbox.empty() || quit; });
        check_quit();
        Reply r = inbox.front();
        inbox.pop_front();
        if (r.kind == kind) {
            awaiting = Await::None;
            changed();
            return r;
        }
    }
}

std::optional<Reply> Game::wait_reply_timeout(Await kind, int ms) {
    awaiting = kind;
    if (!held) throw std::logic_error("wait_reply_timeout outside the engine thread");
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < deadline && !fast_forward) {
        inbox_cv.wait_until(*held, deadline, [&] { return !inbox.empty() || quit || fast_forward; });
        check_quit();
        if (!inbox.empty()) {
            Reply r = inbox.front();
            inbox.pop_front();
            if (r.kind == kind) {
                awaiting = Await::None;
                return r;
            }
        }
    }
    awaiting = Await::None;
    return std::nullopt;
}

// ── UI input (call with `mu` held) ──────────────────────────────────────────

void Game::send(const Reply& r) {
    awaiting = Await::None;
    inbox.push_back(r);
    inbox_cv.notify_all();
}

void Game::draw_pile_clicked(int s) {
    if (awaiting == Await::NextRound) {
        request_next_round();
        return;
    }
    if (deciding == s && decision == Decision::Turn && awaiting == Await::Action)
        send({Await::Action, act_draw});
}

void Game::request_next_round() {
    if (awaiting == Await::NextRound) send({Await::NextRound});
}

void Game::human_pass(int s) {
    if (deciding == s && awaiting == Await::Action) send({Await::Action, act_pass});
}

bool Game::can_play_now(int s, int c) const {
    const Player& p = players[static_cast<std::size_t>(s)];
    if (!round_is_active() || !p.has(c)) return false;
    if (jump_window) {
        auto it = jump_window->eligible.find(s);
        return it != jump_window->eligible.end() && contains(it->second, c);
    }
    if (deciding != s || awaiting != Await::Action) return false;
    switch (decision) {
    case Decision::Turn: return contains(legal_plays(p), c);
    case Decision::Answer: return has_attack() && contains(answers(p, *attack), c);
    case Decision::None: return false;
    }
    return false;
}

void Game::human_play(int s, int c) {
    const Player& p = players[static_cast<std::size_t>(s)];
    if (!round_is_active() || !p.has(c)) return;
    if (jump_window) {
        auto it = jump_window->eligible.find(s);
        if (it != jump_window->eligible.end()) {
            if (awaiting == Await::Jump && contains(it->second, c)) {
                Reply r;
                r.kind = Await::Jump;
                r.seat = s;
                r.card = c;
                send(r);
            } else if (!contains(jump_window->wrong, s)) {
                jump_window->wrong.push_back(s);
            }
            return;
        }
    }
    if (deciding != s || awaiting != Await::Action) return;
    if (can_play_now(s, c))
        send({Await::Action, act_play(c)});
    else
        say(Msg::CardNoGood, s, -1, 0, {}, s);
}

void Game::human_action(int s, const TurnAction& a) {
    if (!round_is_active()) return;
    if (deciding == s && awaiting == Await::Action &&
        (a.is_free() || (a.kind == ActionKind::Invade && decision == Decision::Turn))) {
        send({Await::Action, a});
    } else if (a.kind == ActionKind::CallUno || a.kind == ActionKind::Accuse) {
        Reply r;
        r.kind = Await::Action;
        r.action = a;
        r.seat = s;
        free_queue.push_back(r);
    }
}

void Game::submit_color(int s, CardColor c) {
    if (prompt_seat == s && awaiting == Await::Color && c != CardColor::Wild) {
        Reply r;
        r.kind = Await::Color;
        r.color = c;
        send(r);
    }
}

void Game::submit_victim(int s, int victim) {
    const Prompt& p = pending_prompt;
    if (prompt_seat == s && awaiting == Await::Victim && p.kind == PromptKind::Victim &&
        (contains(p.seats, victim) || (victim < 0 && p.optional))) {
        Reply r;
        r.kind = Await::Victim;
        r.seat = victim;
        send(r);
    }
}

void Game::submit_card(int s, int card) {
    const Prompt& p = pending_prompt;
    if (prompt_seat == s && awaiting == Await::Card && p.kind == PromptKind::Card &&
        (contains(p.cards, card) || (card < 0 && p.optional))) {
        Reply r;
        r.kind = Await::Card;
        r.card = card;
        send(r);
    }
}

void Game::start_fast_forward() {
    fast_forward = true;
    show_fast_forward = false;
    changed();
    inbox_cv.notify_all();
}

void Game::abandon() {
    quit = true;
    inbox_cv.notify_all();
}

// ── decisions: to a person (through the UI) or to the computer player ──────

CardColor Game::choose_color(int s) {
    if (!players[static_cast<std::size_t>(s)].human) return ai_choose_color(s);
    begin_prompt({PromptKind::Color}, s);
    Reply r = wait_reply(Await::Color);
    end_prompt();
    return r.color;
}

int Game::choose_victim(int s, Reason reason, const std::vector<int>& options, bool optional) {
    if (options.empty()) return -1;
    if (!players[static_cast<std::size_t>(s)].human) return ai_choose_victim(s, reason, options);
    // Only one choice: take it.
    if (options.size() == 1 && !optional) return options[0];
    begin_prompt({PromptKind::Victim, reason, options, {}, optional}, s);
    Reply r = wait_reply(Await::Victim);
    end_prompt();
    if (r.seat < 0 && !optional) return options[0];
    return r.seat;
}

int Game::choose_card(int s, Reason reason, const std::vector<int>& options, bool optional) {
    if (options.empty()) return -1;
    if (!players[static_cast<std::size_t>(s)].human) return ai_choose_card(s, reason, options, optional);
    if (options.size() == 1 && !optional) return options[0];
    begin_prompt({PromptKind::Card, reason, {}, options, optional}, s);
    Reply r = wait_reply(Await::Card);
    end_prompt();
    if (r.card < 0 && !optional) return options[0];
    return r.card;
}

// ── internal helpers ────────────────────────────────────────────────────────

void Game::begin_prompt(Prompt p, int s) {
    pending_prompt = std::move(p);
    prompt_seat = s;
    changed();
}

void Game::end_prompt() {
    pending_prompt = Prompt{};
    prompt_seat = -1;
    changed();
}

void Game::fly(int c, Loc from, Loc to, int ms) {
    if (fast_forward || !config.pacing) return;
    flies.push_back({c, from, to, ms});
    if (flies.size() > 200) flies.erase(flies.begin());
}

void Game::say(Msg kind, int seat, int other, int n, CardType card, int to) {
    GameMessage m;
    m.kind = kind;
    m.seat = seat;
    m.other = other;
    m.n = n;
    m.card = card;
    m.to = to;
    m.text = format_message(kind, seat_name(seat), seat_name(other), n, card.name());
    log.push_back(std::move(m));
    if (log.size() > 300) log.pop_front();
    changed();
}

std::vector<int> Game::all_cards() const {
    std::vector<int> all;
    auto add = [&](const std::vector<int>& v) { all.insert(all.end(), v.begin(), v.end()); };
    add(draw_pile);
    add(discard_pile);
    add(neutral);
    for (const RecyclePile& rp : recycle_piles) add(rp.pile);
    for (const Player& p : players) {
        add(p.hand);
        add(p.field);
    }
    if (attack) add(attack->pile);
    return all;
}

void Game::check_cards() const {
    std::vector<int> seen(deck.size(), 0);
    for (int c : all_cards()) ++seen[static_cast<std::size_t>(c)];
    std::string bad;
    for (std::size_t c = 0; c < seen.size(); ++c) {
        if (seen[c] == 1) continue;
        int ci = static_cast<int>(c);
        std::string where;
        if (contains(draw_pile, ci)) where += " draw";
        if (contains(discard_pile, ci)) where += " discard";
        if (contains(neutral, ci)) where += " neutral";
        for (const Player& p : players) {
            if (contains(p.hand, ci)) where += " " + p.name + "-hand";
            if (contains(p.field, ci)) where += " " + p.name + "-field";
        }
        bad += std::format("{} x{} [{} ]; ", deck[c].key(), seen[c], where);
    }
    if (bad.empty()) return;
    std::string recent;
    std::size_t start = log.size() > 40 ? log.size() - 40 : 0;
    for (std::size_t i = start; i < log.size(); ++i) recent += log[i].text + "\n";
    throw std::logic_error(recent + "cards: " + bad);
}

} // namespace hd
