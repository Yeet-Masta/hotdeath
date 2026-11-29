package com.smorgasbork.hotdeath.engine

import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.launch
import kotlin.math.sqrt
import kotlin.random.Random

/** How hard the expert thinks; settable for benchmarks. */
internal object LookaheadLimits {
	/** Time per play. */
	@JvmField var ms = 350L
	/** Rollouts per candidate, time allowing. */
	@JvmField var rollouts = 24
	/** Most cards compared (the heuristic's best ones). */
	@JvmField var candidates = 4
	/** Unpaced games (tests) skip the lookahead unless this is set. */
	@JvmField var inTests = false
}

/**
 * Monte Carlo lookahead for the expert computer player.
 *
 * Each candidate play is tried on many guesses of the hidden cards: the
 * cards this player cannot see (other hands' face-down cards and the draw
 * pile) are shuffled and dealt back out, keeping hand sizes, face-up cards
 * and the colors players are known to be out of. Each guess is then played
 * to the end of the round by quick computer players, and the play that
 * leaves this player with the fewest points against the others wins.
 *
 * Everything works on copies restored from a [GameSnapshot], so it never
 * touches the real game and can run on a background thread.
 */
internal class Lookahead(
	private val snapshot: GameSnapshot,
	private val config: GameConfig,
	private val me: Seat,
	/** Colors each seat is known to be out of, indexed by seat. */
	private val voids: List<Set<CardColor>>,
	private val random: Random,
) {
	private val deck = CardDeck(snapshot.deckType)

	private companion object {
		/** Fewer rollouts than this say too little to go against the heuristic. */
		const val MIN_RUNS = 6
	}

	/** Quick players for the rollouts: no lookahead of their own, no people, no delays. */
	private val rolloutConfig = object : GameConfig by config {
		override val humanSeats: Set<Seat> get() = emptySet()
		override val cheatLevel: Int get() = 0
		override val pauseLength: Int get() = 0
		override val turnSeconds: Int get() = 0
		override fun skill(seat: Seat) = 1
		override fun aggression(seat: Seat) = 0
	}

	/**
	 * The best of [candidates] (deck indices, the heuristic's favourite first),
	 * playing each out [perCandidate] times, or fewer if [deadline]
	 * ([System.nanoTime]) passes. Every candidate is played on the same
	 * guesses, and another card replaces the favourite only when it does
	 * clearly better on them: one lucky guess must not override a sound play.
	 */
	suspend fun best(candidates: List<Int>, perCandidate: Int, deadline: Long): Int? {
		if (candidates.size < 2) return candidates.firstOrNull()
		// Per candidate: sum and sum of squares of (its result - the favourite's).
		val sum = DoubleArray(candidates.size)
		val sq = DoubleArray(candidates.size)
		var runs = 0
		while (runs < perCandidate && System.nanoTime() < deadline) {
			val guess = guess()
			val seed = random.nextInt()
			val base = playOut(guess, candidates[0], seed)
			for (i in 1 until candidates.size) {
				val d = playOut(guess, candidates[i], seed) - base
				sum[i] += d
				sq[i] += d * d
			}
			runs++
		}
		if (runs < MIN_RUNS) return null
		var best = 0
		var bestGain = 0.0
		for (i in 1 until candidates.size) {
			val mean = sum[i] / runs
			val sd = sqrt(((sq[i] / runs) - mean * mean).coerceAtLeast(0.0) * runs / (runs - 1))
			// Fewer points is better: a clear gain is a mean below zero by two standard errors.
			val gain = -mean - 2 * sd / sqrt(runs.toDouble())
			if (gain > bestGain) {
				bestGain = gain
				best = i
			}
		}
		return candidates[best]
	}

	/** Deals the cards this player cannot see back out at random. */
	private fun guess(): GameSnapshot {
		val s = snapshot
		val pool = ArrayList<Int>(s.drawPile)
		val keep = List(4) { ArrayList<Int>() }
		val need = IntArray(4)
		for ((i, ps) in s.players.withIndex()) {
			val faceUp = ps.faceUp ?: config.faceUp
			for (c in ps.heldCards) {
				if (i == me.index || faceUp || c in ps.revealed) keep[i] += c
				else {
					pool += c
					need[i]++
				}
			}
		}
		pool.shuffle(random)
		// Players known to be out of colors first, while cards that fit them remain.
		for (i in (0 until 4).sortedByDescending { voids[it].size }) {
			val out = voids[i]
			var n = need[i]
			if (out.isNotEmpty()) {
				val cards = pool.iterator()
				while (n > 0 && cards.hasNext()) {
					val c = cards.next()
					val col = deck[c]?.color
					if (col != CardColor.WILD && col !in out) {
						keep[i] += c
						cards.remove()
						n--
					}
				}
			}
			repeat(n) { keep[i] += pool.removeAt(pool.lastIndex) }
		}
		return s.copy(
			drawPile = pool,
			players = s.players.mapIndexed { i, ps -> ps.copy(heldCards = keep[i]) },
		)
	}

	/** This player's points minus the others' average once the round is played out. */
	private suspend fun playOut(s: GameSnapshot, card: Int, seed: Int): Double {
		val r = Random(seed)
		val g = Game.restore(s, rolloutConfig, r, pacing = false) { seat ->
			val ai = ComputerController(Random(r.nextInt()))
			if (seat == me) FirstPlay(card, ai) else ai
		}
		// With no delays and no people, the round runs straight through until
		// it waits for the next round (or the game ends).
		coroutineScope {
			val job = launch(start = CoroutineStart.UNDISPATCHED) { g.run() }
			job.cancel()
		}
		val mine = g.player(me).lastScore
		val others = g.players.filter { it.seat != me }.sumOf { it.lastScore } / 3.0
		return mine - others
	}

	/** Makes [card] this seat's next play, then hands every decision to [rest]. */
	private class FirstPlay(private val card: Int, private val rest: PlayerController) : PlayerController by rest {
		private var played = false

		override suspend fun takeTurn(game: Game, me: Player): TurnAction {
			if (played) return rest.takeTurn(game, me)
			played = true
			val c = game.deck[card]
			return if (c != null && game.checkCard(me.hand, c)) TurnAction.Play(c) else rest.takeTurn(game, me)
		}
	}
}
