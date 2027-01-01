// PluginForm / PluginsPanel behaviour, run with:
//   qmltestrunner -import <HxUi qml dir> -input src/app/tests/tst_pluginform.qml   (QT_QPA_PLATFORM=offscreen)
// A json field is a multi-line editor showing the text; edits go back as raw text and only when they parse.
import QtQuick
import QtTest
import HxUi
import "../../../qml"

Item {
    id: root
    width: 800
    height: 600

    // PluginsPanel reads the host's list through `app`, as the real window does
    QtObject {
        id: app
        property ListModel plugins: ListModel {}   // no cards: only the panel's helpers are under test
        property ListModel upstreams: ListModel {}  // the upstream status card on top: none, so it hides
    }

    Component {
        id: formComp
        PluginForm {
            width: 700
            fields: [
                { key: "rules", title: "改写规则", hint: "", type: "json", value: "[]", options: [] },
                { key: "n", title: "最多镜像数", hint: "", type: "number", value: 4, options: [] }
            ]
        }
    }
    Component { id: panelComp; PluginsPanel { width: 700 } }
    SignalSpy { id: spy; signalName: "edited" }

    TestCase {
        name: "PluginForm"
        when: windowShown

        function findEditor(item) {
            if (item.textArea !== undefined && item.errorLine !== undefined) return item
            for (let i = 0; i < item.children.length; ++i) {
                const f = findEditor(item.children[i])
                if (f) return f
            }
            return null
        }

        function test_jsonFieldIsATextEditor() {
            const form = createTemporaryObject(formComp, root)
            spy.clear()
            spy.target = form
            const editor = findEditor(form)
            verify(editor !== null, "json field has a CodeEditor")
            verify(editor.visible)
            compare(editor.text, "[]")
            const rules = '[\n  {"from": "^https://a/(.*)$", "to": "https://m/$1"}\n]'
            editor.text = rules
            editor.save()
            compare(spy.count, 1)
            compare(spy.signalArguments[0][0], "rules")
            compare(typeof spy.signalArguments[0][1], "string")      // raw text, the model parses it
            compare(spy.signalArguments[0][1], rules)
        }

        function test_brokenJsonIsNotSent() {
            const form = createTemporaryObject(formComp, root)
            spy.clear()
            spy.target = form
            const editor = findEditor(form)
            editor.text = '[{"from": '
            verify(editor.problem !== "")
            editor.save()
            compare(spy.count, 0)
            editor.text = "[]"                                        // unchanged: nothing to save
            editor.save()
            compare(spy.count, 0)
        }

        function test_listsFromTheModel() {
            const panel = createTemporaryObject(panelComp, root)
            compare(panel.kindsOf(undefined), [])
            compare(panel.kindsOf("resolver"), ["resolver"])
            compare(panel.kindsOf({ length: 0 }), [])                 // an empty sequence: no blank badge
            compare(panel.kindsOf({ length: 1, 0: "hook" }), ["hook"])
            compare(panel.linkWords({ length: 0 }), "所有链接")
            compare(panel.linkWords(undefined), "")                   // unknown: the card shows no 接管 line
            compare(panel.linkWords("^https://qfile\\.qq\\.com/q/"), "qfile.qq.com/q/… 链接")
            compare(panel.linkWords(["^(https?|ftp)://", "^https://qfile\\.qq\\.com/q/"]),
                    "所有 HTTP / FTP 链接；qfile.qq.com/q/… 链接")
        }
    }
}
