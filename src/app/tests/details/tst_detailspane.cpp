// QML tests of the details pane (qml/Details*.qml, FileSelectList) on the real HxUi: a progress update keeps the
// delegates (tests/details/tst_*.qml, #28).
#include <QtQml/qqmlextensionplugin.h>
#include <QtQuickTest>

Q_IMPORT_QML_PLUGIN(HxUiPlugin)

QUICK_TEST_MAIN(detailspane)
