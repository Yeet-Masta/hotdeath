package com.smorgasbork.hotdeath

import android.content.Intent
import android.content.pm.PackageManager
import android.os.Build
import android.os.Bundle
import android.text.method.ScrollingMovementMethod
import android.view.View
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.TextView
import androidx.annotation.LayoutRes
import androidx.annotation.StringRes
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import androidx.appcompat.app.AppCompatDialog
import java.text.DateFormat
import java.util.Date

class Main : AppCompatActivity() {

	override fun onCreate(savedInstanceState: Bundle?) {
		super.onCreate(savedInstanceState)
		setContentView(R.layout.main)

		findViewById<View>(R.id.btn_continue).setOnClickListener { startGame(GameActivity.STARTUP_MODE_CONTINUE) }
		findViewById<View>(R.id.btn_new_game).setOnClickListener { startGame(GameActivity.STARTUP_MODE_NEW) }
		findViewById<View>(R.id.btn_multiplayer).setOnClickListener { startActivity(Intent(this, MultiplayerActivity::class.java)) }
		findViewById<View>(R.id.btn_settings).setOnClickListener { startActivity(Intent(this, Prefs::class.java)) }
		findViewById<View>(R.id.btn_stats).setOnClickListener { showStats() }
		findViewById<View>(R.id.btn_replays).setOnClickListener { showReplays() }
		findViewById<View>(R.id.btn_help).setOnClickListener { startActivity(Intent(this, RulesActivity::class.java)) }
		findViewById<View>(R.id.btn_about).setOnClickListener {
			showTextDialog(R.layout.dlg_about, R.string.dlg_about_title, getString(R.string.dlg_about_text, versionName()))
		}
		findViewById<View>(R.id.btn_exit).setOnClickListener { finish() }
	}

	override fun onResume() {
		super.onResume()
		val hasSave = PrefsConfig(this).savedGame != null
		findViewById<View>(R.id.btn_continue).visibility = if (hasSave) View.VISIBLE else View.GONE
	}

	private fun startGame(mode: Int) {
		startActivity(Intent(this, GameActivity::class.java).putExtra(GameActivity.STARTUP_MODE, mode))
	}

	private fun showTextDialog(@LayoutRes layout: Int, @StringRes title: Int, body: String) {
		AppCompatDialog(this).apply {
			setContentView(layout)
			setTitle(title)
			findViewById<TextView>(R.id.text)?.apply {
				movementMethod = ScrollingMovementMethod.getInstance()
				text = body
			}
			show()
		}
	}

	private fun showStats() {
		val s = Stats(this)
		val pct = { won: Int, of: Int -> if (of == 0) 0 else won * 100 / of }
		val fav = s.favourite?.let { (t, n) ->
			getString(R.string.stats_favourite, CardText.cardName(this, t, PrefsConfig(this).familyFriendly), n)
		} ?: getString(R.string.stats_favourite_none)
		val body = getString(R.string.stats_body,
			s.games, s.gamesWon, pct(s.gamesWon, s.games),
			s.rounds, s.roundsWon, pct(s.roundsWon, s.rounds),
			s.bestScore?.toString() ?: "–",
			s.penaltyCards) + "\n" + fav
		AlertDialog.Builder(this)
			.setTitle(R.string.stats_title)
			.setMessage(body)
			.setPositiveButton(android.R.string.ok, null)
			.setNeutralButton(R.string.stats_reset) { _, _ ->
				AlertDialog.Builder(this)
					.setMessage(R.string.stats_reset_confirm)
					.setPositiveButton(R.string.stats_reset) { _, _ -> s.reset() }
					.setNegativeButton(android.R.string.cancel, null)
					.show()
			}
			.show()
	}

	/** Saved replays: tap one to watch it, long-press to rename or delete it. */
	private fun showReplays() {
		val store = ReplayStore(filesDir)
		store.list { replays ->
			if (isFinishing) return@list
			if (replays.isEmpty()) {
				AlertDialog.Builder(this)
					.setTitle(R.string.replays_title)
					.setMessage(R.string.replays_none)
					.setPositiveButton(android.R.string.ok, null)
					.show()
				return@list
			}
			val date = DateFormat.getDateTimeInstance(DateFormat.MEDIUM, DateFormat.SHORT)
			val labels = replays.map { "${it.name}\n${date.format(Date(it.savedAt))}" }.toTypedArray()
			val dlg = AlertDialog.Builder(this)
				.setTitle(R.string.replays_title)
				.setItems(labels) { _, i -> startActivity(ReplayActivity.intent(this, replays[i])) }
				.setNegativeButton(android.R.string.cancel, null)
				.show()
			dlg.listView.setOnItemLongClickListener { _, _, i, _ ->
				dlg.dismiss()
				manageReplay(store, replays[i])
				true
			}
		}
	}

	private fun manageReplay(store: ReplayStore, r: ReplayInfo) {
		AlertDialog.Builder(this)
			.setTitle(r.name)
			.setItems(arrayOf(getString(R.string.replay_rename), getString(R.string.replay_delete))) { _, which ->
				if (which == 0) renameReplay(store, r)
				else AlertDialog.Builder(this)
					.setMessage(getString(R.string.replay_delete_confirm, r.name))
					.setPositiveButton(R.string.replay_delete) { _, _ -> store.delete(r) { showReplays() } }
					.setNegativeButton(android.R.string.cancel) { _, _ -> showReplays() }
					.show()
			}
			.setNegativeButton(android.R.string.cancel) { _, _ -> showReplays() }
			.show()
	}

	private fun renameReplay(store: ReplayStore, r: ReplayInfo) {
		val input = EditText(this).apply {
			setText(r.name)
			isSingleLine = true
			selectAll()
		}
		val pad = (20 * resources.displayMetrics.density).toInt()
		AlertDialog.Builder(this)
			.setTitle(R.string.replay_rename)
			.setView(FrameLayout(this).apply { setPadding(pad, 0, pad, 0); addView(input) })
			.setPositiveButton(android.R.string.ok) { _, _ ->
				val name = input.text.toString().trim()
				if (name.isEmpty()) showReplays() else store.rename(r, name) { showReplays() }
			}
			.setNegativeButton(android.R.string.cancel) { _, _ -> showReplays() }
			.show()
	}

	private fun versionName(): String = try {
		val info = if (Build.VERSION.SDK_INT >= 33) {
			packageManager.getPackageInfo(packageName, PackageManager.PackageInfoFlags.of(0))
		} else {
			@Suppress("DEPRECATION")
			packageManager.getPackageInfo(packageName, 0)
		}
		info.versionName ?: ""
	} catch (e: PackageManager.NameNotFoundException) {
		""
	}
}
