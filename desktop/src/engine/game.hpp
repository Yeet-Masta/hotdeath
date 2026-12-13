// The Hot Death Uno Redux rules engine: the round/turn state machine.
// Card effects live in effects.cpp, attacks in attacks.cpp, the computer
// player in ai.cpp.
//
// Threading model: run() runs on its own thread and holds `mu` the whole
// time, except while it waits (animation pacing, a person's decision, the
// next-round click). The UI thread takes `mu` to read state or to submit
// input. abandon() makes the engine thread unwind and return from run().
#pragma once

#include "engine/messages.hpp"
#include "engine/types.hpp"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace hd {

// ── small vector helpers (cards are ints: indices into the deck) ────────────

template <class T> bool contains(const std::vector<T>& v, const T& x) {
    return std::ranges::find(v, x) != v.end();
}
template <class T, class F> std::vector<T> filter(const std::vector<T>& v, F f) {
    std::vector<T> out;
    for (const T& x : v)
        if (f(x)) out.push_back(x);
    return out;
}
template <class T, class F> bool any_of(const std::vector<T>& v, F f) { return std::ranges::any_of(v, f); }
inline bool remove_from(std::vector<int>& a, int c) {
    auto it = std::ranges::find(a, c);
    if (it == a.end()) return false;
    a.erase(it);
    return true;
}
inline void prepend(std::vector<int>& a, int c) { a.insert(a.begin(), c); }

// ── players and their decisions ─────────────────────────────────────────────

enum class ActionKind : std::uint8_t {
    Play,   // play a card (on your turn, as an answer to an attack, or as a jump-in)
    Draw,   // draw one card and end the turn
    Pass,   // take the attack (answers), or end the turn (after drawing, Apocalypse rules)
    Invade, // Conquest: invade instead of playing
    // Free actions: do not use the turn.
    CallUno,
    Accuse,
    AskProphet,
    ChangeColor,
};

// What a player decided to do when asked to act.
struct TurnAction {
    ActionKind kind = ActionKind::Pass;
    int card = -1;     // Play
    int target = -1;   // Invade, Accuse
    CardType about;    // AskProphet
    CardColor color = CardColor::Wild; // ChangeColor

    bool is_free() const {
        return kind == ActionKind::CallUno || kind == ActionKind::Accuse ||
               kind == ActionKind::AskProphet || kind == ActionKind::ChangeColor;
    }
};

inline TurnAction act_play(int c) { return {ActionKind::Play, c}; }
inline constexpr TurnAction act_draw{ActionKind::Draw};
inline constexpr TurnAction act_pass{ActionKind::Pass};

// Seat, hand and table bookkeeping for one player. Cards are deck indices.
struct Player {
    int seat = 0;
    std::string name;
    bool human = false;
    int skill = 1; // 0 (easy) .. 2 (hard)

    std::vector<int> hand;
    // Cards shown to everyone (Glasnost, accusations...).
    std::vector<int> revealed;
    // Every card is visible (face-up option, or revealed at round end).
    bool face_up = false;
    Status status = Status::Active;
    // Cards in front of this player (field cards, Death's clock, armies, War card).
    std::vector<int> field;
    // Turns left before Death removes this player; -1 when Death is not on them.
    int death_clock = -1;
    // The card turned up for Death's clock.
    int clock_card = -1;
    // Armies captured by this player's Conquest (also on `field`).
    std::vector<int> armies;
    // The card turned up for War: this player may not play its color.
    int war_card = -1;
    // Players whose army this player's Conquest has captured.
    std::vector<int> conquered;
    // Yin/Yang partner (the one who dropped out, or the one who kept the hand); -1 for none.
    int teammate = -1;

    bool called_uno = false;
    // Played their last card without having called UNO: they cannot win with it.
    bool emptied_without_uno = false;
    // Cards in other hands this player has seen (Prophet, Gift).
    std::vector<int> peeked;
    // The card drawn this turn (Apocalypse rules let you play it); -2 drew nothing.
    int drawn_this_turn = -1;
    bool asked_prophet_this_turn = false;

    // Rounds won (normal mode) and lost (elimination mode).
    int wins = 0;
    int losses = 0;

    bool active() const { return status == Status::Active; }
    bool has(int c) const { return contains(hand, c); }
    bool is_visible(int c) const { return face_up || contains(revealed, c); }
    // Cards in front of a player that only mark something (War's turned-up
    // card, Death's clock, Conquest armies): not field cards in play,
    // whatever is printed on them.
    bool is_marker(int c) const { return c == war_card || c == clock_card || contains(armies, c); }

    void reset_round(bool face_up_);
    bool remove_card(int c);
    std::vector<int> take_all();
};

// ── attacks ─────────────────────────────────────────────────────────────────

enum class AttackKind : std::uint8_t {
    Draw,     // draw `amount` cards (plus any recycle pile)
    Quit,     // Quitter: removed from the round
    Glasnost, // hand laid out face up
    Ping,     // one card, never changed by anything
    Virus,    // infected
    Rainbow,  // Taste the Rainbow: draw until all four colors or a wild
};

// Draw Twos stack on Draw Twos, Draw Fours (and Eights) on Draw Fours.
enum class StackFamily : std::uint8_t { None, Two, Four };

// An attack on its way to a victim. Answers (stacking, defenses) change it
// until someone takes it or it is blocked.
struct Attack {
    AttackKind kind = AttackKind::Draw;
    // The card that started it.
    CardType card;
    // The physical card that ends up in front of the victim (Virus), or -1.
    int physical = -1;
    StackFamily family = StackFamily::None;
    int source = -1; // who started it (Fuck You sends it back here)
    bool directed = false;
    bool unblockable = false;

    int amount = 0;
    int victim = -1;
    // Who sent it to the current victim.
    int sender = -1;
    // The last player who added to the stack, and how much (AIDS, Clone).
    int last_adder = -1;
    int last_contribution = 0;
    int hot_deaths = 0;
    bool has_harvester = false;
    bool harvester_last = false;
    // A recycle pile riding along: whoever takes the attack takes these too.
    std::vector<int> pile;
    // Play continues after this player.
    int continue_from = -1;
    bool resolved = false;
};

Attack new_attack(AttackKind kind, CardType card, int physical, int amount, StackFamily family,
                  int source, int victim, bool directed, bool unblockable);

// Cards that count as the same card for a jump-in.
bool identical(const CardType& a, const CardType& b);

// ── engine/UI plumbing ──────────────────────────────────────────────────────

struct Config {
    bool face_up = false;
    // Seats played by people; every other seat is a computer.
    std::vector<int> human_seats{0};
    // 0 (fastest) .. 4 (slowest).
    int pause_length = 1;
    // Last player holding cards loses, instead of first out wins.
    bool elimination = false;
    // Call UNO automatically for people.
    bool auto_uno = false;
    // How long people get to jump in.
    int jump_in_ms = 1500;
    // 0 (easy) .. 2 (hard).
    int skill = 1;
    // False in tests: skip all animation delays and jump-in windows.
    bool pacing = true;
    // 0 = random seed.
    std::uint64_t seed = 0;
    // Tests: check that every card is in exactly one place at every turn boundary.
    bool debug = false;
    // Development: card keys (e.g. "wild_mystery_draw") swapped into seat 0's opening hand.
    std::vector<std::string> rig_hand;
};

// What the game is waiting for a player to do.
enum class Decision : std::uint8_t { None, Turn, Answer };

enum class PromptKind : std::uint8_t { None, Color, Victim, Card };

// A decision a person must make before the game can continue.
struct Prompt {
    PromptKind kind = PromptKind::None;
    Reason reason = Reason::Ping;
    std::vector<int> seats;
    std::vector<int> cards;
    bool optional = false;
};

// The kind of reply the engine thread is blocked on.
enum class Await : std::uint8_t { None, Action, Color, Victim, Card, Jump, NextRound };

struct Reply {
    Await kind = Await::None;
    TurnAction action;
    CardColor color = CardColor::Wild;
    int seat = -1;
    int card = -1;
};

enum class LocKind : std::uint8_t { DrawPile, Discard, Hand, Field, Neutral };

struct Loc {
    LocKind kind = LocKind::DrawPile;
    int seat = -1;
};

// A card moving across the table, for the UI to animate.
struct Fly {
    int card = -1;
    Loc from, to;
    int ms = 0;
};

// A pile started by `owner`'s Recycler (or a Clone of one).
struct RecyclePile {
    int owner = -1;
    std::vector<int> pile;
};

// The people who may jump in right now, and with which cards.
struct JumpWindow {
    CardType on;
    std::map<int, std::vector<int>> eligible;
    std::vector<int> wrong;
    std::int64_t until = 0; // steady clock, ms
};

struct JumpResult {
    int seat = -1;
    int card = -1;
};

enum class DrawKind : std::uint8_t {
    Turn,    // drawing to skip a turn
    Attack,  // made to draw by an attack
    Penalty, // a broken rule
    Plain,   // Ping, Spreader, Gift, Gold Coin, card effects: never changed
};

// Milliseconds on a steady clock.
std::int64_t now_ms();

// PCG32: the same random sequence for a seed on every platform.
struct Pcg32 {
    std::uint64_t state = 0x853c49e6748fea9bULL;
    std::uint64_t inc = 0xda3e39cb94b95bdbULL;
    void seed(std::uint64_t init_state, std::uint64_t seq);
    std::uint32_t next();
};

struct Game {
    explicit Game(Config c);
    Game(const Game&) = delete;
    Game& operator=(const Game&) = delete;

    Config config;
    std::vector<CardType> deck;
    std::array<Player, 4> players;
    std::mutex mu;
    Pcg32 rng;

    std::vector<int> draw_pile; // index 0 is the bottom
    std::vector<int> discard_pile;
    std::vector<RecyclePile> recycle_piles;
    // Field cards in neutral play (Famine, War, Horsemen without a holder).
    std::vector<int> neutral;

    int curr = -1;
    int dealer = -1;
    // Who plays after the current turn; set by card effects (-1 = not set).
    int next = -1;

    // The card the next play must match. Usually the top of the pile, but a
    // field card or the "Red 4" after a Horseman counts too.
    CardType top_type;
    bool has_top = false;
    CardColor curr_color = CardColor::Wild;
    Direction direction = Direction::Clockwise;

    // All four Horsemen are in play: original Uno rules for the rest of the round.
    bool apocalypse = false;
    int plague_carrier = -1;
    int prophet = -1;
    // Whose hand the Prophet last saw.
    int prophet_target = -1;
    // Number of cards the last Mystery Draw dealt out (for Clone).
    int last_mystery_amount = 0;
    // Players skipped by the card just played (they may not jump in on it).
    std::vector<int> last_skipped;
    // The Flood's player skips the Plague draw this turn.
    int skip_plague_draw = -1;
    // Drew because they could not play (Plague: one extra).
    bool drew_because_stuck = false;
    // The card drawn last (people's hands are sorted).
    int last_drawn = -1;

    bool round_complete = true;
    bool waiting_to_start = false;
    int round_winner = -1;
    int round_loser = -1;
    int round_number = 0;
    std::atomic<bool> fast_forward{false};
    bool show_next_round = false;
    bool show_fast_forward = false;
    Prompt pending_prompt;
    int prompt_seat = -1;
    int deciding = -1;
    Decision decision = Decision::None;
    // The attack being played out (it lives in launch()'s frame), or null.
    Attack* attack = nullptr;
    std::optional<JumpWindow> jump_window;
    bool show_indicator = false;
    Await awaiting = Await::None;
    std::vector<Reply> free_queue;
    std::atomic<bool> quit{false};
    bool finished_thread = false;

    // For the UI.
    std::deque<GameMessage> log;
    std::vector<Fly> flies;
    // Bumped on every change, so views can tell something happened.
    int version = 0;

    // ── small helpers ───────────────────────────────────────────────────────
    const CardType& t(int c) const { return deck[static_cast<std::size_t>(c)]; }
    int rnd(int n);
    float rndf();
    void shuffle(std::vector<int>& a);
    std::vector<int> active_players() const;
    int active_count() const;
    bool duel() const { return active_count() == 2; }
    bool round_is_active() const { return !waiting_to_start && !round_complete; }
    bool any_human_active() const;
    bool has_attack() const { return attack != nullptr; }
    std::string seat_name(int s) const;
    // The card shown on top of the play area.
    int visible_top() const;
    // The field cards in play in front of `p` (no markers).
    std::vector<int> active_field(const Player& p) const;
    bool has_field(const Player& p, Special s) const;
    int field_card(const Player& p, Special s) const;
    int field_count(const Player& p, Special s) const;
    int virus_count(const Player& p) const { return field_count(p, Special::Virus); }
    int luck_count(const Player& p) const;
    bool has_yin_and_yang(const Player& p) const;
    bool hand_has(const Player& p, Special s) const;
    int hand_first(const Player& p, Special s) const;
    int count_color(const Player& p, CardColor color) const;
    // The War ban, if any.
    std::optional<CardColor> banned_color(const Player& p) const;
    void add_to_hand(Player& p, int c);
    std::vector<int> reveal_current(Player& p);

    // ── main loop ───────────────────────────────────────────────────────────
    // Plays rounds until abandon(). Call it on its own thread.
    void run();
    // Plays `n` complete rounds without a UI (tests, simulations). Every seat
    // must be a computer.
    void play_rounds(int n);
    // Runs `f` on the calling thread as the engine thread (holding `mu`), for tests.
    void run_as_engine(const std::function<void()>& f);
    void reset_round();
    void start_round();
    void run_round();
    void wait_for_next_round();
    void deal_hands();
    void rig_opening_hand();
    void play_turn(int s);
    bool keeps_turn(int c) const;
    std::optional<TurnAction> decide(int s, Decision kind);
    void move_to(int s);
    int draw_for_turn(int s);
    void famine_draw(int s);

    // ── navigation ──────────────────────────────────────────────────────────
    int step_dir(int from, Direction dir) const;
    int step(int from) const { return step_dir(from, direction); }
    // The active player who plays immediately before `from`.
    int before(int from) const { return step_dir(from, reversed(direction)); }
    void reverse_direction() { direction = reversed(direction); }

    // ── card checking ───────────────────────────────────────────────────────
    bool famine_active() const;
    // Whether `t` may be played on the current top card (ignoring whose turn it is).
    bool matches(const CardType& t) const;
    // War says `p` may not play `c`'s color.
    bool banned(const Player& p, int c) const;
    // The cards `p` may play on their turn now.
    std::vector<int> legal_plays(const Player& p) const;

    // ── drawing ─────────────────────────────────────────────────────────────
    // How many cards `p` actually draws for `n` (the draw hierarchy).
    int draw_count(const Player& p, int n, DrawKind kind) const;
    int force_draw(int s, int n, DrawKind kind);
    int draw_one(int s);
    int draw_from_pile();
    void rollover_discard_pile();

    // ── UNO ─────────────────────────────────────────────────────────────────
    void after_play_uno(int s);
    float remember_uno_chance(int s) const;
    float catch_chance(int s) const;
    void call_uno(int s);
    void catch_uno(int caller, int caught);
    void uno_button(int s);

    // ── free actions ────────────────────────────────────────────────────────
    void drain_free();
    void handle_free(int s, const TurnAction& a, bool on_turn);
    bool can_accuse(const Player& p, int target) const;
    bool can_ask_prophet(const Player& p) const;
    bool is_conqueror(const Player& p) const;
    bool can_change_color(const Player& p) const;
    std::vector<int> invade_targets(const Player& p) const;
    bool can_invade(const Player& p, int target) const;
    void computer_free_actions(int s);

    // ── jump-ins ────────────────────────────────────────────────────────────
    std::optional<JumpResult> jump_in(const CardType& played, int by);
    std::optional<JumpResult> reaction_window(const CardType& on,
                                              const std::map<int, std::vector<int>>& eligible_all);

    // ── round end ───────────────────────────────────────────────────────────
    bool check_round_end();
    void set_status(int s, Status st);
    void finish_round(int winner, int loser);

    // ── pacing and waiting ──────────────────────────────────────────────────
    int delay_ms() const;
    int anim_ms() const { return config.pacing ? delay_ms() / 4 : 0; }
    void wait_a_bit(int div);
    void sleep_ms(int ms);
    void check_quit();
    Reply wait_reply(Await kind);
    std::optional<Reply> wait_reply_timeout(Await kind, int ms);

    // ── UI input (call with `mu` held) ──────────────────────────────────────
    void send(const Reply& r);
    // Draw a card, or start the next round.
    void draw_pile_clicked(int s);
    void request_next_round();
    // "Take it" when answering; "end turn" after drawing under Apocalypse rules.
    void human_pass(int s);
    // Whether clicking `c` now would do something (for highlighting).
    bool can_play_now(int s, int c) const;
    void human_play(int s, int c);
    // A free action or an invasion. If `s` is deciding it is handled at once;
    // UNO and accusations from anyone else wait for the next pause between plays.
    void human_action(int s, const TurnAction& a);
    void submit_color(int s, CardColor c);
    void submit_victim(int s, int victim);
    void submit_card(int s, int card);
    void start_fast_forward();
    // Stops the engine thread at its next wait.
    void abandon();

    // ── decisions (decisions in game.cpp) ───────────────────────────────────
    CardColor choose_color(int s);
    int choose_victim(int s, Reason reason, const std::vector<int>& options, bool optional);
    int choose_card(int s, Reason reason, const std::vector<int>& options, bool optional);

    // ── attacks (attacks.cpp) ───────────────────────────────────────────────
    std::vector<int> answers(const Player& p, const Attack& a) const;
    int team_factor(int s, const CardType& t) const;
    void launch(Attack& a);
    void resolve(Attack& a);
    TurnAction ask(int v);
    void answer(int v, int c, Attack& a);
    void add_to_stack(int s, const CardType& t, int value, Attack& a);
    void shield_breaks_on_redirect(Attack& a);
    void break_shield(int v, int shield);
    void take(int v, Attack& a);
    void taste_the_rainbow(int v);

    // ── effects (effects.cpp) ───────────────────────────────────────────────
    void put_on_pile(int c, int from);
    void note_emptied(int s);
    void choose_color_for(int s);
    std::vector<int> others(int s) const;
    int pick(int s, Reason reason, int forced);
    void play_card(int s, int c, bool jumping);
    void base_effect(int s, const CardType& t);
    Attack draw_attack(int s, const CardType& t, int amount, StackFamily family, int victim,
                       bool unblockable) const;
    void color_or_clone(int s, bool cloning, CardColor prev_color);
    void effect(int s, int c, CardType t, CardType prev_top, bool prev_has_top, CardColor prev_color,
                int forced);
    void skip(int s, int k);
    bool reverse_card(int s, const CardType& t, bool is_reverse_card, bool skip_after);
    void backstab(int s, const CardType& t, bool is_reverse_card);
    bool dump_recycle(int s, const CardType& t, int extra, StackFamily family);
    void clone(int s, const CardType& prev_top, bool prev_has_top, CardColor prev_color);
    void to_field(int owner, int c, int from);
    void to_neutral(int c, int from);
    bool activate_if_drawn(int s, int c);
    void team_up(int s);
    void check_apocalypse();
    void death_flip(int v, int clock);
    void war();
    void remove_horseman(int s);
    void cure(int s);
    void flood(int s);
    bool turn_start_effects(int s);
    void end_plague(int carrier);
    void plague_after_turn(int s);
    void remove_player(int s, int by, Special cause);
    void expose_hand(int s);
    void spreader(int s);
    void swap_hands(int a, int b);
    void gift(int s, int forced);
    void gold_coin(int s, int forced);
    void i_dont_like_these(int s);
    void martyr(int s, int forced);
    void chosen_one(int s);
    void necromancer(int s);
    void communism(int s);
    void prophet_look(int s);
    void ask_prophet(int s, const CardType& about);
    void accuse(int s, int t);
    void invade(int s, int t);
    void start_card();

    // ── the computer player (ai.cpp) ────────────────────────────────────────
    int skill_of(int s) const;
    bool friend_of(int me, int p) const;
    std::vector<int> opponents(int me) const;
    int leader(int me, const std::vector<int>& options);
    bool is_defense(int c) const;
    StackFamily stack_family(int c) const;
    int followers(const Player& me, int played, CardColor color, Face face) const;
    CardColor best_color(const Player& me, int without);
    TurnAction ai_take_turn(int s);
    std::optional<TurnAction> ai_invasion(int s);
    float ai_score(int s, int c);
    float ai_special(int s, int c, Special sp, float next_threat, float max_threat, bool elim);
    TurnAction ai_answer(int s);
    CardColor ai_choose_color(int s);
    int ai_choose_victim(int s, Reason reason, const std::vector<int>& options);
    int ai_choose_card(int s, Reason reason, const std::vector<int>& options, bool optional);
    std::optional<int> ai_jump_in_delay(int s, int card, int window_ms);
    int ai_accusation(int s) const;
    std::optional<CardType> ai_prophet_question(int s);

    // ── internal helpers ────────────────────────────────────────────────────
    void begin_prompt(Prompt p, int s);
    void end_prompt();
    void fly(int c, Loc from, Loc to, int ms);
    void changed() { ++version; }
    // Logs an announcement for the UI.
    void say(Msg kind, int seat = -1, int other = -1, int n = 0, CardType card = {}, int to = -1);

    // Every card on the table, for consistency checks.
    std::vector<int> all_cards() const;
    // Throws, with the recent log, if a card is lost or in two places.
    void check_cards() const;

private:
    std::condition_variable inbox_cv;
    std::deque<Reply> inbox;
    // The engine thread's hold on `mu` (set while run() or play_rounds() runs).
    std::unique_lock<std::mutex>* held = nullptr;
};

} // namespace hd
