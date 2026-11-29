// The Hot Death Uno Redux rules engine: drives the round/turn state machine.
// Card effects live in effects.v, attacks in attacks.v, the computer player in ai.v.
//
// Threading model: `run` runs on its own thread and holds `mu` the whole time,
// except while it waits (animation pacing, a person's decision, the next-round
// click). The UI thread takes `mu` to read state or to submit input.
module engine

import rand
import rand.pcg32
import rand.seed
import sync
import time

pub struct Config {
pub mut:
	face_up bool
	// Seats played by people; every other seat is a computer.
	human_seats []int = [0]
	// 0 (fastest) .. 4 (slowest).
	pause_length int = 1
	// Last player holding cards loses, instead of first out wins.
	elimination bool
	// Call UNO automatically for people.
	auto_uno bool
	// How long people get to jump in.
	jump_in_ms int = 1500
	// 0 (easy) .. 2 (hard).
	skill int = 1
	// False in tests: skip all animation delays and jump-in windows.
	pacing bool = true
	// 0 = random seed.
	seed u64
	// Tests: check that every card is in exactly one place at every turn boundary.
	debug bool
	// Development: card keys (e.g. `wild_mystery_draw`) swapped into seat 0's opening hand.
	rig_hand []string
}

// Decision says what the game is waiting for a player to do.
pub enum Decision {
	none_
	turn
	answer
}

pub enum PromptKind {
	none_
	color
	victim
	card
}

// Prompt is a decision a person must make before the game can continue.
pub struct Prompt {
pub:
	kind     PromptKind
	reason   Reason
	seats    []int
	cards    []int
	optional bool
}

// Await is the kind of reply the engine thread is blocked on.
pub enum Await {
	none_
	action
	color
	victim
	card
	jump
	next_round
}

pub struct Reply {
pub:
	kind   Await
	action TurnAction
	color  CardColor
	seat   int = -1
	card   int = -1
}

pub enum LocKind {
	draw_pile
	discard
	hand
	field
	neutral
}

pub struct Loc {
pub:
	kind LocKind
	seat int = -1
}

// Fly is a card moving across the table, for the UI to animate.
pub struct Fly {
pub:
	card int
	from Loc
	to   Loc
	ms   int
}

// RecyclePile is a pile started by `owner`'s Recycler (or a Clone of one).
pub struct RecyclePile {
pub:
	owner int
pub mut:
	pile []int
}

// JumpWindow lists the people who may jump in right now, and with which cards.
pub struct JumpWindow {
pub:
	on       CardType
	eligible map[int][]int
pub mut:
	wrong []int
	until i64 // unix ms
}

@[heap]
pub struct Game {
pub mut:
	config  Config
	deck    []CardType
	players []&Player
	mu      &sync.Mutex = sync.new_mutex()
	inbox   chan Reply  = chan Reply{cap: 64}
	rng     &rand.PRNG  = unsafe { nil }

	draw_pile     []int // index 0 is the bottom
	discard_pile  []int
	recycle_piles []RecyclePile
	// Field cards in neutral play (Famine, War, Horsemen without a holder).
	neutral []int

	curr   int = -1
	dealer int = -1
	// Who plays after the current turn; set by card effects (-1 = not set).
	next int = -1

	// The card the next play must match. Usually the top of the pile, but a
	// field card or the "Red 4" after a Horseman counts too.
	top_type   CardType
	has_top    bool
	curr_color CardColor = .wild
	direction  Direction

	// All four Horsemen are in play: original Uno rules for the rest of the round.
	apocalypse     bool
	plague_carrier int = -1
	prophet        int = -1
	// Whose hand the Prophet last saw.
	prophet_target int = -1
	// Number of cards the last Mystery Draw dealt out (for Clone).
	last_mystery_amount int
	// Players skipped by the card just played (they may not jump in on it).
	last_skipped []int
	// The Flood's player skips the Plague draw this turn.
	skip_plague_draw int = -1
	// Drew because they could not play (Plague: one extra).
	drew_because_stuck bool
	// The card drawn last (people's hands are sorted).
	last_drawn int = -1

	round_complete    bool = true
	waiting_to_start  bool
	round_winner      int = -1
	round_loser       int = -1
	round_number      int
	fast_forward      bool
	show_next_round   bool
	show_fast_forward bool
	pending_prompt    Prompt
	prompt_seat       int = -1
	deciding          int = -1
	decision          Decision
	attack            &Attack = unsafe { nil }
	jump_window       ?JumpWindow
	show_indicator    bool
	awaiting          Await
	free_queue        []Reply
	quit              bool
	finished_thread   bool

	// For the UI.
	log   []GameMessage
	flies []Fly
	// Bumped on every change, so views can tell something happened.
	version int
}

pub fn new_game(config Config) &Game {
	mut g := &Game{
		config: config
		deck:   build_deck()
	}
	mut r := &pcg32.PCG32RNG{}
	if config.seed != 0 {
		r.seed([u32(config.seed), u32(config.seed >> 32), 7, 11])
	} else {
		r.seed(seed.time_seed_array(pcg32.seed_len))
	}
	g.rng = r
	for i in 0 .. 4 {
		g.players << &Player{
			seat:  i
			name:  seat_names[i]
			human: i in config.human_seats
			skill: config.skill
		}
	}
	return g
}

// ── small helpers ───────────────────────────────────────────────────────────

pub fn (g &Game) t(c int) CardType {
	return g.deck[c]
}

pub fn (g &Game) rnd(n int) int {
	if n <= 1 {
		return 0
	}
	return g.rng.intn(n) or { 0 }
}

pub fn (g &Game) rndf() f32 {
	return g.rng.f32()
}

fn (g &Game) shuffle(mut a []int) {
	for i := a.len - 1; i > 0; i-- {
		j := g.rnd(i + 1)
		a[i], a[j] = a[j], a[i]
	}
}

pub fn (g &Game) cp() &Player {
	return g.players[g.curr]
}

pub fn (g &Game) active_players() []&Player {
	return g.players.filter(it.active())
}

pub fn (g &Game) active_count() int {
	mut n := 0
	for p in g.players {
		if p.active() {
			n++
		}
	}
	return n
}

pub fn (g &Game) duel() bool {
	return g.active_count() == 2
}

pub fn (g &Game) round_is_active() bool {
	return !g.waiting_to_start && !g.round_complete
}

pub fn (g &Game) any_human_active() bool {
	return g.players.any(it.human && it.active())
}

pub fn (g &Game) has_attack() bool {
	return !isnil(g.attack)
}

pub fn (g &Game) seat_name(s int) string {
	if s < 0 {
		return ''
	}
	return g.players[s].name
}

// visible_top is the card shown on top of the play area.
pub fn (g &Game) visible_top() int {
	if g.recycle_piles.len > 0 && g.recycle_piles.last().pile.len > 0 {
		return g.recycle_piles.last().pile.last()
	}
	if g.discard_pile.len > 0 {
		return g.discard_pile.last()
	}
	return -1
}

// is_marker: cards in front of a player that only mark something (War's
// turned-up card, Death's clock, Conquest armies). They are not field cards
// in play, whatever is printed on them.
pub fn (p &Player) is_marker(c int) bool {
	return c == p.war_card || c == p.clock_card || c in p.armies
}

// active_field lists the field cards in play in front of `p` (no markers).
pub fn (g &Game) active_field(p &Player) []int {
	return p.field.filter(!p.is_marker(it))
}

pub fn (g &Game) has_field(p &Player, s Special) bool {
	return p.field.any(g.deck[it].special == s && !p.is_marker(it))
}

pub fn (g &Game) field_card(p &Player, s Special) int {
	for c in p.field {
		if g.deck[c].special == s && !p.is_marker(c) {
			return c
		}
	}
	return -1
}

pub fn (g &Game) field_count(p &Player, s Special) int {
	return p.field.filter(g.deck[it].special == s && !p.is_marker(it)).len
}

pub fn (g &Game) virus_count(p &Player) int {
	return g.field_count(p, .virus)
}

pub fn (g &Game) luck_count(p &Player) int {
	return p.field.filter(g.deck[it].special.is_lucky() && !p.is_marker(it)).len
}

pub fn (g &Game) has_yin_and_yang(p &Player) bool {
	return g.has_field(p, .yin) && g.has_field(p, .yang)
}

pub fn (g &Game) hand_has(p &Player, s Special) bool {
	return p.hand.any(g.deck[it].special == s)
}

pub fn (g &Game) hand_first(p &Player, s Special) int {
	for c in p.hand {
		if g.deck[c].special == s {
			return c
		}
	}
	return -1
}

pub fn (g &Game) count_color(p &Player, color CardColor) int {
	return p.hand.filter(g.deck[it].color == color).len
}

// banned_color is the War ban, if any.
pub fn (g &Game) banned_color(p &Player) ?CardColor {
	if p.war_card < 0 {
		return none
	}
	c := g.deck[p.war_card].color
	if c == .wild {
		return none
	}
	return c
}

// add_to_hand adds a card, keeping people's hands and face-up hands sorted.
fn (mut g Game) add_to_hand(mut p Player, c int) {
	p.hand << c
	if p.human || p.face_up {
		p.hand.sort(a < b)
	}
}

fn (mut g Game) reveal_current(mut p Player) []int {
	mut out := []int{}
	for c in p.hand {
		if c !in p.revealed {
			p.revealed << c
			if !p.face_up {
				out << c
			}
		}
	}
	return out
}

// ── main loop ───────────────────────────────────────────────────────────────

// run plays rounds forever (until `quit`). Call it on its own thread: spawn g.run().
pub fn (mut g Game) run() {
	g.mu.lock()
	for i in 0 .. 4 {
		g.players[i].reset_round(g.config.face_up)
		g.players[i].wins = 0
		g.players[i].losses = 0
	}
	g.dealer = g.rnd(4)
	g.start_round()
	for !g.quit {
		g.run_round()
		g.wait_for_next_round()
		g.start_round()
	}
	g.mu.unlock()
}

fn (mut g Game) reset_round() {
	g.direction = .clockwise
	g.draw_pile = []int{len: g.deck.len, init: index}
	g.discard_pile = []
	g.recycle_piles = []
	g.neutral = []
	g.round_complete = false
	g.round_winner = -1
	g.round_loser = -1
	g.apocalypse = false
	g.plague_carrier = -1
	g.prophet = -1
	g.prophet_target = -1
	g.last_mystery_amount = 0
	g.attack = unsafe { nil }
	g.has_top = false
	g.curr_color = .wild
	g.next = -1
	g.show_indicator = false
	g.free_queue = []
	g.round_number++
	for mut p in g.players {
		p.reset_round(g.config.face_up)
	}
	g.changed()
}

fn (mut g Game) start_round() {
	g.show_next_round = false
	g.reset_round()
	g.curr = g.dealer
	g.shuffle(mut g.draw_pile)
	g.wait_a_bit(2)
	g.deal_hands()
	if !g.round_complete {
		g.start_card()
	}
	g.wait_a_bit(1)
}

fn (mut g Game) run_round() {
	mut turns := 0
	for !g.round_complete && !g.quit {
		g.drain_free()
		if g.round_complete {
			break
		}
		turns++
		if turns > max_turns {
			// E.g. everyone left holds Luck, so nobody can ever draw: call it a draw.
			g.finish_round(-1, -1)
			break
		}
		p := g.curr
		if g.config.debug {
			g.check_cards()
		}
		g.play_turn(p)
		if g.check_round_end() {
			break
		}
		n := if g.next >= 0 { g.next } else { g.step(p) }
		g.move_to(n)
	}
}

fn (mut g Game) wait_for_next_round() {
	g.show_next_round = true
	g.message(.tap_draw_pile)
	g.waiting_to_start = true
	g.changed()
	g.wait_reply(.next_round)
	g.waiting_to_start = false
	g.show_next_round = false
}

// ── dealing ─────────────────────────────────────────────────────────────────

fn (mut g Game) deal_hands() {
	d := g.dealer
	g.message_full(.dealing, d, -1, hand_size, CardType{}, -1)
	for _ in 0 .. hand_size {
		for k in 1 .. 5 {
			s := (d + k) % 4
			// Yin, Yang and Plague go straight into play; deal another card in their place.
			for {
				c := g.draw_from_pile()
				if c < 0 {
					break
				}
				mut p := g.players[s]
				g.add_to_hand(mut p, c)
				g.fly(c, Loc{ kind: .draw_pile }, Loc{ kind: .hand, seat: s }, g.anim_ms())
				g.wait_a_bit(60)
				if !g.activate_if_drawn(s, c) {
					break
				}
			}
		}
	}
	g.rig_opening_hand()
	if g.players.any(it.human) {
		g.wait_a_bit(1)
	}
}

// rig_opening_hand swaps the cards named in `config.rig_hand` into seat 0's hand.
fn (mut g Game) rig_opening_hand() {
	mut p := g.players[0]
	for i, key in g.config.rig_hand {
		if i >= p.hand.len {
			break
		}
		idx := g.draw_pile.filter(g.deck[it].key() == key)
		if idx.len == 0 {
			continue
		}
		c := idx[0]
		old := p.hand[i]
		remove_from(mut g.draw_pile, c)
		g.draw_pile.prepend(old)
		p.hand[i] = c
	}
	if p.human {
		p.hand.sort(a < b)
	}
}

// ── turns ───────────────────────────────────────────────────────────────────

fn (mut g Game) play_turn(s int) {
	mut p := g.players[s]
	g.next = -1
	p.drawn_this_turn = -1
	p.asked_prophet_this_turn = false
	g.drew_because_stuck = false
	g.skip_plague_draw = -1

	if !g.apocalypse && g.turn_start_effects(s) {
		return
	}
	g.computer_free_actions(s)
	if !p.active() || g.round_complete {
		return
	}

	mut played := false
	for p.active() && !g.round_complete && !g.quit {
		legal := g.legal_plays(p)
		famine := g.famine_active()
		if famine && legal.len == 0 && !played {
			g.famine_draw(s)
			continue
		}
		if played && (legal.len == 0 || !famine) {
			break
		}
		if p.human {
			g.message_full(.your_play, s, -1, 0, CardType{}, s)
		}
		action := g.decide(s, .turn) or { return }
		if action.is_free() {
			g.handle_free(s, action, true)
			continue
		}
		match action.kind {
			.play {
				c := action.card
				if c !in legal {
					g.message_full(.card_no_good, s, -1, 0, CardType{}, s)
					continue
				}
				g.play_card(s, c, false)
				// Famine: after a plain card that leaves the turn order alone, keep playing.
				if g.famine_active() && g.keeps_turn(c) && g.curr == s && g.next == g.step(s)
					&& p.active() && p.hand.len > 0 {
					played = true
					continue
				}
				break
			}
			.draw {
				if famine && legal.len > 0 {
					g.message_full(.card_no_good, s, -1, 0, CardType{}, s)
					continue
				}
				if p.drawn_this_turn >= 0 {
					continue
				}
				g.drew_because_stuck = legal.len == 0
				c := g.draw_for_turn(s)
				// Original Uno (the Apocalypse) lets you play the card you drew.
				if g.apocalypse && c >= 0 && c in g.legal_plays(p) {
					continue
				}
				break
			}
			.pass {
				if p.drawn_this_turn >= 0 {
					break
				}
				continue
			}
			.invade {
				if !g.can_invade(p, action.target) {
					continue
				}
				g.invade(s, action.target)
				break
			}
			else {}
		}
	}
	if p.active() && !g.round_complete {
		g.plague_after_turn(s)
	}
}

// keeps_turn: a card that does nothing to whose turn it is (Famine keeps you playing after one).
fn (g &Game) keeps_turn(c int) bool {
	return g.deck[c].special == .normal && g.deck[c].is_number()
}

// decide asks a player for a turn or an answer, publishing who is deciding
// so the views can offer the right moves. none: the player is not active.
fn (mut g Game) decide(s int, kind Decision) ?TurnAction {
	if !g.players[s].active() {
		return none
	}
	g.deciding = s
	g.decision = kind
	g.changed()
	action := if g.players[s].human {
		g.wait_reply(.action).action
	} else if kind == .turn {
		g.ai_take_turn(s)
	} else {
		g.ai_answer(s)
	}
	g.deciding = -1
	g.decision = .none_
	g.changed()
	return action
}

fn (mut g Game) move_to(s int) {
	if s != g.curr {
		g.curr = s
		g.changed()
		g.wait_a_bit(2)
	}
}

// draw_for_turn: one card to skip your turn (or because you cannot play).
fn (mut g Game) draw_for_turn(s int) int {
	mut p := g.players[s]
	before := p.hand.len
	n := g.draw_count(p, 1, .turn)
	if n == 0 {
		g.message_full(.skipped, s, -1, 0, CardType{}, -1)
	}
	for _ in 0 .. n {
		g.draw_one(s)
	}
	g.message_full(.draws_card, s, -1, 0, CardType{}, -1)
	mut c := -1
	if p.hand.len > before {
		c = p.hand.last()
		// People's hands are sorted: find the newest card another way.
		if p.human {
			c = g.last_drawn
		}
	}
	p.drawn_this_turn = if c >= 0 {
		c
	} else if p.hand.len > 0 {
		p.hand[0]
	} else {
		-2
	}
	return c
}

fn (mut g Game) famine_draw(s int) {
	mut p := g.players[s]
	mut n := 0
	for g.legal_plays(p).len == 0 {
		if g.draw_one(s) < 0 {
			break
		}
		n++
	}
	g.message_full(.famine_draw, s, -1, n, CardType{}, -1)
	if g.legal_plays(p).len == 0 {
		// Nothing left to draw: the turn just ends.
		g.next = g.step(s)
		p.drawn_this_turn = if p.hand.len > 0 { p.hand[0] } else { -2 }
	}
}

// ── player navigation ───────────────────────────────────────────────────────

// step_dir is the next active player after `from` in `dir`.
pub fn (g &Game) step_dir(from int, dir Direction) int {
	mut p := from
	for _ in 0 .. 4 {
		p = if dir == .clockwise { (p + 1) % 4 } else { (p + 3) % 4 }
		if g.players[p].active() {
			return p
		}
	}
	return from
}

pub fn (g &Game) step(from int) int {
	return g.step_dir(from, g.direction)
}

// before is the active player who plays immediately before `from`.
pub fn (g &Game) before(from int) int {
	return g.step_dir(from, g.direction.reversed())
}

fn (mut g Game) reverse_direction() {
	g.direction = g.direction.reversed()
}

// ── card checking ───────────────────────────────────────────────────────────

pub fn (g &Game) famine_active() bool {
	return !g.apocalypse && g.neutral.any(g.deck[it].special == .famine)
}

// matches: whether `t` may be played on the current top card (ignoring whose turn it is).
pub fn (g &Game) matches(t CardType) bool {
	if !g.has_top {
		return true
	}
	top := g.top_type
	if g.apocalypse {
		b := t.base()
		return b.face.is_wild() || b.color == g.curr_color || b.face == top.base().face
	}
	if t.face.is_wild() {
		return true
	}
	if t.special in [.fuck_you, .magic_5, .clone] {
		return true
	}
	if t.color == g.curr_color {
		return true
	}
	if t.shares_suit(top) {
		return true
	}
	return t.special != .normal && t.special == top.special
}

// banned: War says `p` may not play `c`'s color.
pub fn (g &Game) banned(p &Player, c int) bool {
	if g.apocalypse {
		return false
	}
	ban := g.banned_color(p) or { return false }
	t := g.deck[c]
	if t.special == .fuck_you || t.special == .magic_5 {
		return false
	}
	return t.color == ban
}

// legal_plays lists the cards `p` may play on their turn now.
pub fn (g &Game) legal_plays(p &Player) []int {
	cards := p.hand.filter(g.matches(g.deck[it]) && !g.banned(p, it))
	if !g.apocalypse {
		return cards
	}
	// Original Uno: Wild Draw Four only without a card of the current color.
	has_color := p.hand.any(g.deck[it].base().color == g.curr_color)
	return cards.filter(!(g.deck[it].base().face == .wild_draw_four && has_color))
}

// identical: cards that count as the same card for a jump-in.
pub fn identical(a CardType, b CardType) bool {
	if a == b {
		return true
	}
	if a.color != b.color {
		return false
	}
	if a.special == .sixty_nine && b.special == .normal && (b.face == .six || b.face == .nine) {
		return true
	}
	return b.special == .sixty_nine && a.special == .normal && (a.face == .six || a.face == .nine)
}

// ── drawing ─────────────────────────────────────────────────────────────────

pub enum DrawKind {
	turn    // drawing to skip a turn
	attack  // made to draw by an attack
	penalty // a broken rule
	plain   // Ping, Spreader, Gift, Gold Coin, card effects: never changed
}

// draw_count is how many cards `p` actually draws for `n` (the draw hierarchy).
pub fn (g &Game) draw_count(p &Player, n int, kind DrawKind) int {
	if g.apocalypse || kind == .plain {
		return n
	}
	mut k := n - g.luck_count(p) + g.virus_count(p)
	if kind == .attack && g.plague_carrier >= 0 && g.luck_count(p) == 0 {
		k++
	}
	return if k < 0 { 0 } else { k }
}

// force_draw makes `s` draw `n` cards (after the draw hierarchy); returns how many were drawn.
fn (mut g Game) force_draw(s int, n int, kind DrawKind) int {
	k := g.draw_count(g.players[s], n, kind)
	if k <= 0 {
		return 0
	}
	g.message_full(.drawing, s, -1, k, CardType{}, -1)
	mut drawn := 0
	for _ in 0 .. k {
		if g.draw_one(s) < 0 {
			break
		}
		drawn++
		g.wait_a_bit(15)
	}
	g.wait_a_bit(2)
	return drawn
}

// draw_one draws one card into a hand, putting Yin, Yang and Plague straight into play.
fn (mut g Game) draw_one(s int) int {
	c := g.draw_from_pile()
	if c < 0 {
		g.message(.discard_empty)
		return -1
	}
	mut p := g.players[s]
	g.add_to_hand(mut p, c)
	g.last_drawn = c
	p.called_uno = false
	g.fly(c, Loc{ kind: .draw_pile }, Loc{ kind: .hand, seat: s }, g.anim_ms())
	g.activate_if_drawn(s, c)
	return c
}

fn (mut g Game) draw_from_pile() int {
	if g.draw_pile.len == 0 {
		g.rollover_discard_pile()
	}
	if g.draw_pile.len == 0 {
		return -1
	}
	return g.draw_pile.pop()
}

fn (mut g Game) rollover_discard_pile() {
	if g.discard_pile.len <= 1 {
		return
	}
	top := g.discard_pile.pop()
	mut rest := g.discard_pile.clone()
	g.discard_pile = [top]
	g.message_full(.shuffling_discard, -1, -1, rest.len, CardType{}, -1)
	g.shuffle(mut rest)
	g.draw_pile << rest
	g.changed()
}

// ── UNO ─────────────────────────────────────────────────────────────────────

// after_play_uno: `s` went down to one card by playing: computers may forget to call, and may get caught.
fn (mut g Game) after_play_uno(s int) {
	p := g.players[s]
	if p.hand.len != 1 || p.called_uno {
		return
	}
	if p.human && g.config.auto_uno {
		g.call_uno(s)
		return
	}
	if !p.human && g.rndf() < g.remember_uno_chance(s) {
		g.call_uno(s)
		return
	}
	// Somebody may notice.
	mut order := [0, 1, 2, 3]
	g.shuffle(mut order)
	for q in order {
		qp := g.players[q]
		if q == s || !qp.active() || qp.human {
			continue
		}
		if g.rndf() < g.catch_chance(q) {
			g.catch_uno(q, s)
			return
		}
	}
}

fn (g &Game) remember_uno_chance(s int) f32 {
	return match g.players[s].skill {
		0 { 0.7 }
		1 { 0.9 }
		else { 0.98 }
	}
}

fn (g &Game) catch_chance(s int) f32 {
	return match g.players[s].skill {
		0 { 0.15 }
		1 { 0.3 }
		else { 0.5 }
	}
}

fn (mut g Game) call_uno(s int) {
	g.players[s].called_uno = true
	g.message_full(.calls_uno, s, -1, 0, CardType{}, -1)
}

fn (mut g Game) catch_uno(caller int, caught int) {
	g.message_full(.caught_no_uno, caught, caller, 0, CardType{}, -1)
	g.force_draw(caught, 2, .penalty)
}

// uno_button: call, catch, or a false call.
fn (mut g Game) uno_button(s int) {
	p := g.players[s]
	if p.hand.len <= 2 && !p.called_uno {
		g.call_uno(s)
		return
	}
	for q in g.players {
		if q.seat != s && q.active() && q.hand.len == 1 && !q.called_uno {
			g.catch_uno(s, q.seat)
			return
		}
	}
	if !(p.hand.len <= 2 && p.called_uno) {
		g.message_full(.false_uno, s, -1, 0, CardType{}, -1)
		g.force_draw(s, 2, .penalty)
	}
}

// ── free actions ────────────────────────────────────────────────────────────

// drain_free: free actions from people who are not deciding wait here for the next pause between plays.
fn (mut g Game) drain_free() {
	for g.free_queue.len > 0 && !g.round_complete {
		r := g.free_queue[0]
		g.free_queue.delete(0)
		if g.players[r.seat].active() {
			g.handle_free(r.seat, r.action, false)
		}
	}
}

fn (mut g Game) handle_free(s int, a TurnAction, on_turn bool) {
	p := g.players[s]
	match a.kind {
		.call_uno {
			g.uno_button(s)
		}
		.accuse {
			if g.can_accuse(p, a.target) {
				g.accuse(s, a.target)
			}
		}
		.ask_prophet {
			if on_turn && g.can_ask_prophet(p) {
				g.ask_prophet(s, a.about)
			}
		}
		.change_color {
			if on_turn && g.can_change_color(p) && a.color != .wild {
				g.curr_color = a.color
				g.message_full(.color_change, s, -1, 0, CardType{}, -1)
				g.changed()
			}
		}
		else {}
	}
	g.check_round_end()
}

pub fn (g &Game) can_accuse(p &Player, target int) bool {
	return g.round_is_active() && !g.apocalypse && p.active() && target != p.seat && target >= 0
		&& g.players[target].active()
}

pub fn (g &Game) can_ask_prophet(p &Player) bool {
	if g.prophet < 0 {
		return false
	}
	pr := g.players[g.prophet]
	return !g.apocalypse && pr.seat != p.seat && pr.active() && g.prophet_target >= 0
		&& g.prophet_target != p.seat && !p.asked_prophet_this_turn
}

pub fn (g &Game) is_conqueror(p &Player) bool {
	if g.apocalypse || !g.has_field(p, .conquest) {
		return false
	}
	others := g.players.filter(it.seat != p.seat && it.active())
	return others.len > 0 && others.all(it.seat in p.conquered)
}

pub fn (g &Game) can_change_color(p &Player) bool {
	return g.is_conqueror(p) && p.hand.len != 1
}

pub fn (g &Game) invade_targets(p &Player) []int {
	if g.apocalypse || !g.has_field(p, .conquest) || !p.hand.any(g.deck[it].is_number()) {
		return []
	}
	mut out := []int{}
	for q in g.players {
		if q.seat != p.seat && q.active() && q.seat !in p.conquered {
			out << q.seat
		}
	}
	return out
}

pub fn (g &Game) can_invade(p &Player, target int) bool {
	return target in g.invade_targets(p)
}

// computer_free_actions: computers call a late UNO, catch others and make
// accusations at the start of their turn.
fn (mut g Game) computer_free_actions(s int) {
	p := g.players[s]
	if p.human {
		return
	}
	if p.hand.len == 1 && !p.called_uno && g.rndf() < g.remember_uno_chance(s) {
		g.call_uno(s)
	}
	for q in g.players {
		if q.seat != s && q.active() && q.hand.len == 1 && !q.called_uno {
			if g.rndf() < g.catch_chance(s) {
				g.catch_uno(s, q.seat)
			}
			break
		}
	}
	target := g.ai_accusation(s)
	if target >= 0 && g.can_accuse(p, target) {
		g.accuse(s, target)
	}
	if g.can_ask_prophet(p) {
		if about := g.ai_prophet_question(s) {
			g.ask_prophet(s, about)
		}
	}
}

// ── jump-ins ────────────────────────────────────────────────────────────────

struct JumpResult {
	seat int
	card int
}

// jump_in opens a jump-in window on `played` (just played by `by`). Returns
// who jumped in and with what. Wrong jump-ins are punished here.
fn (mut g Game) jump_in(played CardType, by int) ?JumpResult {
	if g.apocalypse || g.round_complete {
		return none
	}
	mut eligible := map[int][]int{}
	for p in g.players {
		if p.active() && p.seat != by && p.seat !in g.last_skipped {
			eligible[p.seat] = p.hand.filter(identical(g.deck[it], played) && !g.banned(p, it))
		}
	}
	r := g.reaction_window(played, eligible)?
	g.message_full(.jumped_in, r.seat, -1, 0, g.deck[r.card], -1)
	return r
}

// reaction_window gives eligible players a chance to play one of their listed
// cards out of turn. People get `jump_in_ms`; computers answer at a random
// moment within it. Returns the first to act.
fn (mut g Game) reaction_window(on CardType, eligible_all map[int][]int) ?JumpResult {
	mut eligible := map[int][]int{}
	for s, cards in eligible_all {
		if g.players[s].active() && cards.len > 0 {
			eligible[s] = cards
		}
	}
	if eligible.len == 0 {
		return none
	}
	mut humans := []int{}
	for s, _ in eligible {
		if g.players[s].human {
			humans << s
		}
	}
	window_ms := if g.config.pacing && humans.len > 0 && !g.fast_forward {
		g.config.jump_in_ms
	} else {
		0
	}
	mut best_seat := -1
	mut best_card := -1
	mut best_delay := 0
	for s, cards in eligible {
		if g.players[s].human {
			continue
		}
		mut d := g.ai_jump_in_delay(s, cards[0], window_ms) or { continue }
		if d < 0 {
			d = 0
		}
		if d > window_ms {
			d = window_ms
		}
		if best_seat < 0 || d < best_delay {
			best_seat = s
			best_card = cards[0]
			best_delay = d
		}
	}
	mut rs := best_seat
	mut rc := best_card
	if humans.len > 0 && window_ms > 0 {
		mut human_eligible := map[int][]int{}
		for h in humans {
			human_eligible[h] = eligible[h]
			g.message_full(.jump_in_now, h, -1, 0, on, h)
		}
		wait := if best_seat >= 0 { best_delay } else { window_ms }
		g.jump_window = JumpWindow{
			on:       on
			eligible: human_eligible
			until:    time.now().unix_milli() + wait
		}
		g.changed()
		reply := g.wait_reply_timeout(.jump, wait)
		w := g.jump_window or { JumpWindow{} }
		g.jump_window = none
		g.changed()
		for s in w.wrong {
			g.message_full(.wrong_jump_in, s, -1, 0, CardType{}, -1)
			g.force_draw(s, 2, .penalty)
		}
		if r := reply {
			rs = r.seat
			rc = r.card
		}
	}
	if rs < 0 {
		return none
	}
	if !g.players[rs].active() || rc !in g.players[rs].hand {
		return none
	}
	return JumpResult{rs, rc}
}

// ── round end ───────────────────────────────────────────────────────────────

// check_round_end ends the round if it is decided. Returns true if it is over.
fn (mut g Game) check_round_end() bool {
	if g.round_complete {
		return true
	}
	// Anyone left with no cards is out.
	for i in 0 .. 4 {
		mut p := g.players[i]
		if p.active() && p.hand.len == 0 && !g.has_attack() {
			if p.emptied_without_uno {
				// You must call UNO or you cannot win.
				p.emptied_without_uno = false
				g.message_full(.cannot_win_no_uno, i, -1, 0, CardType{}, -1)
				g.force_draw(i, 2, .penalty)
				continue
			}
			if !g.config.elimination {
				g.finish_round(i, -1)
				return true
			}
			g.set_status(i, .finished)
			g.message_full(.player_out, i, -1, 0, CardType{}, -1)
		}
	}
	left := g.active_players()
	if left.len <= 1 {
		first := if left.len > 0 { left[0].seat } else { -1 }
		if g.config.elimination {
			g.finish_round(-1, first)
		} else {
			g.finish_round(first, -1)
		}
		return true
	}
	return false
}

fn (mut g Game) set_status(s int, st Status) {
	mut p := g.players[s]
	p.status = st
	if p.teammate >= 0 && g.players[p.teammate].status == .teamed {
		g.players[p.teammate].status = st
	}
	if p.human && !g.any_human_active() && g.round_is_active() {
		g.show_fast_forward = true
	}
	g.changed()
}

fn (mut g Game) finish_round(winner int, loser int) {
	g.round_complete = true
	g.fast_forward = false
	g.show_fast_forward = false
	g.show_indicator = false
	if winner >= 0 {
		mut w := g.players[winner]
		w.wins++
		if w.teammate >= 0 {
			g.players[w.teammate].wins++
		}
		g.round_winner = winner
		g.dealer = winner
		g.message_full(.round_winner, winner, -1, 0, CardType{}, -1)
	} else if loser >= 0 {
		mut l := g.players[loser]
		l.losses++
		if l.teammate >= 0 {
			g.players[l.teammate].losses++
		}
		g.round_loser = loser
		g.dealer = loser
		g.message_full(.round_loser, loser, -1, 0, CardType{}, -1)
	} else {
		g.message(.round_no_winner)
	}
	for mut p in g.players {
		p.face_up = true
		p.hand.sort(a < b)
	}
	g.changed()
}

// ── pacing ──────────────────────────────────────────────────────────────────

// delay_ms is the base delay between actions, from the game-speed setting.
pub fn (g &Game) delay_ms() int {
	if g.fast_forward {
		return 0
	}
	if !g.any_human_active() {
		return 250
	}
	return match g.config.pause_length {
		0 { 500 }
		1 { 900 }
		2 { 1400 }
		3 { 2200 }
		else { 3200 }
	}
}

pub fn (g &Game) anim_ms() int {
	return if g.config.pacing { g.delay_ms() / 4 } else { 0 }
}

pub fn (mut g Game) wait_a_bit(div int) {
	if !g.config.pacing {
		return
	}
	g.sleep_ms(g.delay_ms() / div)
}

// sleep_ms waits without holding the lock.
fn (mut g Game) sleep_ms(ms int) {
	if ms <= 0 || g.quit {
		g.check_quit()
		return
	}
	g.mu.unlock()
	mut left := ms
	for left > 0 && !g.quit && !g.fast_forward {
		st := if left < 20 { left } else { 20 }
		time.sleep(st * time.millisecond)
		left -= st
	}
	g.mu.lock()
	g.check_quit()
}

// check_quit parks the engine thread for good once the game is abandoned.
fn (mut g Game) check_quit() {
	if g.quit {
		g.finished_thread = true
		g.mu.unlock()
		for {
			time.sleep(1000 * time.hour)
		}
	}
}

// wait_reply blocks (without the lock) until the UI sends a reply of `kind`.
fn (mut g Game) wait_reply(kind Await) Reply {
	g.awaiting = kind
	g.changed()
	for {
		g.mu.unlock()
		r := <-g.inbox
		g.mu.lock()
		g.check_quit()
		if r.kind == kind {
			g.awaiting = .none_
			g.changed()
			return r
		}
	}
	return Reply{}
}

fn (mut g Game) wait_reply_timeout(kind Await, ms int) ?Reply {
	g.awaiting = kind
	deadline := time.now().unix_milli() + ms
	for {
		left := deadline - time.now().unix_milli()
		if left <= 0 || g.fast_forward {
			break
		}
		g.mu.unlock()
		mut got := Reply{}
		mut ok := false
		select {
			r := <-g.inbox {
				got = r
				ok = true
			}
			left * time.millisecond {
			}
		}
		g.mu.lock()
		g.check_quit()
		if ok && got.kind == kind {
			g.awaiting = .none_
			return got
		}
	}
	g.awaiting = .none_
	return none
}

// ── UI input (call with `mu` held) ──────────────────────────────────────────

fn (mut g Game) send(r Reply) {
	g.awaiting = .none_
	g.inbox <- r
}

// draw_pile_clicked: draw a card, or start the next round.
pub fn (mut g Game) draw_pile_clicked(s int) {
	if g.awaiting == .next_round {
		g.request_next_round()
		return
	}
	if g.deciding == s && g.decision == .turn && g.awaiting == .action {
		g.send(Reply{ kind: .action, action: act_draw })
	}
}

pub fn (mut g Game) request_next_round() {
	if g.awaiting == .next_round {
		g.send(Reply{ kind: .next_round })
	}
}

// human_pass: "Take it" when answering; "end turn" after drawing under Apocalypse rules.
pub fn (mut g Game) human_pass(s int) {
	if g.deciding == s && g.awaiting == .action {
		g.send(Reply{ kind: .action, action: act_pass })
	}
}

// can_play_now: whether clicking `c` now would do something (for highlighting).
pub fn (g &Game) can_play_now(s int, c int) bool {
	p := g.players[s]
	if !g.round_is_active() || c !in p.hand {
		return false
	}
	if w := g.jump_window {
		return c in (w.eligible[s] or { []int{} })
	}
	if g.deciding != s || g.awaiting != .action {
		return false
	}
	return match g.decision {
		.turn { c in g.legal_plays(p) }
		.answer { g.has_attack() && c in g.answers(p, g.attack) }
		.none_ { false }
	}
}

// human_play: `s` clicks one of their cards.
pub fn (mut g Game) human_play(s int, c int) {
	p := g.players[s]
	if !g.round_is_active() || c !in p.hand {
		return
	}
	if mut w := g.jump_window {
		if mine := w.eligible[s] {
			if g.awaiting == .jump && c in mine {
				g.send(Reply{ kind: .jump, seat: s, card: c })
			} else if s !in w.wrong {
				w.wrong << s
				g.jump_window = w
			}
			return
		}
	}
	if g.deciding != s || g.awaiting != .action {
		return
	}
	if g.can_play_now(s, c) {
		g.send(Reply{ kind: .action, action: act_play(c) })
	} else {
		g.message_full(.card_no_good, s, -1, 0, CardType{}, s)
	}
}

// human_action: a free action (UNO, accuse, ask the Prophet, change color) or an
// invasion. If `s` is the one deciding it is handled at once; UNO and
// accusations from anyone else wait for the next pause between plays.
pub fn (mut g Game) human_action(s int, a TurnAction) {
	if !g.round_is_active() {
		return
	}
	if g.deciding == s && g.awaiting == .action
		&& (a.is_free() || (a.kind == .invade && g.decision == .turn)) {
		g.send(Reply{ kind: .action, action: a })
	} else if a.kind == .call_uno || a.kind == .accuse {
		g.free_queue << Reply{
			kind:   .action
			action: a
			seat:   s
		}
	}
}

// submit_color answers the open color prompt, if it belongs to `s`.
pub fn (mut g Game) submit_color(s int, c CardColor) {
	if g.prompt_seat == s && g.awaiting == .color && c != .wild {
		g.send(Reply{ kind: .color, color: c })
	}
}

pub fn (mut g Game) submit_victim(s int, victim int) {
	p := g.pending_prompt
	if g.prompt_seat == s && g.awaiting == .victim && p.kind == .victim
		&& (victim in p.seats || (victim < 0 && p.optional)) {
		g.send(Reply{ kind: .victim, seat: victim })
	}
}

pub fn (mut g Game) submit_card(s int, card int) {
	p := g.pending_prompt
	if g.prompt_seat == s && g.awaiting == .card && p.kind == .card
		&& (card in p.cards || (card < 0 && p.optional)) {
		g.send(Reply{ kind: .card, card: card })
	}
}

pub fn (mut g Game) start_fast_forward() {
	g.fast_forward = true
	g.show_fast_forward = false
	g.changed()
}

// abandon stops the engine thread at its next wait. Call with `mu` held.
pub fn (mut g Game) abandon() {
	g.quit = true
	g.inbox.try_push(Reply{})
}

// ── internal helpers ────────────────────────────────────────────────────────

fn (mut g Game) begin_prompt(p Prompt, s int) {
	g.pending_prompt = p
	g.prompt_seat = s
	g.changed()
}

fn (mut g Game) end_prompt() {
	g.pending_prompt = Prompt{}
	g.prompt_seat = -1
	g.changed()
}

fn (mut g Game) fly(c int, from Loc, to Loc, ms int) {
	if g.fast_forward || !g.config.pacing {
		return
	}
	g.flies << Fly{c, from, to, ms}
	if g.flies.len > 200 {
		g.flies.delete(0)
	}
}

fn (mut g Game) changed() {
	g.version++
}

fn (mut g Game) message(kind Msg) {
	g.message_full(kind, -1, -1, 0, CardType{}, -1)
}

fn (mut g Game) message_full(kind Msg, seat int, other int, n int, card CardType, to int) {
	text := format_message(kind, g.seat_name(seat), g.seat_name(other), n, card.name())
	g.log << GameMessage{
		kind:  kind
		seat:  seat
		other: other
		n:     n
		card:  card
		to:    to
		text:  text
	}
	if g.log.len > 300 {
		g.log.delete(0)
	}
	g.changed()
}

// play_rounds plays `n` complete rounds without a UI (tests, simulations).
// Every seat must be a computer.
pub fn (mut g Game) play_rounds(n int) {
	g.mu.lock()
	if g.round_number == 0 {
		g.dealer = g.rnd(4)
	}
	for _ in 0 .. n {
		g.start_round()
		g.run_round()
	}
	g.mu.unlock()
}

// card_count counts every card on the table, for consistency checks.
pub fn (g &Game) all_cards() []int {
	mut all := []int{}
	all << g.draw_pile
	all << g.discard_pile
	all << g.neutral
	for rp in g.recycle_piles {
		all << rp.pile
	}
	for p in g.players {
		all << p.hand
		for c in p.field {
			all << c
		}
	}
	if g.has_attack() {
		all << g.attack.pile
	}
	return all
}

// check_cards panics, with the recent log, if a card is lost or in two places.
pub fn (g &Game) check_cards() {
	mut seen := []int{len: g.deck.len}
	for c in g.all_cards() {
		seen[c]++
	}
	mut bad := []string{}
	for c, n in seen {
		if n != 1 {
			mut where := []string{}
			if c in g.draw_pile {
				where << 'draw'
			}
			if c in g.discard_pile {
				where << 'discard'
			}
			if c in g.neutral {
				where << 'neutral'
			}
			for p in g.players {
				if c in p.hand {
					where << '${p.name} hand'
				}
				if c in p.field {
					where << '${p.name} field'
				}
			}
			bad << '${g.deck[c].key()} x${n} ${where}'
		}
	}
	if bad.len > 0 {
		start := if g.log.len > 40 { g.log.len - 40 } else { 0 }
		for m in g.log[start..] {
			eprintln(m.text)
		}
		panic('cards: ${bad}')
	}
}
