// Core value types for the Hot Death Uno Redux rules engine (Constitution v3.1).
// A port of the Android app's engine (app/src/main/java/.../engine).
// docs/RULES.md explains how each rule of the Constitution is implemented.
module engine

pub enum CardColor {
	red
	green
	blue
	yellow
	wild
}

pub const suits = [CardColor.red, .green, .blue, .yellow]

pub fn (c CardColor) name() string {
	return match c {
		.red { 'Red' }
		.green { 'Green' }
		.blue { 'Blue' }
		.yellow { 'Yellow' }
		.wild { 'Wild' }
	}
}

// Face is the base face ("suit") of a card: what it is in a standard Uno deck.
pub enum Face {
	zero
	one
	two
	three
	four
	five
	six
	seven
	eight
	nine
	skip
	reverse
	draw_two
	wild
	wild_draw_four
}

pub const colored_faces = [Face.zero, .one, .two, .three, .four, .five, .six, .seven, .eight, .nine,
	.skip, .reverse, .draw_two]

pub fn (f Face) number() ?int {
	n := int(f)
	if n <= 9 {
		return n
	}
	return none
}

pub fn (f Face) is_wild() bool {
	return f == .wild || f == .wild_draw_four
}

pub fn (f Face) key() string {
	return match f {
		.skip { 's' }
		.reverse { 'r' }
		.draw_two { 'd' }
		.wild { 'wild' }
		.wild_draw_four { 'wild_drawfour' }
		else { int(f).str() }
	}
}

// Category is how the Constitution groups the new cards.
pub enum Category {
	plain
	field
	defense
	attack
	global
	technical
}

// Special lists every new card in the Constitution (`normal` = a plain card).
pub enum Special {
	normal
	sixty_nine
	aids
	backstab
	blue_shield
	clone
	communism
	conquest
	cure
	death
	delayed_blast
	dodge
	double_skip
	famine
	ftpip
	fuck_you
	gift
	glasnost
	gold_coin
	harvester
	holy_defender
	hot_death
	i_dont_like_these
	luck
	mad
	magic_5
	martyr
	mystery_draw
	necromancer
	penn_state
	ping
	plague
	prophet
	quitter
	recycler
	reverse_skip
	spreader
	swap
	taste_the_rainbow
	chosen_one
	flood
	virus
	war
	yin
	yang
}

pub const all_specials = build_all_specials()

fn build_all_specials() []Special {
	mut out := []Special{}
	for i in int(Special.sixty_nine) .. int(Special.yang) + 1 {
		out << unsafe { Special(i) }
	}
	return out
}

pub fn (s Special) face() Face {
	return match s {
		.normal { Face.zero }
		.sixty_nine, .plague { .six }
		.aids { .three }
		.backstab, .recycler, .swap { .reverse }
		.blue_shield, .clone, .glasnost, .mad, .penn_state { .two }
		.communism, .necromancer { .seven }
		.conquest, .death, .famine, .luck, .war { .four }
		.cure, .i_dont_like_these, .martyr, .ping, .chosen_one { .one }
		.delayed_blast, .mystery_draw, .taste_the_rainbow, .yin, .yang { .wild }
		.dodge, .flood { .eight }
		.double_skip, .reverse_skip { .skip }
		.ftpip, .fuck_you, .gold_coin, .holy_defender, .prophet, .virus { .zero }
		.gift, .magic_5 { .five }
		.harvester, .hot_death { .wild_draw_four }
		.quitter { .nine }
		.spreader { .draw_two }
	}
}

// replaces lists, per copy, the color of the standard card the special replaces.
pub fn (s Special) replaces() []CardColor {
	return match s {
		.normal { []CardColor{} }
		.sixty_nine { [CardColor.red, .yellow] }
		.aids, .clone, .virus { [CardColor.green, .green] }
		.backstab, .cure, .dodge, .double_skip, .gift, .reverse_skip, .spreader { suits }
		.blue_shield, .penn_state { [CardColor.blue, .blue] }
		.communism, .conquest, .death, .famine, .magic_5, .martyr, .prophet, .quitter, .war {
			[
				CardColor.red,
			]
		}
		.delayed_blast, .harvester, .hot_death { [CardColor.wild, .wild] }
		.ftpip, .fuck_you, .recycler, .flood { [CardColor.blue] }
		.glasnost { [CardColor.red, .red] }
		.gold_coin, .i_dont_like_these, .mad, .chosen_one { [CardColor.yellow] }
		.holy_defender { [CardColor.red, .yellow] }
		.luck, .necromancer, .plague { [CardColor.green] }
		.mystery_draw { [CardColor.wild, .wild, .wild] }
		.ping { [CardColor.blue, .blue, .blue] }
		.swap { [CardColor.green, .yellow] }
		.taste_the_rainbow, .yin, .yang { [CardColor.wild] }
	}
}

pub fn (s Special) category() Category {
	return match s {
		.normal { .plain }
		.blue_shield, .conquest, .death, .famine, .luck, .plague, .prophet, .virus, .war, .yin,
		.yang {
			.field
		}
		.aids, .dodge, .ftpip, .fuck_you, .holy_defender, .magic_5, .penn_state { .defense }
		.backstab, .delayed_blast, .glasnost, .harvester, .hot_death, .mad, .mystery_draw, .ping,
		.quitter, .taste_the_rainbow {
			.attack
		}
		.communism, .spreader, .flood { .global }
		else { .technical }
	}
}

// directed cards are marked * in the Constitution: their player picks the target.
pub fn (s Special) directed() bool {
	return s in [.death, .ftpip, .gift, .glasnost, .gold_coin, .mad, .martyr, .ping, .virus]
}

pub fn (s Special) is_horseman() bool {
	return s in [.death, .famine, .war, .conquest]
}

// is_lucky: one card less on every draw.
pub fn (s Special) is_lucky() bool {
	return s in [.luck, .yin, .yang]
}

// activates_when_drawn: field cards that come into play the moment they are drawn.
pub fn (s Special) activates_when_drawn() bool {
	return s in [.yin, .yang, .plague]
}

pub fn (s Special) key() string {
	return s.str()
}

pub fn (s Special) name() string {
	return match s {
		.normal { '' }
		.sixty_nine { '69' }
		.aids { 'AIDS' }
		.backstab { 'Backstab' }
		.blue_shield { 'Blue Shield' }
		.clone { 'Clone' }
		.communism { 'Communism' }
		.conquest { 'Conquest' }
		.cure { 'Cure' }
		.death { 'Death' }
		.delayed_blast { 'Delayed Blast' }
		.dodge { 'Dodge' }
		.double_skip { 'Double Skip' }
		.famine { 'Famine' }
		.ftpip { 'Fuck This Person In Particular' }
		.fuck_you { 'Fuck You' }
		.gift { 'Gift' }
		.glasnost { 'Glasnost' }
		.gold_coin { 'Gold Coin' }
		.harvester { 'Harvester of Sorrows' }
		.holy_defender { 'Holy Defender' }
		.hot_death { 'Hot Death' }
		.i_dont_like_these { "I Don't Like These" }
		.luck { 'Luck' }
		.mad { 'M.A.D.' }
		.magic_5 { 'Magic 5' }
		.martyr { 'Martyr' }
		.mystery_draw { 'Mystery Draw' }
		.necromancer { 'Necromancer' }
		.penn_state { 'Penn State' }
		.ping { 'Ping' }
		.plague { 'Plague' }
		.prophet { 'Prophet' }
		.quitter { 'Quitter' }
		.recycler { 'Recycler' }
		.reverse_skip { 'Reverse Skip' }
		.spreader { 'Spreader' }
		.swap { 'Swap' }
		.taste_the_rainbow { 'Taste the Rainbow' }
		.chosen_one { 'The Chosen One' }
		.flood { 'The Flood' }
		.virus { 'Virus' }
		.war { 'War' }
		.yin { 'Yin' }
		.yang { 'Yang' }
	}
}

// CardType is one distinct card: color, base face and (for new cards) its special.
// Equal types are identical cards for jump-ins.
pub struct CardType {
pub:
	color   CardColor
	face    Face
	special Special
}

pub fn plain(color CardColor, face Face) CardType {
	return CardType{
		color:   if face.is_wild() { CardColor.wild } else { color }
		face:    face
		special: .normal
	}
}

pub fn special_card(s Special, color CardColor) CardType {
	return CardType{
		color:   if s.face().is_wild() { CardColor.wild } else { color }
		face:    s.face()
		special: s
	}
}

// special_type is the special with its first replaced color.
pub fn special_type(s Special) CardType {
	return special_card(s, s.replaces()[0])
}

pub const red_4 = CardType{
	color: .red
	face:  .four
}

pub fn (t CardType) is_special() bool {
	return t.special != .normal
}

// key is the stable name used for artwork (`card_<key>.png`).
pub fn (t CardType) key() string {
	mut s := ''
	if t.color != .wild {
		s += t.color.str() + '_'
	}
	s += t.face.key()
	if t.special != .normal {
		s += '_' + t.special.key()
	}
	return s
}

// base is the plain card this one counts as when specials stop working (the Apocalypse).
pub fn (t CardType) base() CardType {
	return plain(t.color, t.face)
}

pub fn (t CardType) is_number() bool {
	return int(t.face) <= 9
}

// number is the face number, or 69 for the 69 card; none for action cards.
pub fn (t CardType) number() ?int {
	if t.special == .sixty_nine {
		return 69
	}
	return t.face.number()
}

// has_suit: the 69 counts as both a 6 and a 9 for matching.
pub fn (t CardType) has_suit(f Face) bool {
	if t.special == .sixty_nine {
		return f == .six || f == .nine
	}
	return t.face == f
}

pub fn (t CardType) shares_suit(o CardType) bool {
	if t.special == .sixty_nine {
		return o.has_suit(.six) || o.has_suit(.nine)
	}
	return o.has_suit(t.face)
}

pub fn (t CardType) category() Category {
	return t.special.category()
}

pub fn (t CardType) is_field() bool {
	return t.special.category() == .field
}

// plain_name is the plain card's name ("Red 4", "Wild Draw Four").
pub fn (t CardType) plain_name() string {
	face := match t.face {
		.draw_two { 'Draw Two' }
		.skip { 'Skip' }
		.reverse { 'Reverse' }
		.wild { return 'Wild' }
		.wild_draw_four { return 'Wild Draw Four' }
		else { int(t.face).str() }
	}
	return '${t.color.name()} ${face}'
}

// short_name is the special's own name ("Death"), or the plain name.
pub fn (t CardType) short_name() string {
	if t.special == .normal {
		return t.plain_name()
	}
	return t.special.name()
}

// name is the special's name, with its color where there are several ("Blue Cure").
pub fn (t CardType) name() string {
	if t.special == .normal {
		return t.plain_name()
	}
	mut colors := []CardColor{}
	for c in t.special.replaces() {
		if c !in colors {
			colors << c
		}
	}
	if colors.len > 1 && t.color != .wild {
		return '${t.color.name()} ${t.special.name()}'
	}
	return t.special.name()
}

// order sorts types like a hand: by color, then face, plain cards before specials.
pub fn (t CardType) order() int {
	return int(t.color) * 10000 + int(t.face) * 100 + int(t.special)
}

pub fn (t CardType) help() string {
	return match t.special {
		.normal {
			match t.face {
				.draw_two { 'The next player draws 2 cards. Stacks with Draw Twos and Backstab.' }
				.skip { 'Skips the next player.' }
				.reverse { 'Reverses the direction of play.' }
				.wild { 'Plays on anything. Choose the next color.' }
				.wild_draw_four {
					'Plays on anything. Choose the next color; the next player draws 4. Stacks with Draw Fours.'
				}
				else { 'A plain number card.' }
			}
		}
		.sixty_nine {
			'Works as a 6 or a 9 of its color, and its number is 69. Jumps in on (and can be jumped on by) a 6 or 9 of its color.'
		}
		.aids {
			'When you are made to draw, split the cards with whoever made you draw (they get the odd card). On Quitter, its player is removed too; on Glasnost, both hands are shown. Not on Spreader, Ping or field cards.'
		}
		.backstab { 'Reverses play, then the player before you draws 2. Stacks with Draw Twos.' }
		.blue_shield {
			'Field card. Draw attacks on you are blocked and your turn is skipped; 4 or more cards break the shield. Harvester of Sorrows breaks it and you still draw. You may stack instead.'
		}
		.clone {
			"Repeats the effect of the card below it on the next player. On a stack it adds the last card's amount again. Plays on anything. Not field cards or Communism."
		}
		.communism {
			"Everyone's cards are pooled and shared out evenly. Field cards you are dealt come into play for you."
		}
		.conquest {
			'Horseman, field card. On your turn you may invade a player instead of playing: both pick a number card, higher wins. Capture an army from everyone to become the Conqueror and change the color before you play.'
		}
		.cure { 'Cures one Virus on you.' }
		.death {
			'Horseman. Pick a victim; the top card of the draw pile sets how many turns they have left (4 if it is not a number). At 0 they are out. Luck adds a turn, Virus takes one. Unblockable.'
		}
		.delayed_blast {
			'Skips the next player; the one after draws 4. Stacks with Draw Fours. In a duel, a plain Draw Four.'
		}
		.dodge {
			'When attacked, the attack misses you and goes to the next player. Not Harvester of Sorrows, AIDS or Spreader.'
		}
		.double_skip { 'Skips the next two players.' }
		.famine {
			'Horseman. While it is out you must play whenever you can, and keep playing after plain cards. If you cannot play, draw until you can.'
		}
		.ftpip {
			'When attacked, send the attack to a player of your choice. Play continues after you unless they defend.'
		}
		.fuck_you {
			'Sends any attack back to where it started and reverses play. Plays on anything; without an attack it is a Reverse.'
		}
		.gift { 'Give one of your other cards to a player of your choice (not your last card).' }
		.glasnost {
			'Pick a player: their hand is laid out face up. Holding Quitter gets them caught.'
		}
		.gold_coin { 'Flip a coin. Heads: draw one card per player and hand them out as you like.' }
		.harvester { 'Draw 4. Unblockable, stacks with Draw Fours, breaks Blue Shields.' }
		.holy_defender {
			'Blocks attacks except Harvester of Sorrows, Ping, Gift, AIDS and Spreader. Whenever it is played you may remove a Horseman.'
		}
		.hot_death { 'Draw 8. Stacks with Draw Fours and Eights.' }
		.i_dont_like_these { 'Throw away your hand and draw the same number of new cards.' }
		.luck { 'Field card: draw one card less every time you have to draw.' }
		.mad { 'You and a player of your choice drop your hands and leave the round.' }
		.magic_5 {
			'When attacked, takes 8 off the stack for every Hot Death in it. Plays on anything.'
		}
		.martyr { 'You leave the round and give all your cards to a player of your choice.' }
		.mystery_draw {
			'Played on a 1 to 9 (or the 69), the next player draws that many cards. Otherwise a Wild.'
		}
		.necromancer {
			'Bring back a player who is out, with 8 new cards. Anyone can stop it with a Fuck You.'
		}
		.penn_state {
			"The only answer to Spreader, played for you: the Spreader's player draws your 2 cards instead."
		}
		.ping { 'A player of your choice draws exactly 1 card.' }
		.plague {
			"Comes into play when drawn. Everyone else draws a card after each turn until its carrier's next turn."
		}
		.prophet {
			"Field card. You see a player's hand. Others may ask you once a turn whether that player has a card; the answer is always true. A yes on Quitter removes its holder."
		}
		.quitter {
			'The next player is removed from the round (elimination mode: you are). Anyone caught holding it is removed.'
		}
		.recycler {
			'Reverses play. Later cards go on a new pile until a reverse card is played; then the next player draws that whole pile.'
		}
		.reverse_skip { 'Reverses play and skips the next player.' }
		.spreader { 'Everyone else draws 2 and you go again. Only Penn State stops it.' }
		.swap { 'Swap hands with the player before you, then reverse play.' }
		.taste_the_rainbow {
			'The next player draws until they have drawn all four colors or a wild.'
		}
		.chosen_one { 'Draw 5, keep one, the rest go back on top of the draw pile.' }
		.flood {
			'Washes away field cards except Death, War, Conquest, Yin and Yang. Ends the Plague.'
		}
		.virus { 'Infect a player: they draw one extra card every time they draw, until cured.' }
		.war { 'Horseman. Everyone turns up a card and may not play its color until War is gone.' }
		.yin, .yang {
			'Like Luck, and in play the moment you draw it. With its partner (Yin/Yang) on another player you team up; with both you are immune to most attacks.'
		}
	}
}

// ── the deck ─────────────────────────────────────────────────────────────────

pub const standard_decks = 4
pub const hand_size = 8
// Turns after which a round is called a draw (a real round needs a few hundred at most).
pub const max_turns = 2000

// build_deck: four standard Uno decks, with the Constitution's new cards
// replacing the standard cards they are printed over, sorted like a hand.
// A card is identified by its index in this list.
pub fn build_deck() []CardType {
	mut types := []CardType{}
	for _ in 0 .. standard_decks {
		for c in suits {
			for f in colored_faces {
				n := if f == .zero { 1 } else { 2 }
				for _ in 0 .. n {
					types << plain(c, f)
				}
			}
		}
		for _ in 0 .. 4 {
			types << plain(.wild, .wild)
		}
		for _ in 0 .. 4 {
			types << plain(.wild, .wild_draw_four)
		}
	}
	for s in all_specials {
		for color in s.replaces() {
			p := plain(color, s.face())
			i := types.index(p)
			if i < 0 {
				panic('not enough ${p.key()} to make ${s}')
			}
			types[i] = special_card(s, color)
		}
	}
	types.sort_with_compare(fn (a &CardType, b &CardType) int {
		return a.order() - b.order()
	})
	return types
}

// distinct_types lists every distinct card type in the deck, in deck order.
pub fn distinct_types(deck []CardType) []CardType {
	mut out := []CardType{}
	for t in deck {
		if t !in out {
			out << t
		}
	}
	return out
}

pub enum Direction {
	clockwise
	counterclockwise
}

pub fn (d Direction) reversed() Direction {
	return if d == .clockwise { Direction.counterclockwise } else { Direction.clockwise }
}

// Status is where a player stands in the current round.
pub enum Status {
	active
	finished // went out (normal mode: the winner; elimination mode: safe)
	removed  // removed by a card or an accusation
	teamed   // dropped out to join a Yin/Yang team; shares the teammate's result
}

pub const seat_south = 0
pub const seat_west = 1
pub const seat_north = 2
pub const seat_east = 3
pub const seat_names = ['South', 'West', 'North', 'East']
