#include <hxidm/types.h>

namespace hxidm {

QString toString(TaskState s)
{
    switch (s) {
    case TaskState::Queued: return QStringLiteral("queued");
    case TaskState::Resolving: return QStringLiteral("resolving");
    case TaskState::Selecting: return QStringLiteral("selecting");
    case TaskState::Downloading: return QStringLiteral("downloading");
    case TaskState::Paused: return QStringLiteral("paused");
    case TaskState::Seeding: return QStringLiteral("seeding");
    case TaskState::Verifying: return QStringLiteral("verifying");
    case TaskState::Completed: return QStringLiteral("completed");
    case TaskState::Failed: return QStringLiteral("failed");
    }
    return {};
}

} // namespace hxidm
