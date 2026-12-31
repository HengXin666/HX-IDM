// Domain operations shared by REST, aria2 JSON-RPC and MCP. Talks only to hxidm::TaskManager.
#pragma once

#include <hxidm/services.h>

#include <QJsonArray>
#include <QJsonObject>
#include <functional>
#include <optional>
#include <variant>

namespace hxidm::api {

struct ApiError {
    enum class Kind { BadRequest, NotFound, Conflict };
    Kind kind = Kind::BadRequest;
    QString message;
    int httpStatus() const { return kind == Kind::NotFound ? 404 : kind == Kind::Conflict ? 409 : 400; }
    QString code() const;
};

using Outcome = std::variant<QJsonValue, ApiError>;

inline bool failed(const Outcome &o) { return std::holds_alternative<ApiError>(o); }

// Lists plugins for /api/v1/plugins and plugin_list; the app wires the plugin host here.
using PluginLister = std::function<QJsonArray()>;

class ApiService {
public:
    ApiService(TaskManager &tasks, PluginLister plugins);

    TaskManager &tasks() { return m_tasks; }

    QJsonArray listTasks(std::optional<TaskState> filter = std::nullopt) const;
    Outcome getTask(const QJsonValue &id) const;
    // body: url | urls[], dir|saveDir, out|fileName, queue, engine, headers{}, referer, cookie, userAgent,
    //       mirrors[], options{}, autoSelect. Returns {"tasks":[{id,gid}]}.
    Outcome addTasks(const QJsonObject &body);
    Outcome pause(const QJsonValue &id);
    Outcome resume(const QJsonValue &id);
    Outcome remove(const QJsonValue &id, bool deleteFiles);
    QJsonObject pauseAll();
    QJsonObject resumeAll();

    QJsonArray selections(std::optional<TaskId> only = std::nullopt) const;
    // args: taskId, requestId?, fileIndices[] (files) or optionIndex (variants).
    Outcome resolveSelection(const QJsonObject &args);

    QJsonArray queues() const;
    Outcome updateQueue(const QString &name, const QJsonObject &body);

    QJsonObject stats() const;
    void setGlobalLimit(std::optional<qint64> down, std::optional<qint64> up);
    qint64 downLimit() const { return m_downLimit; }
    qint64 upLimit() const { return m_upLimit; }

    QJsonArray engines() const;
    QJsonArray plugins() const;

    std::optional<TaskSnapshot> find(const QJsonValue &id) const;

private:
    Outcome withTask(const QJsonValue &id, const std::function<QJsonValue(const TaskSnapshot &)> &fn) const;

    TaskManager &m_tasks;
    PluginLister m_plugins;
    qint64 m_downLimit = 0;
    qint64 m_upLimit = 0;
};

TaskSpec specFromJson(const QString &source, const QJsonObject &body);

} // namespace hxidm::api
