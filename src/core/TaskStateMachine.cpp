#include "TaskStateMachine.h"

#include "Log.h"

#include <array>

namespace hxidm::core {

namespace {
using S = TaskState;
using E = StateEvent;

constexpr std::array kTable{
    Transition{S::Queued, E::Activate, S::Resolving},
    Transition{S::Resolving, E::Resolve, S::Downloading},
    Transition{S::Resolving, E::RequireSelection, S::Selecting},
    Transition{S::Downloading, E::RequireSelection, S::Selecting},
    Transition{S::Selecting, E::SelectFiles, S::Downloading},

    Transition{S::Resolving, E::Requeue, S::Queued},
    Transition{S::Selecting, E::Requeue, S::Queued},
    Transition{S::Downloading, E::Requeue, S::Queued},
    Transition{S::Verifying, E::Requeue, S::Queued},
    Transition{S::Seeding, E::Requeue, S::Queued},
    Transition{S::Paused, E::Requeue, S::Queued},
    Transition{S::Failed, E::Requeue, S::Queued},
    Transition{S::Completed, E::Requeue, S::Queued},   // multi-file task: a skipped file ticked again

    Transition{S::Queued, E::Pause, S::Paused},
    Transition{S::Resolving, E::Pause, S::Paused},
    Transition{S::Selecting, E::Pause, S::Paused},
    Transition{S::Downloading, E::Pause, S::Paused},
    Transition{S::Verifying, E::Pause, S::Paused},
    Transition{S::Seeding, E::Pause, S::Paused},

    Transition{S::Downloading, E::Verify, S::Verifying},
    Transition{S::Downloading, E::Seed, S::Seeding},
    Transition{S::Verifying, E::Seed, S::Seeding},
    Transition{S::Completed, E::Seed, S::Seeding},   // bt: finished() first, then stateChanged(Seeding)
    Transition{S::Downloading, E::Complete, S::Completed},
    Transition{S::Verifying, E::Complete, S::Completed},
    Transition{S::Seeding, E::Complete, S::Completed},

    Transition{S::Queued, E::Fail, S::Failed},
    Transition{S::Resolving, E::Fail, S::Failed},
    Transition{S::Selecting, E::Fail, S::Failed},
    Transition{S::Downloading, E::Fail, S::Failed},
    Transition{S::Verifying, E::Fail, S::Failed},
    Transition{S::Seeding, E::Fail, S::Failed},
    Transition{S::Paused, E::Fail, S::Failed},
};
} // namespace

QString toString(StateEvent e)
{
    switch (e) {
    case E::Activate: return QStringLiteral("activate");
    case E::Resolve: return QStringLiteral("resolve");
    case E::RequireSelection: return QStringLiteral("require-selection");
    case E::SelectFiles: return QStringLiteral("select-files");
    case E::Requeue: return QStringLiteral("requeue");
    case E::Pause: return QStringLiteral("pause");
    case E::Verify: return QStringLiteral("verify");
    case E::Seed: return QStringLiteral("seed");
    case E::Complete: return QStringLiteral("complete");
    case E::Fail: return QStringLiteral("fail");
    }
    return {};
}

std::span<const Transition> transitionTable() { return kTable; }

std::optional<TaskState> lookupTransition(TaskState from, StateEvent event)
{
    for (const auto &t : kTable) {
        if (t.from == from && t.event == event)
            return t.to;
    }
    return std::nullopt;
}

std::optional<TaskState> transition(TaskId id, TaskState from, StateEvent event)
{
    auto to = lookupTransition(from, event);
    if (!to) {
        qCWarning(lcCore).noquote() << "task" << id.value << "rejected transition" << hxidm::stateName(from)
                                    << "--" << toString(event);
    }
    return to;
}

bool holdsSlot(TaskState s)
{
    return s == S::Resolving || s == S::Downloading || s == S::Verifying;
}

} // namespace hxidm::core
