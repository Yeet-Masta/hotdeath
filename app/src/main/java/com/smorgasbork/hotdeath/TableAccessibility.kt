package com.smorgasbork.hotdeath

import android.graphics.Rect
import android.graphics.RectF
import android.os.Bundle
import androidx.core.view.accessibility.AccessibilityNodeInfoCompat
import androidx.customview.widget.ExploreByTouchHelper
import com.smorgasbork.hotdeath.engine.Prompt
import com.smorgasbork.hotdeath.net.PlayerAction

/** One of the viewer's cards as last drawn, for touch exploration. */
internal class A11yCard(val id: Int, val rect: RectF)

/**
 * Exposes the viewer's cards, the piles and the color chooser as virtual
 * views so TalkBack users can play.
 */
internal class TableAccessibility(private val table: GameTable, private val geo: TableGeometry) : ExploreByTouchHelper(table) {

	private val context get() = table.context

	private fun cardName(id: Int) = table.typeOf(id)?.let { CardText.cardName(context, it, table.familyFriendly) }
		?: context.getString(R.string.a11y_card_back)

	/** Spoken summary of the table. */
	fun describe(): String {
		val v = table.tableView ?: return ""
		val cp = v.currPlayer
		if (v.roundComplete || cp == null) {
			if (cp == null) return context.getString(R.string.a11y_table_dealing)
			val scores = v.players.joinToString(", ") {
				context.getString(R.string.a11y_score_entry, table.nameOf(it.seat), it.totalScore)
			}
			return context.getString(R.string.a11y_table_round_over, scores)
		}
		val hand = v.player(v.me).let { it.table + it.held }
		return context.getString(
			R.string.a11y_table_turn,
			table.nameOf(cp),
			if (v.lastPlayed >= 0) cardName(v.lastPlayed) else "",
			CardText.colorName(context, v.currColor),
			hand.size,
			hand.joinToString(", ") { cardName(it) },
		)
	}

	private val chooserShown get() = table.tableView?.prompt == Prompt.Color

	override fun getVirtualViewAt(x: Float, y: Float): Int {
		if (chooserShown) {
			for (i in 0 until 4) if (geo.chooserRect(i).contains(x, y)) return ID_CHOOSER + i
		}
		table.myCards.forEachIndexed { i, a -> if (a.rect.contains(x, y)) return ID_CARD + i }
		if (table.drawPileRect.contains(x, y)) return ID_DRAW_PILE
		if (table.discardRect.contains(x, y)) return ID_DISCARD_PILE
		return INVALID_ID
	}

	override fun getVisibleVirtualViews(ids: MutableList<Int>) {
		if (table.tableView?.currPlayer == null) return
		if (chooserShown) for (i in 0 until 4) ids += ID_CHOOSER + i
		for (i in table.myCards.indices) ids += ID_CARD + i
		ids += ID_DRAW_PILE
		ids += ID_DISCARD_PILE
	}

	override fun onPopulateNodeForVirtualView(id: Int, node: AccessibilityNodeInfoCompat) {
		val v = table.tableView
		val r: RectF
		when {
			id >= ID_CHOOSER -> {
				val i = id - ID_CHOOSER
				r = geo.chooserRect(i)
				node.contentDescription = CardText.colorName(context, ColorChooserSprite.COLORS[i])
				node.addAction(AccessibilityNodeInfoCompat.ACTION_CLICK)
			}
			id >= ID_CARD -> {
				val a = table.myCards.getOrNull(id - ID_CARD)
				r = a?.rect ?: RectF()
				node.contentDescription = a?.let { cardName(it.id) } ?: ""
				node.addAction(AccessibilityNodeInfoCompat.ACTION_CLICK)
				node.addAction(AccessibilityNodeInfoCompat.ACTION_LONG_CLICK)
			}
			id == ID_DRAW_PILE -> {
				r = table.drawPileRect
				node.contentDescription = context.getString(R.string.a11y_draw_pile, v?.drawPileSize ?: 0)
				node.addAction(AccessibilityNodeInfoCompat.ACTION_CLICK)
			}
			else -> {
				r = table.discardRect
				val top = v?.discard?.lastOrNull()
				node.contentDescription = context.getString(R.string.a11y_discard_pile, top?.let(::cardName) ?: "")
				node.addAction(AccessibilityNodeInfoCompat.ACTION_CLICK)
				if (top != null) node.addAction(AccessibilityNodeInfoCompat.ACTION_LONG_CLICK)
			}
		}
		val bounds = Rect()
		r.roundOut(bounds)
		if (bounds.isEmpty) bounds.set(0, 0, 1, 1)
		@Suppress("DEPRECATION")
		node.setBoundsInParent(bounds)
	}

	override fun onPerformActionForVirtualView(id: Int, action: Int, arguments: Bundle?): Boolean {
		val v = table.tableView ?: return false
		val click = action == AccessibilityNodeInfoCompat.ACTION_CLICK
		val longClick = action == AccessibilityNodeInfoCompat.ACTION_LONG_CLICK
		val help = table.onCardHelp
		when {
			id >= ID_CHOOSER && click -> table.act(PlayerAction.Color(ColorChooserSprite.COLORS[id - ID_CHOOSER]))
			id >= ID_CARD -> {
				val c = table.myCards.getOrNull(id - ID_CARD)?.id ?: return false
				if (click && v.roundIsActive) table.act(PlayerAction.Play(c))
				else if (longClick) table.typeOf(c)?.let { help?.invoke(it) }
				else return false
			}
			id == ID_DRAW_PILE && click -> table.act(if (v.waitingToStartRound) PlayerAction.NextRound else PlayerAction.Draw)
			id == ID_DISCARD_PILE && click -> table.act(PlayerAction.DiscardTap)
			id == ID_DISCARD_PILE && longClick -> v.discard.lastOrNull()?.let(table::typeOf)?.let { help?.invoke(it) }
			else -> return false
		}
		return true
	}

	private companion object {
		const val ID_DRAW_PILE = 1
		const val ID_DISCARD_PILE = 2
		const val ID_CARD = 100
		const val ID_CHOOSER = 1000
	}
}
