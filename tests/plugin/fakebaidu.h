// A fake pan.baidu.com for the hx.baidu tests: the web API the share flow calls (gettemplatevariable, share/verify,
// share/list of the top and of any share folder, share/tplconfig, the share page's jsToken, api/sharedownload,
// api/create, share/transfer + share/taskquery, api/list, xpan filemetas / api/filemetas dlinks, api/filemanager
// delete) and range downloads at /dl/<fs_id> (saved files) and /dl/share/<fs_id> (no-save links). Every API call must
// carry the web client's app_id / channel, a pan.baidu.com Referer and the login cookie (BDUSS); a 提取码 share wants
// BDCLND = the randsk verify gave, and the decoded randsk as sekey. Downloads want UA "pan.baidu.com" and BDUSS;
// HEAD answers 403. Nothing here is real account data.
#pragma once

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QSet>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrlQuery>

struct BdNode {
    QString name;
    bool dir = false;
    QByteArray data;
    QList<BdNode> children;
};

struct BdShare {
    QString passcode;
    QString title;
    QList<BdNode> top;
    bool gone = false;
};

class FakeBaidu : public QTcpServer {
public:
    static constexpr auto kCookie = "BDUSS=fake-bduss; STOKEN=fake-stoken";

    FakeBaidu()
    {
        listen(QHostAddress::LocalHost, 0);
        connect(this, &QTcpServer::pendingConnectionAvailable, this, [this] {
            while (QTcpSocket *s = nextPendingConnection())
                serve(s);
        });
        m_drive.insert(QStringLiteral("/"), {QStringLiteral("0"), true, {}});
    }
    QString base() const { return QStringLiteral("http://127.0.0.1:%1").arg(serverPort()); }

    QMap<QString, BdShare> shares;   // by surl (the id without its leading 1)
    bool svip = false;
    bool xpanCookieOk = true;        // false: xpan filemetas says -6, the web /api/filemetas answers
    qint64 directLimit = -1;         // sharedownload of a file above this size: errno -20 (-1 = none)
    bool capacityFull = false;
    bool asyncTransfer = true;
    QStringList failDownloads;       // names whose download answers 500
    int dlDelayMs = 0;               // each download response waits this long

    int directCalls = 0, transferCalls = 0, xpanCalls = 0, webMetaCalls = 0, mkdirCalls = 0;
    QStringList transferred;         // fs_ids passed to share/transfer
    QStringList deleted;             // paths passed to filemanager delete
    QStringList made;                // folders api/create made
    QSet<qint64> rangeStarts;        // first byte of every ranged download request
    int peakDownloads = 0;

    void addDrive(const QString &path, bool dir, const QByteArray &data = {})
    {
        ensureParents(path);
        m_drive.insert(path, {QString::number(++m_nextId + 900000), dir, data});
    }
    bool exists(const QString &path) const { return m_drive.contains(path); }
    QStringList childrenOf(const QString &dir) const
    {
        QStringList out;
        const QString prefix = dir == QLatin1String("/") ? dir : dir + u'/';
        for (auto it = m_drive.begin(); it != m_drive.end(); ++it)
            if (it.key() != QLatin1String("/") && it.key().startsWith(prefix) && !it.key().mid(prefix.size()).contains(u'/'))
                out << it.key();
        return out;
    }

private:
    struct Request { QByteArray method, path; QUrlQuery query; QHash<QByteArray, QByteArray> headers; QByteArray body; };
    struct DriveItem { QString fsId; bool dir = false; QByteArray data; };
    struct ShareRef { QString surl; QString path; const BdNode *node; };

    static QString sharerRoot(const QString &surl) { return QStringLiteral("/sharer-") + surl; }
    static QString shareId(const QString &surl) { return QStringLiteral("77") + QString::number(qHash(surl) % 100000); }
    static QString randsk(const QString &surl) { return QStringLiteral("rs-") + surl + QStringLiteral("%2B1"); }

    void serve(QTcpSocket *s)
    {
        connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
        connect(s, &QTcpSocket::readyRead, s, [this, s] {
            QByteArray &buf = m_buffers[s];
            buf += s->readAll();
            const qsizetype end = buf.indexOf("\r\n\r\n");
            if (end < 0)
                return;
            Request req = parseHead(buf.left(end));
            const qsizetype len = req.headers.value("content-length").toLongLong();
            if (buf.size() < end + 4 + len)
                return;
            req.body = buf.mid(end + 4, len);
            m_buffers.remove(s);
            respond(s, req);
        });
    }
    static Request parseHead(const QByteArray &head)
    {
        Request r;
        const QList<QByteArray> lines = head.split('\n');
        const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
        r.method = first.value(0);
        const QByteArray target = first.value(1);
        const qsizetype q = target.indexOf('?');
        r.path = q < 0 ? target : target.left(q);
        r.query = QUrlQuery(QString::fromUtf8(q < 0 ? QByteArray() : target.mid(q + 1)));
        for (qsizetype i = 1; i < lines.size(); ++i) {
            const qsizetype c = lines[i].indexOf(':');
            if (c > 0)
                r.headers.insert(lines[i].left(c).trimmed().toLower(), lines[i].mid(c + 1).trimmed());
        }
        return r;
    }
    static QString param(const QUrlQuery &q, const char *key) { return q.queryItemValue(QLatin1String(key), QUrl::FullyDecoded); }
    void send(QTcpSocket *s, int status, const QByteArray &body, const QByteArray &type = "application/json", const QByteArray &extra = {})
    {
        s->write("HTTP/1.1 " + QByteArray::number(status) + " X\r\nContent-Type: " + type + "\r\nContent-Length: "
                 + QByteArray::number(body.size()) + "\r\n" + extra + "Connection: close\r\n\r\n" + body);
        s->disconnectFromHost();
    }
    void ok(QTcpSocket *s, QJsonObject o)
    {
        o.insert("errno", 0);
        send(s, 200, QJsonDocument(o).toJson(QJsonDocument::Compact));
    }
    void err(QTcpSocket *s, int errnum, const QString &msg = {})
    {
        send(s, 200, QJsonDocument(QJsonObject{{"errno", errnum}, {"show_msg", msg}}).toJson(QJsonDocument::Compact));
    }

    void ensureParents(const QString &path)
    {
        QString p = path.section(u'/', 0, -2);
        QStringList chain;
        while (!p.isEmpty() && !m_drive.contains(p)) {
            chain.prepend(p);
            p = p.section(u'/', 0, -2);
        }
        for (const QString &c : chain)
            m_drive.insert(c, {QString::number(++m_nextId + 900000), true, {}});
    }
    void copyIn(const BdNode &n, const QString &dir)
    {
        const QString path = dir + u'/' + n.name;
        addDrive(path, n.dir, n.data);
        for (const auto &c : n.children)
            copyIn(c, path);
    }
    QJsonObject driveJson(const QString &path) const
    {
        const DriveItem &i = m_drive[path];
        return {{"fs_id", i.fsId.toLongLong()}, {"path", path}, {"server_filename", path.section(u'/', -1)},
                {"size", double(i.data.size())}, {"isdir", i.dir ? 1 : 0}};
    }
    // fs_id of a share node: 1<share index><path of child indices>, stable across calls.
    void indexShare(const QString &surl)
    {
        if (m_indexed.contains(surl))
            return;
        m_indexed.insert(surl);
        std::function<void(const QList<BdNode> &, const QString &, const QString &)> walk =
            [&](const QList<BdNode> &nodes, const QString &dir, const QString &prefix) {
                for (int i = 0; i < nodes.size(); ++i) {
                    const QString id = prefix + QString::number(i + 1);
                    const QString path = dir + u'/' + nodes[i].name;
                    m_shareNodes.insert(id, {surl, path, &nodes[i]});
                    walk(nodes[i].children, path, id + u'0');
                }
            };
        walk(shares[surl].top, sharerRoot(surl), QString::number(100 + int(m_indexed.size())));
    }
    QJsonObject shareJson(const QString &id) const
    {
        const ShareRef &r = m_shareNodes[id];
        return {{"fs_id", id.toLongLong()}, {"path", r.path}, {"server_filename", r.node->name},
                {"size", double(r.node->data.size())}, {"isdir", r.node->dir ? "1" : "0"}};
    }
    QStringList shareChildren(const QString &surl, const QString &dir) const
    {
        QStringList out;
        for (auto it = m_shareNodes.begin(); it != m_shareNodes.end(); ++it)
            if (it->surl == surl && it->path.section(u'/', 0, -2) == dir)
                out << it.key();
        std::sort(out.begin(), out.end());
        return out;
    }
    bool unlocked(const Request &r, const QString &surl) const
    {
        return shares[surl].passcode.isEmpty() || r.headers.value("cookie").contains(("BDCLND=" + randsk(surl)).toUtf8());
    }
    QString surlForShareId(const QString &id) const
    {
        for (auto it = shares.begin(); it != shares.end(); ++it)
            if (shareId(it.key()) == id)
                return it.key();
        return {};
    }

    void respond(QTcpSocket *s, const Request &r)
    {
        if (r.path.startsWith("/dl/"))
            return download(s, r);
        if (r.path.startsWith("/s/1")) {
            const QString surl = QString::fromUtf8(r.path.mid(4));
            return send(s, 200, "<html><script>var locals = {}; window.jsToken = \"jt-" + surl.toUtf8() + "\";</script></html>",
                        "text/html");
        }
        if (param(r.query, "app_id") != "250528" || param(r.query, "channel") != "chunlei"
            || !r.headers.value("referer").startsWith("https://pan.baidu.com/"))
            return err(s, 2, "bad client");
        if (!r.headers.value("cookie").contains("BDUSS=fake-bduss"))
            return err(s, -6, QStringLiteral("请先登录"));
        const QUrlQuery body(QString::fromUtf8(r.body));
        if (r.path == "/api/gettemplatevariable")
            return ok(s, {{"result", QJsonObject{{"bdstoken", "bdt"}, {"is_svip", svip ? 1 : 0}, {"is_vip", 0}}}});
        if (r.path == "/share/verify") {
            const QString surl = param(r.query, "surl");
            if (!shares.contains(surl) || shares[surl].gone)
                return err(s, 105, QStringLiteral("啊哦，你来晚了，分享的文件已经被取消了"));
            if (param(body, "pwd") != shares[surl].passcode)
                return err(s, -9, QStringLiteral("提取码错误"));
            return ok(s, {{"randsk", randsk(surl)}});
        }
        if (r.path == "/share/list") {
            QString surl = param(r.query, "shorturl");
            const bool root = param(r.query, "root") == "1";
            if (!root)
                surl = surlForShareId(param(r.query, "shareid"));
            if (surl.isEmpty() || !shares.contains(surl) || shares[surl].gone)
                return err(s, -21, QStringLiteral("分享已取消"));
            if (!unlocked(r, surl))
                return err(s, -9);
            indexShare(surl);
            const QString dir = root ? sharerRoot(surl) : param(r.query, "dir");
            if (!root && param(r.query, "uk") != "4242")
                return err(s, 2, "bad uk");
            QJsonArray list;
            for (const QString &id : shareChildren(surl, dir))
                list.append(shareJson(id));
            QJsonObject o{{"list", list}};
            if (root)
                o = {{"list", list}, {"share_id", shareId(surl).toLongLong()}, {"uk", 4242}, {"title", sharerRoot(surl) + u'/' + shares[surl].title}};
            return ok(s, o);
        }
        if (r.path == "/share/tplconfig")
            return ok(s, {{"data", QJsonObject{{"sign", "sg+/="}, {"timestamp", 1700000000}}}});
        if (r.path == "/api/sharedownload") {
            const QString surl = surlForShareId(param(body, "primaryid"));
            if (surl.isEmpty() || param(r.query, "sign") != "sg+/=" || param(r.query, "timestamp") != "1700000000"
                || param(r.query, "bdstoken") != "bdt" || param(r.query, "jsToken") != "jt-" + surl || param(body, "uk") != "4242")
                return err(s, 2, "bad sign");
            const QString expected = shares[surl].passcode.isEmpty() ? QString() : QUrl::fromPercentEncoding(randsk(surl).toUtf8());
            if (QJsonDocument::fromJson(param(body, "extra").toUtf8()).object().value("sekey").toString() != expected)
                return err(s, -9, "bad sekey");
            const QString id = QString::number(QJsonDocument::fromJson(param(body, "fid_list").toUtf8()).array().first().toVariant().toLongLong());
            if (!m_shareNodes.contains(id) || m_shareNodes[id].node->dir)
                return err(s, 2, "no file");
            if (directLimit >= 0 && m_shareNodes[id].node->data.size() > directLimit)
                return err(s, -20, QStringLiteral("请输入验证码"));
            ++directCalls;
            return ok(s, {{"list", QJsonArray{QJsonObject{{"fs_id", id.toLongLong()}, {"dlink", base() + "/dl/share/" + id + "?sig=d"}}}}});
        }
        if (r.path == "/api/create") {
            ++mkdirCalls;
            const QString path = param(body, "path");
            if (param(r.query, "bdstoken") != "bdt" || param(body, "isdir") != "1")
                return err(s, 2);
            if (m_drive.contains(path))
                return err(s, -8, QStringLiteral("文件已存在"));
            addDrive(path, true);
            made << path;
            return ok(s, {{"fs_id", m_drive[path].fsId.toLongLong()}, {"path", path}, {"isdir", 1}});
        }
        if (r.path == "/share/transfer") {
            ++transferCalls;
            const QString surl = surlForShareId(param(r.query, "shareid"));
            if (surl.isEmpty() || param(r.query, "from") != "4242" || param(r.query, "bdstoken") != "bdt")
                return err(s, 2);
            const QString expected = shares[surl].passcode.isEmpty() ? QString() : QUrl::fromPercentEncoding(randsk(surl).toUtf8());
            if (param(r.query, "sekey") != expected)
                return err(s, -9);
            if (capacityFull)
                return err(s, -10, QStringLiteral("空间不足"));
            const QString to = param(body, "path");
            if (!m_drive.contains(to))
                return err(s, 2, "no dir");
            for (const auto &v : QJsonDocument::fromJson(param(body, "fsidlist").toUtf8()).array()) {
                const QString id = QString::number(v.toVariant().toLongLong());
                transferred << id;
                copyIn(*m_shareNodes[id].node, to);
            }
            if (!asyncTransfer)
                return ok(s, {{"extra", QJsonObject{}}});
            m_taskPolls.insert(QString::number(transferCalls), 0);
            return ok(s, {{"task_id", transferCalls}});
        }
        if (r.path == "/share/taskquery") {
            const QString id = param(r.query, "taskid");
            return ok(s, {{"status", ++m_taskPolls[id] < 2 ? "running" : "success"}});
        }
        if (r.path == "/api/list") {
            const QString dir = param(r.query, "dir");
            if (!m_drive.contains(dir))
                return err(s, -9, QStringLiteral("文件或目录不存在"));
            QJsonArray list;
            for (const QString &p : childrenOf(dir))
                list.append(driveJson(p));
            return ok(s, {{"list", list}});
        }
        if (r.path == "/rest/2.0/xpan/multimedia") {
            ++xpanCalls;
            if (!xpanCookieOk)
                return err(s, -6);
            const QString id = QString::number(QJsonDocument::fromJson(param(r.query, "fsids").toUtf8()).array().first().toVariant().toLongLong());
            for (auto it = m_drive.begin(); it != m_drive.end(); ++it)
                if (it->fsId == id)
                    return ok(s, {{"list", QJsonArray{QJsonObject{{"fs_id", id.toLongLong()}, {"dlink", base() + "/dl/" + id + "?sig=x"}}}}});
            return err(s, 42213, "not found");
        }
        if (r.path == "/api/filemetas") {
            ++webMetaCalls;
            const QString path = QJsonDocument::fromJson(param(r.query, "target").toUtf8()).array().first().toString();
            if (!m_drive.contains(path))
                return err(s, 12);
            return ok(s, {{"info", QJsonArray{QJsonObject{{"dlink", base() + "/dl/" + m_drive[path].fsId + "?sig=w"}}}}});
        }
        if (r.path == "/api/filemanager" && param(r.query, "opera") == "delete") {
            if (param(r.query, "bdstoken") != "bdt")
                return err(s, 2);
            for (const auto &v : QJsonDocument::fromJson(param(body, "filelist").toUtf8()).array()) {
                const QString p = v.toString();
                deleted << p;
                for (const QString &k : m_drive.keys())
                    if (k == p || k.startsWith(p + u'/'))
                        m_drive.remove(k);
            }
            return ok(s, {{"info", QJsonArray{}}});
        }
        err(s, 404, "no route " + QString::fromLatin1(r.path));
    }

    void download(QTcpSocket *s, const Request &r)
    {
        if (r.method == "HEAD")
            return send(s, 403, "forbidden", "text/plain");
        if (r.headers.value("user-agent") != "pan.baidu.com" || !r.headers.value("cookie").contains("BDUSS=fake-bduss"))
            return send(s, 403, QJsonDocument(QJsonObject{{"error_code", 31326}}).toJson(), "application/json");
        const QByteArray *data = nullptr;
        QString name;
        if (r.path.startsWith("/dl/share/")) {
            const QString id = QString::fromLatin1(r.path.mid(10));
            if (m_shareNodes.contains(id)) {
                data = &m_shareNodes[id].node->data;
                name = m_shareNodes[id].node->name;
            }
        } else {
            const QString id = QString::fromLatin1(r.path.mid(4));
            for (auto it = m_drive.begin(); it != m_drive.end(); ++it)
                if (it->fsId == id) {
                    data = &it->data;
                    name = it.key().section(u'/', -1);
                }
        }
        if (!data)
            return send(s, 404, "gone", "text/plain");
        if (failDownloads.contains(name))
            return send(s, 500, "boom", "text/plain");
        const QByteArray bytes = *data;
        peakDownloads = qMax(peakDownloads, ++m_active);
        const auto reply = [this, s, r, bytes] {
            --m_active;
            ranged(s, r, bytes);
        };
        if (dlDelayMs > 0)
            QTimer::singleShot(dlDelayMs, s, reply);
        else
            reply();
    }

    void ranged(QTcpSocket *s, const Request &r, const QByteArray &data)
    {
        const QByteArray range = r.headers.value("range");
        if (!range.startsWith("bytes="))
            return send(s, 200, data, "application/octet-stream", "Accept-Ranges: bytes\r\n");
        const QList<QByteArray> ab = range.mid(6).split('-');
        const qint64 a = ab.value(0).toLongLong();
        const qint64 b = ab.value(1).isEmpty() ? data.size() - 1 : qMin<qint64>(ab.value(1).toLongLong(), data.size() - 1);
        rangeStarts.insert(a);
        if (a >= data.size())
            return send(s, 416, {}, "text/plain", "Content-Range: bytes */" + QByteArray::number(data.size()) + "\r\n");
        send(s, 206, data.mid(a, b - a + 1), "application/octet-stream",
             "Accept-Ranges: bytes\r\nContent-Range: bytes " + QByteArray::number(a) + '-' + QByteArray::number(b) + '/'
                 + QByteArray::number(data.size()) + "\r\n");
    }

    QMap<QString, DriveItem> m_drive;          // by absolute path
    QHash<QString, ShareRef> m_shareNodes;     // by fs_id
    QSet<QString> m_indexed;
    QHash<QTcpSocket *, QByteArray> m_buffers;
    QHash<QString, int> m_taskPolls;
    int m_nextId = 0;
    int m_active = 0;
};
