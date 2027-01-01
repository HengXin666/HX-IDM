#include "hooks.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageAuthenticationCode>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QTimer>

namespace hxidm::hooks {

namespace {

QString kindName(TaskEvent::Kind k)
{
    switch (k) {
    case TaskEvent::Kind::Added: return QStringLiteral("added");
    case TaskEvent::Kind::Started: return QStringLiteral("started");
    case TaskEvent::Kind::Paused: return QStringLiteral("paused");
    case TaskEvent::Kind::Completed: return QStringLiteral("completed");
    case TaskEvent::Kind::Failed: return QStringLiteral("failed");
    case TaskEvent::Kind::Removed: return QStringLiteral("removed");
    }
    return {};
}

class Sender : public QObject {
public:
    void post(const WebhookConfig &cfg, const QByteArray &event, const QByteArray &body, int attempt)
    {
        QNetworkRequest req(cfg.url);
        req.setHeader(QNetworkRequest::ContentTypeHeader, QByteArrayLiteral("application/json"));
        req.setRawHeader("User-Agent", "HX-IDM-Webhook/1");
        req.setRawHeader("X-HXIDM-Event", event);
        if (!cfg.secret.isEmpty())
            req.setRawHeader("X-HXIDM-Signature", webhookSignature(body, cfg.secret));
        for (auto it = cfg.headers.cbegin(); it != cfg.headers.cend(); ++it)
            req.setRawHeader(it.key().toUtf8(), it.value().toUtf8());
        req.setTransferTimeout(cfg.timeoutMs);
        QNetworkReply *reply = m_nam.post(req, body);
        connect(reply, &QNetworkReply::finished, this, [this, reply, cfg, event, body, attempt] {
            reply->deleteLater();
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const bool ok = reply->error() == QNetworkReply::NoError && status >= 200 && status < 300;
            const bool retryable = status == 0 || status == 429 || status >= 500;
            if (ok || !retryable || attempt >= cfg.maxAttempts) {
                if (!ok)
                    qWarning("hxidm webhook %s failed after %d attempt(s): HTTP %d %s", qPrintable(cfg.url.toString()),
                             attempt, status, qPrintable(reply->errorString()));
                return;
            }
            QTimer::singleShot(1000 * (1 << (attempt - 1)), this, [this, cfg, event, body, attempt] {
                post(cfg, event, body, attempt + 1);
            });
        });
    }

private:
    QNetworkAccessManager m_nam;
};

class WebhookHook final : public Hook {
public:
    explicit WebhookHook(QList<WebhookConfig> configs) : m_configs(std::move(configs)) {}
    ~WebhookHook() override { delete m_sender; }

    QString id() const override { return QStringLiteral("builtin.webhook"); }

    void onEvent(const TaskEvent &event) override
    {
        if (!m_sender)
            m_sender = new Sender;
        const QByteArray body = webhookBody(event);
        const QByteArray name = kindName(event.kind).toUtf8();
        for (const WebhookConfig &cfg : std::as_const(m_configs))
            if (cfg.url.isValid() && (cfg.events.isEmpty() || cfg.events.contains(event.kind)))
                m_sender->post(cfg, name, body, 1);
    }

private:
    QList<WebhookConfig> m_configs;
    QPointer<Sender> m_sender;
};

} // namespace

QByteArray webhookSignature(const QByteArray &body, const QByteArray &secret)
{
    return "sha256=" + QMessageAuthenticationCode::hash(body, secret, QCryptographicHash::Sha256).toHex();
}

QByteArray webhookBody(const TaskEvent &event)
{
    const TaskSnapshot &t = event.task;
    QJsonArray files;
    for (const FileEntry &f : t.files)
        files.append(QJsonObject{{"path", f.path}, {"size", f.size}, {"done", f.done}, {"wanted", f.wanted}});
    QJsonObject task{{"id", QString::number(t.id.value)},
                     {"name", t.displayName},
                     {"state", stateName(t.state)},
                     {"source", t.spec.source},
                     {"saveDir", t.spec.saveDir},
                     {"fileName", t.spec.fileName},
                     {"engine", t.engine},
                     {"queue", t.spec.queue},
                     {"total", t.progress.total},
                     {"done", t.progress.done},
                     {"files", files}};
    if (!t.error.message.isEmpty())
        task.insert("error", t.error.message);
    const QJsonObject o{{"event", kindName(event.kind)},
                        {"timestamp", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                        {"task", task}};
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

std::unique_ptr<Hook> makeWebhookHook(QList<WebhookConfig> configs)
{
    return std::make_unique<WebhookHook>(std::move(configs));
}

} // namespace hxidm::hooks
