// What the engine announces, and why it asks for choices.
#pragma once

#include "engine/types.hpp"

#include <string>
#include <string_view>

namespace hd {

// Every kind of announcement. Which fields of GameMessage are used is noted per kind.
enum class Msg : std::uint8_t {
    Dealing, // seat = dealer, n = cards each
    TapDrawPile,
    YourPlay,       // seat (private)
    YourAnswer,     // seat (private), card = attack card, n = cards
    JumpInNow,      // seat (private), card
    CardNoGood,     // seat (private)
    DrawsCard,      // seat
    Drawing,        // seat, n
    TakesAttack,    // seat, n, card
    JumpedIn,       // seat, card
    WrongJumpIn,    // seat
    CallsUno,       // seat
    CaughtNoUno,    // seat = caught, other = caller
    FalseUno,       // seat
    CannotWinNoUno, // seat
    RoundWinner,    // seat
    RoundLoser,     // seat (elimination mode)
    RoundNoWinner,
    PlayerOut,     // seat (finished, elimination mode)
    Removed,       // seat, other = by whom (may be -1), card = how
    Revived,       // seat, other = by whom
    ReviveBlocked, // seat = who blocked, other = target
    ShufflingDiscard, // n
    DiscardEmpty,
    Blocked,       // seat = blocker, card = blocking card
    ShieldAbsorbs, // seat
    ShieldBreaks,  // seat
    Immune,        // seat (Yin and Yang)
    SentBack,      // seat = new victim
    Redirected,    // seat = new victim, other = by whom
    Dodged,        // seat = dodger, other = new victim
    Split,         // seat = AIDS player, other = partner, n = total
    Magic5,        // seat, n = cards removed
    Stacked,       // seat, n = total
    PennState,     // seat
    Skipped,       // seat
    FaceUp,        // seat
    Ping,          // seat = from, other = to
    Gift,          // seat = from, other = to
    GoldCoinUp,    // seat
    GoldCoinDown,  // seat
    Swap,          // seat, other
    Clone,         // card = what was cloned
    Communism,
    IDontLikeThese, // seat
    ChosenOne,      // seat
    Flood,
    FieldActive,  // seat (-1 = neutral), card
    FieldRemoved, // seat (-1 = neutral), card
    Virus,        // seat = infected
    Cured,        // seat
    DeathClock,   // seat, n = turns left
    FamineDraw,   // seat, n
    WarColor,     // seat, card = the card that sets the banned color
    PlagueDraw,   // seat, n
    PlagueOver,   // seat = carrier
    TeamUp,       // seat = keeps hand, other = joins
    Invasion,     // seat = attacker, other = defender
    InvasionWon,  // seat = winner, other = loser
    InvasionTie,
    Conqueror,       // seat
    ColorChange,     // seat
    ProphetSees,     // seat = prophet, other = whose hand
    ProphetQuestion, // seat = asker, other = about, card = what
    ProphetYes,
    ProphetNo,
    Accuses,         // seat = accuser, other = accused
    AccusationRight, // seat = accused
    AccusationWrong, // seat = accuser
    CaughtQuitter,   // seat = holder
    Recycling,       // seat = who started it
    RecycleDump,     // seat, n
    Apocalypse,
    Direction, // reverse, for announcements
    Plays,     // seat, card
};

// Something the UI should show. `to` >= 0 means only that seat sees it.
struct GameMessage {
    Msg kind = Msg::Dealing;
    int seat = -1;
    int other = -1;
    int n = 0;
    CardType card;
    int to = -1;
    std::string text;
};

// Turns a message into English, naming seats `seat` and `other`.
std::string format_message(Msg kind, std::string_view seat, std::string_view other, int n,
                           std::string_view card);

// Why a choice is being asked for.
enum class Reason : std::uint8_t {
    Ping, Glasnost, Gift, Death, Virus, Mad, Martyr, Ftpip, GoldCoin, Prophet, Necromancer,
    Invade, Accuse, GiftCard, Army, ChosenOne, RemoveHorseman,
};

std::string_view question(Reason r);

} // namespace hd
