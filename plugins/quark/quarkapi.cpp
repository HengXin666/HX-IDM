#include "quarkapi.h"

#include <QJsonDocument>
#include <QNetworkCookie>
#include <QNetworkReply>
#include <QTimer>

namespace hxidm::quark {

namespace {
constexpr int kPage = 200;

QString s(const QJsonObject &o, const char *key) { return o.value(QLatin1String(key)).toVariant().toString(); }

bool isDir(const QJsonObject &o)
{
    return o.value(QLatin1String("dir")).toBool() || o.value(QLatin1String("is_dir")).toBool()
        || (o.contains(QLatin1String("file_type")) && o.value(QLatin1String("file_type")).toInt(-1) == 0);
}

DriveItem driveItem(const QJsonObject &o)
{
    return {s(o, "fid"), s(o, "file_name"), o.value(QLatin1String("size")).toVariant().toLongLong(), isDir(o)};
}

QString query(std::initializer_list<std::pair<const char *, QString>> items)
{
    QStringList parts;
    for (const auto &[k, v] : items)
        parts << QLatin1String(k) + u'=' + QString::fromLatin1(QUrl::toPercentEncoding(v));
    return parts.join(u'&');
}
} // namespace

void collectSaveFids(const QJsonValue &v, QStringList &out)
{
    if (v.isObject()) {
        const QJsonObject o = v.toObject();
        for (auto it = o.begin(); it != o.end(); ++it) {
            if ((it.key() == QLatin1String("save_as_top_fids") || it.key() == QLatin1String("save_as_select_top_fids"))
                && it.value().isArray()) {
                for (const auto &f : it.value().toArray()) {
                    const QString fid = f.toVariant().toString();
                    if (!fid.isEmpty() && !out.contains(fid))
                        out << fid;
                }
            } else {
                collectSaveFids(it.value(), out);
            }
        }
    } else if (v.isArray()) {
        for (const auto &x : v.toArray())
            collectSaveFids(x, out);
    }
}

Api::Api(QString base, Credentials creds, Profile profile, QObject *parent)
    : QObject(parent), m_base(std::move(base)), m_creds(std::move(creds)), m_profile(std::move(profile))
{
    while (m_base.endsWith(u'/'))
        m_base.chop(1);
}

QString Api::cookieHeader() const
{
    QStringList parts;
    if (!m_creds.cookie.isEmpty())
        parts << m_creds.cookie;
    for (const auto &[name, value] : m_session)
        parts << name + u'=' + value;
    return parts.join(QStringLiteral("; "));
}

void Api::call(ApiStep step, const QString &path, const QJsonObject *body, Json done, bool hadPasscode)
{
    const QString sep = path.contains(u'?') ? QStringLiteral("&") : QStringLiteral("?");
    QNetworkRequest req(QUrl(m_base + path + sep + QStringLiteral("pr=%1&fr=pc").arg(m_profile.pr)));
    const QString cookie = cookieHeader();
    if (!cookie.isEmpty())
        req.setRawHeader("Cookie", cookie.toUtf8());
    req.setRawHeader("User-Agent", m_creds.userAgent.toUtf8());
    req.setRawHeader("Referer", m_profile.referer().toUtf8());
    req.setRawHeader("Origin", m_profile.web.toUtf8());
    req.setRawHeader("Accept", "application/json, text/plain, */*");
    req.setTransferTimeout(60000);
    // The Cookie header is ours (cookieHeader); Set-Cookie is read by hand below, never by the manager's jar.
    req.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    QNetworkReply *reply = nullptr;
    if (body) {
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json;charset=UTF-8"));
        reply = m_net.post(req, QJsonDocument(*body).toJson(QJsonDocument::Compact));
    } else {
        reply = m_net.get(req);
    }
    connect(reply, &QNetworkReply::finished, this, [this, reply, step, done = std::move(done), hadPasscode] {
        reply->deleteLater();
        if (reply->error() == QNetworkReply::OperationCanceledError)
            return;   // aborted by abortAll(): the job is going away
        const QString login = m_creds.cookie;
        for (const QNetworkCookie &c : reply->header(QNetworkRequest::SetCookieHeader).value<QList<QNetworkCookie>>()) {
            const QString name = QString::fromUtf8(c.name());
            if (name.isEmpty() || login.startsWith(name + u'=') || login.contains(QStringLiteral("; ") + name + u'='))
                continue;
            const auto it = std::find_if(m_session.begin(), m_session.end(), [&](const auto &p) { return p.first == name; });
            if (it != m_session.end())
                it->second = QString::fromUtf8(c.value());
            else
                m_session.append({name, QString::fromUtf8(c.value())});
        }
        const Profile &profile = m_profile;
        const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
        Result<QJsonObject> r;
        if (doc.isObject()) {
            const QJsonObject o = doc.object();
            const int code = o.value(QLatin1String("code")).toInt(0);
            const int status = o.value(QLatin1String("status")).toInt(200);
            if (code != 0 || status >= 400 || http >= 400)
                r.error = classify(step, http >= 400 ? http : status >= 400 ? status : http, code,
                                   o.value(QLatin1String("message")).toString(), hadPasscode, profile);
            else
                r.value = o;
        } else if (http == 0) {
            r.error = classify(step, 0, -1, reply->errorString(), hadPasscode, profile);
        } else {
            r.error = classify(step, http, -1, QStringLiteral("HTTP %1, 返回的不是 JSON").arg(http), hadPasscode, profile);
        }
        done(std::move(r));
    });
}

void Api::token(const QString &pwdId, const QString &passcode, Done<std::pair<QString, QString>> done)
{
    const QJsonObject body{{QStringLiteral("pwd_id"), pwdId}, {QStringLiteral("passcode"), passcode},
                           {QStringLiteral("support_visit_limit_private_share"), true}};
    call(ApiStep::Token, QStringLiteral("/share/sharepage/token"), &body, [done](Result<QJsonObject> r) {
        Result<std::pair<QString, QString>> out{{}, r.error};
        const QJsonObject data = r.value.value(QLatin1String("data")).toObject();
        out.value = {s(data, "stoken"), s(data, "title")};
        if (!out.error && out.value.first.isEmpty())
            out.error = {ErrorKind::Api, QStringLiteral("获取分享令牌失败: 缺少 stoken")};
        done(out);
    }, !passcode.isEmpty());
}

void Api::detail(const QString &pwdId, const QString &stoken, Done<std::pair<QList<ShareItem>, QString>> done,
                 const QString &pdirFid)
{
    detailPage(pwdId, stoken, pdirFid, 1, {}, {}, std::move(done));
}

void Api::detailPage(const QString &pwdId, const QString &stoken, const QString &pdirFid, int page, QList<ShareItem> acc,
                     QString title, Done<std::pair<QList<ShareItem>, QString>> done)
{
    const QString path = QStringLiteral("/share/sharepage/detail?")
        + query({{"pwd_id", pwdId}, {"stoken", stoken}, {"pdir_fid", pdirFid}, {"force", QStringLiteral("0")},
                 {"_page", QString::number(page)}, {"_size", QString::number(kPage)}, {"_fetch_banner", QStringLiteral("0")},
                 {"_fetch_share", QStringLiteral("1")}, {"_fetch_total", QStringLiteral("1")},
                 {"_sort", QStringLiteral("file_type:asc,file_name:asc")}});
    call(ApiStep::Detail, path, nullptr, [=, this](Result<QJsonObject> r) mutable {
        if (r.error)
            return done({{}, r.error});
        const QJsonObject data = r.value.value(QLatin1String("data")).toObject();
        if (title.isEmpty())
            title = s(data.value(QLatin1String("share")).toObject(), "title");
        const QJsonArray list = data.value(QLatin1String("list")).toArray();
        for (const auto &v : list) {
            const QJsonObject o = v.toObject();
            acc.append({s(o, "fid"), s(o, "file_name"), s(o, "share_fid_token"), s(o, "pdir_fid"),
                        o.value(QLatin1String("size")).toVariant().toLongLong(), isDir(o)});
        }
        if (list.size() >= kPage)
            return detailPage(pwdId, stoken, pdirFid, page + 1, acc, title, done);
        Result<std::pair<QList<ShareItem>, QString>> out{{acc, title}, {}};
        if (acc.isEmpty() && pdirFid == QLatin1String("0"))   // code 0, empty top: cancelled, banned or emptied share
            out.error = {ErrorKind::ShareGone, QStringLiteral("分享失效: 分享里没有内容")};
        done(out);
    });
}

void Api::list(const QString &dirFid, Done<QList<DriveItem>> done)
{
    listPage(dirFid, 1, {}, std::move(done));
}

void Api::listPage(const QString &dirFid, int page, QList<DriveItem> acc, Done<QList<DriveItem>> done)
{
    const QString path = QStringLiteral("/file/sort?")
        + query({{"uc_param_str", QString()}, {"pdir_fid", dirFid}, {"_page", QString::number(page)},
                 {"_size", QString::number(kPage)}, {"_sort", QStringLiteral("file_type:asc,updated_at:desc")}});
    call(ApiStep::List, path, nullptr, [=, this](Result<QJsonObject> r) mutable {
        if (r.error)
            return done({{}, r.error});
        const QJsonArray list = r.value.value(QLatin1String("data")).toObject().value(QLatin1String("list")).toArray();
        for (const auto &v : list)
            acc.append(driveItem(v.toObject()));
        if (list.size() >= kPage)
            return listPage(dirFid, page + 1, acc, done);
        done({acc, {}});
    });
}

void Api::probe(Done<bool> done)
{
    const QString path = QStringLiteral("/file/sort?")
        + query({{"uc_param_str", QString()}, {"pdir_fid", QStringLiteral("0")}, {"_page", QStringLiteral("1")},
                 {"_size", QStringLiteral("1")}});
    call(ApiStep::List, path, nullptr, [done = std::move(done)](Result<QJsonObject> r) {
        done({!r.error, r.error});
    });
}

void Api::mkdir(const QString &name, Done<QString> done)
{
    const QJsonObject body{{QStringLiteral("pdir_fid"), QStringLiteral("0")}, {QStringLiteral("file_name"), name},
                           {QStringLiteral("dir_path"), QString()}, {QStringLiteral("dir_init_lock"), false}};
    call(ApiStep::Folder, QStringLiteral("/file"), &body, [done](Result<QJsonObject> r) {
        Result<QString> out{s(r.value.value(QLatin1String("data")).toObject(), "fid"), r.error};
        if (!out.error && out.value.isEmpty())
            out.error = {ErrorKind::Api, QStringLiteral("创建转存目录失败: 未返回 fid")};
        done(out);
    });
}

void Api::save(const QString &pwdId, const QString &stoken, const QString &toFid, const QString &pdirFid,
               const QList<ShareItem> &items, int pollMs, Done<QStringList> done)
{
    QJsonArray fids, tokens;
    for (const auto &it : items) {
        fids.append(it.fid);
        tokens.append(it.token);
    }
    const QJsonObject body{{QStringLiteral("fid_list"), fids}, {QStringLiteral("fid_token_list"), tokens},
                           {QStringLiteral("to_pdir_fid"), toFid}, {QStringLiteral("pwd_id"), pwdId},
                           {QStringLiteral("stoken"), stoken}, {QStringLiteral("pdir_fid"), pdirFid.isEmpty() ? QStringLiteral("0") : pdirFid},
                           {QStringLiteral("pdir_save_all"), false}, {QStringLiteral("exclude_fids"), QJsonArray{}},
                           {QStringLiteral("scene"), QStringLiteral("link")}};
    call(ApiStep::Save, QStringLiteral("/share/sharepage/save"), &body, [=, this](Result<QJsonObject> r) {
        if (r.error)
            return done({{}, r.error});
        QStringList found;
        collectSaveFids(r.value, found);
        const QJsonObject data = r.value.value(QLatin1String("data")).toObject();
        const QString taskId = s(data, "task_id");
        if (!taskId.isEmpty() && (!data.value(QLatin1String("task_sync")).toBool() || found.isEmpty()))
            return pollTask(taskId, 0, pollMs, found, done);
        if (found.isEmpty())
            return done({{}, {ErrorKind::Api, QStringLiteral("转存成功但没有返回新文件 fid, 为避免误删已停止")}});
        done({found, {}});
    });
}

void Api::pollTask(const QString &taskId, int index, int pollMs, QStringList found, Done<QStringList> done)
{
    const int maxPolls = qMax(1, 120000 / pollMs);
    call(ApiStep::Task, QStringLiteral("/task?") + query({{"task_id", taskId}, {"retry_index", QString::number(index)}}),
         nullptr, [=, this](Result<QJsonObject> r) mutable {
             if (r.error)
                 return done({{}, r.error});
             const QJsonObject data = r.value.value(QLatin1String("data")).toObject();
             const int status = data.value(QLatin1String("status")).toInt(-1);
             if (status == 2) {
                 collectSaveFids(r.value, found);
                 if (found.isEmpty())
                     return done({{}, {ErrorKind::Api, QStringLiteral("转存成功但没有返回新文件 fid, 为避免误删已停止")}});
                 return done({found, {}});
             }
             if (status == 3) {
                 const QString msg = s(data, "message");
                 return done({{}, classify(ApiStep::Save, 200, data.value(QLatin1String("code")).toInt(-1), msg, false)});
             }
             if (index + 1 >= maxPolls)
                 return done({{}, {ErrorKind::Api, QStringLiteral("等待夸克转存任务超时")}});
             QTimer::singleShot(pollMs, this, [=, this] { pollTask(taskId, index + 1, pollMs, found, done); });
         });
}

void Api::info(const QString &fid, int pollMs, Done<DriveItem> done)
{
    infoTry(fid, qMax(1, 20000 / pollMs), pollMs, std::move(done));
}

void Api::infoTry(const QString &fid, int left, int pollMs, Done<DriveItem> done)
{
    call(ApiStep::Info, QStringLiteral("/file/info?") + query({{"fid", fid}}), nullptr, [=, this](Result<QJsonObject> r) {
        const QJsonObject data = r.value.value(QLatin1String("data")).toObject();
        if (!r.error && !data.isEmpty())
            return done({driveItem(data), {}});
        if (left <= 1 || r.error.kind == ErrorKind::Login)
            return done({{}, r.error ? r.error : Error{ErrorKind::Api, QStringLiteral("等待转存文件出现超时")}});
        QTimer::singleShot(pollMs, this, [=, this] { infoTry(fid, left - 1, pollMs, done); });
    });
}

void Api::link(const QString &fid, Done<QString> done)
{
    const QJsonObject body{{QStringLiteral("fids"), QJsonArray{fid}}};
    call(ApiStep::Link, QStringLiteral("/file/download"), &body, [fid, done](Result<QJsonObject> r) {
        if (r.error)
            return done({{}, r.error});
        for (const auto &v : r.value.value(QLatin1String("data")).toArray()) {
            const QJsonObject o = v.toObject();
            if (s(o, "fid") == fid && !s(o, "download_url").isEmpty())
                return done({s(o, "download_url"), {}});
        }
        done({{}, {ErrorKind::Api, QStringLiteral("没有拿到下载直链 (文件可能被限制或已过期)")}});
    });
}

void Api::direct(const QString &pwdId, const QString &stoken, const ShareItem &item, Done<QString> done)
{
    const QJsonObject body{{QStringLiteral("fids"), QJsonArray{item.fid}}, {QStringLiteral("fids_token"), QJsonArray{item.token}},
                           {QStringLiteral("pwd_id"), pwdId}, {QStringLiteral("stoken"), stoken}};
    call(ApiStep::Direct, QStringLiteral("/file/download"), &body, [fid = item.fid, done](Result<QJsonObject> r) {
        if (r.error)
            return done({{}, r.error});
        for (const auto &v : r.value.value(QLatin1String("data")).toArray()) {
            const QJsonObject o = v.toObject();
            if (s(o, "fid") == fid && !s(o, "download_url").isEmpty())
                return done({s(o, "download_url"), {}});
        }
        done({{}, {ErrorKind::Api, QStringLiteral("直接获取分享直链失败: 没有返回下载地址")}});
    });
}

void Api::remove(const QStringList &fids, Done<bool> done)
{
    removeBatch(fids, std::move(done));
}

void Api::removeBatch(QStringList fids, Done<bool> done)
{
    if (fids.isEmpty())
        return done({true, {}});
    const QStringList batch = fids.mid(0, 50);
    fids = fids.mid(50);
    const QJsonObject body{{QStringLiteral("action_type"), 2}, {QStringLiteral("filelist"), QJsonArray::fromStringList(batch)},
                           {QStringLiteral("exclude_fids"), QJsonArray{}}};
    call(ApiStep::Delete, QStringLiteral("/file/delete"), &body, [=, this](Result<QJsonObject> r) {
        if (r.error)
            return done({false, r.error});
        removeBatch(fids, done);
    });
}

void Api::abortAll()
{
    for (QNetworkReply *r : m_net.findChildren<QNetworkReply *>())
        r->abort();
}

} // namespace hxidm::quark
