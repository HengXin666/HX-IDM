// The details pane gets new arrays (rows, segments, files) on every progress update, 4 times a second. Its
// repeaters must keep their delegates and only update their values: an array model destroys and rebuilds every
// file block, map and table row on each update, and the app's RSS grew for as long as the pane was open (#28).
// A hidden pane (details off) reads nothing until it is shown again (#30).
import QtQuick
import QtTest
import HxUi
import "../../../../qml"

Item {
    id: root
    width: 900
    height: 2000

    QtObject {   // the controller the views ask: a task's actions (none), its snapshot, log and settings
        id: app
        property int gets: 0
        property int tick: 1
        property QtObject tasks: QtObject {
            signal taskUpdated(var id)
            function get(id) {
                app.gets++
                const size = 64 * 1024 * 1024
                return { id: id, name: "share", state: "downloading", engine: "multi", total: 2 * size,
                         done: app.tick * 1024, fileCount: 2, downSpeed: 1000 + app.tick, connections: 2,
                         mirrors: ["https://a.example/x", "https://b.example/x"],
                         files: [0, 1].map(i => ({ index: i, path: "share/v" + i + ".mp4", size: size,
                                                   done: app.tick * 512, wanted: true })),
                         segments: [0, 1].map(i => ({ file: i, begin: 0, end: size, done: app.tick * 512,
                                                      state: "active", speed: 500 })) }
            }
        }
        signal logChanged(var id)
        function taskActions(id) { return [] }
        function taskLog(id) { return ["12:00:00  started"] }
        function setting(key, def) { return def }
        function setSetting(key, value) {}
    }

    Component { id: segmentsComp; DetailsSegments { width: 860; height: 1900 } }
    Component { id: overviewComp; DetailsOverview { width: 860; height: 1900 } }
    Component { id: paneComp; TaskDetails { width: 860; height: 900 } }
    Component { id: filesComp; FileSelectList { width: 860; height: 600; showProgress: true; selectable: false } }

    TestCase {
        name: "DetailsPane"
        when: windowShown

        readonly property int files: 3
        readonly property int segs: 4
        readonly property int ticks: 20

        // a multi-file task at progress step `tick`: every file active with `segs` segments
        function rows(tick) {
            const out = []
            for (let f = 0; f < files; ++f) {
                const size = 64 * 1024 * 1024, part = size / segs
                const segments = []
                for (let s = 0; s < segs; ++s)
                    segments.push({ file: f, begin: s * part, end: (s + 1) * part, done: tick * 1024 * (s + 1),
                                    speed: 100000 + tick, state: "active" })
                out.push({ row: f, path: "share/v" + f + ".mp4", size: size, done: tick * 10240, segments: segments,
                           kind: "active", speed: 400000 + tick, live: segs, wanted: true, index: f })
            }
            return out
        }

        // the delegates our repeaters / list made: the items whose modelData is a file row or a segment (HxUi's
        // own delegates hold icons and colours)
        function delegates(item, out) {
            out = out || []
            if (out.indexOf(item) >= 0)
                return out   // a Flickable's contentItem is also one of its children
            const d = item.modelData
            if (d && typeof d === "object" && (d.path !== undefined || d.file !== undefined))
                out.push(item)
            for (let i = 0; i < item.children.length; ++i)
                delegates(item.children[i], out)
            if (item.contentItem && item.contentItem !== item && item.contentItem.parent === item)
                delegates(item.contentItem, out)
            return out
        }

        // N updates keep the very same delegate objects, and they show the newest values
        function keepsDelegates(view, set, expected, probe) {
            set(rows(1))
            wait(0)
            const before = delegates(view)
            compare(before.length, expected, "delegates after the first update")
            for (let tick = 2; tick <= ticks; ++tick) {
                set(rows(tick))
                wait(0)
            }
            const after = delegates(view)
            compare(after.length, before.length, "delegates after " + ticks + " updates")
            let same = 0
            for (const d of after)
                same += before.indexOf(d) >= 0 ? 1 : 0
            compare(same, before.length, "delegates recreated by a progress update")
            verify(probe(after), "delegates show the newest values")
        }

        function test_segmentsTabKeepsBlocksAndTableRows() {
            const view = createTemporaryObject(segmentsComp, root, { knownTotal: files * 64 * 1024 * 1024 })
            // a block per file, a table row per segment
            keepsDelegates(view, r => { view.rows = r }, files + files * segs,
                           ds => ds.some(d => d.got === ticks * 1024))
        }

        function test_overviewKeepsMaps() {
            const view = createTemporaryObject(overviewComp, root, { hasMap: true, t: { state: "downloading" } })
            keepsDelegates(view, r => { view.rows = r }, files,
                           ds => ds.every(d => d.modelData.speed === 400000 + ticks))
        }

        function test_fileListKeepsRows() {
            const list = createTemporaryObject(filesComp, root)
            keepsDelegates(list, r => { list.files = r }, files,
                           ds => ds.every(d => d.modelData.done === ticks * 10240))
        }

        function test_hiddenPaneReadsNothing() {
            app.tick = 1
            const pane = createTemporaryObject(paneComp, root, { taskId: 7 })
            wait(0)
            pane.visible = false
            const gets = app.gets
            for (let tick = 2; tick <= ticks; ++tick) {
                app.tick = tick
                app.tasks.taskUpdated(7)
            }
            compare(app.gets, gets, "a hidden pane rebuilt the task")
            pane.visible = true
            compare(app.gets, gets + 1, "shown again: one read")
            compare(pane.t.done, ticks * 1024)
        }
    }
}
