#include <core/Cron.h>

#include <QTest>

using namespace hxidm;
using namespace hxidm::core;

class TstSchedule : public QObject {
    Q_OBJECT
private slots:
    void parseRejects_data();
    void parseRejects();
    void matches_data();
    void matches();
    void previousFire();
    void nextFire();
    void windowStartStop();
    void windowStartOnlyDrains();
    void windowAlwaysOpen();
};

namespace {
QDateTime at(const char *s) { return QDateTime::fromString(QString::fromLatin1(s), "yyyy-MM-dd HH:mm"); }
}

void TstSchedule::parseRejects_data()
{
    QTest::addColumn<QString>("expr");
    for (const char *e : {"", "* * * *", "60 * * * *", "* 24 * * *", "* * 0 * *", "* * * 13 *", "* * * * 8",
                          "5-1 * * * *", "*/0 * * * *", "a * * * *", "1-2-3 * * * *"})
        QTest::newRow(e) << QString::fromLatin1(e);
}

void TstSchedule::parseRejects()
{
    QFETCH(QString, expr);
    QVERIFY(!CronExpr::parse(expr));
}

void TstSchedule::matches_data()
{
    QTest::addColumn<QString>("expr");
    QTest::addColumn<QDateTime>("time");
    QTest::addColumn<bool>("match");
    // 2027-01-04 is a Monday.
    QTest::newRow("star") << "* * * * *" << at("2027-01-04 13:37") << true;
    QTest::newRow("exact") << "30 2 * * *" << at("2027-01-04 02:30") << true;
    QTest::newRow("exact-miss") << "30 2 * * *" << at("2027-01-04 02:31") << false;
    QTest::newRow("list") << "0,15,45 * * * *" << at("2027-01-04 10:45") << true;
    QTest::newRow("range") << "* 9-17 * * *" << at("2027-01-04 17:59") << true;
    QTest::newRow("range-miss") << "* 9-17 * * *" << at("2027-01-04 18:00") << false;
    QTest::newRow("step") << "*/15 * * * *" << at("2027-01-04 10:30") << true;
    QTest::newRow("step-miss") << "*/15 * * * *" << at("2027-01-04 10:31") << false;
    QTest::newRow("range-step") << "10-50/20 * * * *" << at("2027-01-04 10:50") << true;
    QTest::newRow("start-step") << "5/30 * * * *" << at("2027-01-04 10:35") << true;
    QTest::newRow("dow-mon") << "0 2 * * 1" << at("2027-01-04 02:00") << true;
    QTest::newRow("dow-sun-7") << "0 2 * * 7" << at("2027-01-03 02:00") << true;
    QTest::newRow("dow-sun-0") << "0 2 * * 0" << at("2027-01-03 02:00") << true;
    QTest::newRow("weekdays-miss") << "0 2 * * 1-5" << at("2027-01-09 02:00") << false;
    QTest::newRow("dom-or-dow") << "0 2 15 * 1" << at("2027-01-04 02:00") << true;
    QTest::newRow("month") << "0 0 1 2 *" << at("2027-02-01 00:00") << true;
    QTest::newRow("month-miss") << "0 0 1 2 *" << at("2027-03-01 00:00") << false;
}

void TstSchedule::matches()
{
    QFETCH(QString, expr);
    QFETCH(QDateTime, time);
    QFETCH(bool, match);
    const auto c = CronExpr::parse(expr);
    QVERIFY(c);
    QCOMPARE(c->matches(time), match);
}

void TstSchedule::previousFire()
{
    const auto daily = CronExpr::parse("0 2 * * *");
    QCOMPARE(*daily->previousFire(at("2027-01-04 13:00")), at("2027-01-04 02:00"));
    QCOMPARE(*daily->previousFire(at("2027-01-04 01:59")), at("2027-01-03 02:00"));
    QCOMPARE(*daily->previousFire(QDateTime(QDate(2027, 1, 4), QTime(2, 0, 42))), at("2027-01-04 02:00"));
    const auto yearly = CronExpr::parse("30 4 1 3 *");
    QCOMPARE(*yearly->previousFire(at("2027-01-04 00:00")), at("2026-03-01 04:30"));
    QVERIFY(!CronExpr::parse("0 0 31 2 *")->previousFire(at("2027-01-04 00:00")));
}

void TstSchedule::nextFire()
{
    const auto daily = CronExpr::parse("0 2 * * *");
    QCOMPARE(*daily->nextFire(at("2027-01-04 01:59")), at("2027-01-04 02:00"));
    QCOMPARE(*daily->nextFire(QDateTime(QDate(2027, 1, 4), QTime(2, 0, 42))), at("2027-01-05 02:00"));
    QCOMPARE(*CronExpr::parse("*/15 9-17 * * 1-5")->nextFire(at("2027-01-08 17:50")), at("2027-01-11 09:00"));
    QCOMPARE(*CronExpr::parse("30 4 1 3 *")->nextFire(at("2027-01-04 00:00")), at("2027-03-01 04:30"));
    QVERIFY(!CronExpr::parse("0 0 31 2 *")->nextFire(at("2027-01-04 00:00")));
    QueueWindow w;
    w.configure({"q", 1, 0, "0 2 * * *", "0 7 * * *"}, at("2027-01-04 03:00"));
    QCOMPARE(*w.nextFire(at("2027-01-04 03:00")), at("2027-01-04 07:00"));
    QVERIFY(!QueueWindow().nextFire(at("2027-01-04 03:00")));
}

void TstSchedule::windowStartStop()
{
    QueueConfig q{"night", 2, 0, "0 2 * * *", "0 7 * * *"};
    QueueWindow w;
    w.configure(q, at("2027-01-04 12:00"));
    QVERIFY(!w.isOpen());
    QVERIFY(!w.update(at("2027-01-04 12:00"), at("2027-01-05 01:59"), true));
    QVERIFY(w.update(at("2027-01-05 01:59"), at("2027-01-05 02:00"), true));
    QVERIFY(w.update(at("2027-01-05 02:00"), at("2027-01-05 06:59"), false));
    QVERIFY(!w.update(at("2027-01-05 06:59"), at("2027-01-05 07:00"), true));
    w.configure(q, at("2027-01-05 03:00"));
    QVERIFY(w.isOpen());
    // A long gap covering both fires: the later one wins.
    QVERIFY(!w.update(at("2027-01-05 01:00"), at("2027-01-05 08:00"), true));
}

void TstSchedule::windowStartOnlyDrains()
{
    QueueConfig q{"night", 2, 0, "0 2 * * *", {}};
    QueueWindow w;
    w.configure(q, at("2027-01-04 12:00"));
    QVERIFY(!w.update(at("2027-01-04 12:00"), at("2027-01-04 12:01"), true));
    QVERIFY(w.update(at("2027-01-05 01:59"), at("2027-01-05 02:00"), true));
    QVERIFY(w.update(at("2027-01-05 02:00"), at("2027-01-05 03:00"), true));
    QVERIFY(!w.update(at("2027-01-05 03:00"), at("2027-01-05 03:01"), false));
    QVERIFY(!w.update(at("2027-01-05 03:01"), at("2027-01-05 12:00"), true));
}

void TstSchedule::windowAlwaysOpen()
{
    QueueWindow w;
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("invalid cron"));
    w.configure({"q", 1, 0, "bogus", {}}, at("2027-01-04 12:00"));
    QVERIFY(w.isOpen());
    QVERIFY(w.update(at("2027-01-04 12:00"), at("2027-01-04 12:01"), false));
}

QTEST_GUILESS_MAIN(TstSchedule)
#include "tst_schedule.moc"
