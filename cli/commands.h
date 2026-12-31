// hxidm-cli commands over the REST API. Each returns a process exit code.
#pragma once

#include <apiclient.h>

#include <QStringList>
#include <QTextStream>

namespace hxidm::cli {

struct AddOptions {
    QString out;
    QString dir;
    QString queue;
};

int ping(const api::ApiClient &c, QTextStream &out, QTextStream &err, bool json);
int add(const api::ApiClient &c, const QStringList &urls, const AddOptions &opt, QTextStream &out,
        QTextStream &err, bool json);
int list(const api::ApiClient &c, QTextStream &out, QTextStream &err, bool json);
// action: "pause" | "resume" | "remove"
int act(const api::ApiClient &c, const QString &action, const QString &id, bool deleteFiles, QTextStream &out,
        QTextStream &err, bool json);

QString humanBytes(double bytes);

} // namespace hxidm::cli
