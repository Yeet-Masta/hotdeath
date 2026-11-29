module engine

// Card effects. See docs/RULES.md for how each rule of the Constitution is
// read. Every effect leaves `next` set to whoever plays next.

// ── piles ───────────────────────────────────────────────────────────────────

// put_on_pile puts a played card on top of the recycle pile if one is open, else the discard pile.
fn (mut g Game) put_on_pile(c int, from int) {
	if g.recycle_piles.len > 0 {
		g.recycle_piles[g.recycle_piles.len - 1].pile << c
	} else {
		g.discard_pile << c
	}
	from_loc := if from >= 0 { Loc{ kind: .hand, seat: from } } else { Loc{ kind: .draw_pile } }
	g.fly(c, from_loc, Loc{ kind: .discard }, g.anim_ms())
	g.changed()
	g.wait_a_bit(2)
}

fn (mut g Game) note_emptied(s int) {
	mut p := g.players[s]
	if p.hand.len == 0 && !p.called_uno {
		p.emptied_without_uno = true
	}
}

fn (mut g Game) choose_color_for(s int) {
	g.curr_color = g.choose_color(s)
	g.show_indicator = true
	g.changed()
}

fn (g &Game) others(s int) []int {
	mut out := []int{}
	for p in g.players {
		if p.seat != s && p.active() {
			out << p.seat
		}
	}
	return out
}

// pick: `forced` (Clone) or the player's choice among the other active players.
fn (mut g Game) pick(s int, reason Reason, forced int) int {
	if forced >= 0 {
		return forced
	}
	options := g.others(s)
	if options.len == 0 {
		return -1
	}
	v := g.choose_victim(s, reason, options, false)
	return if v >= 0 { v } else { options[0] }
}

fn opens_attack(t CardType, elimination bool) bool {
	return match t.special {
		.normal { t.face == .draw_two || t.face == .wild_draw_four }
		.backstab, .harvester, .hot_death, .delayed_blast, .taste_the_rainbow, .mystery_draw {
			true
		}
		.quitter { !elimination }
		else { false }
	}
}

// activates_as_last_card: "Ending on a special card will not activate",
// except attacks, and Gold Coin is still flipped.
fn activates_as_last_card(t CardType) bool {
	return t.special == .normal || (t.category() == .attack && t.special != .mad)
		|| t.special == .gold_coin
}

// ── playing a card ──────────────────────────────────────────────────────────

// play_card: `s` plays `c` on their turn (or as a jump-in).
fn (mut g Game) play_card(s int, c int, jumping bool) {
	mut p := g.players[s]
	t := g.deck[c]
	p.remove_card(c)
	g.note_emptied(s)
	g.last_skipped = []
	if !jumping {
		g.message_full(.plays, s, -1, 0, t, -1)
	}
	prev_top := g.top_type
	prev_has_top := g.has_top
	prev_color := g.curr_color
	last := p.hand.len == 0
	activates := g.apocalypse || g.config.elimination || !last || activates_as_last_card(t)
	to_field := !g.apocalypse && activates && t.category() == .field
	g.top_type = t
	g.has_top = true
	if t.color != .wild {
		g.curr_color = t.color
	}
	if !to_field {
		g.put_on_pile(c, s)
	}
	if p.hand.len == 1 {
		g.after_play_uno(s)
	}

	if g.apocalypse {
		g.base_effect(s, t)
		return
	}

	// Attacks: an identical card jumping in replaces this one (the stack restarts at it).
	if activates && opens_attack(t, g.config.elimination) {
		if j := g.jump_in(t, s) {
			if t.face.is_wild() {
				g.choose_color_for(s)
			}
			g.move_to(j.seat)
			g.play_card(j.seat, j.card, true)
			return
		}
	}

	if activates {
		g.effect(s, c, t, prev_top, prev_has_top, prev_color, -1)
	} else {
		if t.face.is_wild() {
			g.choose_color_for(s)
		}
		g.next = g.step(s)
	}
	g.show_indicator = true

	// The Plague carrier jumping in puts the Plague on top of their card.
	if jumping && g.plague_carrier == s {
		g.end_plague(s)
	}

	if !opens_attack(t, g.config.elimination) && !g.round_complete && s !in g.last_skipped {
		if j := g.jump_in(t, s) {
			g.move_to(j.seat)
			g.play_card(j.seat, j.card, true)
		}
	}
}

// base_effect: the Apocalypse: every card is its base card, original Uno rules.
fn (mut g Game) base_effect(s int, t CardType) {
	b := t.base()
	match b.face {
		.skip {
			g.skip(s, 1)
		}
		.reverse {
			g.reverse_direction()
			g.next = if g.duel() { s } else { g.step(s) }
		}
		.draw_two {
			v := g.step(s)
			g.message_full(.takes_attack, v, -1, 2, b, -1)
			g.force_draw(v, 2, .attack)
			g.next = g.step(v)
		}
		.wild {
			g.choose_color_for(s)
			g.next = g.step(s)
		}
		.wild_draw_four {
			g.choose_color_for(s)
			v := g.step(s)
			g.message_full(.takes_attack, v, -1, 4, b, -1)
			g.force_draw(v, 4, .attack)
			g.next = g.step(v)
		}
		else {
			g.next = g.step(s)
		}
	}
	g.show_indicator = true
}

fn (mut g Game) draw_attack(s int, t CardType, amount int, family StackFamily, victim int, unblockable bool) &Attack {
	return new_attack(.draw, t, -1, amount * g.team_factor(s, t), family, s, victim,
		false, unblockable)
}

fn (mut g Game) color_or_clone(s int, cloning bool, prev_color CardColor) {
	if cloning && prev_color != .wild {
		g.curr_color = prev_color
	} else {
		g.choose_color_for(s)
	}
}

// effect is the effect of `t` played by `s`. `c` is the physical card, or -1
// when Clone repeats an effect; then `forced` is the player it is aimed at.
fn (mut g Game) effect(s int, c int, t CardType, prev_top CardType, prev_has_top bool, prev_color CardColor, forced int) {
	cloning := c < 0
	g.next = g.step(s)
	target := if forced >= 0 { forced } else { g.step(s) }
	match t.special {
		.normal {
			match t.face {
				.skip {
					g.skip(s, 1)
				}
				.reverse {
					g.reverse_card(s, t, !cloning, false)
				}
				.draw_two {
					mut a := g.draw_attack(s, t, 2, .two, target, false)
					g.launch(mut a)
				}
				.wild {
					g.color_or_clone(s, cloning, prev_color)
				}
				.wild_draw_four {
					g.color_or_clone(s, cloning, prev_color)
					mut a := g.draw_attack(s, t, 4, .four, target, false)
					g.launch(mut a)
				}
				else {}
			}
		}
		.sixty_nine, .aids, .dodge, .ftpip, .magic_5, .penn_state {}
		.holy_defender {
			g.remove_horseman(s)
		}
		.fuck_you {
			g.reverse_card(s, t, false, false)
		}
		.backstab {
			g.backstab(s, t, !cloning)
		}
		.blue_shield, .luck, .conquest, .yin, .yang, .plague {
			if c >= 0 {
				g.to_field(s, c, s)
			}
		}
		.prophet {
			if c >= 0 {
				g.to_field(s, c, s)
				g.prophet_look(s)
			}
		}
		.famine, .war {
			if c >= 0 {
				g.to_neutral(c, s)
			}
		}
		.death {
			if c >= 0 {
				v := g.pick(s, .death, forced)
				if v < 0 {
					g.discard_pile.prepend(c)
				} else {
					g.to_field(v, c, s)
					g.death_flip(v, -1)
				}
			}
		}
		.virus {
			if c >= 0 {
				v := g.pick(s, .virus, forced)
				if v < 0 {
					g.discard_pile.prepend(c)
				} else {
					mut a := new_attack(.virus, t, c, 0, .none_, s, v, true, false)
					g.launch(mut a)
				}
			}
		}
		.clone {
			g.clone(s, prev_top, prev_has_top, prev_color)
		}
		.communism {
			g.communism(s)
		}
		.cure {
			g.cure(s)
		}
		.delayed_blast {
			g.color_or_clone(s, cloning, prev_color)
			mut v := target
			if !g.duel() && forced < 0 {
				g.last_skipped << v
				g.message_full(.skipped, v, -1, 0, CardType{}, -1)
				v = g.step(v)
			}
			mut a := g.draw_attack(s, t, 4, .four, v, false)
			g.launch(mut a)
		}
		.double_skip {
			g.skip(s, if g.duel() { 1 } else { 2 })
		}
		.gift {
			g.gift(s, forced)
		}
		.glasnost {
			v := g.pick(s, .glasnost, forced)
			if v >= 0 {
				mut a := new_attack(.glasnost, t, -1, 0, .none_, s, v, true, false)
				g.launch(mut a)
			}
		}
		.gold_coin {
			g.gold_coin(s, forced)
		}
		.harvester {
			g.color_or_clone(s, cloning, prev_color)
			mut a := g.draw_attack(s, t, 4, .four, target, true)
			g.launch(mut a)
		}
		.hot_death {
			g.color_or_clone(s, cloning, prev_color)
			mut a := g.draw_attack(s, t, 8, .four, target, false)
			g.launch(mut a)
		}
		.i_dont_like_these {
			g.i_dont_like_these(s)
		}
		.mad {
			v := g.pick(s, .mad, forced)
			if v >= 0 {
				g.remove_player(s, s, .mad)
				g.remove_player(v, s, .mad)
			}
		}
		.martyr {
			g.martyr(s, forced)
		}
		.mystery_draw {
			g.color_or_clone(s, cloning, prev_color)
			mut n := 0
			if cloning {
				n = g.last_mystery_amount
			} else if prev_has_top {
				n = prev_top.number() or { 0 }
			}
			if n > 0 {
				if !cloning {
					g.last_mystery_amount = n
				}
				mut a := g.draw_attack(s, t, n, .none_, target, false)
				g.launch(mut a)
			}
		}
		.necromancer {
			g.necromancer(s)
		}
		.ping {
			v := g.pick(s, .ping, forced)
			if v >= 0 {
				mut a := new_attack(.ping, t, -1, 1, .none_, s, v, true, false)
				g.launch(mut a)
			}
		}
		.quitter {
			if g.config.elimination {
				g.remove_player(s, s, .quitter)
			} else {
				mut a := new_attack(.quit, t, -1, 0, .none_, s, target, false, false)
				g.launch(mut a)
			}
		}
		.recycler {
			if cloning {
				g.reverse_direction()
			} else {
				g.reverse_card(s, t, true, false)
			}
			g.recycle_piles << RecyclePile{
				owner: s
			}
			g.message_full(.recycling, s, -1, 0, CardType{}, -1)
			if !g.has_attack() && g.next == s && !g.duel() {
				g.next = g.step(s)
			}
		}
		.reverse_skip {
			if !g.reverse_card(s, t, !cloning, true) {
				g.skip(s, 1)
			}
		}
		.spreader {
			g.spreader(s)
		}
		.swap {
			other := if forced >= 0 { forced } else { g.before(s) }
			g.swap_hands(s, other)
			g.reverse_card(s, t, !cloning, false)
		}
		.taste_the_rainbow {
			g.color_or_clone(s, cloning, prev_color)
			mut a := new_attack(.rainbow, t, -1, 0, .none_, s, target, false, false)
			g.launch(mut a)
		}
		.chosen_one {
			g.chosen_one(s)
		}
		.flood {
			g.flood(s)
		}
	}
	g.changed()
}

fn (mut g Game) skip(s int, k int) {
	mut q := s
	for _ in 0 .. k {
		q = g.step(q)
		g.last_skipped << q
		g.message_full(.skipped, q, -1, 0, CardType{}, -1)
	}
	g.next = g.step(q)
}

// reverse_card reverses play. A reverse card also empties an open recycle pile
// onto the new next player. Returns true if that happened (and `next` is set).
fn (mut g Game) reverse_card(s int, t CardType, is_reverse_card bool, skip_after bool) bool {
	g.reverse_direction()
	g.message(.direction)
	if is_reverse_card && g.dump_recycle(s, t, 0, .none_) {
		return true
	}
	if !skip_after {
		g.next = if g.duel() { s } else { g.step(s) }
	}
	return false
}

fn (mut g Game) backstab(s int, t CardType, is_reverse_card bool) {
	g.reverse_direction()
	if is_reverse_card && g.dump_recycle(s, t, 2 * g.team_factor(s, t), .two) {
		return
	}
	mut a := g.draw_attack(s, t, 2, .two, g.step(s), false)
	g.launch(mut a)
}

// dump_recycle ends the innermost recycle pile: the new next player draws it (plus `extra`).
fn (mut g Game) dump_recycle(s int, t CardType, extra int, family StackFamily) bool {
	if g.recycle_piles.len == 0 {
		return false
	}
	rp := g.recycle_piles.pop()
	mut cards := rp.pile.clone()
	// The reverse card itself stays in play, on the pile below.
	if cards.len > 0 && g.deck[cards.last()] == t {
		top := cards.pop()
		if g.recycle_piles.len > 0 {
			g.recycle_piles[g.recycle_piles.len - 1].pile << top
		} else {
			g.discard_pile << top
		}
	}
	victim := g.step(s)
	mut a := new_attack(.draw, t, -1, extra, family, rp.owner, victim, false, true)
	a.pile = cards
	g.launch(mut a)
	return true
}

fn (mut g Game) clone(s int, prev_top CardType, prev_has_top bool, prev_color CardColor) {
	if !prev_has_top {
		return
	}
	sp := prev_top.special
	if sp == .clone || sp == .communism || prev_top.category() == .field {
		return
	}
	g.message_full(.clone, -1, -1, 0, prev_top, -1)
	if prev_top.face.is_wild() && prev_color != .wild {
		g.curr_color = prev_color
	}
	g.effect(s, -1, prev_top, CardType{}, false, prev_color, g.step(s))
}

// ── field cards ─────────────────────────────────────────────────────────────

// to_field puts `c` in front of `owner`.
fn (mut g Game) to_field(owner int, c int, from int) {
	mut op := g.players[owner]
	op.remove_card(c)
	op.field << c
	from_loc := if from >= 0 { Loc{ kind: .hand, seat: from } } else { Loc{ kind: .draw_pile } }
	g.fly(c, from_loc, Loc{ kind: .field, seat: owner }, g.anim_ms())
	g.message_full(.field_active, owner, -1, 0, g.deck[c], -1)
	g.wait_a_bit(2)
	match g.deck[c].special {
		.plague {
			if g.plague_carrier < 0 {
				g.plague_carrier = owner
			}
		}
		.yin, .yang {
			g.team_up(owner)
		}
		else {}
	}
	g.check_apocalypse()
	g.changed()
}

fn (mut g Game) to_neutral(c int, from int) {
	g.neutral << c
	from_loc := if from >= 0 { Loc{ kind: .hand, seat: from } } else { Loc{ kind: .draw_pile } }
	g.fly(c, from_loc, Loc{ kind: .neutral }, g.anim_ms())
	g.message_full(.field_active, -1, -1, 0, g.deck[c], -1)
	g.wait_a_bit(2)
	if g.deck[c].special == .war {
		g.war()
	}
	g.check_apocalypse()
	g.changed()
}

// activate_if_drawn: Yin, Yang and Plague come into play the moment they are drawn.
fn (mut g Game) activate_if_drawn(s int, c int) bool {
	sp := g.deck[c].special
	if sp == .normal || g.apocalypse || !sp.activates_when_drawn() {
		return false
	}
	if sp == .plague && g.plague_carrier >= 0 {
		return false
	}
	g.to_field(s, c, s)
	return true
}

// team_up: Yin and Yang with different players: the one with more cards joins the other.
fn (mut g Game) team_up(s int) {
	p := g.players[s]
	other := if g.has_field(p, .yin) { Special.yang } else { Special.yin }
	mut q := -1
	for x in g.players {
		if x.seat != s && x.active() && g.has_field(x, other) {
			q = x.seat
			break
		}
	}
	if q < 0 || p.teammate >= 0 || g.players[q].teammate >= 0 {
		return
	}
	keep, drop := if g.players[q].hand.len > p.hand.len { s, q } else { q, s }
	mut dp := g.players[drop]
	for c in dp.take_all() {
		g.discard_pile.prepend(c)
	}
	g.players[keep].teammate = drop
	dp.teammate = keep
	dp.status = .teamed
	if g.plague_carrier == drop {
		g.end_plague(drop)
	}
	g.message_full(.team_up, keep, drop, 0, CardType{}, -1)
	g.changed()
}

fn (mut g Game) check_apocalypse() {
	if g.apocalypse {
		return
	}
	mut in_play := []Special{}
	for p in g.players {
		for c in g.active_field(p) {
			in_play << g.deck[c].special
		}
	}
	for c in g.neutral {
		in_play << g.deck[c].special
	}
	if [Special.death, .famine, .war, .conquest].all(it in in_play) {
		g.apocalypse = true
		if g.has_top {
			g.top_type = g.top_type.base()
		}
		if g.has_attack() {
			g.attack.resolved = true
		}
		g.message(.apocalypse)
		g.changed()
	}
}

// death_flip: Death's clock is the number on the top card of the draw pile, otherwise 4.
fn (mut g Game) death_flip(v int, clock int) {
	mut vp := g.players[v]
	if clock >= 0 {
		vp.death_clock = clock
	} else {
		c := g.draw_from_pile()
		if c < 0 {
			vp.death_clock = 4
		} else if g.deck[c].special.is_horseman() {
			vp.death_clock = 4
			g.to_neutral(c, -1)
		} else if n := g.deck[c].number() {
			vp.death_clock = n
			vp.clock_card = c
			vp.field << c
			g.fly(c, Loc{ kind: .draw_pile }, Loc{ kind: .field, seat: v }, g.anim_ms())
		} else {
			vp.death_clock = 4
			g.discard_pile.prepend(c)
		}
	}
	g.message_full(.death_clock, v, -1, vp.death_clock, CardType{}, -1)
	g.changed()
}

// war: everyone turns up a card; its color is banned for them.
fn (mut g Game) war() {
	for i in 0 .. 4 {
		mut p := g.players[i]
		if !p.active() {
			continue
		}
		c := g.draw_from_pile()
		if c < 0 {
			break
		}
		p.war_card = c
		p.field << c
		g.fly(c, Loc{ kind: .draw_pile }, Loc{ kind: .field, seat: i }, g.anim_ms())
		g.message_full(.war_color, i, -1, 0, g.deck[c], -1)
		g.wait_a_bit(4)
	}
}

// remove_horseman: Holy Defender: its player may take one Horseman out of play.
fn (mut g Game) remove_horseman(s int) {
	if g.apocalypse {
		return
	}
	mut horsemen := []int{}
	for p in g.players {
		for c in g.active_field(p) {
			if g.deck[c].special.is_horseman() {
				horsemen << c
			}
		}
	}
	for c in g.neutral {
		if g.deck[c].special.is_horseman() {
			horsemen << c
		}
	}
	if horsemen.len == 0 {
		return
	}
	c := g.choose_card(s, .remove_horseman, horsemen, true)
	if c < 0 {
		return
	}
	mut holder := -1
	for p in g.players {
		if c in p.field {
			holder = p.seat
		}
	}
	if holder >= 0 {
		remove_from(mut g.players[holder].field, c)
	} else {
		remove_from(mut g.neutral, c)
	}
	g.discard_pile.prepend(c)
	match g.deck[c].special {
		.death {
			if holder >= 0 {
				mut h := g.players[holder]
				h.death_clock = -1
				if h.clock_card >= 0 {
					remove_from(mut h.field, h.clock_card)
					g.discard_pile.prepend(h.clock_card)
				}
				h.clock_card = -1
			}
		}
		.war {
			for mut q in g.players {
				if q.war_card >= 0 {
					remove_from(mut q.field, q.war_card)
					g.discard_pile.prepend(q.war_card)
				}
				q.war_card = -1
			}
		}
		.conquest {
			if holder >= 0 {
				mut h := g.players[holder]
				for k in h.armies {
					remove_from(mut h.field, k)
					g.discard_pile.prepend(k)
				}
				h.armies = []
				h.conquered = []
			}
		}
		else {}
	}
	g.message_full(.field_removed, holder, -1, 0, g.deck[c], -1)
	g.changed()
}

fn (mut g Game) cure(s int) {
	mut p := g.players[s]
	virus := g.field_card(p, .virus)
	if virus < 0 {
		return
	}
	remove_from(mut p.field, virus)
	g.discard_pile.prepend(virus)
	g.message_full(.cured, s, -1, 0, CardType{}, -1)
}

fn (mut g Game) flood(s int) {
	washed := [Special.luck, .blue_shield, .virus, .prophet, .plague]
	for mut q in g.players {
		gone := q.field.filter(g.deck[it].special in washed && !q.is_marker(it))
		q.field = q.field.filter(it !in gone)
		for c in gone {
			g.discard_pile.prepend(c)
		}
	}
	if g.plague_carrier >= 0 {
		g.plague_carrier = -1
		g.skip_plague_draw = s
	}
	g.prophet = -1
	g.prophet_target = -1
	famine := g.neutral.filter(g.deck[it].special == .famine)
	for c in famine {
		remove_from(mut g.neutral, c)
		g.discard_pile.prepend(c)
	}
	g.message(.flood)
}

// ── turn start, Plague ──────────────────────────────────────────────────────

// turn_start_effects: Plague, Death and the Prophet at the start of a turn.
// Returns true if the turn is used up.
fn (mut g Game) turn_start_effects(s int) bool {
	mut p := g.players[s]
	if g.plague_carrier == s {
		g.end_plague(s)
		g.next = g.step(s)
		return true
	}
	if p.death_clock >= 0 && g.has_field(p, .death) {
		left := p.death_clock + g.luck_count(p) - g.virus_count(p)
		if left <= 0 {
			g.remove_player(s, -1, .death)
			g.next = g.step(s)
			return true
		}
		p.death_clock--
		g.message_full(.death_clock, s, -1, left - 1, CardType{}, -1)
	}
	if g.prophet == s {
		g.prophet_look(s)
	}
	return false
}

// end_plague: the Plague goes on top of the pile.
fn (mut g Game) end_plague(carrier int) {
	mut cp := g.players[carrier]
	plague := g.field_card(cp, .plague)
	g.plague_carrier = -1
	g.message_full(.plague_over, carrier, -1, 0, CardType{}, -1)
	if plague >= 0 {
		remove_from(mut cp.field, plague)
		g.put_on_pile(plague, carrier)
		g.top_type = g.deck[plague]
		g.has_top = true
		g.curr_color = g.deck[plague].color
		g.show_indicator = true
	}
}

// plague_after_turn: while Plague is out, everyone who takes a turn draws after it.
fn (mut g Game) plague_after_turn(s int) {
	if g.apocalypse || g.plague_carrier < 0 || g.plague_carrier == s || g.skip_plague_draw == s {
		return
	}
	p := g.players[s]
	if g.luck_count(p) > 0 {
		return
	}
	n := (if g.virus_count(p) > 0 { 2 } else { 1 }) + (if g.drew_because_stuck { 1 } else { 0 })
	g.message_full(.plague_draw, s, -1, n, CardType{}, -1)
	g.force_draw(s, n, .plain)
}

// ── players leaving ─────────────────────────────────────────────────────────

// remove_player: `s` leaves the round: removed in normal mode, safely out in elimination mode.
fn (mut g Game) remove_player(s int, by int, cause Special) {
	mut p := g.players[s]
	if !p.active() {
		return
	}
	cause_t := if cause == .normal { CardType{} } else { special_type(cause) }
	g.message_full(.removed, s, by, 0, cause_t, -1)
	if g.plague_carrier == s {
		g.end_plague(s)
	}
	for c in p.take_all() {
		g.discard_pile.prepend(c)
	}
	for c in p.field {
		// Death and Conquest stay in play.
		sp := g.deck[c].special
		if sp == .death || sp == .conquest {
			g.neutral << c
		} else {
			g.discard_pile.prepend(c)
		}
	}
	p.field = []
	p.armies = []
	p.death_clock = -1
	p.clock_card = -1
	p.war_card = -1
	p.called_uno = false
	if g.prophet == s {
		g.prophet = -1
		g.prophet_target = -1
	}
	if g.prophet_target == s {
		g.prophet_target = -1
	}
	g.set_status(s, if g.config.elimination { Status.finished } else { Status.removed })
	g.check_round_end()
}

// expose_hand: Glasnost: the hand as it is now goes face up. Holding Quitter gets you caught.
fn (mut g Game) expose_hand(s int) {
	mut p := g.players[s]
	g.reveal_current(mut p)
	g.message_full(.face_up, s, -1, 0, CardType{}, -1)
	g.wait_a_bit(2)
	if g.hand_has(p, .quitter) {
		g.message_full(.caught_quitter, s, -1, 0, CardType{}, -1)
		g.remove_player(s, -1, .quitter)
	}
}

// ── technical cards ─────────────────────────────────────────────────────────

fn (mut g Game) spreader(s int) {
	mut last_penn := -1
	mut victims := []int{}
	mut q := g.step(s)
	for q != s && q !in victims {
		victims << q
		q = g.step(q)
	}
	for v in victims {
		mut vp := g.players[v]
		penn := g.hand_first(vp, .penn_state)
		if penn >= 0 {
			vp.remove_card(penn)
			g.put_on_pile(penn, v)
			g.top_type = g.deck[penn]
			g.has_top = true
			g.curr_color = g.deck[penn].color
			g.message_full(.penn_state, v, -1, 0, CardType{}, -1)
			g.force_draw(s, 2, .plain)
			last_penn = v
		} else {
			g.force_draw(v, 2, .plain)
		}
	}
	// The Spreader's player goes again, unless Penn State turned it around.
	g.next = if last_penn >= 0 { g.step(last_penn) } else { s }
}

fn (mut g Game) swap_hands(a int, b int) {
	if a == b {
		return
	}
	mut pa := g.players[a]
	mut pb := g.players[b]
	ca := pa.take_all()
	cb := pb.take_all()
	for c in cb {
		g.add_to_hand(mut pa, c)
		g.fly(c, Loc{ kind: .hand, seat: b }, Loc{ kind: .hand, seat: a }, g.anim_ms())
	}
	for c in ca {
		g.add_to_hand(mut pb, c)
		g.fly(c, Loc{ kind: .hand, seat: a }, Loc{ kind: .hand, seat: b }, g.anim_ms())
	}
	pa.called_uno = false
	pb.called_uno = false
	g.message_full(.swap, a, b, 0, CardType{}, -1)
	g.wait_a_bit(2)
}

fn (mut g Game) gift(s int, forced int) {
	mut p := g.players[s]
	if p.hand.len < 2 {
		return
	}
	card := g.choose_card(s, .gift_card, p.hand.clone(), false)
	if card < 0 {
		return
	}
	to := g.pick(s, .gift, forced)
	if to < 0 {
		return
	}
	p.remove_card(card)
	mut tp := g.players[to]
	g.add_to_hand(mut tp, card)
	tp.called_uno = false
	p.peeked << card
	g.fly(card, Loc{ kind: .hand, seat: s }, Loc{ kind: .hand, seat: to }, g.anim_ms())
	g.message_full(.gift, s, to, 0, CardType{}, -1)
	g.wait_a_bit(2)
}

fn (mut g Game) gold_coin(s int, forced int) {
	if g.rnd(2) == 0 {
		g.message_full(.gold_coin_up, s, -1, 0, CardType{}, -1)
		for _ in 0 .. g.active_count() {
			to := g.pick(s, .gold_coin, forced)
			if to < 0 {
				return
			}
			c := g.draw_from_pile()
			if c < 0 {
				return
			}
			mut tp := g.players[to]
			g.add_to_hand(mut tp, c)
			tp.called_uno = false
			g.fly(c, Loc{ kind: .draw_pile }, Loc{ kind: .hand, seat: to }, g.anim_ms())
			g.wait_a_bit(4)
		}
	} else {
		g.message_full(.gold_coin_down, s, -1, 0, CardType{}, -1)
		// Went out on it: back in.
		if g.players[s].hand.len == 0 {
			g.draw_one(s)
		}
	}
}

fn (mut g Game) i_dont_like_these(s int) {
	mut p := g.players[s]
	n := p.hand.len
	for c in p.take_all() {
		g.discard_pile.prepend(c)
	}
	g.message_full(.i_dont_like_these, s, -1, 0, CardType{}, -1)
	for _ in 0 .. n {
		g.draw_one(s)
	}
}

fn (mut g Game) martyr(s int, forced int) {
	to := g.pick(s, .martyr, forced)
	if to >= 0 {
		mut p := g.players[s]
		mut tp := g.players[to]
		for c in p.take_all() {
			g.add_to_hand(mut tp, c)
			g.fly(c, Loc{ kind: .hand, seat: s }, Loc{ kind: .hand, seat: to }, g.anim_ms())
		}
		tp.called_uno = false
	}
	g.remove_player(s, s, .martyr)
}

fn (mut g Game) chosen_one(s int) {
	mut p := g.players[s]
	mut drawn := []int{}
	for _ in 0 .. 5 {
		c := g.draw_from_pile()
		if c < 0 {
			break
		}
		g.add_to_hand(mut p, c)
		g.fly(c, Loc{ kind: .draw_pile }, Loc{ kind: .hand, seat: s }, g.anim_ms())
		drawn << c
	}
	if drawn.len == 0 {
		return
	}
	g.message_full(.chosen_one, s, -1, 0, CardType{}, -1)
	mut keep := g.choose_card(s, .chosen_one, drawn, false)
	if keep < 0 {
		keep = drawn[0]
	}
	// The rest go back on top, the first one drawn on top again.
	for i := drawn.len - 1; i >= 0; i-- {
		c := drawn[i]
		if c == keep {
			continue
		}
		p.remove_card(c)
		g.draw_pile << c
	}
	p.called_uno = false
	g.activate_if_drawn(s, keep)
	g.changed()
}

fn (mut g Game) necromancer(s int) {
	mut dead := []int{}
	for p in g.players {
		if p.status == .removed || (g.config.elimination && p.status == .finished) {
			dead << p.seat
		}
	}
	if dead.len == 0 {
		return
	}
	mut target := g.choose_victim(s, .necromancer, dead, false)
	if target < 0 {
		target = dead[0]
	}
	// Anyone may stop it with a Fuck You.
	mut blockers := map[int][]int{}
	for q in g.players {
		if q.seat != s && q.active() {
			blockers[q.seat] = q.hand.filter(g.deck[it].special == .fuck_you)
		}
	}
	if block := g.reaction_window(special_type(.fuck_you), blockers) {
		mut bp := g.players[block.seat]
		bp.remove_card(block.card)
		g.note_emptied(block.seat)
		g.put_on_pile(block.card, block.seat)
		g.top_type = g.deck[block.card]
		g.has_top = true
		g.curr_color = g.deck[block.card].color
		g.message_full(.revive_blocked, block.seat, target, 0, CardType{}, -1)
		return
	}
	mut tp := g.players[target]
	// Anything still in front of them (elimination mode keeps it) leaves play;
	// Death and Conquest stay in play, as when a player is removed.
	for c in tp.field {
		sp := g.deck[c].special
		if sp == .death || sp == .conquest {
			g.neutral << c
		} else {
			g.discard_pile.prepend(c)
		}
	}
	tp.field = []
	tp.armies = []
	tp.conquered = []
	tp.death_clock = -1
	tp.clock_card = -1
	tp.war_card = -1
	tp.status = .active
	tp.teammate = -1
	if tp.human {
		// A person is back in: no more fast forward.
		g.fast_forward = false
		g.show_fast_forward = false
	}
	g.message_full(.revived, target, s, 0, CardType{}, -1)
	for _ in 0 .. hand_size {
		g.draw_one(target)
	}
	g.changed()
}

fn (mut g Game) communism(s int) {
	mut order := []int{}
	mut q := g.step(s)
	for q !in order {
		order << q
		q = g.step(q)
	}
	mut pool := []int{}
	for pl in order {
		pool << g.players[pl].take_all()
	}
	// A recycle pile is shared out too, and recycling ends.
	for rp in g.recycle_piles {
		pool << rp.pile
	}
	g.recycle_piles = []
	g.shuffle(mut pool)
	g.message(.communism)
	for i, c in pool {
		to := order[i % order.len]
		mut tp := g.players[to]
		g.add_to_hand(mut tp, c)
		g.fly(c, Loc{ kind: .discard }, Loc{ kind: .hand, seat: to }, g.anim_ms() / 2)
	}
	for pl in order {
		g.players[pl].called_uno = false
		g.players[pl].peeked = []
	}
	g.wait_a_bit(1)
	// Field cards you are dealt come into play for you.
	for pl in order {
		fields := g.players[pl].hand.filter(g.deck[it].is_field())
		for c in fields {
			match g.deck[c].special {
				.famine, .war {
					g.players[pl].remove_card(c)
					g.to_neutral(c, pl)
				}
				.death {
					g.to_field(pl, c, pl)
					g.death_flip(pl, 7)
				}
				.prophet {
					g.to_field(pl, c, pl)
					g.prophet_look(pl)
				}
				.plague {
					if g.plague_carrier < 0 {
						g.to_field(pl, c, pl)
					}
				}
				else {
					g.to_field(pl, c, pl)
				}
			}
		}
	}
}

// ── Prophet ─────────────────────────────────────────────────────────────────

// prophet_look: the Prophet looks at a player's hand. Horsemen seen there come into play.
fn (mut g Game) prophet_look(s int) {
	g.prophet = s
	options := g.others(s)
	if options.len == 0 {
		return
	}
	mut t := g.choose_victim(s, .prophet, options, false)
	if t < 0 {
		t = options[0]
	}
	g.prophet_target = t
	mut pp := g.players[s]
	for c in g.players[t].hand {
		if c !in pp.peeked {
			pp.peeked << c
		}
	}
	g.message_full(.prophet_sees, s, t, 0, CardType{}, -1)
	horsemen := g.players[t].hand.filter(g.deck[it].special.is_horseman())
	for c in horsemen {
		match g.deck[c].special {
			.famine, .war {
				g.players[t].remove_card(c)
				g.to_neutral(c, t)
			}
			.death {
				g.to_field(t, c, t)
				g.death_flip(t, -1)
			}
			else {
				g.to_field(t, c, t)
			}
		}
	}
	g.changed()
}

fn (mut g Game) ask_prophet(s int, about CardType) {
	if g.prophet < 0 || g.prophet_target < 0 {
		return
	}
	pr := g.prophet
	t := g.prophet_target
	g.players[s].asked_prophet_this_turn = true
	g.message_full(.prophet_question, s, t, 0, about, -1)
	g.wait_a_bit(1)
	peeked := g.players[pr].peeked
	yes := g.players[t].hand.any(it in peeked && (if about.special != .normal {
		g.deck[it].special == about.special
	} else {
		g.deck[it] == about
	}))
	g.message(if yes { Msg.prophet_yes } else { Msg.prophet_no })
	g.wait_a_bit(2)
	if !yes {
		return
	}
	match about.special {
		.quitter {
			g.message_full(.caught_quitter, t, -1, 0, CardType{}, -1)
			g.remove_player(t, s, .quitter)
		}
		.mad {
			g.remove_player(t, s, .mad)
			g.remove_player(pr, s, .mad)
		}
		else {}
	}
}

// ── Quitter accusations ─────────────────────────────────────────────────────

fn (mut g Game) accuse(s int, t int) {
	g.message_full(.accuses, s, t, 0, CardType{}, -1)
	mut tp := g.players[t]
	g.reveal_current(mut tp)
	g.wait_a_bit(1)
	quitter := g.hand_first(tp, .quitter)
	if quitter >= 0 {
		g.message_full(.accusation_right, t, -1, 0, CardType{}, -1)
		if g.config.elimination {
			// Elimination mode: the accuser goes out instead and the Quitter is thrown away.
			tp.remove_card(quitter)
			g.discard_pile.prepend(quitter)
			g.set_status(s, .finished)
			g.message_full(.player_out, s, -1, 0, CardType{}, -1)
		} else {
			g.remove_player(t, s, .quitter)
		}
	} else {
		g.message_full(.accusation_wrong, s, -1, 0, CardType{}, -1)
		if g.config.elimination {
			g.force_draw(s, 8, .penalty)
		} else {
			g.remove_player(s, -1, .normal)
		}
	}
}

// ── Conquest ────────────────────────────────────────────────────────────────

fn (mut g Game) invade(s int, t int) {
	g.message_full(.invasion, s, t, 0, CardType{}, -1)
	g.next = g.step(s)
	mut p := g.players[s]
	mut tp := g.players[t]
	def_options := tp.hand.filter(g.deck[it].is_number())
	if def_options.len == 0 {
		g.message_full(.invasion_won, s, t, 0, CardType{}, -1)
		g.force_draw(t, 3, .penalty)
		return
	}
	mine := p.hand.filter(g.deck[it].is_number())
	mut a := g.choose_card(s, .army, mine, false)
	if a < 0 {
		a = mine[0]
	}
	mut d := g.choose_card(t, .army, def_options, false)
	if d < 0 {
		d = def_options[0]
	}
	p.remove_card(a)
	tp.remove_card(d)
	g.fly(a, Loc{ kind: .hand, seat: s }, Loc{ kind: .field, seat: s }, g.anim_ms())
	g.fly(d, Loc{ kind: .hand, seat: t }, Loc{ kind: .field, seat: s }, g.anim_ms())
	g.wait_a_bit(1)
	if g.deck[a].special == .quitter || g.deck[d].special == .quitter {
		g.discard_pile.prepend(a)
		g.discard_pile.prepend(d)
		g.remove_player(s, -1, .quitter)
		g.remove_player(t, -1, .quitter)
		return
	}
	na := g.deck[a].number() or { 0 }
	nd := g.deck[d].number() or { 0 }
	if na > nd {
		p.armies << a
		p.armies << d
		p.field << a
		p.field << d
		p.conquered << t
		g.message_full(.invasion_won, s, t, 0, CardType{}, -1)
		g.force_draw(t, 2, .penalty)
		if g.is_conqueror(p) {
			g.message_full(.conqueror, s, -1, 0, CardType{}, -1)
		}
	} else if na < nd {
		g.discard_pile.prepend(a)
		g.discard_pile.prepend(d)
		g.message_full(.invasion_won, t, s, 0, CardType{}, -1)
		g.force_draw(s, 2, .penalty)
	} else {
		g.discard_pile.prepend(a)
		g.discard_pile.prepend(d)
		g.message(.invasion_tie)
		g.draw_one(s)
		g.draw_one(t)
	}
	g.changed()
}

// ── the first card ──────────────────────────────────────────────────────────

fn start_draw_amount(t CardType) ?int {
	if t.special == .normal && t.face == .draw_two {
		return 2
	}
	if t.special == .normal && t.face == .wild_draw_four {
		return 4
	}
	return match t.special {
		.backstab { 2 }
		.harvester, .delayed_blast { 4 }
		.hot_death { 8 }
		else { none }
	}
}

// start_card turns up the first card and applies the Constitution's special start conditions.
fn (mut g Game) start_card() {
	d := g.dealer
	c := g.draw_from_pile()
	if c < 0 {
		return
	}
	t := g.deck[c]
	sp := t.special
	g.next = g.step(d)
	if sp.is_horseman() {
		// Horsemen go to neutral play; the top card counts as a Red 4.
		g.to_neutral(c, -1)
		g.top_type = red_4
		g.has_top = true
		g.curr_color = .red
		g.show_indicator = true
		g.move_to(g.next)
		return
	}
	g.discard_pile << c
	g.fly(c, Loc{ kind: .draw_pile }, Loc{ kind: .discard }, g.anim_ms())
	g.wait_a_bit(2)
	g.top_type = t
	g.has_top = true
	g.curr_color = t.color
	if t.color == .wild {
		g.choose_color_for(d)
	}
	g.show_indicator = true
	g.changed()

	draw_amount := start_draw_amount(t)
	if t.category() == .field {
		remove_from(mut g.discard_pile, c)
		g.to_field(d, c, -1)
		if sp == .prophet {
			g.prophet_look(d)
		}
	} else if sp == .ping || sp == .glasnost {
		options := g.others(d)
		reason := if sp == .ping { Reason.ping } else { Reason.glasnost }
		mut v := g.choose_victim(d, reason, options, false)
		if v < 0 {
			v = options[0]
		}
		kind := if sp == .ping { AttackKind.ping } else { AttackKind.glasnost }
		mut a := new_attack(kind, t, -1, if sp == .ping { 1 } else { 0 }, .none_, d, v,
			true, false)
		g.launch(mut a)
	} else if sp == .quitter {
		g.remove_player(d, -1, .quitter)
	} else if sp == .spreader {
		for p in g.active_players() {
			g.force_draw(p.seat, 2, .plain)
		}
	} else if sp == .taste_the_rainbow {
		g.message_full(.takes_attack, d, -1, 0, t, -1)
		mut a := new_attack(.rainbow, t, -1, 0, .none_, d, d, false, true)
		g.launch(mut a)
	} else if n := draw_amount {
		if sp == .backstab {
			g.reverse_direction()
		}
		g.message_full(.takes_attack, d, -1, n, t, -1)
		g.force_draw(d, n, .attack)
	} else if t.face == .reverse {
		g.reverse_direction()
		if sp == .recycler {
			g.recycle_piles << RecyclePile{
				owner: d
			}
		}
	} else if sp == .reverse_skip {
		g.reverse_direction()
		g.skip(d, 1)
	} else if sp == .double_skip {
		g.skip(d, 2)
	} else if sp == .normal && t.face == .skip {
		g.skip(d, 1)
	}
	has_draw := draw_amount != none
	first := if t.face == .reverse || sp == .backstab || has_draw || sp == .spreader
		|| sp == .quitter || t.category() == .field || sp == .taste_the_rainbow {
		g.step(d)
	} else if g.next >= 0 {
		g.next
	} else {
		g.step(d)
	}
	g.next = -1
	g.move_to(first)
}
