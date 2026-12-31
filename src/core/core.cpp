#include "core.h"

namespace hxidm::core {

std::unique_ptr<hxidm::TaskManager> makeTaskManager(const QString &dataDir)
{
    return makeTaskManagerImpl(TaskManagerOptions{.dataDir = dataDir});
}

std::unique_ptr<TaskManagerImpl> makeTaskManagerImpl(TaskManagerOptions options)
{
    return std::make_unique<TaskManagerImpl>(std::move(options));
}

} // namespace hxidm::core
