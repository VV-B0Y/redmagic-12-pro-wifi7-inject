package com.rm12.rftile

import android.service.quicksettings.Tile
import android.service.quicksettings.TileService
import java.io.BufferedReader
import java.io.InputStreamReader
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.concurrent.thread

class RfTileService : TileService() {

    private val busy = AtomicBoolean(false)

    private fun runSu(cmd: String): String {
        return try {
            val proc = Runtime.getRuntime().exec(arrayOf("su", "-c", cmd))
            val out = BufferedReader(InputStreamReader(proc.inputStream)).use { it.readText() }
            proc.waitFor()
            out.trim()
        } catch (_: Exception) {
            ""
        }
    }

    private fun refreshTile() {
        val tile = qsTile ?: return
        thread {
            val mode = runSu("cat /sys/module/qca_cld3_fig_v2/parameters/con_mode 2>/dev/null || echo 0")
            val freq = runSu("cat /sys/module/rm12_mon_inject/parameters/tx_freq 2>/dev/null || echo ''")
            val txOk = runSu("cat /sys/module/rm12_mon_inject/parameters/tx_ok 2>/dev/null || echo ''")
            val isMon = mode == "4"
            tile.state = if (isMon) Tile.STATE_ACTIVE else Tile.STATE_INACTIVE
            tile.label = "RM12 RF"
            tile.subtitle = if (isMon) {
                if (freq.isNotEmpty()) "MON · ${freq}MHz · TX:$txOk" else "MON · con_mode=4"
            } else {
                "Managed · Wi-Fi"
            }
            tile.updateTile()
        }
    }

    override fun onStartListening() {
        super.onStartListening()
        refreshTile()
    }

    override fun onClick() {
        super.onClick()
        if (!busy.compareAndSet(false, true)) return
        val tile = qsTile ?: run {
            busy.set(false)
            return
        }
        val wasActive = tile.state == Tile.STATE_ACTIVE
        tile.subtitle = if (wasActive) "Restoring Wi-Fi..." else "Enabling MON+TX..."
        tile.updateTile()

        thread {
            try {
                if (wasActive) {
                    runSu("/data/adb/ksu/bin/rm12-wifi managed")
                } else {
                    runSu("/data/adb/ksu/bin/rm12-wifi mon")
                }
            } finally {
                busy.set(false)
                refreshTile()
            }
        }
    }
}
