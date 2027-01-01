// F6Cron: the queue schedule as times and weekdays over the cron pair core keeps (QueueConfig scheduleCron /
// stopCron, "m h * * dow"). Only that simple shape maps to the pickers; anything else is shown as custom.
//   F6Cron.parse("0 2 * * 1-5")             -> { hour: 2, minute: 0, days: [1, 2, 3, 4, 5] }   (null if not simple)
//   F6Cron.pair(2, 0, 7, 0, [0..6])         -> ["0 2 * * *", "0 7 * * *"]  (a stop at or before the start: next day)
//   F6Cron.describe(start, stop)            -> "每天 02:00–07:00"
// days: 0 = 周日 ... 6 = 周六, as cron counts them.
.pragma library

const dayNames = ["日", "一", "二", "三", "四", "五", "六"]
const allDays = [0, 1, 2, 3, 4, 5, 6]

function pad(n) { return (n < 10 ? "0" : "") + n }
function timeText(h, m) { return pad(h) + ":" + pad(m) }

function parseDays(field) {
    if (field === "*") return allDays.slice()
    const set = {}
    for (const item of field.split(",")) {
        const r = item.split("-")
        if (r.length > 2 || item.indexOf("/") >= 0) return null
        const a = Number(r[0]), b = Number(r.length === 2 ? r[1] : r[0])
        if (!/^\d+$/.test(r[0]) || !/^\d+$/.test(r[r.length - 1]) || a > b || b > 7) return null
        for (let d = a; d <= b; ++d) set[d % 7] = true
    }
    return allDays.filter(d => set[d])
}

function parse(cron) {
    const f = String(cron || "").trim().split(/\s+/)
    if (f.length !== 5 || !/^\d+$/.test(f[0]) || !/^\d+$/.test(f[1]) || f[2] !== "*" || f[3] !== "*") return null
    const minute = Number(f[0]), hour = Number(f[1])
    if (minute > 59 || hour > 23) return null
    const days = parseDays(f[4])
    return days && days.length ? { hour: hour, minute: minute, days: days } : null
}

function daysField(days) {
    const d = allDays.filter(x => days.indexOf(x) >= 0)
    return d.length === 7 ? "*" : d.join(",")
}

function build(hour, minute, days) { return minute + " " + hour + " * * " + daysField(days) }

// The start / stop crons of a daily window; a stop at or before the start falls on the next day.
function pair(startH, startM, stopH, stopM, days) {
    const overnight = stopH * 60 + stopM <= startH * 60 + startM
    const stopDays = overnight ? days.map(d => (d + 1) % 7) : days
    return [build(startH, startM, days), build(stopH, stopM, stopDays)]
}

function daysText(days) {
    const d = allDays.filter(x => days.indexOf(x) >= 0)
    if (d.length === 7) return qsTr("每天")
    if (d.join() === "1,2,3,4,5") return qsTr("工作日")
    if (d.join() === "0,6") return qsTr("周末")
    // Monday first, the way a Chinese week reads
    return qsTr("周") + d.slice().sort((a, b) => (a + 6) % 7 - (b + 6) % 7).map(x => dayNames[x]).join("、")
}

// { start: {hour, minute}, stop: {hour, minute} | null, days } or null when the pair does not fit the pickers.
function windowOf(startCron, stopCron) {
    const s = parse(startCron)
    if (!s) return null
    if (!String(stopCron || "").trim()) return { start: s, stop: null, days: s.days }
    const e = parse(stopCron)
    if (!e) return null
    return { start: s, stop: e, days: s.days }
}

function describe(startCron, stopCron) {
    if (!String(startCron || "").trim() && !String(stopCron || "").trim()) return qsTr("全天运行")
    const w = windowOf(startCron, stopCron)
    if (!w) return qsTr("自定义计划（cron：%1 / %2）").arg(startCron || "—").arg(stopCron || "—")
    const from = timeText(w.start.hour, w.start.minute)
    if (!w.stop) return qsTr("%1 %2 开始").arg(daysText(w.days)).arg(from)
    const overnight = w.stop.hour * 60 + w.stop.minute <= w.start.hour * 60 + w.start.minute
    const to = (overnight ? qsTr("次日 ") : "") + timeText(w.stop.hour, w.stop.minute)
    return qsTr("%1 %2–%3").arg(daysText(w.days)).arg(from).arg(to)
}
