module engine

// The computer player.
//
// Every legal play is scored on what it does for this player:
//  - shedding a card, and how many of the cards left can follow it;
//  - keeping wilds and defense cards for when they are needed;
//  - hurting whoever is closest to going out, and protecting itself when it
//    is close (or, in elimination mode, getting out at all);
//  - what each special card is worth in the current situation.
//
// Skill (0 easy .. 2 hard) sets how much noise is added to the scores, how
// often it jumps in, and whether it uses what it has seen of other hands.

const ai_defenses = [Special.holy_defender, .fuck_you, .ftpip, .dodge, .aids, .magic_5, .penn_state]
// Cheapest defense first; Fuck You and FTPIP also send the attack somewhere useful.
const ai_defense_order = [Special.ftpip, .fuck_you, .dodge, .aids, .holy_defender]
// Cards that play on anything.
const ai_anywhere = [Special.fuck_you, .magic_5, .clone]
// Field cards The Flood discards.
const ai_flooded = [Special.luck, .blue_shield, .prophet, .virus, .famine, .plague]

fn (g &Game) skill_of(s int) int {
	k := g.players[s].skill
	return if k < 0 {
		0
	} else if k > 2 {
		2
	} else {
		k
	}
}

// threat: how close `p` is to going out: 1 with one card, falling off quickly.
fn threat(p &Player) f32 {
	return match p.hand.len {
		0 { 0 }
		1 { 1 }
		2 { 0.7 }
		3 { 0.4 }
		4 { 0.2 }
		else { 0.08 }
	}
}

// friend: people on the same Yin/Yang team are not attacked.
fn (g &Game) friend(me int, p int) bool {
	return p == me || p == g.players[me].teammate
}

fn (g &Game) opponents(me int) []&Player {
	return g.players.filter(it.active() && !g.friend(me, it.seat))
}

// leader is the opponent closest to going out (ties broken at random).
fn (g &Game) leader(me int, options []int) int {
	mut foes := options.filter(!g.friend(me, it))
	if foes.len == 0 {
		foes = options.clone()
	}
	mut best := foes[0]
	mut best_key := 1 << 30
	for s in foes {
		k := g.players[s].hand.len * 100 + g.rnd(100)
		if k < best_key {
			best_key = k
			best = s
		}
	}
	return best
}

fn (g &Game) is_defense(c int) bool {
	return g.deck[c].special in ai_defenses
}

// stack_family is which stack `c` can join when answering an attack, if any.
fn (g &Game) stack_family(c int) StackFamily {
	t := g.deck[c]
	sp := t.special
	if sp in [.spreader, .mystery_draw, .taste_the_rainbow] {
		return .none_
	}
	if sp == .backstab || (sp == .normal && t.face == .draw_two) {
		return .two
	}
	if sp in [.hot_death, .harvester, .delayed_blast] || (sp == .normal && t.face == .wild_draw_four) {
		return .four
	}
	return .none_
}

// followers: cards of the hand (without `played`) that could follow a card of color/face.
fn (g &Game) followers(me &Player, played int, color CardColor, face Face) int {
	mut n := 0
	for c in me.hand {
		if c == played {
			continue
		}
		t := g.deck[c]
		if t.color == color || t.face == face || t.face.is_wild() || t.special in ai_anywhere {
			n++
		}
	}
	return n
}

// best_color is the color this player would name: the one it holds the most of, by count and then by value.
fn (g &Game) best_color(me &Player, without int) CardColor {
	ban := g.banned_color(me) or { CardColor.wild }
	mut best := CardColor.red
	mut best_score := -1
	for col in suits {
		if col == ban {
			continue
		}
		mut count := 0
		mut specials := 0
		for c in me.hand {
			if c != without && g.deck[c].color == col {
				count++
				if g.deck[c].special != .normal {
					specials++
				}
			}
		}
		sc := count * 10 + specials * 3 + g.rnd(3)
		if sc > best_score {
			best_score = sc
			best = col
		}
	}
	return best
}

// ── turns ───────────────────────────────────────────────────────────────────

fn (mut g Game) ai_take_turn(s int) TurnAction {
	g.wait_a_bit(1)
	me := g.players[s]
	if me.drawn_this_turn != -1 {
		// Apocalypse rules: play the drawn card if possible.
		if me.drawn_this_turn >= 0 && me.drawn_this_turn in g.legal_plays(me) {
			return act_play(me.drawn_this_turn)
		}
		return act_pass
	}
	if g.can_change_color(me) {
		best := g.best_color(me, -1)
		if best != g.curr_color && g.count_color(me, g.curr_color) < g.count_color(me, best) {
			return TurnAction{
				kind:  .change_color
				color: best
			}
		}
	}
	if inv := g.ai_invasion(s) {
		return inv
	}
	legal := g.legal_plays(me)
	if legal.len == 0 {
		return act_draw
	}
	noise := match g.skill_of(s) {
		0 { f32(14) }
		1 { f32(4) }
		else { f32(0.5) }
	}
	mut best := legal[0]
	mut best_score := f32(-1e9)
	for c in legal {
		sc := g.ai_score(s, c) + g.rndf() * noise
		if sc > best_score {
			best_score = sc
			best = c
		}
	}
	return act_play(best)
}

// ai_invasion: invade only with an army likely to win.
fn (mut g Game) ai_invasion(s int) ?TurnAction {
	me := g.players[s]
	targets := g.invade_targets(me)
	if targets.len == 0 {
		return none
	}
	mut army := -1
	for c in me.hand {
		t := g.deck[c]
		if t.special == .normal || t.special == .sixty_nine {
			if n := t.number() {
				if n > army {
					army = n
				}
			}
		}
	}
	if army < 0 {
		return none
	}
	chance := if army >= 9 {
		f32(0.8)
	} else if army >= 7 {
		f32(0.5)
	} else {
		f32(0)
	}
	if g.rndf() >= chance {
		return none
	}
	return TurnAction{
		kind:   .invade
		target: g.leader(s, targets)
	}
}

fn (g &Game) ai_score(s int, c int) f32 {
	me := g.players[s]
	t := g.deck[c]
	elim := g.config.elimination
	hand_after := me.hand.len - 1
	next := g.step(s)
	next_threat := if g.friend(s, next) { f32(0) } else { threat(g.players[next]) }
	mut max_threat := f32(0)
	for o in g.opponents(s) {
		if threat(o) > max_threat {
			max_threat = threat(o)
		}
	}
	urgent := max_threat >= 0.7
	sp := t.special

	// Shedding is the point of the game; going out wins it.
	mut sc := f32(10)
	if hand_after == 0 {
		sc += 200
	}

	// How well the rest of the hand follows this card.
	color := if t.color == .wild { g.best_color(me, c) } else { t.color }
	follow := g.followers(me, c, color, t.face)
	sc += f32(follow) * 2.5
	if t.color != .wild {
		sc += f32(g.count_color(me, t.color)) * 1.5
	}

	// Keep the last card playable: a wild or a defense is the best card to finish on.
	if hand_after == 1 {
		for x in me.hand {
			if x != c {
				if g.deck[x].face.is_wild() {
					sc += 15
				}
				break
			}
		}
		if follow == 0 {
			sc -= 20
		}
	}

	// Wilds are flexible: spend them early only when the hand is small or someone is close.
	if t.face.is_wild() && sp == .normal {
		sc -= if me.hand.len <= 3 || urgent { f32(0) } else { f32(12) }
	}
	if t.face == .wild_draw_four && sp == .normal {
		sc += 4 + 30 * next_threat
	}

	// Plain attacks and turn-stealers: best against a next player who is close to going out.
	if sp == .normal {
		match t.face {
			.draw_two {
				sc += 3 + 25 * next_threat
			}
			.skip {
				sc += 2 + 25 * next_threat
			}
			.reverse {
				bt := threat(g.players[g.before(s)])
				sc += 1 + 15 * (next_threat - (if bt > 1 { f32(1) } else { bt }))
			}
			else {}
		}
	}

	// Stackable attacks are also the best answer to an attack: keep one back
	// unless it can hurt someone close to going out.
	family := g.stack_family(c)
	if family != .none_ && hand_after > 1 {
		same := me.hand.filter(it != c && g.stack_family(it) == family).len
		reserve := if family == .four { f32(14) } else { f32(7) }
		if same == 0 {
			sc -= reserve * (1 - next_threat)
		}
	}

	// Defenses are worth more in hand than on the pile.
	if g.is_defense(c) {
		sc -= 22 + (if me.hand.filter(g.is_defense(it)).len <= 1 { f32(10) } else { f32(0) })
	}

	if sp != .normal {
		sc += g.ai_special(s, c, sp, next_threat, max_threat, elim)
	}
	return sc
}

fn (g &Game) ai_special(s int, c int, sp Special, next_threat f32, max_threat f32, elim bool) f32 {
	me := g.players[s]
	hand := f32(me.hand.len)
	mut total := 0
	for p in g.active_players() {
		total += p.hand.len
	}
	n_active := if g.active_count() < 1 { 1 } else { g.active_count() }
	avg := f32(total) / f32(n_active)
	return match sp {
		// Leaving the round: winning in elimination mode, losing otherwise.
		.mad {
			if elim {
				f32(80)
			} else if max_threat >= 1 && hand > 6 {
				f32(10)
			} else {
				f32(-120)
			}
		}
		.martyr {
			if elim { f32(70) } else { f32(-150) }
		}
		.quitter {
			if elim { f32(90) } else { 20 + 40 * next_threat }
		}
		// Field cards help every turn they stay out.
		.luck, .blue_shield, .yin, .yang {
			30
		}
		.prophet {
			22
		}
		.conquest {
			18
		}
		.death {
			10 + 40 * max_threat
		}
		.virus {
			12 + 25 * max_threat
		}
		.famine, .war {
			if hand <= 4 { f32(12) } else { f32(-6) }
		}
		.plague {
			if hand <= 3 { f32(8) } else { f32(-4) }
		}
		.cure {
			if g.virus_count(me) > 0 { f32(45) } else { f32(-6) }
		}
		.glasnost {
			holds := g.players.any(it.seat != s && it.active() && g.hand_has(it, .quitter))
			8 + (if holds { f32(30) } else { f32(0) })
		}
		.i_dont_like_these {
			if hand >= 9 { f32(12) } else { f32(-25) }
		}
		.communism {
			(hand - avg) * 8 - 4
		}
		.swap {
			b := g.before(s)
			if g.friend(s, b) { f32(-40) } else { (hand - 1 - f32(g.players[b].hand.len)) * 7 }
		}
		.necromancer {
			if g.players.any(it.status == .removed) {
				if elim { f32(15) } else { f32(-35) }
			} else {
				f32(0)
			}
		}
		// Spreader hits everyone and you go again.
		.spreader {
			14 + 20 * max_threat
		}
		.hot_death {
			8 + 45 * next_threat
		}
		.harvester {
			6 + 40 * next_threat
		}
		.delayed_blast {
			6 + 35 * threat(g.players[g.step(g.step(s))])
		}
		.backstab {
			6 + 30 * threat(g.players[g.before(s)])
		}
		.taste_the_rainbow {
			6 + 30 * next_threat
		}
		.mystery_draw {
			n := if g.has_top { g.top_type.number() or { 0 } } else { 0 }
			if (n >= 1 && n <= 9) || n == 69 {
				4 + f32(n) * 2 * (0.5 + next_threat)
			} else {
				f32(-6)
			}
		}
		.ping, .gold_coin, .gift {
			6 + 10 * max_threat
		}
		.chosen_one {
			if hand <= 4 { f32(8) } else { f32(2) }
		}
		.double_skip, .reverse_skip {
			3 + 25 * next_threat
		}
		.recycler {
			2
		}
		.flood {
			mine_lost := g.active_field(me).filter(g.deck[it].special in ai_flooded).len
			mut theirs := 0
			for p in g.players {
				if !g.friend(s, p.seat) {
					theirs += g.active_field(p).filter(g.deck[it].special in ai_flooded).len
				}
			}
			f32(theirs - mine_lost) * 12
		}
		.clone {
			4
		}
		// Defenses: the score already charges for spending them.
		else {
			0
		}
	}
}

// ── answering attacks ───────────────────────────────────────────────────────

fn (mut g Game) ai_answer(s int) TurnAction {
	g.wait_a_bit(2)
	if !g.has_attack() {
		return act_pass
	}
	a := g.attack
	me := g.players[s]
	opts := g.answers(me, a)
	if opts.len == 0 {
		return act_pass
	}
	if a.kind == .quit && g.config.elimination {
		return act_pass
	}
	// Magic 5 against Hot Death costs nothing worth keeping.
	for c in opts {
		if g.deck[c].special == .magic_5 {
			return act_play(c)
		}
	}
	cost := match a.kind {
		.quit { f32(1000) }
		.glasnost {
			if g.hand_has(me, .quitter) { f32(1000) } else { f32(1) }
		}
		.ping { f32(1.5) }
		.virus { f32(8) }
		.rainbow { f32(5) }
		.draw { f32(g.draw_count(me, a.amount, .attack) + a.pile.len) }
	}
	// Each card drawn hurts more the closer we are to going out.
	pain := cost * (1 + 2 * threat(me))

	// Stacking passes the attack on and sheds a card: always better than taking it.
	stack := opts.filter(!g.is_defense(it))
	if stack.len > 0 {
		mut pick := stack[0]
		mut best := -1
		for c in stack {
			k := if g.deck[c].face.is_wild() { 0 } else { g.count_color(me, g.deck[c].color) }
			if k > best {
				best = k
				pick = c
			}
		}
		return act_play(pick)
	}

	// A defense is worth spending when the attack hurts more than the card is worth keeping.
	defenses := me.hand.filter(g.is_defense(it)).len
	keep := if defenses >= 2 { f32(1.5) } else { f32(3) }
	if pain >= keep || cost >= 1000 {
		for sp in ai_defense_order {
			for c in opts {
				if g.deck[c].special == sp {
					return act_play(c)
				}
			}
		}
	}
	return act_pass
}

fn (mut g Game) ai_choose_color(s int) CardColor {
	g.wait_a_bit(2)
	return g.best_color(g.players[s], -1)
}

fn (mut g Game) ai_choose_victim(s int, reason Reason, options []int) int {
	g.wait_a_bit(2)
	if options.len == 0 {
		return -1
	}
	if reason == .necromancer {
		// Bring back whoever helps most.
		mut best := options[0]
		mut best_k := 1 << 30
		for o in options {
			k := g.players[o].hand.len + g.rnd(3)
			if k < best_k {
				best_k = k
				best = o
			}
		}
		return best
	}
	return g.leader(s, options)
}

fn (mut g Game) ai_choose_card(s int, reason Reason, options []int, optional bool) int {
	g.wait_a_bit(2)
	if options.len == 0 {
		return -1
	}
	me := g.players[s]
	elim := g.config.elimination
	match reason {
		.gift_card {
			// Slip someone the Quitter (then accuse them); otherwise the card we can use least.
			for c in options {
				if g.deck[c].special == .quitter {
					return c
				}
			}
			mut best := -1
			mut best_k := 1 << 30
			for c in options {
				if g.is_defense(c) || g.deck[c].face.is_wild() {
					continue
				}
				k := g.count_color(me, g.deck[c].color) * 10 + (if g.deck[c].special != .normal {
					5
				} else {
					0
				})
				if k < best_k {
					best_k = k
					best = c
				}
			}
			return if best >= 0 { best } else { options[0] }
		}
		.army {
			if elim {
				for c in options {
					if g.deck[c].special == .quitter {
						return c
					}
				}
			}
			mut best := -1
			mut best_n := -1
			for c in options {
				if !elim && g.deck[c].special == .quitter {
					continue
				}
				n := g.deck[c].number() or { 0 }
				if n > best_n {
					best_n = n
					best = c
				}
			}
			return if best >= 0 { best } else { options[0] }
		}
		.chosen_one {
			mut best := options[0]
			mut best_k := -1
			for c in options {
				t := g.deck[c]
				k := (if g.is_defense(c) { 30 } else { 0 }) + (if t.face.is_wild() { 20 } else { 0 }) +
					(if t.special != .normal { 10 } else { 0 }) + g.count_color(me, t.color)
				if k > best_k {
					best_k = k
					best = c
				}
			}
			return best
		}
		.remove_horseman {
			for c in options {
				if g.deck[c].special == .death && c in me.field {
					return c
				}
			}
			for c in options {
				if g.deck[c].special == .famine {
					return c
				}
			}
			for c in options {
				if g.deck[c].special == .conquest && c !in me.field {
					return c
				}
			}
			for c in options {
				if g.deck[c].special == .war {
					return c
				}
			}
			return -1
		}
		else {
			return options[g.rnd(options.len)]
		}
	}
}

// ai_jump_in_delay: after how many ms the computer jumps in with `card`, or none for never.
fn (g &Game) ai_jump_in_delay(s int, card int, window_ms int) ?int {
	sp := g.deck[card].special
	if !g.config.elimination && (sp == .mad || sp == .martyr) {
		return none
	}
	// Do not throw away a defense just to jump in.
	if sp in ai_defenses && g.players[s].hand.len > 2 {
		return none
	}
	sk := g.skill_of(s)
	chance := match sk {
		0 { f32(0.35) }
		1 { f32(0.6) }
		else { f32(0.85) }
	}
	if g.rndf() >= chance {
		return none
	}
	if window_ms <= 0 {
		return 0
	}
	// Better players react faster.
	slowest := match sk {
		0 { window_ms }
		1 { window_ms * 3 / 4 }
		else { window_ms / 2 }
	}
	span := if slowest - 250 > 1 { slowest - 250 } else { 1 }
	return 250 + g.rnd(span)
}

// ai_accusation: someone this player knows is holding the Quitter.
fn (g &Game) ai_accusation(s int) int {
	me := g.players[s]
	for q in g.players {
		if q.seat == s || !q.active() {
			continue
		}
		for c in q.hand {
			if g.deck[c].special == .quitter && (q.is_visible(c) || c in me.peeked) {
				return q.seat
			}
		}
	}
	return -1
}

// ai_prophet_question: ask the Prophet about the Quitter now and then; good players ask more.
fn (g &Game) ai_prophet_question(s int) ?CardType {
	chance := match g.skill_of(s) {
		0 { f32(0.15) }
		1 { f32(0.3) }
		else { f32(0.5) }
	}
	if g.rndf() < chance {
		return special_type(.quitter)
	}
	return none
}
