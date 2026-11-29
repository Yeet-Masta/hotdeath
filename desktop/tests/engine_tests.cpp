// Rules engine tests: deck, matching, the draw hierarchy, thousands of
// simulated rounds with card-conservation checks, a scripted person playing
// through the same calls the UI makes, and the jump-in window.
//
// Run: hotdeath_tests (or ctest). Exits non-zero on the first failure.
#include "engine/game.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <format>
#include <functional>
#include <string>
#include <thread>

using namespace hd;

namespace {

int checks = 0;

#define CHECK(cond)                                                                                           \
    do {                                                                                                      \
        ++checks;                                                                                             \
        if (!(cond)) throw std::runtime_error(std::format("{}:{}: CHECK({}) failed", __FILE__, __LINE__, #cond)); \
    } while (0)

Config sim(std::uint64_t seed) {
    Config c;
    c.human_seats = {};
    c.pacing = false;
    c.seed = seed;
    return c;
}

int index_of(const Game& g, const CardType& t) {
    for (std::size_t i = 0; i < g.deck.size(); ++i)
        if (g.deck[i] == t) return static_cast<int>(i);
    return -1;
}

void check_conservation(const Game& g) {
    std::vector<int> all = g.all_cards();
    std::ranges::sort(all);
    CHECK(all.size() == 432);
    for (std::size_t i = 0; i < all.size(); ++i) CHECK(all[i] == static_cast<int>(i));
}

void test_deck() {
    std::vector<CardType> d = build_deck();
    CHECK(d.size() == 432);
    // Quantities are exactly the Constitution's.
    for (Special s : all_specials()) {
        auto n = std::ranges::count_if(d, [&](const CardType& t) { return t.special == s; });
        CHECK(n == static_cast<long>(special_replaces(s).size()));
    }
    CHECK(std::ranges::count_if(d, [](const CardType& t) { return t.special == Special::MysteryDraw; }) == 3);
    CHECK(std::ranges::count_if(d, [](const CardType& t) { return t.special == Special::Ping; }) == 3);
    CHECK(all_specials().size() == 44);
    // Sorted like a hand.
    for (std::size_t i = 1; i < d.size(); ++i) CHECK(d[i - 1].order() <= d[i].order());
    CHECK(special_type(Special::Magic5).key() == "red_5_magic_5");
    CHECK(special_type(Special::HotDeath).key() == "wild_drawfour_hot_death");
    CHECK(special_card(Special::Cure, CardColor::Blue).name() == "Blue Cure");
}

void test_matching() {
    Game g(sim(1));
    g.top_type = plain(CardColor::Red, Face::Six);
    g.has_top = true;
    g.curr_color = CardColor::Red;
    CHECK(g.matches(plain(CardColor::Blue, Face::Six)));
    CHECK(g.matches(special_card(Special::SixtyNine, CardColor::Yellow))); // 69 counts as a 6
    CHECK(!g.matches(plain(CardColor::Blue, Face::Seven)));
    CHECK(g.matches(special_type(Special::FuckYou)));
    CHECK(g.matches(special_type(Special::Magic5)));
    CHECK(g.matches(plain(CardColor::Wild, Face::Wild)));
    CHECK(identical(special_card(Special::SixtyNine, CardColor::Red), plain(CardColor::Red, Face::Nine)));
    CHECK(!identical(special_card(Special::SixtyNine, CardColor::Red), plain(CardColor::Yellow, Face::Nine)));
}

void test_draw_hierarchy() {
    Game g(sim(1));
    g.reset_round();
    Player& p = g.players[0];
    p.field.push_back(index_of(g, special_type(Special::Luck)));
    CHECK(g.draw_count(p, 4, DrawKind::Attack) == 3);
    CHECK(g.draw_count(p, 1, DrawKind::Plain) == 1);
    p.field.push_back(index_of(g, special_type(Special::Virus)));
    CHECK(g.draw_count(p, 4, DrawKind::Attack) == 4);
}

void test_simulated_rounds() {
    for (int sd = 1; sd <= 300; ++sd) {
        Config c = sim(static_cast<std::uint64_t>(sd));
        c.skill = sd % 3;
        c.debug = true;
        Game g(c);
        g.play_rounds(3);
        check_conservation(g);
        CHECK(g.round_complete);
        int total = 0;
        for (const Player& p : g.players) total += p.wins;
        CHECK(total <= 6); // Yin/Yang teammates share a win
    }
}

void test_simulated_elimination() {
    for (int sd = 1000; sd < 1300; ++sd) {
        Config c = sim(static_cast<std::uint64_t>(sd));
        c.elimination = true;
        c.debug = true;
        Game g(c);
        g.play_rounds(3);
        check_conservation(g);
    }
}

void test_rounds_usually_have_winners() {
    int no_winner = 0;
    for (int sd = 200; sd < 300; ++sd) {
        Game g(sim(static_cast<std::uint64_t>(sd)));
        g.play_rounds(1);
        if (g.round_winner < 0) ++no_winner;
    }
    std::printf("  rounds without a winner: %d/100\n", no_winner);
    CHECK(no_winner < 20);
}

// A driver plays seat 0 through the same calls the UI makes, for many rounds,
// while the engine runs on its own thread.
void test_human_seat_via_ui_api() {
    for (int sd = 1; sd < 25; ++sd) {
        Config c;
        c.human_seats = {0};
        c.pacing = false;
        c.seed = static_cast<std::uint64_t>(sd) * 7919;
        c.elimination = sd % 2 == 0;
        c.debug = true;
        Game g(c);
        std::exception_ptr failure;
        std::thread engine([&] {
            try {
                g.run();
            } catch (...) {
                failure = std::current_exception();
            }
        });
        int rounds = 0, steps = 0;
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (rounds < 4 && !failure) {
            if (std::chrono::steady_clock::now() > deadline) {
                std::lock_guard lk(g.mu);
                g.abandon();
                break;
            }
            {
                std::lock_guard lk(g.mu);
                ++steps;
                const Player& me = g.players[0];
                switch (g.awaiting) {
                case Await::NextRound:
                    check_conservation(g);
                    if (++rounds < 4) g.request_next_round();
                    break;
                case Await::Action:
                    if (g.decision == Decision::Turn) {
                        std::vector<int> legal = g.legal_plays(me);
                        if (steps % 5 == 0)
                            g.human_action(0, {ActionKind::CallUno});
                        else if (me.drawn_this_turn != -1)
                            g.human_pass(0);
                        else if (!legal.empty() && steps % 4 != 0)
                            g.human_play(0, legal[static_cast<std::size_t>(steps) % legal.size()]);
                        else
                            g.draw_pile_clicked(0);
                    } else if (g.decision == Decision::Answer && g.has_attack()) {
                        std::vector<int> opts = g.answers(me, *g.attack);
                        if (!opts.empty() && steps % 2 == 0)
                            g.human_play(0, opts[0]);
                        else
                            g.human_pass(0);
                    }
                    break;
                case Await::Color: g.submit_color(0, suits[static_cast<std::size_t>(steps) % 4]); break;
                case Await::Victim: {
                    const Prompt& p = g.pending_prompt;
                    if (p.optional && steps % 3 == 0)
                        g.submit_victim(0, -1);
                    else
                        g.submit_victim(0, p.seats[static_cast<std::size_t>(steps) % p.seats.size()]);
                    break;
                }
                case Await::Card: {
                    const Prompt& p = g.pending_prompt;
                    if (p.optional && steps % 3 == 0)
                        g.submit_card(0, -1);
                    else
                        g.submit_card(0, p.cards[static_cast<std::size_t>(steps) % p.cards.size()]);
                    break;
                }
                default: break;
                }
            }
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
        {
            std::lock_guard lk(g.mu);
            g.abandon();
        }
        engine.join();
        if (failure) std::rethrow_exception(failure);
        CHECK(rounds == 4);
        CHECK(g.finished_thread);
    }
}

// A person clicking a wrong card in the jump-in window draws 2; the right card jumps in.
void test_human_jump_in_window() {
    Config c;
    c.human_seats = {0};
    c.jump_in_ms = 3000;
    c.pause_length = 0;
    c.seed = 5;
    Game g(c);
    g.reset_round();
    g.dealer = 3;
    // Only seat 0 is eligible, so no computer can win the race.
    int red5 = index_of(g, plain(CardColor::Red, Face::Five));
    int blue7 = index_of(g, plain(CardColor::Blue, Face::Seven));
    remove_from(g.draw_pile, red5);
    remove_from(g.draw_pile, blue7);
    g.players[0].hand = {red5, blue7};
    std::optional<JumpResult> res;
    std::thread window([&] {
        g.run_as_engine([&] { res = g.reaction_window(plain(CardColor::Red, Face::Five), {{0, {red5}}}); });
    });
    // Wait for the window to open.
    for (;;) {
        {
            std::lock_guard lk(g.mu);
            if (g.jump_window && g.awaiting == Await::Jump) break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    {
        std::lock_guard lk(g.mu);
        g.human_play(0, blue7); // wrong card
        g.human_play(0, red5);  // right card
    }
    window.join();
    CHECK(res.has_value());
    CHECK(res->seat == 0);
    CHECK(res->card == red5);
    // The wrong click cost 2 cards.
    CHECK(g.players[0].hand.size() == 4);
    CHECK(std::ranges::any_of(g.log, [](const GameMessage& m) { return m.kind == Msg::WrongJumpIn; }));
}

} // namespace

int main() {
    struct Test {
        const char* name;
        std::function<void()> fn;
    };
    const Test tests[] = {
        {"deck", test_deck},
        {"matching", test_matching},
        {"draw hierarchy", test_draw_hierarchy},
        {"simulated rounds", test_simulated_rounds},
        {"simulated elimination rounds", test_simulated_elimination},
        {"rounds usually have winners", test_rounds_usually_have_winners},
        {"a person playing through the UI calls", test_human_seat_via_ui_api},
        {"jump-in window", test_human_jump_in_window},
    };
    int failed = 0;
    for (const Test& t : tests) {
        auto start = std::chrono::steady_clock::now();
        try {
            t.fn();
            auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
            std::printf("ok    %s (%lld ms)\n", t.name, static_cast<long long>(ms.count()));
        } catch (const std::exception& e) {
            ++failed;
            std::printf("FAIL  %s\n%s\n", t.name, e.what());
        }
    }
    std::printf("%d checks, %d failed tests\n", checks, failed);
    return failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
