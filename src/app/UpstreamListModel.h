// UpstreamListModel: the 解析插件 status list: every direct-link upstream a plugin declares and how it is doing.
//   roles: pluginId, pluginName, upstreamId, name, url, kindText, thirdParty, note,
//          stateText (可用 / 不可用 / 需登录 / 限流 / 未知 / 检查中 / 已停用), tone (HxUi Badge tone), detail, checking
//   QML: app.upstreams.checkAll(); app.upstreams.statusForUrl(text) -> { pluginName, stateText, tone, ... } | {}
// The source (wiring) does the checks; the model only formats rows and forwards requests.
#pragma once

#include <hxidm/plugin.h>

#include <QAbstractListModel>
#include <functional>

namespace hxidm::app {

struct AppUpstreamRow {
    QString pluginId;
    QString pluginName;
    bool pluginEnabled = false;
    Upstream upstream;
    UpstreamStatus status;
    bool checking = false;
};

struct AppUpstreams {
    std::function<QList<AppUpstreamRow>()> rows;
    std::function<void(const QString &pluginId)> check;      // empty id = every enabled plugin
    std::function<QString(const QUrl &url)> pluginFor;        // plugin with upstreams that takes this url
};

class UpstreamListModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
public:
    enum Role {
        PluginIdRole = Qt::UserRole + 1, PluginNameRole, UpstreamIdRole, NameRole, UrlRole, KindTextRole,
        ThirdPartyRole, NoteRole, StateTextRole, ToneRole, DetailRole, CheckingRole
    };

    using QAbstractListModel::QAbstractListModel;
    void setSource(AppUpstreams source);
    void refresh();                                  // re-read rows from the source

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return int(rows_.size()); }

    Q_INVOKABLE void checkAll();
    Q_INVOKABLE void checkPlugin(const QString &pluginId);
    // The first url in `text` that a plugin with upstreams takes, summarised over that plugin's upstreams
    // (the worst state wins): { pluginId, pluginName, stateText, tone, detail, checked }. Empty when none takes it.
    Q_INVOKABLE QVariantMap statusForUrl(const QString &text) const;

    static QString stateText(const AppUpstreamRow &row);
    static QString tone(const AppUpstreamRow &row);
    static QString kindText(UpstreamKind kind);
    static QString detail(const AppUpstreamRow &row);

signals:
    void countChanged();

private:
    AppUpstreams source_;
    QList<AppUpstreamRow> rows_;
};

} // namespace hxidm::app
