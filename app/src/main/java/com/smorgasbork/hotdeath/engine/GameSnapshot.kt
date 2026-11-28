package com.smorgasbork.hotdeath.engine

/** The state at a turn boundary: everything needed to save and resume a game. */
data class GameSnapshot(
	val deckType: DeckType,
	val drawPile: List<Int>,
	val discardPile: List<Int>,
	val currColor: Int,
	val direction: Int,
	val cardsPlayed: Int,
	val roundComplete: Boolean,
	val currCard: Int,
	val prevCard: Int,
	val currPlayer: Int,
	val dealer: Int,
	val nextPlayerPreset: Int,
	val players: List<PlayerSnapshot>,
	val penalty: PenaltySnapshot,
)

data class PlayerSnapshot(
	val active: Boolean,
	val totalScore: Int,
	val lastScore: Int,
	val hasTriedDrawing: Boolean,
	val lastDrawn: Int,
	val virusPenalty: Int,
	val lastVirusPenalty: Int,
	val tableCards: List<Int>,
	val heldCards: List<Int>,
	val revealed: List<Int>,
	/** Null in saves from older versions. */
	val faceUp: Boolean?,
)

data class PenaltySnapshot(
	val type: Int,
	val numCards: Int,
	val hasHotDeath: Boolean,
	val generatingPlayer: Int,
	val victim: Int,
	val secondaryVictim: Int,
	val origCard: Int,
)

/** The game's state now, as a [GameSnapshot]. */
internal fun Game.capture(): GameSnapshot = GameSnapshot(
	deckType = deckType,
	drawPile = drawPile.asList.map { it.deckIndex },
	discardPile = discardPile.asList.map { it.deckIndex },
	currColor = currColor?.id ?: 0,
	direction = direction.id,
	cardsPlayed = cardsPlayed,
	roundComplete = roundComplete,
	currCard = lastPlayedCard?.deckIndex ?: -1,
	prevCard = prevCard?.deckIndex ?: -1,
	currPlayer = currPlayer?.seat?.number ?: 0,
	dealer = dealer?.seat?.number ?: 0,
	nextPlayerPreset = nextPlayerPreset?.seat?.number ?: 0,
	players = players.map { p ->
		PlayerSnapshot(
			active = p.active,
			totalScore = p.totalScore,
			lastScore = p.lastScore,
			hasTriedDrawing = p.hasTriedDrawing,
			lastDrawn = p.lastDrawn?.deckIndex ?: -1,
			virusPenalty = p.virusPenalty,
			lastVirusPenalty = p.lastVirusPenalty,
			tableCards = p.hand.tableCards.map { it.deckIndex },
			heldCards = p.hand.heldCards.map { it.deckIndex },
			revealed = p.hand.revealedCards.map { it.deckIndex },
			faceUp = p.hand.faceUp,
		)
	},
	penalty = PenaltySnapshot(
		type = penalty.type.id,
		numCards = penalty.numCards,
		hasHotDeath = penalty.hasHotDeath,
		generatingPlayer = penalty.generatingPlayer?.seat?.number ?: 0,
		victim = penalty.victim?.seat?.number ?: 0,
		secondaryVictim = penalty.secondaryVictim?.seat?.number ?: 0,
		origCard = penalty.origCard?.deckIndex ?: -1,
	),
)
