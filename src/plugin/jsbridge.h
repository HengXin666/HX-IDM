// The native half of the `hx` object a script sees. Lives on the plugin's worker thread; every
// callback into JS runs there. Only http(s) is reachable through fetch.
#pragma once

#include "plugin/calltable.h"

#include <QJSValue>
#include <QObject>
#include <functional>

class QNetworkAccessManager;

namespace hxidm::plugin {

using LogFn = std::function<void(const QString &)>;

class JsBridge : public QObject {
    Q_OBJECT
public:
    JsBridge(CallTable &calls, LogFn log, int fetchTimeoutMs, QObject *parent);

    Q_INVOKABLE void log(const QString &message);
    Q_INVOKABLE void fetch(const QString &url, const QString &optionsJson, const QJSValue &done);
    Q_INVOKABLE void sleep(int ms, const QJSValue &done);
    Q_INVOKABLE void complete(int callId, bool ok, const QString &json);
    Q_INVOKABLE QString resolveUrl(const QString &base, const QString &relative) const;

private:
    CallTable &m_calls;
    LogFn m_log;
    int m_fetchTimeoutMs;
    QNetworkAccessManager *m_nam;
};

} // namespace hxidm::plugin
