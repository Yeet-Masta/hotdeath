#include "engine/messages.hpp"

#include <format>

namespace hd {

std::string format_message(Msg kind, std::string_view seat, std::string_view other, int n,
                           std::string_view card) {
    using enum Msg;
    switch (kind) {
    case Dealing: return std::format("{} deals {} cards each", seat, n);
    case TapDrawPile: return "Click the draw pile (or Next Round) for the next round";
    case YourPlay: return "Your play";
    case YourAnswer: return std::format("You are attacked by {}: answer or take it", card);
    case JumpInNow: return std::format("Jump in with your {}!", card);
    case CardNoGood: return "You can't play that card";
    case DrawsCard: return std::format("{} draws a card", seat);
    case Drawing: return std::format("{} draws {}", seat, n);
    case TakesAttack: return std::format("{} takes {} ({})", seat, card, n);
    case JumpedIn: return std::format("{} jumps in with {}!", seat, card);
    case WrongJumpIn: return std::format("{} jumped in with the wrong card: draw 2", seat);
    case CallsUno: return std::format("{}: UNO!", seat);
    case CaughtNoUno: return std::format("{} caught {} without UNO: draw 2", other, seat);
    case FalseUno: return std::format("False UNO call by {}: draw 2", seat);
    case CannotWinNoUno: return std::format("{} went out without calling UNO: draw 2", seat);
    case RoundWinner: return std::format("{} wins the round!", seat);
    case RoundLoser: return std::format("{} is last and loses the round!", seat);
    case RoundNoWinner: return "No winner this round: nobody can make a move";
    case PlayerOut: return std::format("{} is out!", seat);
    case Removed: return std::format("{} is out of the round ({})", seat, card);
    case Revived: return std::format("{} is back from the dead!", seat);
    case ReviveBlocked: return std::format("{} stops {} coming back", seat, other);
    case ShufflingDiscard: return std::format("Shuffling {} cards into the draw pile", n);
    case DiscardEmpty: return "No cards left to draw";
    case Blocked: return std::format("{} blocks it with {}", seat, card);
    case ShieldAbsorbs: return std::format("{}'s Blue Shield absorbs it", seat);
    case ShieldBreaks: return std::format("{}'s Blue Shield breaks", seat);
    case Immune: return std::format("{} is immune (Yin and Yang)", seat);
    case SentBack: return std::format("Fuck You! It goes back to {}", seat);
    case Redirected: return std::format("{} sends it to {}", other, seat);
    case Dodged: return std::format("{} dodges onto {}", seat, other);
    case Split: return std::format("{} splits {} cards with {}", seat, n, other);
    case Magic5: return std::format("{}'s Magic 5 removes {}", seat, n);
    case Stacked: return std::format("{} stacks: {}", seat, n);
    case PennState: return std::format("{} plays Penn State!", seat);
    case Skipped: return std::format("{} is skipped", seat);
    case FaceUp: return std::format("{}'s hand is face up", seat);
    case Ping: return std::format("{} pings {}", seat, other);
    case Gift: return std::format("{} gives {} a card", seat, other);
    case GoldCoinUp: return std::format("{}'s Gold Coin lands face up", seat);
    case GoldCoinDown: return std::format("{}'s Gold Coin lands face down", seat);
    case Swap: return std::format("{} and {} swap hands", seat, other);
    case Clone: return std::format("Clone repeats {}", card);
    case Communism: return "Communism! Everyone shares";
    case IDontLikeThese: return std::format("{} doesn't like these", seat);
    case ChosenOne: return std::format("{} is the Chosen One", seat);
    case Flood: return "The Flood washes the table";
    case FieldActive: return std::format("{} is in play", card);
    case FieldRemoved: return std::format("{} is gone", card);
    case Virus: return std::format("{} is infected", seat);
    case Cured: return std::format("{} is cured", seat);
    case DeathClock: return std::format("{} has {} turns to live", seat, n);
    case FamineDraw: return std::format("{} draws {} (Famine)", seat, n);
    case WarColor: return std::format("{} may not play {}'s color", seat, card);
    case PlagueDraw: return std::format("{} draws {} (Plague)", seat, n);
    case PlagueOver: return "The Plague ends";
    case TeamUp: return std::format("{} joins {} (Yin and Yang)", other, seat);
    case Invasion: return std::format("{} invades {}!", seat, other);
    case InvasionWon: return std::format("{} beats {}", seat, other);
    case InvasionTie: return "The armies tie";
    case Conqueror: return std::format("{} is the Conqueror!", seat);
    case ColorChange: return std::format("{} changes the color", seat);
    case ProphetSees: return std::format("The Prophet ({}) sees {}'s hand", seat, other);
    case ProphetQuestion: return std::format("{} asks: does {} have {}?", seat, other, card);
    case ProphetYes: return "The Prophet says yes";
    case ProphetNo: return "The Prophet says no";
    case Accuses: return std::format("{} accuses {} of holding Quitter!", seat, other);
    case AccusationRight: return std::format("{} had the Quitter!", seat);
    case AccusationWrong: return std::format("{} was wrong!", seat);
    case CaughtQuitter: return std::format("{} is caught with the Quitter", seat);
    case Recycling: return std::format("{} starts recycling", seat);
    case RecycleDump: return std::format("{} picks up the recycle pile ({})", seat, n);
    case Apocalypse: return "The Apocalypse! Original Uno rules from now on";
    case Direction: return "Reverse!";
    case Plays: return std::format("{} plays {}", seat, card);
    }
    return "";
}

std::string_view question(Reason r) {
    using enum Reason;
    switch (r) {
    case Ping: return "Who gets pinged?";
    case Glasnost: return "Whose hand goes face up?";
    case Gift: return "Who gets the gift?";
    case Death: return "Who does Death come for?";
    case Virus: return "Who gets the Virus?";
    case Mad: return "Who goes with you?";
    case Martyr: return "Who gets your cards?";
    case Ftpip: return "Who takes the attack?";
    case GoldCoin: return "Who gets this card?";
    case Prophet: return "Whose hand do you look at?";
    case Necromancer: return "Who comes back?";
    case Invade: return "Who do you invade?";
    case Accuse: return "Who has the Quitter?";
    case GiftCard: return "Which card do you give?";
    case Army: return "Choose your army";
    case ChosenOne: return "Which card do you keep?";
    case RemoveHorseman: return "Remove a Horseman?";
    }
    return "";
}

} // namespace hd
