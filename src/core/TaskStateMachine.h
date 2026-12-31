// One state machine for every protocol (docs/ARCHITECTURE.md §2). The table is data; nothing else decides.
#pragma once

#include <hxidm/types.h>

#include <optional>
#include <span>

namespace hxidm::core {

enum class StateEvent : std::uint8_t {
    Activate,          // queue slot granted: Queued -> Resolving
    Resolve,           // pipeline done, job started: Resolving -> Downloading
    RequireSelection,  // resolver returned several items, or engine wants a file choice
    SelectFiles,       // engine-level selection answered: Selecting -> Downloading
    Requeue,           // back to the queue: retry, manual start, schedule stop, restore
    Pause,
    Verify,
    Seed,
    Complete,
    Fail,
};
inline constexpr int kStateEventCount = 10;
inline constexpr int kTaskStateCount = 9;

struct Transition {
    TaskState from;
    StateEvent event;
    TaskState to;
};

QString toString(StateEvent e);

std::span<const Transition> transitionTable();
// Pure lookup.
std::optional<TaskState> lookupTransition(TaskState from, StateEvent event);
// Lookup that logs a rejected transition (category hxidm.core) with the task id.
std::optional<TaskState> transition(TaskId id, TaskState from, StateEvent event);

// States that hold a queue slot.
bool holdsSlot(TaskState s);

} // namespace hxidm::core
