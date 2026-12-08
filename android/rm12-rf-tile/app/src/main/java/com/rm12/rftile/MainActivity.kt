package com.rm12.rftile

import android.content.ComponentName
import android.graphics.Color
import android.graphics.Typeface
import android.os.Bundle
import android.service.quicksettings.TileService
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import androidx.appcompat.app.AppCompatActivity
import java.io.BufferedReader
import java.io.InputStreamReader
import kotlin.concurrent.thread

class MainActivity : AppCompatActivity() {

    private lateinit var outputView: TextView
    private lateinit var statusHeader: TextView

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        val scroll = ScrollView(this).apply {
            setBackgroundColor(Color.parseColor("#0B0F17"))
        }

        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(40, 48, 40, 48)
        }

        val title = TextView(this).apply {
            text = "RM12 Pro Wi-Fi 7 RF Control"
            textSize = 22f
            setTypeface(null, Typeface.BOLD)
            setTextColor(Color.parseColor("#F8FAFC"))
        }

        statusHeader = TextView(this).apply {
            text = "Add the 'RM12 RF' Quick-Settings Tile in your shade for 1-tap toggle."
            textSize = 13f
            setTextColor(Color.parseColor("#94A3B8"))
            setPadding(0, 8, 0, 24)
        }

        root.addView(title)
        root.addView(statusHeader)

        fun addRow(vararg items: Pair<String, String>) {
            val row = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                setPadding(0, 0, 0, 14)
            }
            for ((label, cmd) in items) {
                val btn = Button(this).apply {
                    text = label
                    isAllCaps = false
                    setTextColor(Color.parseColor("#F8FAFC"))
                    setBackgroundColor(Color.parseColor("#1E293B"))
                    setOnClickListener { runCommand(label, cmd) }
                }
                val lp = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply {
                    setMargins(6, 0, 6, 0)
                }
                row.addView(btn, lp)
            }
            root.addView(row)
        }

        addRow(
            "Smart MON (Auto)" to "/data/adb/ksu/bin/rm12-wifi mon auto",
            "Managed Wi-Fi" to "/data/adb/ksu/bin/rm12-wifi managed"
        )
        addRow(
            "MON 2.4G (Ch 6)" to "/data/adb/ksu/bin/rm12-wifi mon 2437",
            "MON 5G (Ch 161)" to "/data/adb/ksu/bin/rm12-wifi mon 5805"
        )
        addRow(
            "Scan Rank" to "/data/adb/ksu/bin/rm12-wifi scan-rank",
            "Safety Check" to "/data/adb/ksu/bin/rm12-wifi safety"
        )
        addRow(
            "Watchdog ON (30m)" to "/data/adb/ksu/bin/rm12-watchdog on",
            "Watchdog OFF" to "/data/adb/ksu/bin/rm12-watchdog off"
        )
        addRow(
            "Status" to "/data/adb/ksu/bin/rm12-wifi status; echo ''; /data/adb/ksu/bin/rm12-watchdog status",
            "Full Reset" to "/data/adb/ksu/bin/rm12-wifi reset"
        )
        addRow(
            "Post-Reboot Init (rm12-init)" to "/data/adb/ksu/bin/rm12-init"
        )

        outputView = TextView(this).apply {
            text = "Loading status..."
            textSize = 12f
            typeface = Typeface.MONOSPACE
            setTextColor(Color.parseColor("#E2E8F0"))
            setBackgroundColor(Color.parseColor("#111827"))
            setPadding(24, 24, 24, 24)
        }

        val outLp = LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT,
            LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { topMargin = 16 }
        root.addView(outputView, outLp)

        scroll.addView(root)
        setContentView(scroll)

        runCommand("Status", "/data/adb/ksu/bin/rm12-wifi status; echo ''; /data/adb/ksu/bin/rm12-watchdog status")
    }

    private fun runCommand(label: String, cmd: String) {
        outputView.text = "[*] Running: $label...\n"
        thread {
            val res = try {
                val proc = Runtime.getRuntime().exec(arrayOf("su", "-c", cmd))
                val out = BufferedReader(InputStreamReader(proc.inputStream)).use { it.readText() }
                val err = BufferedReader(InputStreamReader(proc.errorStream)).use { it.readText() }
                proc.waitFor()
                (out + if (err.isNotBlank()) "\n$err" else "").trim()
            } catch (e: Exception) {
                "Error: ${e.message}"
            }
            runOnUiThread {
                outputView.text = if (res.isBlank()) "(done)" else res
                try {
                    TileService.requestListeningState(
                        this,
                        ComponentName(this, RfTileService::class.java)
                    )
                } catch (_: Exception) {
                }
            }
        }
    }
}
