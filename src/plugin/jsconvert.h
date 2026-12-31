// JSON shapes crossing the script boundary. Script output is untrusted: parse, never assume.
#pragma once

#include "plugin/calltable.h"

#include <hxidm/plugin.h>

#include <QJsonObject>

namespace hxidm::plugin {

QJsonObject headersToJson(const QHash<QString, QString> &headers);
QHash<QString, QString> headersFromJson(const QJsonValue &v);

QJsonObject specToJson(const TaskSpec &spec);
// Fields present in `json` override `base`; anything malformed keeps the base value.
TaskSpec specFromJson(const QJsonValue &json, TaskSpec base);

ResolveResult resolveResultFrom(const CallResult &r);
QJsonObject eventToJson(const TaskEvent &e);

} // namespace hxidm::plugin
