// What `hxidm --native-messaging` (host org.hx.idm) does with the browser extension's messages.
// The running app is reached over its SingleInstance socket first (user-only, needs no REST token, works with the
// API switched off), the app is started in the background when nobody answers, and the REST API is the last resort.
//   auto handler = nativeBridgeHandler({.deliver = ..., .launch = launchResidentApp, .rest = restForwardingHandler(c)});
//   runNativeHost(in, out, handler);
#pragma once

#include "SingleInstance.h"

#include <nativehost.h>

#include <functional>

namespace hxidm {
class TaskManager;
}

namespace hxidm::app {

struct NativeBridgeDeps {
    std::function<bool(const InstanceRequest &)> deliver;   // false: no instance answered
    std::function<bool()> launch;                           // start the resident app; false: could not
    std::function<void(int ms)> sleep;                      // defaults to QThread::msleep
    hxidm::api::NativeHandler rest;                         // may be empty
    int launchWaitMs = 10000;
    int pollMs = 250;
};

// ping -> {ok, host:true, running, via}; add -> {ok, via:"instance"|"rest"} or {ok:false, error}.
hxidm::api::NativeHandler nativeBridgeHandler(NativeBridgeDeps deps);

// `systemctl --user start hx-idm.service` when that unit is installed (the app then lives in its own cgroup, not the
// browser's), else this executable (the AppImage when $APPIMAGE is set) detached with --start-hidden.
bool launchResidentApp();

// The running app's side: each REST-style body becomes one task per url. Returns how many were added.
int addHandedOffTasks(TaskManager &tasks, const QJsonArray &bodies);

} // namespace hxidm::app
