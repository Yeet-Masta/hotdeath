package com.smorgasbork.hotdeath.engine

import kotlin.math.pow
import kotlin.math.sqrt
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import kotlin.random.Random

/**
 * AI player. Skill levels (per seat, from [GameConfig.skill]):
 *   0 = Weak    – plays the highest-value valid card; naive victim choice
 *   1 = Strong  – holds wilds while opponents have many cards; smarter heuristics;
 *                 targets the opponent closest to winning
 *   2 = Expert  – all of Strong, plus color-balance optimisation, endgame pressure
 *                 (skip cards to protect its own win), smarter v3 card use, and
 *                 a Monte Carlo lookahead: its best few plays are each played out
 *                 to the end of the round on guesses of the hidden cards
 *                 ([Lookahead]), and a play that clearly does better wins
 *
 * Strong and Expert also look ahead: they count the cards they have not seen
 * and remember who had to draw on which color, to judge whether the player
 * after them can follow a play. They pick plays and colors that leave
 * someone close to going out stuck, and plan their last two cards so the
 * final one stays playable. (Expert weighs this fully, Strong half.)
 *
 * Strong and Expert also stop the next player when they are about to go out,
 * shed points when anyone is close to winning, keep Holy Defender and
 * Fuck You for when they are attacked, get rid of the Shitter whenever they
 * can, and pick colors that let them dump their most expensive cards.
 *
 * Aggression biases attacks toward seats played by people.
 */
class ComputerController(private val random: Random = Random.Default) : PlayerController {

	private companion object {
		/** Hand size at or below which the AI is in "endgame" mode. */
		const val ENDGAME_HAND_SIZE = 3
		/** Bonus for skip-family cards that protect the AI's own endgame. */
		const val ENDGAME_SKIP_BONUS = 60
		/** Draw-penalty size at which the AI strongly prefers defenders. */
		const val DEFEND_THRESHOLD = 4
		/** Hand size at which an opponent is "about to go out". */
		const val THREAT_HAND_SIZE = 2
		/** Bonus for skip/draw cards that hit a next player who is about to go out. */
		const val STOP_BONUS = 70
		/** Cost of spending a defender when nothing is attacking. */
		const val SPEND_DEFENDER_COST = 40
		/** Bonus for getting the Shitter out of the hand. */
		const val DUMP_SHITTER_BONUS = 200
	}

	private var skill = 1
	private var aggression = 0

	private fun readSettings(game: Game, me: Player) {
		skill = game.config.skill(me.seat)
		aggression = game.config.aggression(me.seat)
	}

	// -------------------------------------------------------------------------
	// Decisions
	// -------------------------------------------------------------------------

	override suspend fun chooseNumCardsToDeal(game: Game, me: Player): Int = random.nextInt(11) + 5

	override suspend fun chooseColor(game: Game, me: Player): CardColor {
		readSettings(game, me)
		game.waitABit()
		// Pick the color we hold the most of so follow-up plays are more likely.
		// Stronger players also count what those cards are worth, to dump points.
		val values = if (skill >= 1) me.hand.estimateValue() else null
		val read = if (skill >= 1) TableRead(game, me) else null
		return bestColor(game, me, values, read, without = null)
	}

	/**
	 * The color to name: the one we can follow with most (and, for stronger
	 * players, dump the most points in), and that the player after us is
	 * least likely to follow.
	 */
	private fun bestColor(game: Game, me: Player, values: HandValue?, read: TableRead?, without: Card?): CardColor {
		val cards = me.hand.cards
		val next = game.getNextPlayer(me)
		var best = CardColor.RED
		var bestScore = Int.MIN_VALUE
		for (suit in CardColor.SUITS) {
			var count = 0
			var worth = 0
			for (c in cards) if (c !== without && c.color == suit) {
				count++
				if (values != null) worth += values.valueOf(c)
			}
			var s = count * 10 + worth / 5
			if (read != null && next !== me) s += (stuckBonus(next) * (1f - read.pFollow(next, suit, null)) / 2).toInt()
			// Naming a color we do not hold only makes sense to block someone.
			if (count == 0) s -= 15
			if (s > bestScore) {
				bestScore = s
				best = suit
			}
		}
		return best
	}

	override suspend fun chooseVictim(game: Game, me: Player, reason: VictimReason): Seat {
		readSettings(game, me)
		game.waitABit()
		// Ping is unblockable, so always aim it at the most threatening opponent.
		if (skill == 0 && reason != VictimReason.PING) return chooseVictimWeak(game, me)
		return fewestCardsOpponent(game, me) ?: fallbackVictim(game, me)
	}

	/**
	 * The active opponent with the fewest cards (closest to winning), treating
	 * people as having fewer cards the more aggressive this AI is.
	 */
	private fun fewestCardsOpponent(game: Game, me: Player): Seat? {
		var minCards = Int.MAX_VALUE
		var best: Seat? = null
		for (p in game.players.asReversed()) {
			if (p === me || !p.active) continue
			var count = p.hand.size
			if (p.isHuman) count -= aggression * 2
			if (count < minCards) {
				minCards = count
				best = p.seat
			}
		}
		return best
	}

	private fun fallbackVictim(game: Game, me: Player): Seat =
		game.players.firstOrNull { it !== me && it.active }?.seat ?: me.seat

	/** Clockwise from SOUTH when aggressive, otherwise counter-clockwise from EAST. */
	private fun chooseVictimWeak(game: Game, me: Player): Seat {
		val order = if (aggression > 3) game.players else game.players.asReversed()
		return order.firstOrNull { it !== me && it.active }?.seat ?: fallbackVictim(game, me)
	}

	// -------------------------------------------------------------------------
	// Turn
	// -------------------------------------------------------------------------

	override suspend fun takeTurn(game: Game, me: Player): TurnAction {
		readSettings(game, me)
		game.waitABit()

		val hand = me.hand
		if (!game.hasValidCards(hand)) {
			return if (me.hasTriedDrawing) TurnAction.Pass else TurnAction.Draw
		}

		// If we just drew, play it if legal – otherwise pass.
		me.lastDrawn?.let { drawn ->
			return if (game.checkCard(hand, drawn)) TurnAction.Play(drawn) else TurnAction.Pass
		}

		val values = hand.estimateValue()
		val read = if (skill >= 1 && !game.penalty.isActive) TableRead(game, me) else null
		val ctx = Context(
			game = game,
			me = me,
			values = values,
			opponentMinCards = minCardsRemaining(game, me),
			wildCount = hand.countSuit(CardColor.WILD),
			penaltyCards = game.penalty.numCards,
			baseBalance = colorBalance(hand, null),
			read = read,
			wildColor = if (read != null) bestColor(game, me, values, read, without = null) else null,
		)

		var maxTestVal = Int.MIN_VALUE
		var best: Card? = null
		val scored = ArrayList<Pair<Card, Int>>()
		for (tc in hand.cards) {
			val check = game.evaluate(hand, tc)
			if (check == PlayCheck.INVALID) continue
			// Always play a defender immediately when under a heavy penalty.
			if (check == PlayCheck.DEFENDER && ctx.penaltyCards >= DEFEND_THRESHOLD) return TurnAction.Play(tc)
			val testVal = scoreCandidate(ctx, tc)
			scored += tc to testVal
			if (testVal >= maxTestVal) {
				maxTestVal = testVal
				best = tc
			}
		}

		if (skill >= 2 && scored.size >= 2 && (game.paced || LookaheadLimits.inTests)) {
			lookahead(game, me, scored)?.let { best = it }
		}
		return best?.let { TurnAction.Play(it) } ?: TurnAction.Draw
	}

	/**
	 * Plays the most promising cards out to the end of the round on guesses
	 * of the hidden cards (see [Lookahead]), off the main thread, and returns
	 * the one that did best; null if there was no time.
	 */
	private suspend fun lookahead(game: Game, me: Player, scored: List<Pair<Card, Int>>): Card? {
		val top = scored.sortedByDescending { it.second }.take(LookaheadLimits.candidates).map { it.first }
		val look = Lookahead(game.capture(), game.config, me.seat, game.players.map { it.voids.toSet() }, Random(random.nextLong()))
		val ids = top.map { it.deckIndex }
		val deadline = System.nanoTime() + LookaheadLimits.ms * 1_000_000
		val pick = withContext(Dispatchers.Default) { look.best(ids, LookaheadLimits.rollouts, deadline) } ?: return null
		// The table may have changed while we thought (e.g. the seat was taken back).
		return top.firstOrNull { it.deckIndex == pick && it in me.hand }
	}

	private class Context(
		val game: Game,
		val me: Player,
		/** Card values of the whole hand, computed once per turn. */
		val values: HandValue,
		val opponentMinCards: Int,
		val wildCount: Int,
		val penaltyCards: Int,
		/** Color balance of the whole hand, computed once per turn. */
		val baseBalance: Double,
		/** What we can tell about the other hands; null when not looking ahead. */
		val read: TableRead?,
		/** The color we would name after a wild. */
		val wildColor: CardColor?,
	)

	/** Heuristic value of playing `tc`. Higher = more desirable. */
	private fun scoreCandidate(ctx: Context, tc: Card): Int {
		val base = ctx.values.valueOf(tc)
		if (skill == 0) return base

		var testVal = if (tc.color == CardColor.WILD) {
			// Hold wilds while opponents still have many cards AND the draw pile is healthy.
			val drawPileHealthy = ctx.game.drawPile.size > 15
			val opponentsHaveCards = ctx.wildCount < ctx.opponentMinCards - 1
			if (opponentsHaveCards && drawPileHealthy) 0 else base
		} else {
			base
		}

		testVal = adjustForMad(ctx, tc, testVal)
		testVal = adjustForSixtyNine(ctx, tc, testVal)
		testVal = adjustForMysteryDraw(ctx, tc, testVal)
		testVal = adjustForV3Cards(ctx, tc, testVal)
		testVal = adjustForThreat(ctx, tc, testVal, base)
		testVal = adjustForKeepers(ctx, tc, testVal)

		if (skill >= 2) {
			testVal = adjustForColorBalance(ctx, tc, testVal)
			testVal = adjustForEndgamePressure(ctx, tc, testVal)
		}
		testVal = adjustForLookahead(ctx, tc, testVal)

		if (ctx.penaltyCards >= DEFEND_THRESHOLD) testVal = adjustForDefender(ctx, tc, testVal)
		return testVal
	}

	// -------------------------------------------------------------------------
	// Heuristic adjustors
	// -------------------------------------------------------------------------

	private fun adjustForMad(ctx: Context, tc: Card, testVal: Int): Int {
		if (tc.type != CardType.YELLOW_1_MAD || ctx.game.activePlayerCount <= 3) return testVal
		val newHandValue = ctx.me.hand.estimateValue(tc).total
		return when {
			newHandValue < 10 -> testVal + 100
			newHandValue < 20 -> testVal + 70
			newHandValue < 50 -> 0
			else -> testVal - 20
		}
	}

	private fun adjustForSixtyNine(ctx: Context, tc: Card, testVal: Int): Int {
		if (tc.type != CardType.YELLOW_69) return testVal
		return ctx.values.total - ctx.me.hand.estimateValue(tc).total
	}

	private fun adjustForMysteryDraw(ctx: Context, tc: Card, testVal: Int): Int {
		if (tc.type != CardType.WILD_MYSTERY) return testVal
		val lpc = ctx.game.lastPlayedCard ?: return testVal
		if (lpc.type == CardType.YELLOW_69) return testVal + 200
		val n = lpc.value.number ?: return testVal
		return when {
			n <= 0 -> testVal
			n < 5 -> testVal + 15
			n < 8 -> testVal + 30
			else -> testVal + 50
		}
	}

	/**
	 *  - Backstab: bonus when the player before us is close to winning (they draw 2)
	 *  - Swap:     bonus when we hold more cards than the player before us
	 *  - Clone:    bonus proportional to the strength of the previous card
	 *  - Ping:     bonus the fewer cards the most threatening opponent holds
	 */
	private fun adjustForV3Cards(ctx: Context, tc: Card, testValIn: Int): Int {
		var testVal = testValIn
		val game = ctx.game
		when (tc.value) {
			CardValue.REVERSE_BACKSTAB -> {
				val before = game.getPlayerBefore(ctx.me)
				if (before !== ctx.me) {
					val theirCards = before.hand.size
					if (theirCards <= 3) testVal += 50 else if (theirCards <= 6) testVal += 25
				}
			}
			CardValue.REVERSE_SWAP -> {
				val before = game.getPlayerBefore(ctx.me)
				if (before !== ctx.me) {
					val delta = before.hand.size - ctx.me.hand.size // positive = we'd gain cards
					testVal += when {
						delta < -3 -> 60
						delta < 0 -> 30
						delta > 3 -> -40
						else -> -10
					}
				}
			}
			CardValue.CLONE -> {
				val prev = game.lastPlayedCard ?: return testVal - 10
				testVal += when (prev.value) {
					CardValue.WILD_DRAW -> 80
					CardValue.DRAW -> 40
					CardValue.DRAW_SPREAD -> 70
					CardValue.SKIP, CardValue.SKIP_DOUBLE -> 30
					else -> 10
				}
			}
			else -> if (tc.type == CardType.BLUE_1_PING) {
				testVal += 15
				testVal += when {
					ctx.opponentMinCards <= 1 -> 40
					ctx.opponentMinCards <= 2 -> 25
					ctx.opponentMinCards <= 3 -> 10
					else -> 0
				}
			}
		}
		return testVal
	}

	/**
	 * When the next player is about to go out, hit them with a skip or draw
	 * card; when anyone is close, get rid of expensive cards first.
	 */
	private fun adjustForThreat(ctx: Context, tc: Card, testValIn: Int, base: Int): Int {
		var testVal = testValIn
		val next = ctx.game.getNextPlayer(ctx.me)
		if (next !== ctx.me && next.hand.size <= THREAT_HAND_SIZE) {
			val v = tc.value
			if (v.isSkipFamily || v == CardValue.REVERSE_SKIP || v.isDrawFamily) testVal += STOP_BONUS
			else if (v.isReverseFamily && ctx.game.activePlayerCount > 2) testVal += STOP_BONUS / 3
		}
		if (ctx.opponentMinCards <= THREAT_HAND_SIZE) testVal += base / 2
		return testVal
	}

	/** Keep defenders for real attacks; never keep the Shitter. */
	private fun adjustForKeepers(ctx: Context, tc: Card, testVal: Int): Int = when {
		tc.type == CardType.YELLOW_0_SHITTER -> testVal + DUMP_SHITTER_BONUS
		ctx.game.penalty.isActive -> testVal
		(tc.type == CardType.RED_0_HD || tc.type == CardType.BLUE_0_FUCK_YOU) && ctx.me.hand.size > ENDGAME_HAND_SIZE ->
			testVal - SPEND_DEFENDER_COST
		else -> testVal
	}

	/** Near our own win, prefer cards that stop opponents from going out first. */
	private fun adjustForEndgamePressure(ctx: Context, tc: Card, testValIn: Int): Int {
		var testVal = testValIn
		if (ctx.me.hand.size > ENDGAME_HAND_SIZE) return testVal
		val v = tc.value
		if (v.isSkipFamily || v == CardValue.REVERSE_SKIP) testVal += ENDGAME_SKIP_BONUS
		if (v.isDrawFamily) testVal += ENDGAME_SKIP_BONUS / 2
		// Save the wild if a matching color card will do.
		if (tc.color == CardColor.WILD && ctx.me.hand.countSuit(ctx.game.currColor) > 0) testVal -= 20
		return testVal
	}

	/** Under a draw penalty, strongly reward a legal defender. */
	private fun adjustForDefender(ctx: Context, tc: Card, testVal: Int): Int {
		val isDefender = tc.type == CardType.RED_0_HD || tc.type == CardType.BLUE_0_FUCK_YOU
				|| tc.type == CardType.GREEN_3_AIDS || tc.type == CardType.RED_5_MAGIC
		val isStack = tc.value == CardValue.WILD_DRAW && ctx.game.penalty.origCard?.value == CardValue.WILD_DRAW
		return if (isDefender || isStack) testVal + ctx.penaltyCards * 15 else testVal
	}

	private fun adjustForColorBalance(ctx: Context, tc: Card, testVal: Int): Int {
		if ((ctx.opponentMinCards + aggression / 3) <= 3) return testVal
		if (ctx.baseBalance == 0.0) return testVal
		val change = (colorBalance(ctx.me.hand, tc) - ctx.baseBalance) / ctx.baseBalance
		return when {
			change < -0.5 -> testVal + 40
			change < -0.25 -> testVal + 20
			change > 0.5 -> testVal - 40
			change > 0.25 -> testVal - 20
			else -> testVal
		}
	}

	// -------------------------------------------------------------------------
	// Lookahead
	// -------------------------------------------------------------------------

	/**
	 * What this player can tell about the other hands: the cards it has not
	 * seen (deck minus its hand, the discard pile and face-up cards), and the
	 * colors each player is known to be out of.
	 */
	private class TableRead(game: Game, private val me: Player) {
		private val byColor = IntArray(CardColor.entries.size)
		private val byValue = IntArray(CardValue.entries.size)
		private var unseen = 0

		init {
			val seen = HashSet<Card>(game.deck.cards.size)
			seen.addAll(me.hand.cards)
			seen.addAll(game.discardPile.asList)
			for (p in game.players) if (p !== me) for (c in p.hand.cards) if (p.hand.isVisible(c)) seen += c
			for (c in game.deck.cards) if (c !in seen) {
				byColor[c.color.ordinal]++
				byValue[c.value.ordinal]++
				unseen++
			}
		}

		/** Chance that [p] holds a card that plays on [color] (and [value], if given). */
		fun pFollow(p: Player, color: CardColor, value: CardValue?): Float {
			if (p === me || !p.active) return 1f
			var hidden = 0
			for (c in p.hand.cards) {
				if (!p.hand.isVisible(c)) hidden++
				else if (c.color == color || c.color == CardColor.WILD || (value != null && c.value == value)) return 1f
			}
			if (hidden == 0 || unseen == 0) return 0f
			// They had to draw on this color and have not been given cards since.
			if (color in p.voids) return if (value == null) 0f else 0.1f
			var fits = byColor[color.ordinal] + byColor[CardColor.WILD.ordinal]
			if (value != null) fits += byValue[value.ordinal] / 2
			val miss = 1f - (fits.toFloat() / unseen).coerceIn(0f, 1f)
			var none = 1f
			repeat(hidden) { none *= miss }
			return 1f - none
		}
	}

	/** How much leaving [p] unable to play is worth: a lot when they are about to go out. */
	private fun stuckBonus(p: Player): Float {
		val urgency = when (p.hand.size) {
			0 -> 0f
			1 -> 1f
			2 -> 0.7f
			3 -> 0.4f
			4 -> 0.2f
			else -> 0.08f
		}
		return 10f + 90f * urgency
	}

	/**
	 * Who [tc] passes over (they lose their turn) and who then plays, or null
	 * for cards that start an attack instead.
	 */
	private fun turnAfter(game: Game, me: Player, tc: Card): Pair<List<Player>, Player>? {
		val v = tc.value
		if (game.activePlayerCount < 2 || v == CardValue.WILD_DRAW || v == CardValue.DRAW_SPREAD) return null
		// Reverse-Skip turns the play around first, then skips.
		val step: (Player) -> Player =
			if (v == CardValue.REVERSE_SKIP) game::getPlayerBefore else { p -> game.getNextPlayer(p) }
		val skips = when {
			v == CardValue.SKIP_DOUBLE && game.activePlayerCount > 2 -> 2
			v.isSkipFamily || v == CardValue.REVERSE_SKIP || v == CardValue.DRAW -> 1
			else -> 0
		}
		if (skips == 0 && v.isReverseFamily) {
			return emptyList<Player>() to if (game.activePlayerCount == 2) me else game.getPlayerBefore(me)
		}
		val passed = ArrayList<Player>(skips)
		var p = step(me)
		repeat(skips) {
			if (p !== me) passed += p
			p = step(p)
		}
		return passed to p
	}

	/**
	 * One play ahead: will whoever plays next be able to follow this card?
	 * And with two cards left, keep the one that can follow it.
	 */
	private fun adjustForLookahead(ctx: Context, tc: Card, testValIn: Int): Int {
		val read = ctx.read ?: return testValIn
		val weight = if (skill >= 2) 1f else 0.5f
		val me = ctx.me
		val color = if (tc.color == CardColor.WILD) ctx.wildColor ?: return testValIn else tc.color
		var bonus = 0f

		// Players a skip or draw passes over are certainly stuck; the one who
		// plays next is stuck only if they cannot follow.
		turnAfter(ctx.game, me, tc)?.let { (passed, f) ->
			for (p in passed) bonus += stuckBonus(p)
			if (f !== me) bonus += stuckBonus(f) * (1f - read.pFollow(f, color, tc.value))
		}

		val cards = me.hand.cards
		if (cards.size == 2) {
			val last = if (cards[0] === tc) cards[1] else cards[0]
			bonus += if (last.color == CardColor.WILD || last.color == color || last.value == tc.value) 60f else -30f
		}

		var follow = 0
		for (c in cards) if (c !== tc && (c.color == color || c.value == tc.value || c.color == CardColor.WILD)) follow++
		bonus += follow * 3f

		return testValIn + (bonus * weight).toInt()
	}

	// -------------------------------------------------------------------------
	// Helpers
	// -------------------------------------------------------------------------

	/** Spread of the four suit counts (lower = more balanced), optionally without one card. */
	internal fun colorBalance(hand: Hand, exclude: Card?): Double {
		val totals = IntArray(4)
		for (c in hand.cards) {
			if (c === exclude) continue
			val i = CardColor.SUITS.indexOf(c.color)
			if (i >= 0) totals[i]++
		}
		val avg = totals.sum() / 4.0
		return sqrt(totals.sumOf { (it - avg).pow(2) })
	}

	private fun minCardsRemaining(game: Game, me: Player): Int =
		game.players.filter { it !== me && it.active }.minOfOrNull { it.hand.size } ?: Int.MAX_VALUE
}
