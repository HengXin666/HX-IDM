#include "baiduapi.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QTimer>

namespace hxidm::baidu {

namespace {
constexpr int kSharePage = 100;
constexpr int kDrivePage = 1000;

QString s(const QJsonObject &o, const char *key) { return o.value(QLatin1String(key)).toVariant().toString(); }

QString enc(const QString &v) { return QString::fromLatin1(QUrl::toPercentEncoding(v)); }

QString query(std::initializer_list<std::pair<const char *, QString>> items)
{
    QStringList parts;
    for (const auto &[k, v] : items)
        parts << QLatin1String(k) + u'=' + enc(v);
    return parts.join(u'&');
}

QByteArray form(std::initializer_list<std::pair<const char *, QString>> items) { return query(items).toUtf8(); }

Item item(const QJsonObject &o)
{
    const QString path = s(o, "path");
    QString name = s(o, "server_filename");
    if (name.isEmpty())
        name = path.section(u'/', -1);
    return {s(o, "fs_id"), name, path, o.value(QLatin1String("size")).toVariant().toLongLong(),
            o.value(QLatin1String("isdir")).toVariant().toInt() == 1};
}

int errnoOf(const QJsonObject &o)
{
    for (const char *key : {"errno", "error_code"})
        if (o.contains(QLatin1String(key)))
            return o.value(QLatin1String(key)).toVariant().toInt();
    return 0;
}

QString messageOf(const QJsonObject &o)
{
    for (const char *key : {"show_msg", "errmsg", "error_msg", "msg"})
        if (const QString m = s(o, key); !m.isEmpty())
            return m;
    return {};
}

QString jsonList(const QStringList &values, bool quoted)
{
    QJsonArray a;
    for (const QString &v : values) {
        if (quoted)
            a.append(v);
        else
            a.append(v.toLongLong());
    }
    return QString::fromUtf8(QJsonDocument(a).toJson(QJsonDocument::Compact));
}
} // namespace

Api::Api(QString base, Credentials creds, QString accessToken, QObject *parent)
    : QObject(parent), m_base(std::move(base)), m_creds(std::move(creds)), m_accessToken(std::move(accessToken))
{
    while (m_base.endsWith(u'/'))
        m_base.chop(1);
}

QString Api::cookieHeader() const
{
    QStringList parts;
    if (!m_creds.cookie.isEmpty())
        parts << m_creds.cookie;
    if (!m_randsk.isEmpty())
        parts << QStringLiteral("BDCLND=") + m_randsk;
    return parts.join(QStringLiteral("; "));
}

QString Api::sekey() const
{
    return QUrl::fromPercentEncoding(m_randsk.toUtf8());
}

QString Api::withToken(const QString &url) const
{
    if (m_accessToken.isEmpty())
        return url;
    return url + (url.contains(u'?') ? u'&' : u'?') + QStringLiteral("access_token=") + enc(m_accessToken);
}

void Api::call(ApiStep step, const QString &path, const QByteArray *body, Json done, bool hadPasscode,
               const QString &referer)
{
    const QString sep = path.contains(u'?') ? QStringLiteral("&") : QStringLiteral("?");
    QNetworkRequest req(QUrl(m_base + path + sep + QStringLiteral("channel=chunlei&web=1&app_id=250528&clienttype=0")));
    if (const QString cookie = cookieHeader(); !cookie.isEmpty())
        req.setRawHeader("Cookie", cookie.toUtf8());
    req.setRawHeader("User-Agent", m_creds.userAgent.toUtf8());
    req.setRawHeader("Referer", (referer.isEmpty() ? QStringLiteral("https://pan.baidu.com/disk/main") : referer).toUtf8());
    req.setRawHeader("Accept", "application/json, text/plain, */*");
    req.setTransferTimeout(60000);
    req.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    QNetworkReply *reply = nullptr;
    if (body) {
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded; charset=UTF-8"));
        reply = m_net.post(req, *body);
    } else {
        reply = m_net.get(req);
    }
    connect(reply, &QNetworkReply::finished, this, [reply, step, done = std::move(done), hadPasscode] {
        reply->deleteLater();
        if (reply->error() == QNetworkReply::OperationCanceledError)
            return;   // abortAll(): the job is going away
        const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
        Result<QJsonObject> r;
        if (doc.isObject()) {
            const QJsonObject o = doc.object();
            const int errnum = errnoOf(o);
            if (errnum != 0 || http >= 400)
                r.error = classify(step, http, errnum, messageOf(o), hadPasscode);
            else
                r.value = o;
        } else if (http == 0) {
            r.error = classify(step, 0, 0, reply->errorString(), hadPasscode);
        } else {
            r.error = classify(step, http, 0, QStringLiteral("HTTP %1, 返回的不是 JSON").arg(http), hadPasscode);
        }
        done(std::move(r));
    });
}

void Api::account(Done<Account> done)
{
    const QString fields = QStringLiteral(R"(["bdstoken","token","uk","is_vip","is_svip"])");
    call(ApiStep::Account, QStringLiteral("/api/gettemplatevariable?") + query({{"fields", fields}}), nullptr,
         [done](Result<QJsonObject> r) {
             const QJsonObject res = r.value.value(QLatin1String("result")).toObject();
             Result<Account> out{{s(res, "bdstoken"), res.value(QLatin1String("is_svip")).toVariant().toInt() == 1}, r.error};
             if (!out.error && out.value.bdstoken.isEmpty())
                 out.error = notLoggedIn(QStringLiteral("没有拿到 bdstoken"));
             done(out);
         });
}

void Api::verify(const ShareLink &link, Done<bool> done)
{
    const QString referer = QStringLiteral("https://pan.baidu.com/share/init?surl=") + link.surl;
    const QString path = QStringLiteral("/share/verify?")
        + query({{"surl", link.surl}, {"t", QString::number(QDateTime::currentMSecsSinceEpoch())}});
    const QByteArray body = form({{"pwd", link.passcode}, {"vcode", QString()}, {"vcode_str", QString()}});
    call(ApiStep::Verify, path, &body, [this, done](Result<QJsonObject> r) {
        if (r.error)
            return done({false, r.error});
        m_randsk = s(r.value, "randsk");
        if (m_randsk.isEmpty())
            return done({false, {ErrorKind::Api, QStringLiteral("验证提取码失败: 没有返回 randsk")}});
        done({true, {}});
    }, true, referer);
}

void Api::list(const ShareLink &link, const QString &shareId, const QString &uk, const QString &dir,
               Done<ShareListing> done)
{
    listPage(link, shareId, uk, dir, 1, {}, std::move(done));
}

void Api::listPage(const ShareLink &link, const QString &shareId, const QString &uk, const QString &dir, int page,
                   ShareListing acc, Done<ShareListing> done)
{
    QString path = QStringLiteral("/share/list?");
    if (dir.isEmpty())
        path += query({{"shorturl", link.surl}, {"root", QStringLiteral("1")}});
    else
        path += query({{"shareid", shareId}, {"uk", uk}, {"dir", dir}});
    path += u'&' + query({{"page", QString::number(page)}, {"num", QString::number(kSharePage)}, {"order", QStringLiteral("name")},
                          {"desc", QStringLiteral("0")}, {"showempty", QStringLiteral("0")}});
    const QString referer = QStringLiteral("https://pan.baidu.com/s/") + link.shortUrl();
    call(ApiStep::List, path, nullptr, [=, this](Result<QJsonObject> r) mutable {
        if (r.error)
            return done({{}, r.error});
        if (acc.shareId.isEmpty())
            acc.shareId = s(r.value, "share_id").isEmpty() ? s(r.value, "shareid") : s(r.value, "share_id");
        if (acc.uk.isEmpty())
            acc.uk = s(r.value, "uk").isEmpty() ? s(r.value, "share_uk") : s(r.value, "uk");
        if (acc.title.isEmpty())
            acc.title = s(r.value, "title").section(u'/', -1);
        const QJsonArray list = r.value.value(QLatin1String("list")).toArray();
        for (const auto &v : list)
            acc.items.append(item(v.toObject()));
        if (list.size() >= kSharePage)
            return listPage(link, shareId, uk, dir, page + 1, acc, done);
        Result<ShareListing> out{acc, {}};
        if (dir.isEmpty() && acc.items.isEmpty())
            out.error = {ErrorKind::ShareGone, QStringLiteral("分享失效: 分享里没有内容")};
        else if (dir.isEmpty() && (acc.shareId.isEmpty() || acc.uk.isEmpty()))
            out.error = {ErrorKind::Api, QStringLiteral("读取分享内容失败: 没有返回 share_id / uk")};
        done(out);
    }, !link.passcode.isEmpty(), referer);
}

void Api::jsToken(const ShareLink &link, Done<QString> done)
{
    QNetworkRequest req(QUrl(m_base + QStringLiteral("/s/") + link.shortUrl()));
    if (const QString cookie = cookieHeader(); !cookie.isEmpty())
        req.setRawHeader("Cookie", cookie.toUtf8());
    req.setRawHeader("User-Agent", m_creds.userAgent.toUtf8());
    req.setTransferTimeout(30000);
    req.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    QNetworkReply *reply = m_net.get(req);
    connect(reply, &QNetworkReply::finished, this, [reply, done] {
        reply->deleteLater();
        if (reply->error() == QNetworkReply::OperationCanceledError)
            return;
        static const QRegularExpression re(QStringLiteral(R"(jsToken["']?\s*[:=]\s*(?:decodeURIComponent\()?["']([^"']+)["'])"));
        const auto m = re.match(QString::fromUtf8(reply->read(4 << 20)));
        done({m.hasMatch() ? QUrl::fromPercentEncoding(m.captured(1).toUtf8()) : QString(), {}});
    });
}

void Api::sign(const ShareLink &link, Done<Sign> done)
{
    const QString path = QStringLiteral("/share/tplconfig?")
        + query({{"surl", link.shortUrl()}, {"fields", QStringLiteral("sign,timestamp")}, {"view_mode", QStringLiteral("1")}});
    call(ApiStep::Sign, path, nullptr, [done](Result<QJsonObject> r) {
        const QJsonObject data = r.value.value(QLatin1String("data")).toObject();
        Result<Sign> out{{s(data, "sign"), s(data, "timestamp")}, r.error};
        if (!out.error && (out.value.sign.isEmpty() || out.value.timestamp.isEmpty()))
            out.error = {ErrorKind::Api, QStringLiteral("读取分享签名失败: 没有 sign / timestamp")};
        done(out);
    }, false, QStringLiteral("https://pan.baidu.com/s/") + link.shortUrl());
}

void Api::direct(const Sign &sg, const QString &bdstoken, const QString &jsToken, const QString &shareId,
                 const QString &uk, const QString &fsId, Done<QString> done)
{
    const QString path = QStringLiteral("/api/sharedownload?")
        + query({{"sign", sg.sign}, {"timestamp", sg.timestamp}, {"bdstoken", bdstoken}, {"jsToken", jsToken}});
    const QString key = sekey();
    const QString extra = key.isEmpty() ? QStringLiteral("{}")
                                        : QString::fromUtf8(QJsonDocument(QJsonObject{{QStringLiteral("sekey"), key}}).toJson(QJsonDocument::Compact));
    const QByteArray body = form({{"encrypt", QStringLiteral("0")}, {"product", QStringLiteral("share")}, {"uk", uk},
                                  {"primaryid", shareId}, {"fid_list", jsonList({fsId}, false)}, {"extra", extra}});
    call(ApiStep::Direct, path, &body, [this, fsId, done](Result<QJsonObject> r) {
        if (r.error)
            return done({{}, r.error});
        const QJsonValue list = r.value.value(QLatin1String("list"));
        if (!list.isArray())   // a string here: the share wants a captcha or the file is too big
            return done({{}, classify(ApiStep::Direct, 200, -20, QString(), false)});
        for (const auto &v : list.toArray()) {
            const QJsonObject o = v.toObject();
            if ((s(o, "fs_id") == fsId || s(o, "fs_id").isEmpty()) && !s(o, "dlink").isEmpty())
                return done({withToken(s(o, "dlink")), {}});
        }
        done({{}, {ErrorKind::Api, QStringLiteral("直接获取分享直链失败: 没有返回 dlink")}});
    });
}

void Api::mkdir(const QString &path, const QString &bdstoken, Done<QString> done)
{
    const QByteArray body = form({{"path", path}, {"isdir", QStringLiteral("1")}, {"rtype", QStringLiteral("0")},
                                  {"block_list", QStringLiteral("[]")}});
    call(ApiStep::Folder, QStringLiteral("/api/create?") + query({{"a", QStringLiteral("commit")}, {"bdstoken", bdstoken}}),
         &body, [path, done](Result<QJsonObject> r) {
             if (r.error)
                 return done({{}, r.error});
             const QString made = s(r.value, "path");
             done({made.isEmpty() ? path : made, {}});
         });
}

void Api::transfer(const QString &shareId, const QString &uk, const QStringList &fsIds, const QString &toPath,
                   const QString &bdstoken, int pollMs, Done<bool> done)
{
    const QString path = QStringLiteral("/share/transfer?")
        + query({{"shareid", shareId}, {"from", uk}, {"sekey", sekey()}, {"ondup", QStringLiteral("newcopy")},
                 {"async", QStringLiteral("1")}, {"bdstoken", bdstoken}});
    const QByteArray body = form({{"fsidlist", jsonList(fsIds, false)}, {"path", toPath}});
    call(ApiStep::Save, path, &body, [=, this](Result<QJsonObject> r) {
        if (r.error)
            return done({false, r.error});
        const QString taskId = s(r.value, "task_id");
        if (!taskId.isEmpty() && taskId != QLatin1String("0"))
            return pollTask(taskId, qMax(1, 120000 / pollMs), pollMs, done);
        done({true, {}});
    });
}

void Api::pollTask(const QString &taskId, int left, int pollMs, Done<bool> done)
{
    call(ApiStep::Task, QStringLiteral("/share/taskquery?") + query({{"taskid", taskId}}), nullptr,
         [=, this](Result<QJsonObject> r) {
             if (r.error)
                 return done({false, r.error});
             const QString status = s(r.value, "status");
             if (status == QLatin1String("success"))
                 return done({true, {}});
             if (status == QLatin1String("failed"))
                 return done({false, classify(ApiStep::Save, 200, r.value.value(QLatin1String("task_errno")).toVariant().toInt(),
                                              messageOf(r.value), false)});
             if (left <= 1)
                 return done({false, {ErrorKind::Api, QStringLiteral("等待百度转存任务超时")}});
             QTimer::singleShot(pollMs, this, [=, this] { pollTask(taskId, left - 1, pollMs, done); });
         });
}

void Api::driveList(const QString &dir, Done<QList<Item>> done)
{
    drivePage(dir, 1, {}, std::move(done));
}

void Api::drivePage(const QString &dir, int page, QList<Item> acc, Done<QList<Item>> done)
{
    const QString path = QStringLiteral("/api/list?")
        + query({{"dir", dir}, {"page", QString::number(page)}, {"num", QString::number(kDrivePage)},
                 {"order", QStringLiteral("name")}, {"desc", QStringLiteral("0")}});
    call(ApiStep::DriveList, path, nullptr, [=, this](Result<QJsonObject> r) mutable {
        if (r.error)
            return done({{}, r.error});
        const QJsonArray list = r.value.value(QLatin1String("list")).toArray();
        for (const auto &v : list)
            acc.append(item(v.toObject()));
        if (list.size() >= kDrivePage)
            return drivePage(dir, page + 1, acc, done);
        done({acc, {}});
    });
}

void Api::dlink(const QString &fsId, const QString &filePath, Done<QString> done)
{
    const QString xpan = withToken(QStringLiteral("/rest/2.0/xpan/multimedia?")
                                   + query({{"method", QStringLiteral("filemetas")}, {"fsids", jsonList({fsId}, false)},
                                            {"dlink", QStringLiteral("1")}}));
    call(ApiStep::Link, xpan, nullptr, [=, this](Result<QJsonObject> r) {
        if (!r.error) {
            for (const auto &v : r.value.value(QLatin1String("list")).toArray())
                if (const QString url = s(v.toObject(), "dlink"); !url.isEmpty())
                    return done({withToken(url), {}});
        }
        if (r.error.kind == ErrorKind::Network || r.error.kind == ErrorKind::ShareGone
            || r.error.message.contains(QStringLiteral("9013")))
            return done({{}, r.error});
        // The web client's own file API, by path.
        const QString web = QStringLiteral("/api/filemetas?")
            + query({{"target", jsonList({filePath}, true)}, {"dlink", QStringLiteral("1")}});
        call(ApiStep::Link, web, nullptr, [=, this](Result<QJsonObject> w) {
            if (w.error)
                return done({{}, w.error});
            for (const auto &v : w.value.value(QLatin1String("info")).toArray())
                if (const QString url = s(v.toObject(), "dlink"); !url.isEmpty())
                    return done({withToken(url), {}});
            done({{}, {ErrorKind::Api, QStringLiteral("获取下载直链失败: 没有返回 dlink")}});
        });
    });
}

void Api::remove(const QStringList &paths, const QString &bdstoken, Done<bool> done)
{
    const QByteArray body = form({{"filelist", jsonList(paths, true)}});
    call(ApiStep::Delete, QStringLiteral("/api/filemanager?")
             + query({{"opera", QStringLiteral("delete")}, {"async", QStringLiteral("0")}, {"onnest", QStringLiteral("fail")},
                      {"bdstoken", bdstoken}}),
         &body, [done](Result<QJsonObject> r) { done({!r.error, r.error}); });
}

void Api::abortAll()
{
    for (QNetworkReply *r : m_net.findChildren<QNetworkReply *>())
        r->abort();
}

} // namespace hxidm::baidu
