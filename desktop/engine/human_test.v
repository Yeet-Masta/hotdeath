module engine

import time

fn engine_thread(mut g Game) {
	g.run()
}

// A driver plays seat 0 through the same calls the UI makes, for many rounds,
// while the engine runs on its own thread.
fn test_human_seat_via_ui_api() {
	for sd in 1 .. 25 {
		mut g := new_game(Config{
			human_seats: [0]
			pacing:      false
			seed:        u64(sd * 7919)
			elimination: sd % 2 == 0
			debug:       true
		})
		spawn engine_thread(mut g)
		mut rounds := 0
		mut steps := 0
		deadline := time.now().unix_milli() + 20000
		for rounds < 4 {
			assert time.now().unix_milli() < deadline, 'stuck: awaiting ${g.awaiting}'
			g.mu.lock()
			steps++
			me := g.players[0]
			match g.awaiting {
				.next_round {
					mut all := g.all_cards()
					all.sort()
					if all.len != 432 {
						mut seen := map[int]int{}
						for c in all {
							seen[c]++
						}
						for c in 0 .. 432 {
							if seen[c] != 1 {
								println('card ${c} ${g.deck[c].key()} x${seen[c]} draw=${c in g.draw_pile} discard=${c in g.discard_pile} neutral=${c in g.neutral}')
								for pl in g.players {
									println('  ${pl.name} hand=${c in pl.hand} field=${c in pl.field} status=${pl.status}')
								}
							}
						}
						for m in g.log[g.log.len - 60..] {
							println(m.text)
						}
					}
					assert all.len == 432
					rounds++
					if rounds < 4 {
						g.request_next_round()
					}
				}
				.action {
					if g.decision == .turn {
						legal := g.legal_plays(me)
						if steps % 5 == 0 {
							g.human_action(0, TurnAction{ kind: .call_uno })
						} else if me.drawn_this_turn != -1 {
							g.human_pass(0)
						} else if legal.len > 0 && steps % 4 != 0 {
							g.human_play(0, legal[steps % legal.len])
						} else {
							g.draw_pile_clicked(0)
						}
					} else if g.decision == .answer && g.has_attack() {
						opts := g.answers(me, g.attack)
						if opts.len > 0 && steps % 2 == 0 {
							g.human_play(0, opts[0])
						} else {
							g.human_pass(0)
						}
					}
				}
				.color {
					g.submit_color(0, suits[steps % 4])
				}
				.victim {
					p := g.pending_prompt
					if p.optional && steps % 3 == 0 {
						g.submit_victim(0, -1)
					} else {
						g.submit_victim(0, p.seats[steps % p.seats.len])
					}
				}
				.card {
					p := g.pending_prompt
					if p.optional && steps % 3 == 0 {
						g.submit_card(0, -1)
					} else {
						g.submit_card(0, p.cards[steps % p.cards.len])
					}
				}
				else {}
			}
			g.mu.unlock()
			time.sleep(200 * time.microsecond)
		}
		g.mu.lock()
		g.abandon()
		g.mu.unlock()
		println('seed ${sd}: ${rounds} rounds, ${steps} driver steps')
	}
}
