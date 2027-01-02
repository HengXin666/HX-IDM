// Fake 天翼云盘 (web + open API on one server) for the tianyi plugin: share info, access code check, paged folder
// listing, the ssoH5 redirect chain that hands out an accessToken for the login cookie, and md5-signed
// getFileDownloadUrl. Synthetic ids, names and cookie; no real data.
#pragma once

#include "testhttpserver.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrlQuery>

class FakeTianyi {
public:
    static constexpr auto kCookie = "COOKIE_LOGIN_USER=synthetic-user; JSESSIONID=s1";
    static constexpr auto kAccessCode = "ab12";

    bool ssoGivesToken = true;
    int tokenIssued = 0;
    int badSignatures = 0;
    int expireFirstTokens = 0;        // the next n tokens are reported invalid by getFileDownloadUrl
    QList<QByteArray> ssoCookies;      // Cookie header seen on each ssoH5 hop
    QList<QByteArray> listQueries;

    explicit FakeTianyi(TestHttpServer &server) : m_server(server)
    {
        server.handle("/api/open/share/getShareInfoByCodeV2.action", [](const TestRequest &r) {
            const QUrlQuery q(query(r));
            const QString code = q.queryItemValue("shareCode");
            if (code == "fileA")
                return json({{"res_code", 0}, {"shareId", 11}, {"fileId", "f1"}, {"fileName", "a.mkv"},
                             {"fileSize", 1234}, {"isFolder", false}, {"shareMode", 3}, {"needAccessCode", 0}});
            if (code == "dirB")
                return json({{"res_code", 0}, {"fileId", "d0"}, {"fileName", "合集:第1期"}, {"isFolder", true},
                             {"shareMode", 1}, {"needAccessCode", 1}});
            return json({{"res_code", "ShareInfoNotFound"}, {"res_message", "ShareInfoNotFound"}});
        });
        server.handle("/api/open/share/checkAccessCode.action", [](const TestRequest &r) {
            const QUrlQuery q(query(r));
            if (q.queryItemValue("shareCode") == "dirB" && q.queryItemValue("accessCode") == kAccessCode)
                return json({{"res_code", 0}, {"shareId", 22}});
            return json({{"res_code", "ShareAccessCodeError"}, {"res_message", "访问码错误"}});
        });
        server.handle("/api/open/share/listShareDir.action", [this](const TestRequest &r) {
            listQueries << r.target;
            const QUrlQuery q(query(r));
            if (q.queryItemValue("shareId") != "22" || q.queryItemValue("accessCode") != kAccessCode
                || q.queryItemValue("pageSize") != "100")
                return json({{"res_code", "ShareAccessCodeError"}});
            const QString dir = q.queryItemValue("fileId");
            const int page = q.queryItemValue("pageNum").toInt();
            QJsonArray files, folders;
            if (dir == "d0" && page == 1) {
                for (int i = 0; i < 99; ++i)
                    files << file(QStringLiteral("p%1").arg(i), QStringLiteral("part%1.rar").arg(i, 3, 10, QLatin1Char('0')), 10 + i);
                folders << QJsonObject{{"id", "d1"}, {"name", "sub/dir"}};
            } else if (dir == "d0" && page == 2) {
                files << file("p99", "part099.rar", 109) << file("p100", "part100.rar", 110);
            } else if (dir == "d1" && page == 1) {
                files << file("s1", "inner.txt", 5);
            }
            return json({{"res_code", 0}, {"fileListAO", QJsonObject{{"count", dir == "d0" ? 102 : 1},
                                                                      {"fileList", files}, {"folderList", folders}}}});
        });
        server.handle("/open/oauth2/ssoH5.action", [this](const TestRequest &r) {
            ssoCookies << r.headers.value("cookie");
            if (r.headers.value("cookie") != kCookie)
                return redirect(m_server.url("/login.html"));
            if (!ssoGivesToken)
                return TestRoute{200, "application/json", "{\"result\":0}", {}, {}};
            return redirect("/sso/hop2?paras=x");
        });
        server.handle("/sso/hop2", [this](const TestRequest &r) {
            ssoCookies << r.headers.value("cookie");
            ++tokenIssued;
            return redirect(m_server.url(QStringLiteral("/sso/done?expiresIn=1&accessToken=TOK%1").arg(tokenIssued)));
        });
        server.handle("/open/file/getFileDownloadUrl.action", [this](const TestRequest &r) {
            const QUrlQuery q(query(r));
            const QByteArray token = r.headers.value("accesstoken"), ts = r.headers.value("timestamp");
            const QByteArray plain = "AccessToken=" + token + "&Timestamp=" + ts + "&dt=1&fileId="
                                     + q.queryItemValue("fileId").toUtf8() + "&shareId=" + q.queryItemValue("shareId").toUtf8();
            const QByteArray want = QCryptographicHash::hash(plain, QCryptographicHash::Md5).toHex();
            if (r.headers.value("sign-type") != "1" || r.headers.value("signature") != want || q.queryItemValue("dt") != "1") {
                ++badSignatures;
                return json({{"res_code", "InvalidSignature"}, {"res_message", "bad sign"}});
            }
            if (!token.startsWith("TOK"))
                return json({{"res_code", "InvalidAccessToken"}});
            if (token.mid(3).toInt() <= expireFirstTokens)
                return json({{"res_code", "InvalidAccessToken"}, {"res_message", "expired"}});
            return json({{"res_code", 0}, {"fileDownloadUrl", m_server.url("/cdn/") + q.queryItemValue("fileId")
                                                                 + "?s=" + q.queryItemValue("shareId") + "&amp;sig=1"}});
        });
        server.handle("/api/open/file/getFileDownloadUrl.action", [this](const TestRequest &r) {
            const QUrlQuery q(query(r));
            if (r.headers.value("cookie") != kCookie || r.headers.value("sign-type") != "1")
                return json({{"res_code", "InvalidSessionKey"}, {"res_message", "user not login"}});
            return json({{"res_code", 0}, {"fileDownloadUrl", m_server.url("/web/") + q.queryItemValue("fileId")}});
        });
    }

private:
    static QString query(const TestRequest &r)
    {
        const qsizetype at = r.target.indexOf('?');
        return at < 0 ? QString() : QString::fromUtf8(r.target.mid(at + 1));
    }
    static TestRoute json(const QJsonObject &o)
    {
        return {200, "application/json;charset=UTF-8", QJsonDocument(o).toJson(QJsonDocument::Compact), {}, {}};
    }
    static TestRoute redirect(const QString &to)
    {
        TestRoute t{302, "text/html", "", {}, {}};
        t.extraHeaders << "Location: " + to.toUtf8();
        return t;
    }
    static QJsonObject file(const QString &id, const QString &name, qint64 size)
    {
        return {{"id", id}, {"name", name}, {"size", size}, {"md5", "MD5-" + id}};
    }

    TestHttpServer &m_server;
};
