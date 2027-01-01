// A fake Quark drive for the quark plugin tests: the /1/clouddrive JSON API the flow calls (token, detail, file
// sort / mkdir / info / download / delete, sharepage/save + /task) and range downloads of the saved files at
// /dl/<fid> (HEAD answers 403 like the real OSS links). One login cookie; shares with or without a passcode.
#pragma once

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrlQuery>

struct FakeNode {
    QString name;
    bool dir = false;
    QByteArray data;
    QList<FakeNode> children;
};

struct FakeShare {
    QString passcode;
    QString title;
    QList<FakeNode> top;
    bool gone = false;
};

class FakeQuark : public QTcpServer {
public:
    static constexpr auto kCookie = "kps=good; sign=x";

    FakeQuark()
    {
        listen(QHostAddress::LocalHost, 0);
        connect(this, &QTcpServer::pendingConnectionAvailable, this, [this] {
            while (QTcpSocket *s = nextPendingConnection())
                serve(s);
        });
        m_drive.insert(QStringLiteral("0"), {QStringLiteral("0"), {}, {}, true, {}});
    }
    QString base() const { return QStringLiteral("http://127.0.0.1:%1").arg(serverPort()); }

    QMap<QString, FakeShare> shares;
    bool asyncSave = true;
    bool capacityFull = false;
    QStringList failDownloads;      // file names whose /dl answers 500
    QStringList deleted;            // fids passed to /file/delete, in order
    QStringList savedTop;           // every fid save created at the top
    int saveCalls = 0;

    struct Item { QString fid, parent, name; bool dir = false; QByteArray data; };
    QString addDriveItem(const QString &parent, const QString &name, bool dir, const QByteArray &data = {})
    {
        const QString fid = QStringLiteral("f%1").arg(++m_nextFid);
        m_drive.insert(fid, {fid, parent, name, dir, data});
        return fid;
    }
    QList<Item> childrenOf(const QString &fid) const
    {
        QList<Item> out;
        for (const auto &i : m_drive)
            if (i.parent == fid && i.fid != QLatin1String("0"))
                out << i;
        return out;
    }
    QString findChild(const QString &parent, const QString &name) const
    {
        for (const auto &i : m_drive)
            if (i.parent == parent && i.name == name)
                return i.fid;
        return {};
    }
    bool exists(const QString &fid) const { return m_drive.contains(fid); }

private:
    struct Request { QByteArray method, path; QUrlQuery query; QHash<QByteArray, QByteArray> headers; QByteArray body; };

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
    static void send(QTcpSocket *s, int status, const QByteArray &body, const QByteArray &type = "application/json",
                     const QByteArray &extra = {})
    {
        s->write("HTTP/1.1 " + QByteArray::number(status) + " X\r\nContent-Type: " + type + "\r\nContent-Length: "
                 + QByteArray::number(body.size()) + "\r\n" + extra + "Connection: close\r\n\r\n" + body);
        s->disconnectFromHost();
    }
    static void ok(QTcpSocket *s, const QJsonValue &data)
    {
        send(s, 200, QJsonDocument(QJsonObject{{"status", 200}, {"code", 0}, {"message", "ok"}, {"data", data}}).toJson());
    }
    static void err(QTcpSocket *s, int http, int status, int code, const QString &msg)
    {
        send(s, http, QJsonDocument(QJsonObject{{"status", status}, {"code", code}, {"message", msg}}).toJson());
    }
    QJsonObject json(const Item &i) const
    {
        return {{"fid", i.fid}, {"file_name", i.name}, {"dir", i.dir}, {"file_type", i.dir ? 0 : 1},
                {"size", double(i.data.size())}, {"pdir_fid", i.parent}};
    }
    QString copyIn(const FakeNode &n, const QString &parent)
    {
        const QString fid = addDriveItem(parent, n.name, n.dir, n.data);
        for (const auto &c : n.children)
            copyIn(c, fid);
        return fid;
    }

    void respond(QTcpSocket *s, const Request &r)
    {
        if (r.path.startsWith("/dl/"))
            return download(s, r);
        if (r.headers.value("cookie") != kCookie)
            return err(s, 401, 401, 31001, "require login [guest]");
        const QJsonObject body = QJsonDocument::fromJson(r.body).object();
        const QString pwdId = r.query.queryItemValue("pwd_id").isEmpty() ? body.value("pwd_id").toString()
                                                                       : r.query.queryItemValue("pwd_id");
        if (r.path == "/share/sharepage/token") {
            if (!shares.contains(pwdId) || shares[pwdId].gone)
                return err(s, 404, 404, 41006, QStringLiteral("分享不存在"));
            const FakeShare &sh = shares[pwdId];
            const QString pass = body.value("passcode").toString();
            if (!sh.passcode.isEmpty() && pass.isEmpty())
                return err(s, 200, 404, 41008, QStringLiteral("需要提取码"));
            if (!sh.passcode.isEmpty() && pass != sh.passcode)
                return err(s, 200, 404, 41007, QStringLiteral("提取码错误"));
            return ok(s, QJsonObject{{"stoken", "st-" + pwdId}, {"title", sh.title}});
        }
        if (r.path == "/share/sharepage/detail") {
            if (r.query.queryItemValue("stoken") != "st-" + pwdId)
                return err(s, 400, 400, 14001, "stoken invalid");
            QJsonArray list;
            const auto &top = shares[pwdId].top;
            for (int i = 0; i < top.size(); ++i)
                list.append(QJsonObject{{"fid", QStringLiteral("s%1").arg(i)}, {"file_name", top[i].name},
                                        {"dir", top[i].dir}, {"size", double(top[i].data.size())},
                                        {"pdir_fid", "0"}, {"share_fid_token", QStringLiteral("tok%1").arg(i)}});
            return ok(s, QJsonObject{{"list", list}, {"share", QJsonObject{{"title", shares[pwdId].title}}}});
        }
        if (r.path == "/file/sort") {
            QJsonArray list;
            for (const auto &i : childrenOf(r.query.queryItemValue("pdir_fid")))
                list.append(json(i));
            return ok(s, QJsonObject{{"list", list}});
        }
        if (r.path == "/file" && r.method == "POST")
            return ok(s, QJsonObject{{"fid", addDriveItem(body.value("pdir_fid").toString(), body.value("file_name").toString(), true)}});
        if (r.path == "/share/sharepage/save") {
            ++saveCalls;
            if (capacityFull)
                return err(s, 400, 400, 32003, "capacity limit[{0}]");
            QJsonArray fids;
            const auto &top = shares[pwdId].top;
            for (const auto &f : body.value("fid_list").toArray()) {
                const int idx = f.toString().mid(1).toInt();
                const QString fid = copyIn(top[idx], body.value("to_pdir_fid").toString());
                savedTop << fid;
                fids.append(fid);
            }
            const QJsonObject result{{"save_as", QJsonObject{{"save_as_top_fids", fids}}}};
            if (!asyncSave)
                return ok(s, QJsonObject{{"task_id", "t1"}, {"task_sync", true}, {"save_as", result.value("save_as")}});
            m_tasks.insert(QStringLiteral("t%1").arg(saveCalls), result);
            m_taskPolls.insert(QStringLiteral("t%1").arg(saveCalls), 0);
            return ok(s, QJsonObject{{"task_id", QStringLiteral("t%1").arg(saveCalls)}});
        }
        if (r.path == "/task") {
            const QString id = r.query.queryItemValue("task_id");
            if (++m_taskPolls[id] < 2)
                return ok(s, QJsonObject{{"status", 1}});
            QJsonObject data = m_tasks.value(id);
            data.insert("status", 2);
            return ok(s, data);
        }
        if (r.path == "/file/info") {
            const QString fid = r.query.queryItemValue("fid");
            if (!m_drive.contains(fid))
                return err(s, 404, 404, 23002, "file not found");
            return ok(s, json(m_drive[fid]));
        }
        if (r.path == "/file/download") {
            const QString fid = body.value("fids").toArray().first().toString();
            if (!m_drive.contains(fid))
                return err(s, 404, 404, 23002, "file not found");
            return ok(s, QJsonArray{QJsonObject{{"fid", fid}, {"download_url", base() + "/dl/" + fid + "?sig=abc"}}});
        }
        if (r.path == "/file/delete") {
            for (const auto &f : body.value("filelist").toArray()) {
                deleted << f.toString();
                removeTree(f.toString());
            }
            return ok(s, QJsonObject{{"task_id", "del"}});
        }
        err(s, 404, 404, 404, "no route " + QString::fromLatin1(r.path));
    }

    void removeTree(const QString &fid)
    {
        for (const auto &c : childrenOf(fid))
            removeTree(c.fid);
        m_drive.remove(fid);
    }

    void download(QTcpSocket *s, const Request &r)
    {
        const QString fid = QString::fromLatin1(r.path.mid(4));
        if (r.method == "HEAD")
            return send(s, 403, "SignatureDoesNotMatch", "text/plain");
        if (r.headers.value("cookie") != kCookie || !r.headers.value("user-agent").contains("quark-cloud-drive")
            || r.headers.value("referer") != "https://pan.quark.cn/")
            return send(s, 403, "forbidden", "text/plain");
        if (!m_drive.contains(fid))
            return send(s, 404, "gone", "text/plain");
        if (failDownloads.contains(m_drive[fid].name))
            return send(s, 500, "boom", "text/plain");
        const QByteArray &data = m_drive[fid].data;
        const QByteArray range = r.headers.value("range");
        if (!range.startsWith("bytes="))
            return send(s, 200, data, "application/octet-stream", "Accept-Ranges: bytes\r\n");
        const QList<QByteArray> ab = range.mid(6).split('-');
        const qint64 a = ab.value(0).toLongLong();
        const qint64 b = ab.value(1).isEmpty() ? data.size() - 1 : qMin<qint64>(ab.value(1).toLongLong(), data.size() - 1);
        if (a >= data.size())
            return send(s, 416, {}, "text/plain", "Content-Range: bytes */" + QByteArray::number(data.size()) + "\r\n");
        send(s, 206, data.mid(a, b - a + 1), "application/octet-stream",
             "Accept-Ranges: bytes\r\nContent-Range: bytes " + QByteArray::number(a) + '-' + QByteArray::number(b) + '/'
                 + QByteArray::number(data.size()) + "\r\n");
    }

    QMap<QString, Item> m_drive;
    QHash<QTcpSocket *, QByteArray> m_buffers;
    QHash<QString, QJsonObject> m_tasks;
    QHash<QString, int> m_taskPolls;
    int m_nextFid = 0;
};
