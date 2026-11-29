#include "engine/types.hpp"

#include <algorithm>
#include <format>
#include <stdexcept>

namespace hd {

using enum CardColor;

std::string_view color_name(CardColor c) {
    switch (c) {
    case Red: return "Red";
    case Green: return "Green";
    case Blue: return "Blue";
    case Yellow: return "Yellow";
    case Wild: return "Wild";
    }
    return "";
}

std::string_view color_key(CardColor c) {
    switch (c) {
    case Red: return "red";
    case Green: return "green";
    case Blue: return "blue";
    case Yellow: return "yellow";
    case Wild: return "wild";
    }
    return "";
}

std::optional<int> face_number(Face f) {
    int n = static_cast<int>(f);
    if (n <= 9) return n;
    return std::nullopt;
}

std::string face_key(Face f) {
    switch (f) {
    case Face::Skip: return "s";
    case Face::Reverse: return "r";
    case Face::DrawTwo: return "d";
    case Face::Wild: return "wild";
    case Face::WildDrawFour: return "wild_drawfour";
    default: return std::to_string(static_cast<int>(f));
    }
}

const std::vector<Special>& all_specials() {
    static const std::vector<Special> out = [] {
        std::vector<Special> v;
        for (int i = static_cast<int>(Special::SixtyNine); i <= static_cast<int>(Special::Yang); ++i)
            v.push_back(static_cast<Special>(i));
        return v;
    }();
    return out;
}

Face special_face(Special s) {
    using enum Special;
    switch (s) {
    case Normal: return Face::Zero;
    case SixtyNine: case Plague: return Face::Six;
    case Aids: return Face::Three;
    case Backstab: case Recycler: case Swap: return Face::Reverse;
    case BlueShield: case Clone: case Glasnost: case Mad: case PennState: return Face::Two;
    case Communism: case Necromancer: return Face::Seven;
    case Conquest: case Death: case Famine: case Luck: case War: return Face::Four;
    case Cure: case IDontLikeThese: case Martyr: case Ping: case ChosenOne: return Face::One;
    case DelayedBlast: case MysteryDraw: case TasteTheRainbow: case Yin: case Yang: return Face::Wild;
    case Dodge: case Flood: return Face::Eight;
    case DoubleSkip: case ReverseSkip: return Face::Skip;
    case Ftpip: case FuckYou: case GoldCoin: case HolyDefender: case Prophet: case Virus: return Face::Zero;
    case Gift: case Magic5: return Face::Five;
    case Harvester: case HotDeath: return Face::WildDrawFour;
    case Quitter: return Face::Nine;
    case Spreader: return Face::DrawTwo;
    }
    return Face::Zero;
}

std::vector<CardColor> special_replaces(Special s) {
    using enum Special;
    switch (s) {
    case Normal: return {};
    case SixtyNine: return {Red, Yellow};
    case Aids: case Clone: case Virus: return {Green, Green};
    case Backstab: case Cure: case Dodge: case DoubleSkip: case Gift: case ReverseSkip: case Spreader:
        return {suits.begin(), suits.end()};
    case BlueShield: case PennState: return {Blue, Blue};
    case Communism: case Conquest: case Death: case Famine: case Magic5: case Martyr: case Prophet:
    case Quitter: case War:
        return {Red};
    case DelayedBlast: case Harvester: case HotDeath: return {Wild, Wild};
    case Ftpip: case FuckYou: case Recycler: case Flood: return {Blue};
    case Glasnost: return {Red, Red};
    case GoldCoin: case IDontLikeThese: case Mad: case ChosenOne: return {Yellow};
    case HolyDefender: return {Red, Yellow};
    case Luck: case Necromancer: case Plague: return {Green};
    case MysteryDraw: return {Wild, Wild, Wild};
    case Ping: return {Blue, Blue, Blue};
    case Swap: return {Green, Yellow};
    case TasteTheRainbow: case Yin: case Yang: return {Wild};
    }
    return {};
}

Category special_category(Special s) {
    using enum Special;
    switch (s) {
    case Normal: return Category::Plain;
    case BlueShield: case Conquest: case Death: case Famine: case Luck: case Plague: case Prophet:
    case Virus: case War: case Yin: case Yang:
        return Category::Field;
    case Aids: case Dodge: case Ftpip: case FuckYou: case HolyDefender: case Magic5: case PennState:
        return Category::Defense;
    case Backstab: case DelayedBlast: case Glasnost: case Harvester: case HotDeath: case Mad:
    case MysteryDraw: case Ping: case Quitter: case TasteTheRainbow:
        return Category::Attack;
    case Communism: case Spreader: case Flood: return Category::Global;
    default: return Category::Technical;
    }
}

bool is_directed(Special s) {
    using enum Special;
    switch (s) {
    case Death: case Ftpip: case Gift: case Glasnost: case GoldCoin: case Mad: case Martyr: case Ping:
    case Virus:
        return true;
    default: return false;
    }
}

bool is_horseman(Special s) {
    using enum Special;
    return s == Death || s == Famine || s == War || s == Conquest;
}

bool is_lucky(Special s) {
    using enum Special;
    return s == Luck || s == Yin || s == Yang;
}

bool activates_when_drawn(Special s) {
    using enum Special;
    return s == Yin || s == Yang || s == Plague;
}

namespace {
struct SpecialInfo {
    std::string_view key, name;
};
constexpr std::array<SpecialInfo, 45> special_info{{
    {"normal", ""},
    {"sixty_nine", "69"},
    {"aids", "AIDS"},
    {"backstab", "Backstab"},
    {"blue_shield", "Blue Shield"},
    {"clone", "Clone"},
    {"communism", "Communism"},
    {"conquest", "Conquest"},
    {"cure", "Cure"},
    {"death", "Death"},
    {"delayed_blast", "Delayed Blast"},
    {"dodge", "Dodge"},
    {"double_skip", "Double Skip"},
    {"famine", "Famine"},
    {"ftpip", "Fuck This Person In Particular"},
    {"fuck_you", "Fuck You"},
    {"gift", "Gift"},
    {"glasnost", "Glasnost"},
    {"gold_coin", "Gold Coin"},
    {"harvester", "Harvester of Sorrows"},
    {"holy_defender", "Holy Defender"},
    {"hot_death", "Hot Death"},
    {"i_dont_like_these", "I Don't Like These"},
    {"luck", "Luck"},
    {"mad", "M.A.D."},
    {"magic_5", "Magic 5"},
    {"martyr", "Martyr"},
    {"mystery_draw", "Mystery Draw"},
    {"necromancer", "Necromancer"},
    {"penn_state", "Penn State"},
    {"ping", "Ping"},
    {"plague", "Plague"},
    {"prophet", "Prophet"},
    {"quitter", "Quitter"},
    {"recycler", "Recycler"},
    {"reverse_skip", "Reverse Skip"},
    {"spreader", "Spreader"},
    {"swap", "Swap"},
    {"taste_the_rainbow", "Taste the Rainbow"},
    {"chosen_one", "The Chosen One"},
    {"flood", "The Flood"},
    {"virus", "Virus"},
    {"war", "War"},
    {"yin", "Yin"},
    {"yang", "Yang"},
}};
} // namespace

std::string_view special_key(Special s) { return special_info[static_cast<std::size_t>(s)].key; }
std::string_view special_name(Special s) { return special_info[static_cast<std::size_t>(s)].name; }

// ── CardType ────────────────────────────────────────────────────────────────

CardType plain(CardColor color, Face face) {
    return {is_wild(face) ? Wild : color, face, Special::Normal};
}

CardType special_card(Special s, CardColor color) {
    Face f = special_face(s);
    return {is_wild(f) ? Wild : color, f, s};
}

CardType special_type(Special s) { return special_card(s, special_replaces(s).front()); }

std::string CardType::key() const {
    std::string s;
    if (color != Wild) {
        s += color_key(color);
        s += '_';
    }
    s += face_key(face);
    if (special != Special::Normal) {
        s += '_';
        s += special_key(special);
    }
    return s;
}

CardType CardType::base() const { return plain(color, face); }

std::optional<int> CardType::number() const {
    if (special == Special::SixtyNine) return 69;
    return face_number(face);
}

bool CardType::has_suit(Face f) const {
    if (special == Special::SixtyNine) return f == Face::Six || f == Face::Nine;
    return face == f;
}

bool CardType::shares_suit(const CardType& o) const {
    if (special == Special::SixtyNine) return o.has_suit(Face::Six) || o.has_suit(Face::Nine);
    return o.has_suit(face);
}

std::string CardType::plain_name() const {
    std::string f;
    switch (face) {
    case Face::DrawTwo: f = "Draw Two"; break;
    case Face::Skip: f = "Skip"; break;
    case Face::Reverse: f = "Reverse"; break;
    case Face::Wild: return "Wild";
    case Face::WildDrawFour: return "Wild Draw Four";
    default: f = std::to_string(static_cast<int>(face));
    }
    return std::format("{} {}", color_name(color), f);
}

std::string CardType::short_name() const {
    if (special == Special::Normal) return plain_name();
    return std::string(special_name(special));
}

std::string CardType::name() const {
    if (special == Special::Normal) return plain_name();
    std::vector<CardColor> colors;
    for (CardColor c : special_replaces(special))
        if (std::ranges::find(colors, c) == colors.end()) colors.push_back(c);
    if (colors.size() > 1 && color != Wild)
        return std::format("{} {}", color_name(color), special_name(special));
    return std::string(special_name(special));
}

int CardType::order() const {
    return static_cast<int>(color) * 10000 + static_cast<int>(face) * 100 + static_cast<int>(special);
}

std::string CardType::help() const {
    using enum Special;
    switch (special) {
    case Normal:
        switch (face) {
        case Face::DrawTwo: return "The next player draws 2 cards. Stacks with Draw Twos and Backstab.";
        case Face::Skip: return "Skips the next player.";
        case Face::Reverse: return "Reverses the direction of play.";
        case Face::Wild: return "Plays on anything. Choose the next color.";
        case Face::WildDrawFour:
            return "Plays on anything. Choose the next color; the next player draws 4. Stacks with Draw Fours.";
        default: return "A plain number card.";
        }
    case SixtyNine:
        return "Works as a 6 or a 9 of its color, and its number is 69. Jumps in on (and can be jumped on by) a 6 or 9 of its color.";
    case Aids:
        return "When you are made to draw, split the cards with whoever made you draw (they get the odd card). On Quitter, its player is removed too; on Glasnost, both hands are shown. Not on Spreader, Ping or field cards.";
    case Backstab: return "Reverses play, then the player before you draws 2. Stacks with Draw Twos.";
    case BlueShield:
        return "Field card. Draw attacks on you are blocked and your turn is skipped; 4 or more cards break the shield. Harvester of Sorrows breaks it and you still draw. You may stack instead.";
    case Clone:
        return "Repeats the effect of the card below it on the next player. On a stack it adds the last card's amount again. Plays on anything. Not field cards or Communism.";
    case Communism:
        return "Everyone's cards are pooled and shared out evenly. Field cards you are dealt come into play for you.";
    case Conquest:
        return "Horseman, field card. On your turn you may invade a player instead of playing: both pick a number card, higher wins. Capture an army from everyone to become the Conqueror and change the color before you play.";
    case Cure: return "Cures one Virus on you.";
    case Death:
        return "Horseman. Pick a victim; the top card of the draw pile sets how many turns they have left (4 if it is not a number). At 0 they are out. Luck adds a turn, Virus takes one. Unblockable.";
    case DelayedBlast:
        return "Skips the next player; the one after draws 4. Stacks with Draw Fours. In a duel, a plain Draw Four.";
    case Dodge:
        return "When attacked, the attack misses you and goes to the next player. Not Harvester of Sorrows, AIDS or Spreader.";
    case DoubleSkip: return "Skips the next two players.";
    case Famine:
        return "Horseman. While it is out you must play whenever you can, and keep playing after plain cards. If you cannot play, draw until you can.";
    case Ftpip:
        return "When attacked, send the attack to a player of your choice. Play continues after you unless they defend.";
    case FuckYou:
        return "Sends any attack back to where it started and reverses play. Plays on anything; without an attack it is a Reverse.";
    case Gift: return "Give one of your other cards to a player of your choice (not your last card).";
    case Glasnost: return "Pick a player: their hand is laid out face up. Holding Quitter gets them caught.";
    case GoldCoin: return "Flip a coin. Heads: draw one card per player and hand them out as you like.";
    case Harvester: return "Draw 4. Unblockable, stacks with Draw Fours, breaks Blue Shields.";
    case HolyDefender:
        return "Blocks attacks except Harvester of Sorrows, Ping, Gift, AIDS and Spreader. Whenever it is played you may remove a Horseman.";
    case HotDeath: return "Draw 8. Stacks with Draw Fours and Eights.";
    case IDontLikeThese: return "Throw away your hand and draw the same number of new cards.";
    case Luck: return "Field card: draw one card less every time you have to draw.";
    case Mad: return "You and a player of your choice drop your hands and leave the round.";
    case Magic5: return "When attacked, takes 8 off the stack for every Hot Death in it. Plays on anything.";
    case Martyr: return "You leave the round and give all your cards to a player of your choice.";
    case MysteryDraw:
        return "Played on a 1 to 9 (or the 69), the next player draws that many cards. Otherwise a Wild.";
    case Necromancer:
        return "Bring back a player who is out, with 8 new cards. Anyone can stop it with a Fuck You.";
    case PennState:
        return "The only answer to Spreader, played for you: the Spreader's player draws your 2 cards instead.";
    case Ping: return "A player of your choice draws exactly 1 card.";
    case Plague:
        return "Comes into play when drawn. Everyone else draws a card after each turn until its carrier's next turn.";
    case Prophet:
        return "Field card. You see a player's hand. Others may ask you once a turn whether that player has a card; the answer is always true. A yes on Quitter removes its holder.";
    case Quitter:
        return "The next player is removed from the round (elimination mode: you are). Anyone caught holding it is removed.";
    case Recycler:
        return "Reverses play. Later cards go on a new pile until a reverse card is played; then the next player draws that whole pile.";
    case ReverseSkip: return "Reverses play and skips the next player.";
    case Spreader: return "Everyone else draws 2 and you go again. Only Penn State stops it.";
    case Swap: return "Swap hands with the player before you, then reverse play.";
    case TasteTheRainbow: return "The next player draws until they have drawn all four colors or a wild.";
    case ChosenOne: return "Draw 5, keep one, the rest go back on top of the draw pile.";
    case Flood: return "Washes away field cards except Death, War, Conquest, Yin and Yang. Ends the Plague.";
    case Virus: return "Infect a player: they draw one extra card every time they draw, until cured.";
    case War: return "Horseman. Everyone turns up a card and may not play its color until War is gone.";
    case Yin:
    case Yang:
        return "Like Luck, and in play the moment you draw it. With its partner (Yin/Yang) on another player you team up; with both you are immune to most attacks.";
    }
    return "";
}

// ── the deck ────────────────────────────────────────────────────────────────

std::vector<CardType> build_deck() {
    std::vector<CardType> types;
    for (int d = 0; d < standard_decks; ++d) {
        for (CardColor c : suits)
            for (Face f : colored_faces)
                for (int k = 0, n = f == Face::Zero ? 1 : 2; k < n; ++k) types.push_back(plain(c, f));
        for (int k = 0; k < 4; ++k) types.push_back(plain(Wild, Face::Wild));
        for (int k = 0; k < 4; ++k) types.push_back(plain(Wild, Face::WildDrawFour));
    }
    for (Special s : all_specials()) {
        for (CardColor color : special_replaces(s)) {
            CardType p = plain(color, special_face(s));
            auto it = std::ranges::find(types, p);
            if (it == types.end())
                throw std::logic_error(std::format("not enough {} to make {}", p.key(), special_key(s)));
            *it = special_card(s, color);
        }
    }
    std::ranges::stable_sort(types, [](const CardType& a, const CardType& b) { return a.order() < b.order(); });
    return types;
}

std::vector<CardType> distinct_types(const std::vector<CardType>& deck) {
    std::vector<CardType> out;
    for (const CardType& t : deck)
        if (std::ranges::find(out, t) == out.end()) out.push_back(t);
    return out;
}

} // namespace hd
