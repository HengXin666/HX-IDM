#include "plugin/jsruntime.h"

#include <QFile>
#include <QJSEngine>
#include <QJsonDocument>
#include <QThread>

namespace hxidm::plugin {

namespace {

// Builds `hx`, wraps main.js CommonJS-style and dispatches calls. Results cross back as JSON text.
constexpr auto kBootstrap = R"JS(
(function (native) {
  var settings = Object.freeze({});
  var callHeaders = {};
  var exportsObj = {};
  // QJSEngine has no async/await: a generator export runs as a coroutine, `yield promise` awaits it.
  function isIterator(r) { return r && typeof r.next === 'function' && typeof r.throw === 'function'; }
  function drive(gen) {
    return new Promise(function (resolve, reject) {
      function step(method, arg) {
        var s;
        try { s = gen[method](arg); } catch (e) { reject(e); return; }
        if (s.done) { resolve(s.value); return; }
        Promise.resolve(s.value).then(function (v) { step('next', v); }, function (e) { step('throw', e); });
      }
      step('next');
    });
  }
  function run(fn, self, args) {
    var r = fn.apply(self, args);
    return isIterator(r) ? drive(r) : r;
  }
  var hx = {
    log: function () { native.log(Array.prototype.map.call(arguments, String).join(' ')); },
    fetch: function (url, opts) {
      return new Promise(function (resolve, reject) {
        native.fetch(String(url), JSON.stringify(opts || {}), function (raw) {
          var r = JSON.parse(raw);
          if (r.error !== undefined) { reject(new Error(r.error)); return; }
          r.ok = r.status >= 200 && r.status < 300;
          r.json = function () { return JSON.parse(r.text); };
          resolve(r);
        });
      });
    },
    sleep: function (ms) { return new Promise(function (resolve) { native.sleep(Number(ms) || 0, resolve); }); },
    cookies: function (domain) {
      var jar = settings.cookies || {};
      if (domain && typeof jar === 'object' && jar[domain]) return String(jar[domain]);
      return callHeaders.Cookie || callHeaders.cookie || settings.cookie || '';
    },
    resolveUrl: function (base, rel) { return native.resolveUrl(String(base), String(rel)); },
    async: function (genFn) { return function () { return run(genFn, this, arguments); }; }
  };
  Object.defineProperty(hx, 'settings', { get: function () { return settings; }, enumerable: true });
  Object.freeze(hx);
  var console = { log: hx.log, info: hx.log, warn: hx.log, error: hx.log };
  return {
    setSettings: function (json) { settings = Object.freeze(JSON.parse(json)); },
    load: function (factory) {
      var module = { exports: {} };
      factory(module, module.exports, hx, console);
      exportsObj = module.exports || {};
      return Object.keys(exportsObj).filter(function (k) { return typeof exportsObj[k] === 'function'; });
    },
    invoke: function (id, name, argsJson) {
      var args = JSON.parse(argsJson);
      if (name === 'resolve' && args[1] && typeof args[1] === 'object') callHeaders = args[1];
      Promise.resolve().then(function () {
        if (typeof exportsObj[name] !== 'function') throw new Error(name + '() is not exported');
        return run(exportsObj[name], exportsObj, args);
      }).then(function (v) {
        native.complete(id, true, JSON.stringify(v === undefined ? null : v));
      }, function (e) {
        native.complete(id, false, String(e && e.message ? e.message : e));
      });
    }
  };
})
)JS";

constexpr auto kAutoExport = R"JS(
;if (typeof resolve === 'function' && typeof module.exports.resolve !== 'function') module.exports.resolve = resolve;
if (typeof accelerate === 'function' && typeof module.exports.accelerate !== 'function') module.exports.accelerate = accelerate;
if (typeof onEvent === 'function' && typeof module.exports.onEvent !== 'function') module.exports.onEvent = onEvent;
if (typeof probe === 'function' && typeof module.exports.probe !== 'function') module.exports.probe = probe;
)JS";

QString describe(const QJSValue &e)
{
    const QJSValue line = e.property(QStringLiteral("lineNumber"));
    return line.isUndefined() ? e.toString() : QStringLiteral("%1 (line %2)").arg(e.toString(), line.toString());
}

// Empty when the last call did not throw.
QString takeError(QJSEngine *engine)
{
    return engine->hasError() ? describe(engine->catchError()) : QString();
}

} // namespace

class JsWorker : public QObject {
public:
    JsWorker(QString scriptPath, CallTable &calls, LogFn log, int timeoutMs, std::atomic<QJSEngine *> &engineOut)
        : m_scriptPath(std::move(scriptPath)), m_calls(calls), m_log(std::move(log)), m_timeoutMs(timeoutMs)
        , m_engineOut(engineOut)
    {
    }

    void init()
    {
        // Qt 6.8's incremental GC frees values held by suspended generators (#18): collect in one go.
        // The engine reads this once, when it is built.
        const bool gcEnv = !qEnvironmentVariableIsSet("QV4_GC_TIMELIMIT");
        if (gcEnv)
            qputenv("QV4_GC_TIMELIMIT", "0");
        m_engine = new QJSEngine(this);
        if (gcEnv)
            qunsetenv("QV4_GC_TIMELIMIT");
        m_engine->installExtensions(QJSEngine::GarbageCollectionExtension);
        auto *bridge = new JsBridge(m_calls, m_log, m_timeoutMs, this);
        m_api = m_engine->evaluate(QLatin1String(kBootstrap)).call({m_engine->newQObject(bridge)});
        m_engineOut.store(m_engine);
    }

    void load(int callId, const QString &settingsJson)
    {
        m_engine->setInterrupted(false);
        QFile file(m_scriptPath);
        if (!file.open(QIODevice::ReadOnly)) {
            m_calls.finish(callId, {false, {}, QStringLiteral("cannot read %1").arg(m_scriptPath)});
            return;
        }
        m_api.property(QStringLiteral("setSettings")).call({settingsJson});
        const QString wrapped = QStringLiteral("(function (module, exports, hx, console) {\n%1\n%2})")
                                    .arg(QString::fromUtf8(file.readAll()), QLatin1String(kAutoExport));
        const QJSValue factory = m_engine->evaluate(wrapped, m_scriptPath, 0);
        QString error = factory.isError() ? describe(factory) : takeError(m_engine);
        const QJSValue names = error.isEmpty() ? m_api.property(QStringLiteral("load")).call({factory}) : QJSValue();
        if (error.isEmpty())
            error = takeError(m_engine);
        if (!error.isEmpty()) {
            m_calls.finish(callId, {false, {}, error});
            return;
        }
        QJsonArray list;
        const int n = names.property(QStringLiteral("length")).toInt();
        for (int i = 0; i < n; ++i)
            list.append(names.property(quint32(i)).toString());
        m_calls.finish(callId, {true, list, {}});
    }

    void invoke(int callId, const QString &fn, const QString &argsJson)
    {
        m_engine->setInterrupted(false);
        m_api.property(QStringLiteral("invoke")).call({callId, fn, argsJson});
        if (const QString error = takeError(m_engine); !error.isEmpty())
            m_calls.finish(callId, {false, {}, error});
    }

    void setSettings(const QString &json)
    {
        m_engine->setInterrupted(false);
        m_api.property(QStringLiteral("setSettings")).call({json});
        takeError(m_engine);
    }

private:
    QString m_scriptPath;
    CallTable &m_calls;
    LogFn m_log;
    int m_timeoutMs;
    std::atomic<QJSEngine *> &m_engineOut;
    QJSEngine *m_engine = nullptr;
    QJSValue m_api;
};

JsRuntime::JsRuntime(QString scriptPath, std::chrono::milliseconds timeout, LogFn log)
    : m_timeout(timeout)
    , m_calls([this] {
        if (QJSEngine *e = m_engine.load())
            e->setInterrupted(true);
    })
    , m_thread(new QThread)
    , m_worker(new JsWorker(std::move(scriptPath), m_calls, std::move(log), int(timeout.count()), m_engine))
{
    m_thread->setObjectName(QStringLiteral("hxidm-js"));
    m_worker->moveToThread(m_thread);
    QObject::connect(m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    m_thread->start();
    QMetaObject::invokeMethod(m_worker, [w = m_worker] { w->init(); }, Qt::BlockingQueuedConnection);
}

JsRuntime::~JsRuntime()
{
    if (QJSEngine *e = m_engine.load())
        e->setInterrupted(true);
    m_calls.stop();
    m_thread->quit();
    m_thread->wait();
    m_engine.store(nullptr);
    delete m_thread;
}

QString JsRuntime::load(const QJsonObject &settings)
{
    auto [id, future] = m_calls.open(m_timeout);
    const QString json = QString::fromUtf8(QJsonDocument(settings).toJson(QJsonDocument::Compact));
    QMetaObject::invokeMethod(m_worker, [w = m_worker, id, json] { w->load(id, json); }, Qt::QueuedConnection);
    future.waitForFinished();
    const CallResult r = future.result();
    if (!r.ok)
        return r.error;
    m_exports.clear();
    for (const QJsonValue &v : r.value.toArray())
        m_exports << v.toString();
    return {};
}

QFuture<CallResult> JsRuntime::call(const QString &fn, const QJsonArray &args)
{
    auto [id, future] = m_calls.open(m_timeout);
    const QString json = QString::fromUtf8(QJsonDocument(args).toJson(QJsonDocument::Compact));
    QMetaObject::invokeMethod(m_worker, [w = m_worker, id, fn, json] { w->invoke(id, fn, json); },
                              Qt::QueuedConnection);
    return future;
}

void JsRuntime::setSettings(const QJsonObject &settings)
{
    const QString json = QString::fromUtf8(QJsonDocument(settings).toJson(QJsonDocument::Compact));
    QMetaObject::invokeMethod(m_worker, [w = m_worker, json] { w->setSettings(json); }, Qt::QueuedConnection);
}

} // namespace hxidm::plugin
