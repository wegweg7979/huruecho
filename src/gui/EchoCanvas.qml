import QtQuick

// The tape-echo display: live output spectrum (grey, log frequency) over a
// tape-transport diagram — record head at the left, the three playback heads
// placed proportionally to their delay, and the spring tank zigzag on the
// right. Active heads/the spring are lit by the current mode.
Item {
    id: canvas
    objectName: "echoCanvas"
    property var echoModel

    readonly property real fMin: 20.0
    readonly property real fMax: 20000.0

    function xForFreq(f) { return width * Math.log(Math.max(fMin, f) / fMin) / Math.log(fMax / fMin) }

    Canvas {
        id: paint
        anchors.fill: parent

        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            const w = width, h = height
            if (w < 20 || h < 20) return
            const m = canvas.echoModel
            const specH = h * 0.52
            const tapeY = h * 0.74

            function roundRect(x, y, rw, rh, r) {
                ctx.beginPath()
                ctx.moveTo(x + r, y)
                ctx.arcTo(x + rw, y, x + rw, y + rh, r)
                ctx.arcTo(x + rw, y + rh, x, y + rh, r)
                ctx.arcTo(x, y + rh, x, y, r)
                ctx.arcTo(x, y, x + rw, y, r)
                ctx.closePath()
            }

            // background
            ctx.fillStyle = theme.darkBackground
            ctx.fillRect(0, 0, w, h)

            // log-frequency grid (spectrum zone only)
            ctx.strokeStyle = theme.lighterBackground
            ctx.lineWidth = 1
            ctx.font = "10px monospace"
            ctx.fillStyle = theme.muted
            for (const f of [30, 60, 120, 250, 500, 1000, 2000, 4000, 8000, 16000]) {
                const x = canvas.xForFreq(f)
                ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, specH); ctx.stroke()
                ctx.fillText(f >= 1000 ? (f / 1000) + "k" : String(f), x + 3, specH - 4)
            }

            // spectrum
            const sp = m ? m.spectrum : []
            if (sp.length > 0) {
                ctx.strokeStyle = theme.lighterBackground
                ctx.fillStyle = "rgba(120,130,160,0.35)"
                ctx.beginPath()
                for (let b = 0; b < sp.length; ++b) {
                    const f = canvas.fMin * Math.pow(canvas.fMax / canvas.fMin, b / (sp.length - 1))
                    const x = canvas.xForFreq(f)
                    const lvl = Math.max(-120, Math.min(0, sp[b]))
                    const y = specH * (1.0 - (lvl + 120) / 120) * 0.92
                    if (b === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y)
                }
                ctx.lineTo(w, specH); ctx.lineTo(0, specH); ctx.closePath()
                ctx.fill()
            }

            // caption plate (keeps the text readable over the spectrum fill)
            ctx.fillStyle = theme.darkBackground
            ctx.fillRect(8, 4, 330, 42)

            // caption: mode + head delay times
            const heads = m ? m.headsActive : [0, 0, 0]
            const delays = m ? [m.head1Ms, m.head2Ms, m.head3Ms] : [0, 0, 0]
            ctx.fillStyle = theme.brightForeground
            ctx.font = "13px monospace"
            ctx.fillText(m ? m.modeName : "", 12, 20)
            ctx.fillStyle = theme.muted
            ctx.font = "11px monospace"
            ctx.fillText("H1 " + Math.round(delays[0]) + " ms   H2 "
                         + Math.round(delays[1]) + " ms   H3 "
                         + Math.round(delays[2]) + " ms", 12, 38)

            // ---- tape transport ----
            const usableL = 78
            const usableR = w * 0.72
            // tape line
            ctx.strokeStyle = theme.muted
            ctx.lineWidth = 3
            ctx.beginPath(); ctx.moveTo(16, tapeY); ctx.lineTo(usableR + 24, tapeY); ctx.stroke()
            ctx.fillStyle = theme.muted
            ctx.font = "10px monospace"
            ctx.fillText("tape →", 16, tapeY - 26)

            // record head
            roundRect(usableL - 27, tapeY - 15, 54, 30, 5)
            ctx.fillStyle = theme.red
            ctx.fill()
            ctx.strokeStyle = theme.darkBackground
            ctx.lineWidth = 1.5
            ctx.stroke()
            ctx.fillStyle = theme.darkBackground
            ctx.font = "bold 11px monospace"
            ctx.fillText("REC", usableL - 13, tapeY + 4)

            // playback heads at proportional delays
            ctx.font = "11px monospace"
            for (let i = 0; i < 3; ++i) {
                const frac = Math.max(0, Math.min(1, delays[i] / 489))
                const hx = usableL + frac * (usableR - usableL)
                const active = heads.length > i && heads[i] ? true : false
                roundRect(hx - 27, tapeY - 15, 54, 30, 5)
                ctx.fillStyle = active ? theme.accent : theme.muted
                ctx.fill()
                ctx.strokeStyle = theme.darkBackground
                ctx.lineWidth = 1.5
                ctx.stroke()
                ctx.fillStyle = active ? theme.darkBackground : theme.brightForeground
                ctx.font = "bold 11px monospace"
                ctx.fillText("H" + (i + 1), hx - 11, tapeY + 4)
                ctx.fillStyle = active ? theme.accent : theme.muted
                ctx.font = "10px monospace"
                ctx.fillText(Math.round(delays[i]) + " ms", hx - 20, tapeY + 30)
            }

            // spring tank zigzag on the right
            const reverbOn = m ? m.reverbActive : false
            const sx0 = w * 0.79, sx1 = w - 24
            ctx.strokeStyle = reverbOn ? theme.yellow : theme.muted
            ctx.lineWidth = reverbOn ? 3 : 2
            ctx.beginPath()
            const teeth = 12
            for (let i = 0; i <= teeth; ++i) {
                const sx = sx0 + (sx1 - sx0) * i / teeth
                const sy = tapeY + (i % 2 === 0 ? -14 : 14)
                if (i === 0) ctx.moveTo(sx, sy); else ctx.lineTo(sx, sy)
            }
            ctx.stroke()
            ctx.fillStyle = reverbOn ? theme.yellow : theme.muted
            ctx.font = "10px monospace"
            ctx.fillText("SPRING", sx0, tapeY + 34)
        }

        Connections {
            target: canvas.echoModel
            function onChanged() { paint.requestPaint() }
            function onMetersChanged() { paint.requestPaint() }
        }
        Connections {
            target: canvas
            function onWidthChanged() { paint.requestPaint() }
            function onHeightChanged() { paint.requestPaint() }
        }
    }
}
