// Built-in event hooks. Owner: W8. Contract: include/hxidm/plugin.h (Hook), docs/ARCHITECTURE.md §1.
// Usage: registry.addHook(hxidm::hooks::makeWebhookHook({cfg}).release());
// Hooks do their network / process work asynchronously on the thread that calls onEvent (an event loop is needed).
#pragma once

#include <hxidm/plugin.h>

#include <QHash>
#include <QStringList>
#include <QUrl>
#include <functional>
#include <memory>

namespace hxidm::hooks {

struct WebhookConfig {
    QUrl url;
    QByteArray secret;                       // non-empty: X-HXIDM-Signature: sha256=<hex HMAC-SHA256 of body>
    QList<TaskEvent::Kind> events;           // empty = every event
    QHash<QString, QString> headers;         // extra request headers
    int maxAttempts = 4;                     // network errors and 5xx are retried with 1 s, 2 s, 4 s backoff
    int timeoutMs = 10000;
};

// Body: {"event":"completed","timestamp":"<ISO 8601 UTC>","task":{id,name,state,source,saveDir,engine,
//        queue,total,done,files:[...],error}}. Headers: Content-Type application/json, X-HXIDM-Event.
std::unique_ptr<hxidm::Hook> makeWebhookHook(QList<WebhookConfig> configs);
QByteArray webhookBody(const TaskEvent &event);           // exposed for receivers and tests
QByteArray webhookSignature(const QByteArray &body, const QByteArray &secret);   // "sha256=<hex>"

struct PostProcessResult {
    TaskId task;
    QStringList outputs;                     // final paths after remux / move
    QStringList log;                         // one line per step
    bool ok = true;
};

struct PostProcessConfig {
    bool moveByCategory = false;
    QString categoryRoot;                    // empty = the task's save dir
    QHash<QString, QStringList> categories;  // folder -> extensions; empty = defaultCategories()
    QString command;                         // e.g. "notify-send done {name}"; {path} {name} {dir} per output; no shell, "double quotes" group an argument
    bool remux = true;                       // hls .ts -> .mp4, dash video+audio -> .mp4, when ffmpeg is found
    QString ffmpegPath;                      // empty = search PATH
    int commandTimeoutMs = 10 * 60 * 1000;
    std::function<void(const PostProcessResult &)> onDone;   // optional, called on the hook's thread
};

QHash<QString, QStringList> defaultCategories();
// Runs on TaskEvent::Kind::Completed only: remux -> move to category -> command, in that order.
std::unique_ptr<hxidm::Hook> makePostProcessHook(PostProcessConfig config);

} // namespace hxidm::hooks
