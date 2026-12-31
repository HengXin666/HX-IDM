// JSON shapes shared by REST, MCP and the CLI. Parsing of ids happens here, at the boundary.
#pragma once

#include <hxidm/types.h>

#include <QJsonArray>
#include <QJsonObject>
#include <optional>

namespace hxidm::api {

QString stateName(TaskState s);
std::optional<TaskState> parseStateName(const QString &name);
QString errorKindName(TaskError::Kind k);

QString idString(TaskId id);
// Accepts 42, "42" or a 16-hex aria2 gid. Returns nullopt for anything else.
std::optional<TaskId> parseTaskId(const QJsonValue &v);
std::optional<TaskId> parseTaskId(const QString &s);

QString gidOf(TaskId id);                      // 16 lower-case hex digits
std::optional<TaskId> parseGid(const QString &gid);

QJsonObject fileJson(const FileEntry &f);
QJsonObject taskJson(const TaskSnapshot &t);   // list / get shape (openapi: Task)
QJsonValue pendingSelectionJson(const TaskSnapshot &t);  // null unless state == Selecting

// Rate strings "1048576", "512K", "1M", "1.5m" -> bytes/s. nullopt on garbage.
std::optional<qint64> parseRate(const QString &s);

} // namespace hxidm::api
