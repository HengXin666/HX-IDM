#include "hellohook.h"

#include <QFile>
#include <QJsonObject>

namespace {

QString kindName(hxidm::TaskEvent::Kind k)
{
    using K = hxidm::TaskEvent::Kind;
    switch (k) {
    case K::Added: return QStringLiteral("added");
    case K::Started: return QStringLiteral("started");
    case K::Paused: return QStringLiteral("paused");
    case K::Completed: return QStringLiteral("completed");
    case K::Failed: return QStringLiteral("failed");
    case K::Removed: return QStringLiteral("removed");
    }
    return {};
}

} // namespace

hxidm::PluginInfo HelloHookPlugin::info() const
{
    hxidm::PluginInfo i;
    i.id = QStringLiteral("hx.hello-hook");
    i.name = QStringLiteral("Hello Hook");
    i.version = QStringLiteral("1.0.0");
    i.description = QStringLiteral("示例 C++ 插件: 记录每个任务事件");
    i.settingsSchema = QJsonObject{
        {QStringLiteral("type"), QStringLiteral("object")},
        {QStringLiteral("properties"),
         QJsonObject{{QStringLiteral("logFile"),
                      QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                                  {QStringLiteral("title"), QStringLiteral("日志文件 (留空只输出到控制台)")},
                                  {QStringLiteral("default"), QString()}}}}},
    };
    return i;
}

void HelloHookPlugin::configure(const QJsonObject &settings)
{
    QMutexLocker lock(&m_mutex);
    m_logFile = settings.value(QLatin1String("logFile")).toString();
}

void HelloHookPlugin::onEvent(const hxidm::TaskEvent &event)
{
    const QString line = QStringLiteral("hello-hook: %1 #%2 %3")
                             .arg(kindName(event.kind))
                             .arg(event.task.id.value)
                             .arg(event.task.displayName);
    qInfo().noquote() << line;
    QMutexLocker lock(&m_mutex);
    if (m_logFile.isEmpty())
        return;
    QFile f(m_logFile);
    if (f.open(QIODevice::Append | QIODevice::Text))
        f.write(line.toUtf8() + '\n');
}
