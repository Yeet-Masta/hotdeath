module engine

pub enum ActionKind {
	play   // play a card (on your turn, as an answer to an attack, or as a jump-in)
	draw   // draw one card and end the turn
	pass   // take the attack (answers), or end the turn (after drawing, Apocalypse rules)
	invade // Conquest: invade instead of playing
	// free actions: do not use the turn
	call_uno
	accuse
	ask_prophet
	change_color
}

// TurnAction is what a player decided to do when asked to act.
pub struct TurnAction {
pub:
	kind   ActionKind
	card   int = -1 // play
	target int = -1 // invade, accuse
	about  CardType  // ask_prophet
	color  CardColor // change_color
}

pub fn (a TurnAction) is_free() bool {
	return a.kind in [.call_uno, .accuse, .ask_prophet, .change_color]
}

pub fn act_play(c int) TurnAction {
	return TurnAction{
		kind: .play
		card: c
	}
}

pub const act_draw = TurnAction{
	kind: .draw
}
pub const act_pass = TurnAction{
	kind: .pass
}

// Player holds seat, hand and table bookkeeping for one player. Cards are deck indices.
@[heap]
pub struct Player {
pub:
	seat int
pub mut:
	name  string
	human bool
	skill int = 1 // 0 (easy) .. 2 (hard)

	hand []int
	// Cards shown to everyone (Glasnost, accusations...).
	revealed []int
	// Every card is visible (face-up option, or revealed at round end).
	face_up bool
	status  Status
	// Cards in play in front of this player (field cards, Death's clock, armies, War card).
	field []int
	// Turns left before Death removes this player; -1 when Death is not on them.
	death_clock int = -1
	// The card turned up for Death's clock.
	clock_card int = -1
	// Armies captured by this player's Conquest (also on `field`).
	armies []int
	// The card turned up for War: this player may not play its color.
	war_card int = -1
	// Players whose army this player's Conquest has captured.
	conquered []int
	// Yin/Yang partner (the one who dropped out, or the one who kept the hand); -1 for none.
	teammate int = -1

	called_uno bool
	// Played their last card without having called UNO: they cannot win with it.
	emptied_without_uno bool
	// Cards in other hands this player has seen (Prophet, Gift).
	peeked []int
	// The card drawn this turn (Apocalypse rules let you play it).
	drawn_this_turn         int = -1
	asked_prophet_this_turn bool

	// Rounds won (normal mode) and lost (elimination mode).
	wins   int
	losses int
}

pub fn (p &Player) active() bool {
	return p.status == .active
}

pub fn (p &Player) has(c int) bool {
	return c in p.hand
}

pub fn (p &Player) is_visible(c int) bool {
	return p.face_up || c in p.revealed
}

fn (mut p Player) reset_round(face_up bool) {
	p.hand = []
	p.revealed = []
	p.face_up = face_up
	p.status = .active
	p.field = []
	p.death_clock = -1
	p.clock_card = -1
	p.armies = []
	p.emptied_without_uno = false
	p.war_card = -1
	p.conquered = []
	p.teammate = -1
	p.called_uno = false
	p.peeked = []
	p.drawn_this_turn = -1
	p.asked_prophet_this_turn = false
}

fn (mut p Player) remove_card(c int) bool {
	i := p.hand.index(c)
	if i < 0 {
		return false
	}
	p.hand.delete(i)
	j := p.revealed.index(c)
	if j >= 0 {
		p.revealed.delete(j)
	}
	return true
}

fn (mut p Player) take_all() []int {
	out := p.hand.clone()
	p.hand = []
	p.revealed = []
	return out
}

fn remove_from(mut a []int, c int) bool {
	i := a.index(c)
	if i < 0 {
		return false
	}
	a.delete(i)
	return true
}

// Attack kinds.
pub enum AttackKind {
	draw     // draw `amount` cards (plus any recycle pile)
	quit     // Quitter: removed from the round
	glasnost // hand laid out face up
	ping     // one card, never changed by anything
	virus    // infected
	rainbow  // Taste the Rainbow: draw until all four colors or a wild
}

// StackFamily: Draw Twos on Draw Twos, Draw Fours (and Eights) on Draw Fours.
pub enum StackFamily {
	none_
	two
	four
}

// Attack is an attack on its way to a victim. Answers (stacking, defenses)
// change it until someone takes it or it is blocked.
@[heap]
pub struct Attack {
pub:
	kind AttackKind
	// The card that started it.
	card CardType
	// The physical card that ends up in front of the victim (Virus), or -1.
	physical    int = -1
	family      StackFamily
	source      int // who started it (Fuck You sends it back here)
	directed    bool
	unblockable bool
pub mut:
	amount int
	victim int
	// Who sent it to the current victim.
	sender int
	// The last player who added to the stack, and how much (AIDS, Clone).
	last_adder        int
	last_contribution int
	hot_deaths        int
	has_harvester     bool
	harvester_last    bool
	// A recycle pile riding along: whoever takes the attack takes these too.
	pile []int
	// Play continues after this player.
	continue_from int
	resolved      bool
}

fn new_attack(kind AttackKind, card CardType, physical int, amount int, family StackFamily, source int, victim int, directed bool, unblockable bool) &Attack {
	return &Attack{
		kind:              kind
		card:              card
		physical:          physical
		amount:            amount
		family:            family
		source:            source
		victim:            victim
		directed:          directed
		unblockable:       unblockable
		sender:            source
		last_adder:        source
		last_contribution: amount
		hot_deaths:        if card.special == .hot_death { 1 } else { 0 }
		has_harvester:     card.special == .harvester
		harvester_last:    card.special == .harvester
		continue_from:     if directed { source } else { victim }
	}
}
