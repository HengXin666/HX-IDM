// UpstreamListModel over a fake source: state words and tones, the new-task dialog summary, refresh shapes.
#include "UpstreamListModel.h"

#include <QSignalSpy>
#include <QTest>

using namespace hxidm;
using namespace hxidm::app;

namespace {

AppUpstreamRow row(const char *plugin, const char *id, UpstreamKind kind, UpstreamHealth health, bool checked = true)
{
    AppUpstreamRow r;
    r.pluginId = QString::fromLatin1(plugin);
    r.pluginName = r.pluginId.toUpper();
    r.pluginEnabled = true;
    r.upstream.id = QString::fromLatin1(id);
    r.upstream.name = r.upstream.id;
    r.upstream.kind = kind;
    r.status.health = health;
    if (checked)
        r.status.checkedAt = QDateTime::currentDateTimeUtc();
    return r;
}

} // namespace

class TstUpstreamModel : public QObject {
    Q_OBJECT
private slots:
    void wordsAndTones()
    {
        auto r = row("p", "a", UpstreamKind::OfficialApi, UpstreamHealth::Ok);
        QCOMPARE(UpstreamListModel::stateText(r), QStringLiteral("可用"));
        QCOMPARE(UpstreamListModel::tone(r), QStringLiteral("success"));
        r.status.health = UpstreamHealth::Down;
        QCOMPARE(UpstreamListModel::stateText(r), QStringLiteral("不可用"));
        QCOMPARE(UpstreamListModel::tone(r), QStringLiteral("danger"));
        r.status.health = UpstreamHealth::NeedsLogin;
        QCOMPARE(UpstreamListModel::stateText(r), QStringLiteral("需登录"));
        r.status.health = UpstreamHealth::RateLimited;
        QCOMPARE(UpstreamListModel::stateText(r), QStringLiteral("限流"));
        QCOMPARE(UpstreamListModel::tone(r), QStringLiteral("warning"));
        r.status.health = UpstreamHealth::Unknown;
        QCOMPARE(UpstreamListModel::stateText(r), QStringLiteral("未知"));
        r.checking = true;
        QCOMPARE(UpstreamListModel::stateText(r), QStringLiteral("检查中"));
        r.checking = false;
        r.pluginEnabled = false;
        QCOMPARE(UpstreamListModel::stateText(r), QStringLiteral("已停用"));

        auto failed = row("p", "a", UpstreamKind::OfficialApi, UpstreamHealth::Down);
        failed.status.error = QStringLiteral("HTTP 503");
        failed.status.latencyMs = 40;
        QVERIFY(UpstreamListModel::detail(failed).contains(QStringLiteral("HTTP 503")));
        QVERIFY(UpstreamListModel::detail(failed).contains(QStringLiteral("40 ms")));
        QVERIFY(UpstreamListModel::detail(row("p", "t", UpstreamKind::ThirdPartyParse, UpstreamHealth::Unknown, false))
                    .contains(QStringLiteral("第三方")));
        QVERIFY(UpstreamListModel::kindText(UpstreamKind::ThirdPartyParse).contains(QStringLiteral("需手动开启")));
    }

    void dialogSummaryTakesTheWorstOfficialUpstream()
    {
        QList<AppUpstreamRow> rows{row("quark", "drive", UpstreamKind::NeedsLogin, UpstreamHealth::Ok),
                                   row("quark", "share", UpstreamKind::OfficialApi, UpstreamHealth::NeedsLogin),
                                   row("quark", "parse", UpstreamKind::ThirdPartyParse, UpstreamHealth::Down),
                                   row("only3p", "x", UpstreamKind::ThirdPartyParse, UpstreamHealth::RateLimited)};
        QStringList checked;
        UpstreamListModel model;
        model.setSource({[&] { return rows; }, [&](const QString &id) { checked << id; },
                         [](const QUrl &u) {
                             return u.host() == QLatin1String("pan.quark.cn") ? QStringLiteral("quark")
                                  : u.host() == QLatin1String("p.test")       ? QStringLiteral("only3p")
                                                                              : QString();
                         }});
        QCOMPARE(model.rowCount(), 4);

        const QVariantMap q = model.statusForUrl(QStringLiteral("看看 https://pan.quark.cn/s/abc 提取码 1234"));
        QCOMPARE(q.value("pluginId").toString(), QStringLiteral("quark"));
        QCOMPARE(q.value("stateText").toString(), QStringLiteral("需登录"));   // not the third-party 不可用
        QVERIFY(q.value("checked").toBool());
        QCOMPARE(model.statusForUrl(QStringLiteral("https://p.test/1")).value("stateText").toString(), QStringLiteral("限流"));
        QVERIFY(model.statusForUrl(QStringLiteral("https://example.com/a.zip")).isEmpty());
        QVERIFY(model.statusForUrl(QStringLiteral("no link here")).isEmpty());

        model.checkAll();
        model.checkPlugin(QStringLiteral("quark"));
        QCOMPARE(checked, (QStringList{QString(), QStringLiteral("quark")}));
    }

    void refreshKeepsRowsWhenOnlyStatesChange()
    {
        QList<AppUpstreamRow> rows{row("a", "1", UpstreamKind::OfficialApi, UpstreamHealth::Unknown, false)};
        UpstreamListModel model;
        model.setSource({[&] { return rows; }, {}, {}});
        QSignalSpy reset(&model, &QAbstractItemModel::modelReset);
        QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
        rows[0].status.health = UpstreamHealth::Ok;
        model.refresh();
        QCOMPARE(reset.size(), 0);
        QCOMPARE(changed.size(), 1);
        QCOMPARE(model.data(model.index(0), UpstreamListModel::StateTextRole).toString(), QStringLiteral("可用"));
        rows << row("b", "2", UpstreamKind::OfficialApi, UpstreamHealth::Ok);
        model.refresh();
        QCOMPARE(reset.size(), 1);
        QCOMPARE(model.count(), 2);
    }
};

QTEST_GUILESS_MAIN(TstUpstreamModel)
#include "tst_upstreammodel.moc"
