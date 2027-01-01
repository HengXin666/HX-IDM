#include "UpstreamListModel.h"

#include <QLocale>
#include <QRegularExpression>

namespace hxidm::app {

namespace {

// Worse first: what the dialog's dot shows for a plugin with several upstreams.
int severity(const AppUpstreamRow &r)
{
    if (r.checking)
        return 0;
    switch (r.status.health) {
    case UpstreamHealth::Down: return 5;
    case UpstreamHealth::NeedsLogin: return 4;
    case UpstreamHealth::RateLimited: return 3;
    case UpstreamHealth::Unknown: return 2;
    case UpstreamHealth::Ok: return 1;
    }
    return 0;
}

} // namespace

void UpstreamListModel::setSource(AppUpstreams source)
{
    source_ = std::move(source);
    refresh();
}

void UpstreamListModel::refresh()
{
    QList<AppUpstreamRow> next = source_.rows ? source_.rows() : QList<AppUpstreamRow>{};
    const bool sameShape = next.size() == rows_.size()
        && std::equal(next.begin(), next.end(), rows_.begin(), [](const AppUpstreamRow &a, const AppUpstreamRow &b) {
               return a.pluginId == b.pluginId && a.upstream.id == b.upstream.id;
           });
    if (sameShape) {
        rows_ = std::move(next);
        if (!rows_.isEmpty())
            emit dataChanged(index(0), index(int(rows_.size()) - 1));
        return;
    }
    beginResetModel();
    rows_ = std::move(next);
    endResetModel();
    emit countChanged();
}

int UpstreamListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QString UpstreamListModel::kindText(UpstreamKind kind)
{
    switch (kind) {
    case UpstreamKind::OfficialApi: return tr("官方接口");
    case UpstreamKind::NeedsLogin: return tr("官方接口 · 用登录 Cookie");
    case UpstreamKind::ThirdPartyParse: return tr("第三方解析 · 需手动开启, 链接会发给第三方");
    }
    return {};
}

QString UpstreamListModel::stateText(const AppUpstreamRow &r)
{
    if (r.checking)
        return tr("检查中");
    if (!r.pluginEnabled)
        return tr("已停用");
    switch (r.status.health) {
    case UpstreamHealth::Ok: return tr("可用");
    case UpstreamHealth::Down: return tr("不可用");
    case UpstreamHealth::NeedsLogin: return tr("需登录");
    case UpstreamHealth::RateLimited: return tr("限流");
    case UpstreamHealth::Unknown: break;
    }
    return tr("未知");
}

QString UpstreamListModel::tone(const AppUpstreamRow &r)
{
    if (r.checking)
        return QStringLiteral("info");
    if (!r.pluginEnabled)
        return QStringLiteral("neutral");
    switch (r.status.health) {
    case UpstreamHealth::Ok: return QStringLiteral("success");
    case UpstreamHealth::Down: return QStringLiteral("danger");
    case UpstreamHealth::NeedsLogin:
    case UpstreamHealth::RateLimited: return QStringLiteral("warning");
    case UpstreamHealth::Unknown: break;
    }
    return QStringLiteral("neutral");
}

QString UpstreamListModel::detail(const AppUpstreamRow &r)
{
    if (!r.status.checkedAt.isValid())
        return r.upstream.kind == UpstreamKind::ThirdPartyParse ? tr("后台不检查第三方服务, 点检查才会请求")
                                                                : tr("还没检查过");
    QStringList parts{tr("检查于 %1").arg(QLocale().toString(r.status.checkedAt.toLocalTime(), QStringLiteral("MM-dd HH:mm")))};
    if (r.status.latencyMs >= 0 && r.status.health != UpstreamHealth::Unknown)
        parts << QStringLiteral("%1 ms").arg(r.status.latencyMs);
    if (!r.status.error.isEmpty())
        parts << r.status.error;
    return parts.join(QStringLiteral(" · "));
}

QVariant UpstreamListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= rows_.size())
        return {};
    const AppUpstreamRow &r = rows_.at(index.row());
    switch (role) {
    case PluginIdRole: return r.pluginId;
    case PluginNameRole: return r.pluginName;
    case UpstreamIdRole: return r.upstream.id;
    case NameRole: return r.upstream.name;
    case UrlRole: return r.upstream.url.toString();
    case KindTextRole: return kindText(r.upstream.kind);
    case ThirdPartyRole: return r.upstream.kind == UpstreamKind::ThirdPartyParse;
    case NoteRole: return r.upstream.note;
    case StateTextRole: return stateText(r);
    case ToneRole: return tone(r);
    case DetailRole: return detail(r);
    case CheckingRole: return r.checking;
    }
    return {};
}

QHash<int, QByteArray> UpstreamListModel::roleNames() const
{
    return {{PluginIdRole, "pluginId"}, {PluginNameRole, "pluginName"}, {UpstreamIdRole, "upstreamId"},
            {NameRole, "name"}, {UrlRole, "url"}, {KindTextRole, "kindText"}, {ThirdPartyRole, "thirdParty"},
            {NoteRole, "note"}, {StateTextRole, "stateText"}, {ToneRole, "tone"}, {DetailRole, "detail"},
            {CheckingRole, "checking"}};
}

void UpstreamListModel::checkAll()
{
    if (source_.check)
        source_.check({});
}

void UpstreamListModel::checkPlugin(const QString &pluginId)
{
    if (source_.check)
        source_.check(pluginId);
}

QVariantMap UpstreamListModel::statusForUrl(const QString &text) const
{
    static const QRegularExpression urlRe(QStringLiteral("https?://\\S+"));
    const QRegularExpressionMatch m = urlRe.match(text);
    if (!m.hasMatch() || !source_.pluginFor)
        return {};
    const QString pluginId = source_.pluginFor(QUrl(m.captured()));
    // Third-party upstreams count only when the plugin has nothing else.
    const AppUpstreamRow *worst = nullptr;
    for (const bool official : {true, false}) {
        for (const AppUpstreamRow &r : rows_) {
            if (r.pluginId == pluginId && (r.upstream.kind != UpstreamKind::ThirdPartyParse || !official)
                && (!worst || severity(r) > severity(*worst)))
                worst = &r;
        }
        if (worst)
            break;
    }
    if (pluginId.isEmpty() || !worst)
        return {};
    return {{QStringLiteral("pluginId"), pluginId},
            {QStringLiteral("pluginName"), worst->pluginName},
            {QStringLiteral("stateText"), stateText(*worst)},
            {QStringLiteral("tone"), tone(*worst)},
            {QStringLiteral("checked"), worst->checking || worst->status.checkedAt.isValid()},
            {QStringLiteral("detail"), worst->upstream.name + QStringLiteral(" · ") + detail(*worst)}};
}

} // namespace hxidm::app
