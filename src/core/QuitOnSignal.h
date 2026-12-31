// SIGTERM, SIGINT and SIGHUP end the event loop instead of the process, so destructors run and
// TaskManagerImpl pauses its jobs and saves their resume data. Call once, after QCoreApplication exists.
#pragma once

namespace hxidm::core {

void quitOnTerminationSignals();

} // namespace hxidm::core
