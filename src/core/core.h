// Public entry of hxidm_core (docs/ARCHITECTURE.md §5). App and API layers include only this.
#pragma once

#include "Cron.h"
#include "QuitOnSignal.h"
#include "RegistryImpl.h"
#include "SeriesGrouping.h"
#include "Settings.h"
#include "SourceParser.h"
#include "SpecJson.h"
#include "Store.h"
#include "TaskExport.h"
#include "TaskManagerImpl.h"
#include "TaskStateMachine.h"
#include "TokenBucketBandwidth.h"

#include <memory>

namespace hxidm::core {

// TaskManager over <dataDir>/hxidm.sqlite. Register engines/resolvers/hooks on registry() right after;
// restored tasks start on the first event-loop turn.
std::unique_ptr<hxidm::TaskManager> makeTaskManager(const QString &dataDir);
// Same, with test/tuning options and the concrete type (store(), settings(), bandwidthImpl()).
std::unique_ptr<TaskManagerImpl> makeTaskManagerImpl(TaskManagerOptions options);

} // namespace hxidm::core
