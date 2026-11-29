// Core value types for the Hot Death Uno Redux rules engine (Constitution v3.1).
// A port of the Android app's engine (app/src/main/java/.../engine).
// docs/RULES.md explains how each rule of the Constitution is implemented.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace hd {

enum class CardColor : std::uint8_t { Red, Green, Blue, Yellow, Wild };

inline constexpr std::array<CardColor, 4> suits{CardColor::Red, CardColor::Green, CardColor::Blue,
                                                 CardColor::Yellow};

std::string_view color_name(CardColor c); // "Red"
std::string_view color_key(CardColor c);  // "red"

// Face is the base face ("suit") of a card: what it is in a standard Uno deck.
enum class Face : std::uint8_t {
    Zero, One, Two, Three, Four, Five, Six, Seven, Eight, Nine,
    Skip, Reverse, DrawTwo, Wild, WildDrawFour,
};

inline constexpr std::array<Face, 13> colored_faces{
    Face::Zero, Face::One, Face::Two,   Face::Three, Face::Four, Face::Five,   Face::Six,
    Face::Seven, Face::Eight, Face::Nine, Face::Skip, Face::Reverse, Face::DrawTwo};

std::optional<int> face_number(Face f);
constexpr bool is_wild(Face f) { return f == Face::Wild || f == Face::WildDrawFour; }
std::string face_key(Face f);

// Category is how the Constitution groups the new cards.
enum class Category : std::uint8_t { Plain, Field, Defense, Attack, Global, Technical };

// Special lists every new card in the Constitution (Normal = a plain card).
enum class Special : std::uint8_t {
    Normal,
    SixtyNine, Aids, Backstab, BlueShield, Clone, Communism, Conquest, Cure, Death, DelayedBlast,
    Dodge, DoubleSkip, Famine, Ftpip, FuckYou, Gift, Glasnost, GoldCoin, Harvester, HolyDefender,
    HotDeath, IDontLikeThese, Luck, Mad, Magic5, Martyr, MysteryDraw, Necromancer, PennState, Ping,
    Plague, Prophet, Quitter, Recycler, ReverseSkip, Spreader, Swap, TasteTheRainbow, ChosenOne,
    Flood, Virus, War, Yin, Yang,
};

// Every special card, in declaration order.
const std::vector<Special>& all_specials();

Face special_face(Special s);
// The color of the standard card each copy of the special replaces.
std::vector<CardColor> special_replaces(Special s);
Category special_category(Special s);
// Directed cards are marked * in the Constitution: their player picks the target.
bool is_directed(Special s);
bool is_horseman(Special s);
// One card less on every draw.
bool is_lucky(Special s);
// Field cards that come into play the moment they are drawn.
bool activates_when_drawn(Special s);
std::string_view special_key(Special s);  // "blue_shield"
std::string_view special_name(Special s); // "Blue Shield"

// CardType is one distinct card: color, base face and (for new cards) its special.
// Equal types are identical cards for jump-ins.
struct CardType {
    CardColor color = CardColor::Red;
    Face face = Face::Zero;
    Special special = Special::Normal;

    bool operator==(const CardType&) const = default;

    bool is_special() const { return special != Special::Normal; }
    // The stable name used for artwork (card_<key>.png).
    std::string key() const;
    // The plain card this one counts as when specials stop working (the Apocalypse).
    CardType base() const;
    bool is_number() const { return static_cast<int>(face) <= 9; }
    // The face number, or 69 for the 69 card; nothing for action cards.
    std::optional<int> number() const;
    // The 69 counts as both a 6 and a 9 for matching.
    bool has_suit(Face f) const;
    bool shares_suit(const CardType& o) const;
    Category category() const { return special_category(special); }
    bool is_field() const { return category() == Category::Field; }
    // "Red 4", "Wild Draw Four".
    std::string plain_name() const;
    // The special's own name ("Death"), or the plain name.
    std::string short_name() const;
    // The special's name, with its color where there are several ("Blue Cure").
    std::string name() const;
    // Sorts like a hand: by color, then face, plain cards before specials.
    int order() const;
    std::string help() const;
};

CardType plain(CardColor color, Face face);
CardType special_card(Special s, CardColor color);
// The special with its first replaced color.
CardType special_type(Special s);

inline constexpr CardType red_4{CardColor::Red, Face::Four, Special::Normal};

// ── the deck ────────────────────────────────────────────────────────────────

inline constexpr int standard_decks = 4;
inline constexpr int hand_size = 8;
// Turns after which a round is called a draw (a real round needs a few hundred at most).
inline constexpr int max_turns = 2000;

// Four standard Uno decks, with the Constitution's new cards replacing the
// standard cards they are printed over, sorted like a hand. A card is
// identified by its index in this list.
std::vector<CardType> build_deck();
// Every distinct card type in the deck, in deck order.
std::vector<CardType> distinct_types(const std::vector<CardType>& deck);

enum class Direction : std::uint8_t { Clockwise, Counterclockwise };
constexpr Direction reversed(Direction d) {
    return d == Direction::Clockwise ? Direction::Counterclockwise : Direction::Clockwise;
}

// Where a player stands in the current round.
enum class Status : std::uint8_t {
    Active,
    Finished, // went out (normal mode: the winner; elimination mode: safe)
    Removed,  // removed by a card or an accusation
    Teamed,   // dropped out to join a Yin/Yang team; shares the teammate's result
};

inline constexpr int seat_south = 0;
inline constexpr int seat_west = 1;
inline constexpr int seat_north = 2;
inline constexpr int seat_east = 3;
inline constexpr std::array<std::string_view, 4> seat_names{"South", "West", "North", "East"};

} // namespace hd
