package com.smorgasbork.hotdeath

import android.content.Context
import android.content.Intent
import android.graphics.Color
import android.os.Bundle
import android.util.TypedValue
import android.view.Gravity
import android.view.View
import android.widget.Button
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.RelativeLayout
import android.widget.RelativeLayout.LayoutParams
import android.widget.TextView
import android.widget.Toast
import androidx.appcompat.app.AppCompatActivity
import com.smorgasbork.hotdeath.engine.CardType
import com.smorgasbork.hotdeath.engine.Seat
import com.smorgasbork.hotdeath.net.TableView
import com.smorgasbork.hotdeath.net.ViewEvent

/**
 * Plays back a saved replay on a table: play / pause, step from play to play,
 * skip to the next round, and play faster. The table only shows what the
 * player who recorded it saw.
 */
class ReplayActivity : AppCompatActivity() {

	private lateinit var table: GameTable
	private lateinit var message: TextView
	private lateinit var btnPlay: Button
	private lateinit var btnSpeed: Button

	private var frames: List<ReplayFrame> = emptyList()
	/** The next frame to show. */
	private var next = 0
	private var playing = false
	private var speed = 1
	/** Show everyone's held cards (only for games played on this device). */
	private var showAll = false
	private lateinit var btnShowAll: Button
	private var ready = false
	private val familyFriendly by lazy { PrefsConfig(this).familyFriendly }
	private val view: TableView? get() = frames.getOrNull(next - 1)?.view

	private fun viewOf(f: ReplayFrame) = f.view(showAll)

	private val tick = Runnable { step() }
	private val hideMessage = Runnable { message.visibility = View.INVISIBLE }

	override fun onCreate(savedInstanceState: Bundle?) {
		super.onCreate(savedInstanceState)
		val info = ReplayInfo(
			intent.getStringExtra(EXTRA_ID) ?: return finish(),
			intent.getStringExtra(EXTRA_NAME).orEmpty(),
			intent.getLongExtra(EXTRA_SAVED_AT, 0),
		)
		title = info.name
		table = GameTable(this).apply {
			id = View.generateViewId()
			bottomMarginExternal = dpToPx(58)
			onCardHelp = ::showCardHelp
			nameOf = ::nameOf
			onLayoutReady = { if (!ready) start() }
		}
		setContentView(buildLayout())

		next = savedInstanceState?.getInt(STATE_NEXT) ?: 0
		speed = savedInstanceState?.getInt(STATE_SPEED) ?: 1
		playing = savedInstanceState?.getBoolean(STATE_PLAYING) ?: true
		showAll = savedInstanceState?.getBoolean(STATE_SHOW_ALL) ?: false
		showSpeed()
		ReplayStore(filesDir).load(info) { loaded ->
			if (isFinishing || isDestroyed) return@load
			if (loaded.isEmpty()) {
				Toast.makeText(this, R.string.replay_unreadable, Toast.LENGTH_LONG).show()
				finish()
				return@load
			}
			frames = loaded
			btnShowAll.visibility = if (loaded.any { it.hands != null }) View.VISIBLE else View.GONE
			showShowAll()
			start()
		}
	}

	/** Starts once both the frames and the table's layout are ready. */
	private fun start() {
		if (ready || frames.isEmpty() || table.width == 0) return
		ready = true
		if (next > 0) jumpTo(next - 1) else table.bind(null, familyFriendly)
		setPlaying(playing)
	}

	override fun onSaveInstanceState(outState: Bundle) {
		super.onSaveInstanceState(outState)
		outState.putInt(STATE_NEXT, next)
		outState.putInt(STATE_SPEED, speed)
		outState.putBoolean(STATE_PLAYING, playing)
		outState.putBoolean(STATE_SHOW_ALL, showAll)
	}

	override fun onPause() {
		super.onPause()
		table.removeCallbacks(tick)
	}

	override fun onResume() {
		super.onResume()
		if (ready && playing && next < frames.size) schedule()
	}

	override fun onDestroy() {
		if (::table.isInitialized) {
			table.removeCallbacks(tick)
			message.removeCallbacks(hideMessage)
		}
		super.onDestroy()
	}

	// ── playback ──────────────────────────────────────────────────────────────

	private fun step() {
		val f = frames.getOrNull(next) ?: return setPlaying(false)
		next++
		show(viewOf(f), f.event?.faster(speed))
		if (next >= frames.size) {
			setPlaying(false)
			showMessage(getString(R.string.replay_end))
		} else if (playing) {
			schedule()
		}
	}

	private fun schedule() {
		table.removeCallbacks(tick)
		val gap = frames.getOrNull(next)?.gapMs ?: return
		table.postDelayed(tick, gap / speed)
	}

	private fun show(v: TableView, e: ViewEvent?) {
		table.update(v, e)
		if (e is ViewEvent.Message) showMessage(CardText.message(this, e.message, familyFriendly, ::nameOf))
	}

	/** Shows the table as it was just before frame [k], then frame [k] with its animation. */
	private fun jumpTo(k: Int) {
		val i = k.coerceIn(0, frames.size - 1)
		table.bind(frames.getOrNull(i - 1)?.let(::viewOf), familyFriendly)
		next = i
		message.visibility = View.INVISIBLE
		step()
	}

	private fun setPlaying(p: Boolean) {
		playing = p && next < frames.size
		btnPlay.setText(if (playing) R.string.replay_pause else R.string.replay_play)
		if (playing) schedule() else table.removeCallbacks(tick)
	}

	/** The latest play before the one on show, or the first frame. */
	private fun previousPlay() {
		val k = (next - 2 downTo 0).firstOrNull { frames[it].event is ViewEvent.Discarded } ?: 0
		jumpTo(k)
	}

	private fun nextPlay() {
		val k = (next until frames.size).firstOrNull { frames[it].event is ViewEvent.Discarded } ?: return
		jumpTo(k)
	}

	private fun nextRound() {
		val k = (next until frames.size).firstOrNull { frames[it].event == ViewEvent.RoundReset } ?: return
		jumpTo(k)
	}

	private fun toggleShowAll() {
		showAll = !showAll
		showShowAll()
		frames.getOrNull(next - 1)?.let { table.bind(viewOf(it), familyFriendly) }
	}

	private fun showShowAll() {
		btnShowAll.setText(if (showAll) R.string.replay_hide_all else R.string.replay_show_all)
	}

	private fun showSpeed() {
		btnSpeed.text = getString(R.string.replay_speed, speed)
	}

	// ── layout ────────────────────────────────────────────────────────────────

	private fun buildLayout(): RelativeLayout {
		val root = RelativeLayout(this)
		message = TextView(this).apply {
			setTextColor(Color.WHITE)
			setBackgroundColor(0x99000000.toInt())
			setTextSize(TypedValue.COMPLEX_UNIT_SP, 15f)
			gravity = Gravity.CENTER
			val pad = dpToPx(8)
			setPadding(pad, pad / 2, pad, pad / 2)
			visibility = View.INVISIBLE
		}
		val bar = LinearLayout(this).apply {
			orientation = LinearLayout.HORIZONTAL
			gravity = Gravity.CENTER
		}
		fun button(label: Int, onClick: () -> Unit) = Button(this).apply {
			setText(label)
			setTextColor(Color.WHITE)
			setBackgroundColor(0x99000000.toInt())
			isAllCaps = true
			setOnClickListener { onClick() }
			bar.addView(this, LinearLayout.LayoutParams(0, dpToPx(42), 1f).apply {
				val m = dpToPx(4)
				setMargins(m, 0, m, 0)
			})
		}
		button(R.string.replay_prev, ::previousPlay)
		btnPlay = button(R.string.replay_play) { setPlaying(!playing) }
		button(R.string.replay_next, ::nextPlay)
		button(R.string.replay_next_round, ::nextRound)
		btnSpeed = button(R.string.replay_play) {
			speed = if (speed >= 4) 1 else speed * 2
			showSpeed()
			if (playing) schedule()
		}
		btnShowAll = button(R.string.replay_show_all, ::toggleShowAll).apply { visibility = View.GONE }

		root.addView(table)
		root.addView(message, LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT).apply {
			addRule(RelativeLayout.ALIGN_PARENT_TOP)
			addRule(RelativeLayout.CENTER_HORIZONTAL)
		})
		root.addView(bar, LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT).apply {
			addRule(RelativeLayout.ALIGN_BOTTOM, table.id)
			bottomMargin = dpToPx(8)
		})
		root.fitsSystemWindows = true
		return root
	}

	private fun showMessage(text: String) {
		message.text = text
		message.visibility = View.VISIBLE
		message.post { message.translationY = (table.messageAnchorY - message.height).toFloat() }
		message.removeCallbacks(hideMessage)
		message.postDelayed(hideMessage, MESSAGE_MS / speed)
	}

	private fun nameOf(seat: Seat): String = view?.name(seat) ?: CardText.seatName(this, seat)

	private fun showCardHelp(type: CardType) {
		TapDismissableDialog(this).apply {
			setContentView(R.layout.dlg_card_help)
			setTitle(CardText.cardName(this@ReplayActivity, type, familyFriendly))
			findViewById<TextView>(R.id.text)?.setText(CardText.help(type, familyFriendly))
			findViewById<ImageView>(R.id.image)?.setImageResource(CardText.drawable(type, familyFriendly))
			show()
		}
	}

	private fun dpToPx(dp: Int): Int = (dp * resources.displayMetrics.density + 0.5f).toInt()

	companion object {
		private const val EXTRA_ID = "replay_id"
		private const val EXTRA_NAME = "replay_name"
		private const val EXTRA_SAVED_AT = "replay_saved_at"
		private const val STATE_NEXT = "next"
		private const val STATE_SPEED = "speed"
		private const val STATE_PLAYING = "playing"
		private const val STATE_SHOW_ALL = "show_all"
		private const val MESSAGE_MS = 2000L

		fun intent(ctx: Context, r: ReplayInfo): Intent = Intent(ctx, ReplayActivity::class.java)
			.putExtra(EXTRA_ID, r.id)
			.putExtra(EXTRA_NAME, r.name)
			.putExtra(EXTRA_SAVED_AT, r.savedAt)

		/** The same event with its animation [by] times as fast. */
		private fun ViewEvent.faster(by: Int): ViewEvent = if (by == 1) this else when (this) {
			is ViewEvent.Dealt -> copy(durationMs = durationMs / by)
			is ViewEvent.Drawn -> copy(durationMs = durationMs / by)
			is ViewEvent.Flipped -> copy(durationMs = durationMs / by)
			is ViewEvent.Discarded -> copy(durationMs = durationMs / by)
			is ViewEvent.CheatSwap -> copy(durationMs = durationMs / by)
			is ViewEvent.PointerMoved -> copy(durationMs = durationMs / by)
			is ViewEvent.IndicatorChanged -> copy(durationMs = durationMs / by)
			is ViewEvent.ColorChooser -> copy(durationMs = durationMs / by)
			ViewEvent.RoundReset, is ViewEvent.Message -> this
		}
	}
}
