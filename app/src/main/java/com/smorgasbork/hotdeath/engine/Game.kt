package com.smorgasbork.hotdeath.engine

import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.first
import kotlin.random.Random

/**
 * The Hot Death rules engine: drives the round/turn state machine and all
 * card effects.
 *
 * Threading model: [run] is a suspend function meant to run on the main
 * dispatcher. All waiting (animation pacing, player decisions, the next-round
 * tap) suspends instead of blocking, so the UI can read game state directly
 * from the same thread without locks. The engine never touches Android
 * classes; it reports what happened through [listener].
 *
 * The rules are split by topic into extensions on this class: which cards
 * may be played (PlayRules.kt), what special cards do (SpecialCards.kt),
 * settling attacks (Penalties.kt) and saving the state (GameSnapshot.kt).
 */
class Game private constructor(
	val config: GameConfig,
	val deck: CardDeck,
	private val random: Random,
	/** False in tests: skip all animation delays. */
	private val pacing: Boolean,
	/** Chooses who plays each seat instead of [GameConfig.humanSeats] (lookahead, tests). */
	controllerFor: ((Seat) -> PlayerController)? = null,
) {

	val deckType: DeckType get() = deck.deckType
	/** Animations and delays are on (a real game, not a test or a lookahead rollout). */
	val paced: Boolean get() = pacing
	val standardRules: Boolean get() = deckType.standardRules

	val players: List<Player> = Seat.entries.map { seat ->
		val controller = controllerFor?.invoke(seat)
			?: if (seat in config.humanSeats) HumanController() else ComputerController()
		Player(seat, controller)
	}

	val southPlayer: Player get() = players[Seat.SOUTH.index]

	/** The controller for a person's seat, or null for a computer seat. */
	fun humanController(seat: Seat): HumanController? = player(seat).controller as? HumanController

	/** True while at least one person is still in the round. */
	val anyHumanActive: Boolean get() = players.any { it.isHuman && it.active }

	var listener: GameListener? = null
	var logger: (String) -> Unit = {}

	// ── table state ───────────────────────────────────────────────────────────

	val drawPile = CardPile()
	val discardPile = CardPile()
	val penalty = Penalty()

	var currPlayer: Player? = null
		internal set
	var dealer: Player? = null
		private set
	internal var nextPlayerPreset: Player? = null
	private var numCardsToDeal = 0

	var lastPlayedCard: Card? = null
		internal set
	internal var prevCard: Card? = null

	var direction: Direction = Direction.NONE
		internal set
	var currColor: CardColor? = null
		internal set
	internal var cardsPlayed = 0
	internal var forceDrawing = false

	// ── round / UI state ──────────────────────────────────────────────────────

	var roundComplete: Boolean = true
		private set
	var waitingToStartRound: Boolean = false
		private set
	var gameOver: Boolean = false
		private set
	/** Seat with the lowest score once the game is over. */
	var gameWinner: Seat? = null
		private set
	var fastForward: Boolean = false
		private set

	var showNextRoundButton: Boolean = false
		private set
	var showFastForwardButton: Boolean = false
		private set
	var showMenu: Boolean = false
		private set
	var pendingPrompt: Prompt? = null
		private set
	/** Who must answer [pendingPrompt]. */
	var promptSeat: Seat? = null
		private set

	/** The person whose decision is timed, while the clock runs. */
	var clockSeat: Seat? = null
		private set
	/** When [clockSeat]'s time runs out ([System.currentTimeMillis]). */
	var clockDeadline: Long = 0
		private set

	/** What the direction indicator currently shows (for views attaching mid-game). */
	var indicatorDirection: Direction = Direction.NONE
		private set
	var indicatorColor: CardColor? = null
		private set

	/** State at the last turn boundary; what gets saved. Null until a round runs. */
	var snapshot: GameSnapshot? = null
		private set

	private val paused = MutableStateFlow(false)
	private var nextRoundSignal: CompletableDeferred<Unit>? = null
	private var resuming = false

	internal val cp: Player get() = currPlayer!!

	val activePlayerCount: Int get() = players.count { it.active }
	val roundIsActive: Boolean get() = !waitingToStartRound && !gameOver
	val currPlayerUnderAttack: Boolean get() = penalty.isActive
	val currPlayerHasDrawn: Boolean get() = currPlayer?.hasTriedDrawing == true

	fun player(seat: Seat): Player = players[seat.index]

	// =========================================================================
	// Main loop
	// =========================================================================

	suspend fun run() {
		if (resuming) {
			resuming = false
			if (roundComplete) {
				setShowNextRound(true)
				waitForNextRound()
				startRound()
			} else {
				emit(GameEvent.PointerMoved(cp.seat, Direction.NONE, 0))
				announceIndicator(direction, currColor)
				if (!anyHumanActive) setShowFastForward(true)
			}
		} else {
			startGame()
		}

		while (!gameOver) {
			runRound()
			if (!gameOver) {
				waitForNextRound()
				startRound()
			}
		}
		changed()
	}

	private suspend fun startGame() {
		resetGame()
		startRound()
	}

	private fun resetGame() {
		gameOver = false
		gameWinner = null
		for (p in players) p.resetGame(config.faceUp)
		dealer = players[random.nextInt(4)]
	}

	private fun resetRound() {
		direction = Direction.CLOCKWISE
		drawPile.apply { while (!isEmpty) draw(); addAll(deck.cards) }
		discardPile.apply { while (!isEmpty) draw() }
		cardsPlayed = 0
		roundComplete = false
		indicatorDirection = Direction.NONE
		indicatorColor = null
		emit(GameEvent.RoundReset)
		for (p in players) p.resetRound(config.faceUp)
		penalty.reset()
		lastPlayedCard = null
		prevCard = null
		nextPlayerPreset = null
	}

	private suspend fun startRound() {
		awaitUnpaused()
		setShowNextRound(false)
		resetRound()
		currPlayer = dealer
		emit(GameEvent.PointerMoved(cp.seat, Direction.NONE, 0))

		drawPile.shuffle(random)

		val d = dealer!!
		numCardsToDeal = if (standardRules) 7 else d.controller.chooseNumCardsToDeal(this, d)

		waitABit(2)
		dealHands()
		postDealHands()
		waitABit()
	}

	private suspend fun runRound() {
		while (true) {
			snapshot = capture()
			awaitUnpaused()
			if (roundComplete) return
			if (cardsPlayed >= STALEMATE_PLAYS) {
				// With few players and an empty draw pile, attack cards can cycle
				// between hands forever. Call it: the lowest hand wins the round.
				message(GameMessage.Stalemate)
				finishRound(players.filter { it.active }.minBy { it.hand.calculateValue().total })
				return
			}
			if (!advanceRound()) return
		}
	}

	private suspend fun waitForNextRound() {
		message(GameMessage.TapDrawPile)
		waitingToStartRound = true
		val signal = CompletableDeferred<Unit>()
		nextRoundSignal = signal
		changed()
		signal.await()
	}

	// =========================================================================
	// Dealing
	// =========================================================================

	private suspend fun dealHands() {
		awaitUnpaused()
		val d = dealer!!
		message(GameMessage.Dealing(d.seat, numCardsToDeal))
		var p = getNextPlayer(d)
		repeat(4 * numCardsToDeal) {
			val c = drawPile.draw() ?: return@repeat
			p.hand.add(c)
			emit(GameEvent.CardDealt(c, d.seat, p.seat, p.hand.isVisible(c), animMs()))
			waitABit(60)
			p = getNextPlayer(p)
		}
		waitABit(2)
	}

	private fun isCheatCard(c: Card): Boolean = when (c.type) {
		CardType.RED_0_HD, CardType.RED_2_GLASNOST, CardType.RED_5_MAGIC, CardType.RED_D_SPREADER,
		CardType.YELLOW_69, CardType.GREEN_D_SPREADER, CardType.WILD_MYSTERY, CardType.GREEN_3_AIDS,
		CardType.WILD_DB, CardType.BLUE_2_SHIELD, CardType.GREEN_4_IRISH, CardType.WILD_DRAW_FOUR -> true
		else -> false
	}

	private suspend fun postDealHands() {
		for (p in players) {
			if (p.hand.hasAllBastardCards()) {
				message(GameMessage.AllBastardCards(p.seat))
				finishRound(p)
				return
			}
		}

		// People see their own cards turn over; nobody else does.
		val humans = players.filter { it.isHuman }
		for (p in humans) {
			p.hand.sort()
			for (c in p.hand.heldCards) emit(GameEvent.CardFlipped(c, animMs()))
		}
		if (humans.isNotEmpty()) waitABit()

		// Cheat (single-player only): swap good cards from the draw pile into the human hand.
		val cheater = humans.singleOrNull()
		var cheatLevel = if (cheater != null) config.cheatLevel else 0
		var i = drawPile.size - 1
		while (i >= 0 && cheatLevel > 0) {
			val newCard = drawPile[i]
			if (newCard != null && isCheatCard(newCard)) {
				val pos = drawPile.remove(newCard)
				if (pos != -1) {
					val oldCard = cheater!!.hand.swapRandom(newCard, random)
					drawPile.insert(oldCard, pos)
					emit(GameEvent.CheatSwap(cheater.seat, newCard, oldCard, animMs()))
					waitABit(2)
					cheatLevel--
				}
			}
			i--
		}

		do {
			val c = drawPile.draw() ?: break
			lastPlayedCard = c
			currColor = c.color
			discardPile.add(c)
			if ((c.value == CardValue.REVERSE || c.value == CardValue.REVERSE_SKIP) && !standardRules) {
				changeDirection()
			}
			animateDiscard(c, null)
		} while (standardRules && currColor == CardColor.WILD)

		if (!standardRules) handleSpecialCards(virtualPlayer = true)

		if (nextPlayerPreset != null || standardRules) currPlayer = nextPlayer()
	}

	// =========================================================================
	// Turns
	// =========================================================================

	private suspend fun advanceRound(): Boolean {
		val p = currPlayer ?: return false

		if (p.isHuman) {
			message(GameMessage.YourPlay(p.seat))
			setShowMenu(true)
		} else {
			setShowMenu(false)
		}

		val action = if (penalty.isActive && !hasValidCards(p.hand)) {
			// Nothing can answer the attack: take it.
			waitABit()
			TurnAction.Pass
		} else {
			p.controller.takeTurn(this, p)
		}

		if (hasValidCards(p.hand) && action != TurnAction.Pass) {
			if (!handleValidCardsTurn(action)) return false
		} else {
			handleNoValidCardsTurn()
		}

		// Check for a winner after every player action.
		for (pl in players) {
			val h = pl.hand
			val allBastard = h.hasAllBastardCards()
			if (allBastard) message(GameMessage.AllBastardCards(pl.seat))
			if ((allBastard || h.isEmpty) && !penalty.isActive) {
				finishRound(pl)
				return false
			}
		}
		return true
	}

	private suspend fun handleValidCardsTurn(action: TurnAction): Boolean {
		when (action) {
			is TurnAction.Play -> return executeCardPlay(action.card)
			TurnAction.Draw -> if (!cp.hasTriedDrawing) executeDrawCard()
			TurnAction.Pass -> {}
		}
		return true
	}

	private suspend fun executeCardPlay(card: Card): Boolean {
		val p = cp
		prevCard = lastPlayedCard
		lastPlayedCard = card
		p.hand.remove(card)
		logger("${p.seat} plays ${card.type}")
		cardsPlayed++
		discardPile.add(card)

		if (card.value == CardValue.REVERSE || card.value == CardValue.REVERSE_SKIP ||
			(card.type == CardType.BLUE_0_FUCK_YOU && (penalty.victim === p || penalty.secondaryVictim === p))) {
			changeDirection()
		}

		currColor = card.color
		animateDiscard(card, p.seat)
		handleSpecialCards(virtualPlayer = false)

		// if the previous player set us up, and we did not throw something
		// that negates the penalty, we get penalized now
		if (penalty.isActive
			&& (penalty.victim === currPlayer
					|| lastPlayedCard?.type == CardType.YELLOW_1_MAD
					|| penalty.victim == null && penalty.secondaryVictim === currPlayer)) {
			assessPenalty()
		}
		if (!penalty.isActive && cp.hand.isEmpty) {
			finishRound(cp)
			return false
		}
		currPlayer = nextPlayer()
		return true
	}

	private suspend fun executeDrawCard() {
		val p = cp
		val card = playerDraws(p) ?: return
		p.voids.clear()
		emit(GameEvent.CardDrawn(card, p.seat, p.hand.isVisible(card), animMs()))
		waitABit(2)
		logger("${p.seat} draws ${card.type}")
	}

	private suspend fun handleNoValidCardsTurn() {
		if (penalty.isActive) {
			assessPenalty()
			if (currColor == CardColor.WILD) {
				currColor = cp.controller.chooseColor(this, cp)
				announceIndicator(direction, currColor)
			}
			currPlayer = nextPlayer()
		} else if (cp.hasTriedDrawing) {
			currPlayer = nextPlayer()
		} else {
			val p = cp
			// Nothing in this hand fit: everyone now knows it holds none of this color.
			p.voids.clear()
			currColor?.takeIf { it != CardColor.WILD }?.let { p.voids += it }
			val card = playerDraws(p) ?: return
			emit(GameEvent.CardDrawn(card, p.seat, p.hand.isVisible(card), animMs()))
			waitABit(2)
			logger("${p.seat} draws a card")
			message(GameMessage.PlayerDrawsCard(p.seat))
			if (!hasValidCards(p.hand)) currPlayer = nextPlayer()
		}
	}

	/** A player voluntarily draws one card. */
	private fun playerDraws(p: Player): Card? {
		p.hasTriedDrawing = true
		val c = drawFromPile() ?: return null
		p.hand.add(c)
		p.lastDrawn = c
		return c
	}

	// =========================================================================
	// Player navigation
	// =========================================================================

	fun getNextPlayer(from: Player? = null): Player = step(from ?: cp, direction)

	/** The active player who plays immediately before `from` in the current direction. */
	fun getPlayerBefore(from: Player): Player = step(from, direction.reversed())

	private fun step(from: Player, dir: Direction): Player {
		var p = from
		for (i in 0 until 4) {
			p = if (dir == Direction.CLOCKWISE) players[p.seat.number % 4] else players[(p.seat.number + 2) % 4]
			if (p.active) return p
		}
		return p
	}

	internal suspend fun nextPlayer(): Player {
		var dir = direction
		cp.resetLastDrawn()

		val preset = nextPlayerPreset
		val p = if (preset != null) {
			nextPlayerPreset = null
			dir = Direction.NONE
			preset
		} else {
			getNextPlayer()
		}

		if (p !== currPlayer) {
			emit(GameEvent.PointerMoved(p.seat, dir, animMs()))
			waitABit(2)
		}
		return p
	}

	// =========================================================================
	// Round finish / scoring
	// =========================================================================

	internal suspend fun finishRound(winner: Player) {
		fastForward = false
		setShowFastForward(false)
		setShowMenu(false)
		announceIndicator(direction, null)

		dealer = winner
		calculateScore(winner)
		roundComplete = true

		for (p in players) {
			p.active = true
			revealHand(p)
		}

		message(GameMessage.RoundWinner(winner.seat))

		val endScore = if (standardRules) 500 else 1000
		if (players.any { it.totalScore >= endScore }) gameOver = true

		snapshot = capture()
		if (!gameOver) {
			setShowNextRound(true)
		} else {
			gameWinner = players.minByOrNull { it.totalScore }!!.seat
		}
		changed()
	}

	private fun calculateScore(winner: Player) {
		val scores = IntArray(4)
		for ((i, p) in players.withIndex()) {
			if (p.hand.hasAllBastardCards()) continue
			val v = p.hand.calculateValue()
			scores[i] = v.total
			p.virusPenalty += 10 * v.aidsCount
		}
		val maxScore = maxOf(0, scores.maxOrNull() ?: 0)

		// Shitter penalty: whoever holds the Shitter inherits the highest score.
		for ((i, p) in players.withIndex()) {
			if (!p.hand.hasAllBastardCards() && p.hand.has(CardType.YELLOW_0_SHITTER)) scores[i] = maxScore
			p.lastScore = scores[i]
			val virusPen = if (p === winner) 0 else p.virusPenalty
			p.lastVirusPenalty = virusPen
			p.totalScore += scores[i] + virusPen
		}
	}

	private suspend fun revealHand(p: Player) = animateFlips(p.hand.revealAll())

	internal suspend fun placeOnTable(p: Player) = animateFlips(p.hand.moveAllToTable())

	private suspend fun animateFlips(cards: List<Card>) {
		cards.forEachIndexed { i, c ->
			emit(GameEvent.CardFlipped(c, animMs()))
			waitABit(if (i == cards.lastIndex) 2 else 120)
		}
	}

	// =========================================================================
	// Draw pile
	// =========================================================================

	internal fun drawFromPile(): Card? {
		if (drawPile.isEmpty) {
			return if (rolloverDiscardPile() > 0) drawPile.draw() else null
		}
		val c = drawPile.draw()
		// Proactively roll over if the draw pile is now empty and the discard pile has enough cards.
		// Quietly: the drawn card is not in a hand yet, so the table is not in a state to show.
		if (drawPile.isEmpty && discardPile.size >= 5) rolloverDiscardPile(notify = false)
		return c
	}

	internal fun rolloverDiscardPile(notify: Boolean = true): Int {
		val numPlayed = discardPile.size
		if (numPlayed > 1) {
			val topCard = discardPile.draw()!!
			message(GameMessage.ShufflingDiscard(numPlayed - 1))
			while (!discardPile.isEmpty) drawPile.add(discardPile.draw()!!)
			drawPile.shuffle(random)
			discardPile.add(topCard)
			if (notify) changed()
			return numPlayed - 1
		}
		if (!forceDrawing) {
			changed()
			message(GameMessage.DiscardEmpty)
		}
		return 0
	}

	// =========================================================================
	// Pacing
	// =========================================================================

	/** Base delay between actions, from the game-speed setting. */
	fun delayMs(): Long {
		if (fastForward) return 0
		if (!anyHumanActive) return 250
		return when (config.pauseLength) {
			0 -> 700
			1 -> 1200
			2 -> 1700
			3 -> 2900
			else -> 4000
		}
	}

	internal fun animMs(): Long = if (pacing) delayMs() / 4 else 0

	internal suspend fun waitABit(div: Int = 1) {
		if (!pacing) return
		val d = delayMs() / div
		if (d > 0) delay(d)
	}

	fun pause() {
		paused.value = true
	}

	fun unpause() {
		paused.value = false
	}

	private suspend fun awaitUnpaused() {
		paused.first { !it }
	}

	// =========================================================================
	// UI input (call on the main thread)
	// =========================================================================

	/** [seat] taps the draw pile (draw a card, or start the next round). */
	fun drawPileTapped(seat: Seat) {
		if (waitingToStartRound) {
			requestNextRound()
			return
		}
		val p = currPlayer
		if (p == null || p.seat != seat || !p.isHuman || penalty.isActive) return
		humanController(seat)?.submitTurn(TurnAction.Draw)
	}

	fun discardPileTapped() {
		if (waitingToStartRound) requestNextRound()
	}

	fun requestNextRound() {
		if (!waitingToStartRound) return
		waitingToStartRound = false
		showNextRoundButton = false
		nextRoundSignal?.complete(Unit)
		nextRoundSignal = null
		changed()
	}

	fun humanPass(seat: Seat) {
		val p = currPlayer ?: return
		if (p.seat == seat && p.isHuman) humanController(seat)?.submitTurn(TurnAction.Pass)
	}

	fun humanPlay(seat: Seat, c: Card) {
		val p = currPlayer ?: return
		val h = humanController(seat) ?: return
		if (p.seat != seat) {
			// Tapping a card on someone else's turn: say so.
			if (roundIsActive && player(seat).isHuman && c in player(seat).hand && pendingPrompt == null)
				message(GameMessage.CardNoGood(seat, NoGoodReason.NotYourTurn))
			return
		}
		if (!p.isHuman || !roundIsActive || !h.awaitingTurn || c !in p.hand) return
		if (checkCard(p.hand, c)) h.submitTurn(TurnAction.Play(c))
		else message(GameMessage.CardNoGood(seat, whyInvalid(p.hand, c)))
	}

	/** Answers the open prompt, if it belongs to [seat]. */
	fun submitColor(seat: Seat, c: CardColor) {
		if (promptSeat == seat && c != CardColor.WILD) humanController(seat)?.submitColor(c)
	}

	fun submitVictim(seat: Seat, victim: Seat) {
		val p = pendingPrompt as? Prompt.Victim ?: return
		if (promptSeat == seat && victim in p.options) humanController(seat)?.submitVictim(victim)
	}

	fun submitNumCardsToDeal(seat: Seat, n: Int) {
		if (promptSeat == seat) humanController(seat)?.submitNumCardsToDeal(n)
	}

	/** A person left: a computer plays that seat from now on. */
	fun handOverToComputer(seat: Seat) {
		val h = humanController(seat) ?: return
		h.handOver()
		if (!anyHumanActive && roundIsActive) setShowFastForward(true)
		changed()
	}

	/** A person (e.g. one who reconnected) plays [seat] again. */
	fun takeBack(seat: Seat) {
		val h = humanController(seat) ?: return
		if (h.autopilot == null) return
		h.takeBack()
		fastForward = false
		showFastForwardButton = false
		changed()
	}

	fun startFastForward() {
		fastForward = true
		showFastForwardButton = false
		changed()
	}

	// =========================================================================
	// Internal helpers
	// =========================================================================

	/** A person can now act on their turn. */
	internal fun turnStarted() = changed()

	internal fun startClock(seat: Seat, limitMs: Long) {
		clockSeat = seat
		clockDeadline = System.currentTimeMillis() + limitMs
	}

	internal fun stopClock() {
		if (clockSeat == null) return
		clockSeat = null
		changed()
	}

	internal fun timedOut(seat: Seat) = message(GameMessage.TimedOut(seat))

	internal fun beginPrompt(p: Prompt, seat: Seat) {
		pendingPrompt = p
		promptSeat = seat
		if (p == Prompt.Color) emit(GameEvent.ColorChooserShown(true, animMs()))
		changed()
	}

	internal fun endPrompt() {
		if (pendingPrompt == Prompt.Color) emit(GameEvent.ColorChooserShown(false, animMs()))
		pendingPrompt = null
		promptSeat = null
		changed()
	}

	private suspend fun animateDiscard(card: Card, from: Seat?) {
		emit(GameEvent.CardDiscarded(card, from, animMs()))
		waitABit(2)
		announceIndicator(direction, currColor)
	}

	internal suspend fun announceIndicator(dir: Direction, color: CardColor?) {
		if (dir == indicatorDirection && color == indicatorColor) return
		indicatorDirection = dir
		indicatorColor = color
		emit(GameEvent.IndicatorChanged(dir, color, animMs()))
		waitABit(2)
	}

	internal fun changeDirection() {
		direction = direction.reversed()
		logger("direction change → $direction")
	}

	private fun setShowNextRound(show: Boolean) {
		showNextRoundButton = show
		changed()
	}

	internal fun setShowFastForward(show: Boolean) {
		showFastForwardButton = show
		changed()
	}

	private fun setShowMenu(show: Boolean) {
		showMenu = show
		changed()
	}

	internal fun emit(e: GameEvent) {
		listener?.onEvent(e)
	}

	internal fun changed() = emit(GameEvent.StateChanged)

	internal fun message(m: GameMessage) {
		if (!fastForward) emit(GameEvent.Message(m))
	}

	companion object {
		/** Plays in one round after which it is called a stalemate (far more than a real round needs). */
		const val STALEMATE_PLAYS = 1000

		fun newGame(
			config: GameConfig, random: Random = Random.Default, pacing: Boolean = true,
			controllerFor: ((Seat) -> PlayerController)? = null,
		): Game = Game(config, CardDeck(config.deckType), random, pacing, controllerFor)

		/** Rebuilds a game from a snapshot; throws [IllegalArgumentException] if it is unusable. */
		fun restore(
			s: GameSnapshot, config: GameConfig, random: Random = Random.Default, pacing: Boolean = true,
			controllerFor: ((Seat) -> PlayerController)? = null,
		): Game {
			val g = Game(config, CardDeck(s.deckType), random, pacing, controllerFor)
			fun card(i: Int): Card? = g.deck[i]
			fun seatPlayer(n: Int): Player? = Seat.fromNumber(n)?.let { g.player(it) }

			g.drawPile.addAll(s.drawPile.mapNotNull(::card))
			g.discardPile.addAll(s.discardPile.mapNotNull(::card))
			g.currColor = CardColor.fromId(s.currColor)
			g.direction = Direction.fromId(s.direction)
			g.cardsPlayed = s.cardsPlayed
			g.roundComplete = s.roundComplete
			g.lastPlayedCard = card(s.currCard)
			g.prevCard = card(s.prevCard)

			require(s.players.size == 4) { "expected 4 players" }
			for ((i, ps) in s.players.withIndex()) {
				val p = g.players[i]
				val faceUp = ps.faceUp ?: config.faceUp
				val h = Hand(faceUp).also { it.keepSorted = p.controller is HumanController }
				h.restore(ps.tableCards.mapNotNull(::card), ps.heldCards.mapNotNull(::card), ps.revealed.mapNotNull(::card))
				p.replaceHand(h)
				p.active = ps.active
				p.totalScore = ps.totalScore
				p.lastScore = ps.lastScore
				p.virusPenalty = ps.virusPenalty
				p.lastVirusPenalty = ps.lastVirusPenalty
				p.hasTriedDrawing = ps.hasTriedDrawing
				p.lastDrawn = card(ps.lastDrawn)
			}

			val pen = s.penalty
			g.penalty.restore(PenaltyType.fromId(pen.type), pen.numCards, pen.hasHotDeath, card(pen.origCard),
				seatPlayer(pen.generatingPlayer), seatPlayer(pen.victim), seatPlayer(pen.secondaryVictim))

			g.currPlayer = requireNotNull(seatPlayer(s.currPlayer)) { "no current player" }
			g.dealer = requireNotNull(seatPlayer(s.dealer)) { "no dealer" }
			g.nextPlayerPreset = seatPlayer(s.nextPlayerPreset)
			if (!g.roundComplete) requireNotNull(g.lastPlayedCard) { "no card in play" }

			g.snapshot = s
			g.resuming = true
			return g
		}
	}
}
