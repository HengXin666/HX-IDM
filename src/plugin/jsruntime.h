// One QJSEngine on its own thread per script plugin. Calls return futures and never block the caller;
// each has a deadline, after which it fails with a timeout and the engine is interrupted, so a looping
// or hanging script cannot stall the host. Note: a timeout also aborts other in-flight calls of the
// same plugin that happen to be running script code at that moment.
#pragma once

#include "plugin/calltable.h"
#include "plugin/jsbridge.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>
#include <atomic>
#include <chrono>
#include <memory>

class QJSEngine;
class QThread;

namespace hxidm::plugin {

class JsWorker;

class JsRuntime {
public:
    JsRuntime(QString scriptPath, std::chrono::milliseconds timeout, LogFn log);
    ~JsRuntime();
    JsRuntime(const JsRuntime &) = delete;
    JsRuntime &operator=(const JsRuntime &) = delete;

    // Evaluates main.js (blocks the caller up to the timeout). Returns an error or empty.
    QString load(const QJsonObject &settings);
    QStringList exports() const { return m_exports; }
    bool exports(const QString &fn) const { return m_exports.contains(fn); }

    QFuture<CallResult> call(const QString &fn, const QJsonArray &args);
    void setSettings(const QJsonObject &settings);

private:
    std::chrono::milliseconds m_timeout;
    std::atomic<QJSEngine *> m_engine{nullptr};
    CallTable m_calls;
    QThread *m_thread;
    JsWorker *m_worker;
    QStringList m_exports;
};

} // namespace hxidm::plugin
