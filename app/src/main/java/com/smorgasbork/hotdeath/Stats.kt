package com.smorgasbork.hotdeath

import android.content.Context
import android.content.SharedPreferences
import androidx.preference.PreferenceManager
import com.smorgasbork.hotdeath.engine.CardDeck
import com.smorgasbork.hotdeath.engine.CardType
import com.smorgasbork.hotdeath.engine.Msg
import com.smorgasbork.hotdeath.net.TableView
import com.smorgasbork.hotdeath.net.ViewEvent

/** Lifetime totals for the person at this device, kept in shared preferences. */
class Stats(context: Context) {

	private val prefs: SharedPreferences = PreferenceManager.getDefaultSharedPreferences(context.applicationContext)

	private fun get(key: String) = prefs.getInt(key, 0)
	private fun bump(key: String, by: Int = 1) {
		if (by != 0) prefs.edit().putInt(key, get(key) + by).apply()
	}

	val rounds get() = get(ROUNDS)
	val roundsWon get() = get(ROUNDS_WON)
	val elimRounds get() = get(ELIM_ROUNDS)
	val elimLost get() = get(ELIM_LOST)
	val removed get() = get(REMOVED)
	val attackCards get() = get(ATTACK_CARDS)
	val jumpIns get() = get(JUMP_INS)
	val unoCatches get() = get(UNO_CATCHES)
	val unoCaught get() = get(UNO_CAUGHT)

	/** The card played most often (by name, any color), with its count. */
	val favourite: Pair<String, Int>?
		get() = prefs.all.entries
			.filter { it.key.startsWith(PLAYED) }
			.mapNotNull { e -> (e.value as? Int)?.let { e.key.removePrefix(PLAYED) to it } }
			.maxByOrNull { it.second }

	fun normalRound(won: Boolean) {
		bump(ROUNDS)
		if (won) bump(ROUNDS_WON)
	}

	fun eliminationRound(lost: Boolean) {
		bump(ELIM_ROUNDS)
		if (lost) bump(ELIM_LOST)
	}

	fun wasRemoved() = bump(REMOVED)
	fun tookAttack(cards: Int) = bump(ATTACK_CARDS, cards)
	fun jumpedIn() = bump(JUMP_INS)
	fun caughtSomeone() = bump(UNO_CATCHES)
	fun gotCaught() = bump(UNO_CAUGHT)

	/** Counts [t] by its special's name, or the plain card's key. */
	fun played(t: CardType) = bump(PLAYED + (t.special?.key ?: t.key))

	fun reset() {
		val e = prefs.edit()
		for (k in prefs.all.keys) if (k.startsWith(PREFIX)) e.remove(k)
		e.apply()
	}

	companion object {
		private const val PREFIX = "stats_"
		private const val ROUNDS = PREFIX + "rounds"
		private const val ROUNDS_WON = PREFIX + "rounds_won"
		private const val ELIM_ROUNDS = PREFIX + "elim_rounds"
		private const val ELIM_LOST = PREFIX + "elim_lost"
		private const val REMOVED = PREFIX + "removed"
		private const val ATTACK_CARDS = PREFIX + "attack_cards"
		private const val JUMP_INS = PREFIX + "jump_ins"
		private const val UNO_CATCHES = PREFIX + "uno_catches"
		private const val UNO_CAUGHT = PREFIX + "uno_caught"
		/** Followed by a special's key ("death") or a plain card's key. */
		const val PLAYED = PREFIX + "played_"
	}
}

/**
 * Watches one game's updates and keeps [Stats]. The first view is only a
 * baseline, so a resumed or rotated game is not counted twice.
 */
class GameRecorder(private val stats: Stats) {

	private var lastRoundComplete: Boolean? = null

	fun record(v: TableView, e: ViewEvent?) {
		val me = v.me
		when (e) {
			is ViewEvent.Discarded -> if (e.from == me) CardDeck.STANDARD[e.card]?.type?.let(stats::played)
			is ViewEvent.Message -> {
				val m = e.message
				when (m.kind) {
					Msg.TAKES_ATTACK -> if (m.seat == me) stats.tookAttack(m.n)
					Msg.REMOVED -> if (m.seat == me) stats.wasRemoved()
					Msg.JUMPED_IN -> if (m.seat == me) stats.jumpedIn()
					Msg.CAUGHT_NO_UNO -> when (me) {
						m.seat -> stats.gotCaught()
						m.other -> stats.caughtSomeone()
						else -> {}
					}
					else -> {}
				}
			}
			else -> {}
		}
		if (lastRoundComplete == false && v.roundComplete) {
			// Elimination rounds name a loser; normal rounds a winner (or nobody).
			if (v.roundLoser != null) stats.eliminationRound(lost = v.roundLoser == me)
			else stats.normalRound(won = v.roundWinner == me)
		}
		lastRoundComplete = v.roundComplete
	}
}
