// JSON shapes of contract types, for the Store and for API layers that want the same encoding.
#pragma once

#include <hxidm/services.h>

#include <QJsonArray>
#include <QJsonObject>

namespace hxidm::core {

QJsonObject toJson(const TaskSpec &spec);
TaskSpec specFromJson(const QJsonObject &o);
QJsonArray toJson(const QList<FileEntry> &files);
QList<FileEntry> filesFromJson(const QJsonArray &a);
QJsonObject toJson(const TaskError &e);
TaskError errorFromJson(const QJsonObject &o);
QJsonObject toJson(const QueueConfig &q);
QueueConfig queueFromJson(const QJsonObject &o);
std::optional<TaskState> taskStateFromString(const QString &s);

} // namespace hxidm::core
