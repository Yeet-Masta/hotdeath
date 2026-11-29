module engine

const answer_defenses = [Special.holy_defender, .fuck_you, .ftpip, .dodge, .aids, .magic_5]

// stack_value is how much `t` adds to a stack in the attack's family, or none if it does not stack there.
fn stack_value(t CardType, a &Attack) ?int {
	if a.family == .none_ || a.kind != .draw {
		return none
	}
	match a.family {
		.two {
			if t.special == .clone {
				return a.last_contribution
			}
			if t.special == .backstab {
				return 2
			}
			if t.special == .normal && t.face == .draw_two {
				return 2
			}
		}
		.four {
			match t.special {
				.clone { return a.last_contribution }
				.hot_death { return 8 }
				.harvester, .delayed_blast { return 4 }
				.normal {
					if t.face == .wild_draw_four {
						return 4
					}
				}
				else {}
			}
		}
		.none_ {}
	}
	return none
}

fn stacks(t CardType, a &Attack) bool {
	stack_value(t, a) or { return false }
	return true
}

// answers lists the cards `p` may answer `a` with.
pub fn (g &Game) answers(p &Player, a &Attack) []int {
	if g.apocalypse || a.victim != p.seat {
		return []
	}
	mut out := []int{}
	for c in p.hand {
		s := g.deck[c].special
		if s in answer_defenses {
			if can_defend(s, a) {
				out << c
			}
		} else if stacks(g.deck[c], a) && !g.banned(p, c) {
			out << c
		}
	}
	return out
}

fn can_defend(s Special, a &Attack) bool {
	blockable := !a.unblockable && !a.has_harvester
	return match s {
		.holy_defender { blockable && a.kind != .ping }
		.fuck_you { blockable || (a.pile.len > 0 && !a.has_harvester) }
		.ftpip { blockable }
		.dodge { blockable || (a.pile.len > 0 && !a.has_harvester) }
		.aids { !a.unblockable && a.pile.len == 0 && a.kind in [.draw, .quit, .glasnost] }
		.magic_5 { a.kind == .draw && a.hot_deaths > 0 }
		else { false }
	}
}

// team_factor: a team of two (Yin and Yang on different players) doubles its attacks.
fn (g &Game) team_factor(s int, t CardType) int {
	if g.players[s].teammate >= 0 && t.special != .harvester && t.special != .ping {
		return 2
	}
	return 1
}

// launch starts `a` and plays it out. When it returns, `next` is set.
fn (mut g Game) launch(mut a Attack) {
	g.attack = a
	g.changed()
	g.resolve(mut a)
	// A blocked Virus is thrown away.
	if a.physical >= 0 && !g.players.any(a.physical in it.field) {
		g.discard_pile.prepend(a.physical)
	}
	// A recycle pile nobody picked up (immunity, the Apocalypse) goes back under the pile.
	for c in a.pile {
		g.discard_pile.prepend(c)
	}
	a.pile = []
	g.attack = unsafe { nil }
	g.changed()
	g.next = g.step(a.continue_from)
}

fn (mut g Game) resolve(mut a Attack) {
	for !a.resolved && !g.round_complete {
		v := a.victim
		vp := g.players[v]
		if !vp.active() {
			return
		}
		g.move_to(v)

		// Yin and Yang on one player: immune to most attacks.
		if !g.apocalypse && g.has_yin_and_yang(vp) && a.kind != .quit && a.kind != .ping {
			opts := g.answers(vp, a).filter(stacks(g.deck[it], a))
			choice := if opts.len == 0 { act_pass } else { g.ask(v, a) }
			if choice.kind == .play && choice.card in opts {
				g.answer(v, choice.card, mut a)
				continue
			}
			if a.kind == .draw && a.harvester_last {
				g.take(v, mut a)
			} else {
				g.message_full(.immune, v, -1, 0, CardType{}, -1)
				if !a.directed {
					a.continue_from = v
				}
			}
			return
		}

		opts := g.answers(vp, a)
		mut choice := act_pass
		if opts.len == 0 {
			g.wait_a_bit(2)
		} else {
			g.message_full(.your_answer, v, -1, a.amount, a.card, v)
			choice = g.ask(v, a)
		}
		if choice.kind == .play && choice.card in opts {
			g.answer(v, choice.card, mut a)
		} else {
			g.take(v, mut a)
			return
		}
	}
}

// ask asks the victim for an answer, handling free actions along the way.
fn (mut g Game) ask(v int, a &Attack) TurnAction {
	for {
		action := g.decide(v, .answer) or { return act_pass }
		if action.is_free() {
			g.handle_free(v, action, false)
			if !g.players[v].active() || g.round_complete {
				return act_pass
			}
			continue
		}
		return action
	}
	return act_pass
}

// answer: `v` answers `a` with `c`.
fn (mut g Game) answer(v int, c int, mut a Attack) {
	mut vp := g.players[v]
	t := g.deck[c]
	vp.remove_card(c)
	g.note_emptied(v)
	g.message_full(.plays, v, -1, 0, t, -1)
	g.top_type = t
	g.has_top = true
	if t.color != .wild {
		g.curr_color = t.color
	}
	g.put_on_pile(c, v)
	if vp.hand.len == 1 {
		g.after_play_uno(v)
	}
	if stack := stack_value(t, a) {
		if t.special !in answer_defenses {
			if t.face.is_wild() {
				g.curr_color = g.choose_color(v)
				g.show_indicator = true
			}
			g.add_to_stack(v, t, stack, mut a)
			// Someone holding the same card may jump in: the stack restarts at their card.
			if j := g.jump_in(t, v) {
				mut jp := g.players[j.seat]
				jp.remove_card(j.card)
				g.note_emptied(j.seat)
				g.put_on_pile(j.card, j.seat)
				jt := g.deck[j.card]
				g.top_type = jt
				a.amount = 0
				a.hot_deaths = 0
				a.has_harvester = false
				val := stack_value(jt, a) or { 2 }
				g.add_to_stack(j.seat, jt, val, mut a)
			}
			return
		}
	}

	a.continue_from = v
	match t.special {
		.holy_defender {
			g.message_full(.blocked, v, -1, 0, t, -1)
			a.resolved = true
			g.remove_horseman(v)
		}
		.fuck_you {
			g.reverse_direction()
			to := if a.source != v && g.players[a.source].active() { a.source } else { a.sender }
			a.sender = v
			a.victim = to
			a.continue_from = to
			g.message_full(.sent_back, to, -1, 0, CardType{}, -1)
			g.shield_breaks_on_redirect(mut a)
		}
		.ftpip {
			options := g.others(v)
			mut to := g.choose_victim(v, .ftpip, options, false)
			if to < 0 {
				to = options[0]
			}
			a.sender = v
			a.victim = to
			// Play continues after the FTPIP player unless the new victim defends.
			a.continue_from = v
			g.message_full(.redirected, to, v, 0, CardType{}, -1)
			g.shield_breaks_on_redirect(mut a)
		}
		.dodge {
			to := g.step(v)
			a.sender = v
			a.victim = to
			a.continue_from = if a.directed { a.source } else { to }
			g.message_full(.dodged, v, to, 0, CardType{}, -1)
		}
		.aids {
			mut partner := if a.last_adder != v { a.last_adder } else { a.sender }
			if !g.players[partner].active() {
				partner = a.source
			}
			g.message_full(.split, v, partner, a.amount, CardType{}, -1)
			a.resolved = true
			match a.kind {
				.draw {
					total := a.amount
					g.force_draw(partner, (total + 1) / 2, .attack)
					g.force_draw(v, total / 2, .attack)
				}
				.quit {
					g.remove_player(v, a.source, .quitter)
					if partner != v {
						g.remove_player(partner, v, .aids)
					}
				}
				.glasnost {
					g.expose_hand(v)
					if partner != v {
						g.expose_hand(partner)
					}
				}
				else {}
			}
			if a.directed {
				a.continue_from = a.source
			}
		}
		.magic_5 {
			removed := 8 * a.hot_deaths
			a.amount = if a.amount - removed > 0 { a.amount - removed } else { 0 }
			a.hot_deaths = 0
			g.message_full(.magic_5, v, -1, removed, CardType{}, -1)
			if a.amount == 0 && a.pile.len == 0 {
				a.resolved = true
			}
		}
		else {}
	}
}

fn (mut g Game) add_to_stack(s int, t CardType, value int, mut a Attack) {
	contribution := value * g.team_factor(s, t)
	a.amount += contribution
	a.last_adder = s
	a.sender = s
	a.last_contribution = contribution
	if t.special == .hot_death {
		a.hot_deaths++
	}
	a.harvester_last = t.special == .harvester
	if a.harvester_last {
		a.has_harvester = true
	}
	if t.special == .backstab {
		g.reverse_direction()
	}
	mut to := g.step(s)
	if t.special == .delayed_blast && !g.duel() {
		g.last_skipped << to
		g.message_full(.skipped, to, -1, 0, CardType{}, -1)
		to = g.step(to)
	}
	a.victim = to
	a.continue_from = to
	g.message_full(.stacked, s, -1, a.amount, CardType{}, -1)
}

// shield_breaks_on_redirect: Fuck You / FTPIP aimed at a Blue Shield always
// break it; only a Harvester still gets through.
fn (mut g Game) shield_breaks_on_redirect(mut a Attack) {
	v := a.victim
	if g.apocalypse || a.kind != .draw {
		return
	}
	shield := g.field_card(g.players[v], .blue_shield)
	if shield < 0 {
		return
	}
	g.break_shield(v, shield)
	if !a.has_harvester {
		a.resolved = true
		if !a.directed {
			a.continue_from = v
		}
	}
}

fn (mut g Game) break_shield(v int, shield int) {
	mut vp := g.players[v]
	remove_from(mut vp.field, shield)
	g.discard_pile.prepend(shield)
	g.message_full(.shield_breaks, v, -1, 0, CardType{}, -1)
	g.changed()
}

// take: `v` takes `a`.
fn (mut g Game) take(v int, mut a Attack) {
	a.resolved = true
	if !a.directed {
		a.continue_from = v
	}
	mut vp := g.players[v]
	match a.kind {
		.draw, .rainbow {
			shield := if g.apocalypse || a.pile.len > 0 {
				-1
			} else {
				g.field_card(vp, .blue_shield)
			}
			if shield >= 0 {
				if a.has_harvester {
					g.break_shield(v, shield)
				} else if a.kind == .rainbow || a.amount >= 4 {
					g.break_shield(v, shield)
					return
				} else {
					g.message_full(.shield_absorbs, v, -1, 0, CardType{}, -1)
					return
				}
			}
			if a.kind == .rainbow {
				g.taste_the_rainbow(v)
				return
			}
			mut n := a.amount
			if vp.teammate >= 0 && !a.has_harvester {
				n = (n + 1) / 2
			}
			g.message_full(.takes_attack, v, -1, n + a.pile.len, a.card, -1)
			if a.pile.len > 0 {
				g.message_full(.recycle_dump, v, -1, a.pile.len, CardType{}, -1)
				for c in a.pile {
					g.add_to_hand(mut vp, c)
					g.fly(c, Loc{ kind: .discard }, Loc{ kind: .hand, seat: v }, g.anim_ms())
					g.wait_a_bit(15)
				}
				vp.called_uno = false
				a.pile = []
			}
			if n > 0 {
				g.force_draw(v, n, .attack)
			}
		}
		.ping {
			g.message_full(.ping, a.sender, v, 0, CardType{}, -1)
			g.force_draw(v, 1, .plain)
		}
		.quit {
			g.remove_player(v, a.sender, .quitter)
		}
		.glasnost {
			g.expose_hand(v)
		}
		.virus {
			if a.physical >= 0 {
				vp.field << a.physical
				g.fly(a.physical, Loc{ kind: .discard }, Loc{ kind: .field, seat: v }, g.anim_ms())
			}
			g.message_full(.virus, v, -1, 0, CardType{}, -1)
			g.changed()
		}
	}
}

// taste_the_rainbow: draw until all four colors or any wild have come up.
fn (mut g Game) taste_the_rainbow(v int) {
	mut seen := []CardColor{}
	mut n := 0
	for {
		c := g.draw_one(v)
		if c < 0 {
			break
		}
		n++
		col := g.deck[c].color
		if col == .wild {
			break
		}
		if col !in seen {
			seen << col
		}
		if seen.len == 4 {
			break
		}
		g.wait_a_bit(15)
	}
	g.message_full(.drawing, v, -1, n, CardType{}, -1)
}
