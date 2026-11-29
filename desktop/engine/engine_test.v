module engine

fn test_deck() {
	d := build_deck()
	assert d.len == 432
	// Quantities are exactly the Constitution's.
	for s in all_specials {
		n := d.filter(it.special == s).len
		assert n == s.replaces().len, '${s}'
	}
	assert d.filter(it.special == .mystery_draw).len == 3
	assert d.filter(it.special == .ping).len == 3
	// Sorted like a hand.
	for i in 1 .. d.len {
		assert d[i - 1].order() <= d[i].order()
	}
}

fn test_matching() {
	mut g := new_game(Config{ human_seats: [], pacing: false, seed: 1 })
	g.top_type = plain(.red, .six)
	g.has_top = true
	g.curr_color = .red
	assert g.matches(plain(.blue, .six))
	assert g.matches(special_card(.sixty_nine, .yellow)) // 69 counts as a 6
	assert !g.matches(plain(.blue, .seven))
	assert g.matches(special_type(.fuck_you))
	assert g.matches(special_type(.magic_5))
	assert g.matches(plain(.wild, .wild))
	assert identical(special_card(.sixty_nine, .red), plain(.red, .nine))
	assert !identical(special_card(.sixty_nine, .red), plain(.yellow, .nine))
}

fn test_draw_hierarchy() {
	mut g := new_game(Config{ human_seats: [], pacing: false, seed: 1 })
	g.reset_round()
	luck := g.deck.index(special_type(.luck))
	mut p := g.players[0]
	p.field << luck
	assert g.draw_count(p, 4, .attack) == 3
	assert g.draw_count(p, 1, .plain) == 1
	virus := g.deck.index(special_type(.virus))
	p.field << virus
	assert g.draw_count(p, 4, .attack) == 4
}

fn check_conservation(g &Game) {
	mut all := g.all_cards()
	all.sort()
	assert all.len == 432, 'cards on table: ${all.len}'
	for i in 0 .. all.len {
		assert all[i] == i
	}
}

fn test_simulated_rounds() {
	for sd in 1 .. 301 {
		mut g := new_game(Config{
			human_seats: []
			pacing:      false
			seed:        u64(sd)
			skill:       sd % 3
			debug:       true
		})
		g.play_rounds(3)
		check_conservation(g)
		assert g.round_complete
		mut total := 0
		for p in g.players {
			total += p.wins
		}
		assert total <= 6 // Yin/Yang teammates share a win
	}
}

fn test_simulated_elimination() {
	for sd in 1000 .. 1300 {
		mut g := new_game(Config{
			human_seats: []
			pacing:      false
			seed:        u64(sd)
			elimination: true
			debug:       true
		})
		g.play_rounds(3)
		check_conservation(g)
	}
}

fn test_rounds_usually_have_winners() {
	mut no_winner := 0
	mut turns_total := 0
	for sd in 200 .. 300 {
		mut g := new_game(Config{
			human_seats: []
			pacing:      false
			seed:        u64(sd)
		})
		g.play_rounds(1)
		if g.round_winner < 0 {
			no_winner++
		}
		turns_total += g.log.len
	}
	println('rounds without a winner: ${no_winner}/100, avg log lines ${turns_total / 100}')
	assert no_winner < 20
}
