#include <core/TaskStateMachine.h>

#include <QSet>
#include <QTest>

using namespace hxidm;
using namespace hxidm::core;

class TstStateMachine : public QObject {
    Q_OBJECT
private slots:
    void everyPairMatchesSpec();
    void tableHasNoDuplicates();
    void illegalTransitionIsLogged();
    void slotHolders();
};

namespace {
using S = TaskState;
using E = StateEvent;
// Written independently of the table: the expected answer for every (state, event).
std::optional<S> expected(S from, E ev)
{
    const bool live = from != S::Completed && from != S::Failed;
    switch (ev) {
    case E::Activate: return from == S::Queued ? std::optional(S::Resolving) : std::nullopt;
    case E::Resolve: return from == S::Resolving ? std::optional(S::Downloading) : std::nullopt;
    case E::RequireSelection:
        return from == S::Resolving || from == S::Downloading ? std::optional(S::Selecting) : std::nullopt;
    case E::SelectFiles: return from == S::Selecting ? std::optional(S::Downloading) : std::nullopt;
    case E::Requeue:   // Completed too: a multi-file task gets a file it skipped ticked again
        return from != S::Queued ? std::optional(S::Queued) : std::nullopt;
    case E::Pause: return live && from != S::Paused ? std::optional(S::Paused) : std::nullopt;
    case E::Verify: return from == S::Downloading ? std::optional(S::Verifying) : std::nullopt;
    case E::Seed:
        return from == S::Downloading || from == S::Verifying || from == S::Completed ? std::optional(S::Seeding)
                                                                                      : std::nullopt;
    case E::Complete:
        return from == S::Downloading || from == S::Verifying || from == S::Seeding ? std::optional(S::Completed)
                                                                                     : std::nullopt;
    case E::Fail: return live ? std::optional(S::Failed) : std::nullopt;
    }
    return std::nullopt;
}
} // namespace

void TstStateMachine::everyPairMatchesSpec()
{
    int legal = 0;
    for (int s = 0; s < kTaskStateCount; ++s) {
        for (int e = 0; e < kStateEventCount; ++e) {
            const auto got = lookupTransition(S(s), E(e));
            const auto want = expected(S(s), E(e));
            if (got != want) {
                QFAIL(qPrintable(QStringLiteral("%1 -- %2").arg(hxidm::stateName(S(s)), toString(E(e)))));
            }
            legal += got.has_value();
        }
    }
    QCOMPARE(legal, int(transitionTable().size()));
}

void TstStateMachine::tableHasNoDuplicates()
{
    QSet<int> seen;
    for (const auto &t : transitionTable()) {
        const int key = int(t.from) * 100 + int(t.event);
        QVERIFY2(!seen.contains(key), "duplicate (from, event)");
        seen.insert(key);
    }
}

void TstStateMachine::illegalTransitionIsLogged()
{
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("task 7 rejected transition completed -- pause"));
    QCOMPARE(transition(TaskId{7}, S::Completed, E::Pause), std::nullopt);
    QCOMPARE(transition(TaskId{7}, S::Queued, E::Activate), std::optional(S::Resolving));
}

void TstStateMachine::slotHolders()
{
    QVERIFY(holdsSlot(S::Resolving) && holdsSlot(S::Downloading) && holdsSlot(S::Verifying));
    QVERIFY(!holdsSlot(S::Queued) && !holdsSlot(S::Selecting) && !holdsSlot(S::Seeding) && !holdsSlot(S::Paused));
}

QTEST_GUILESS_MAIN(TstStateMachine)
#include "tst_statemachine.moc"
