// Fake qfile.qq.com noauth API for the qq-flash-transfer plugin: checks signatures, serves a paged tree
#pragma once

#include "testhttpserver.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageAuthenticationCode>

class FakeQFile {
public:
    static constexpr auto kPrefix = "/http2rpc/gotrpc/noauth/";
    static constexpr auto kFileset = "集-1";   // non-ASCII so the signed body needs UTF-8
    static constexpr auto kSoloFileset = "solo";   // share "one1": a single file
    static constexpr qint64 kCaptcha = 170019016;

    QList<int> batchSizes;
    int badSignatures = 0;
    QString filesetName = QStringLiteral(" 闪传/合集: 第1期? ");   // needs sanitizing before it is a folder
    bool filesetFails = false;
    int filesetCalls = 0;

    explicit FakeQFile(TestHttpServer &server) : m_server(server)
    {
        on("trpc.file.flashtransfer.FlashTransferService/GetFilesetIDByCode", "0x93eb", "2", [](const QJsonObject &b) {
            const QString code = b.value("code").toString();
            if (code == "captcha")
                return reply({}, kCaptcha, "need verify");
            if (code == "one1")
                return reply({{"fileset_id", QString::fromUtf8(kSoloFileset)}});
            if (code != "abc123")
                return reply({}, 1, "no such share");
            return reply({{"fileset_id", QString::fromUtf8(kFileset)}});
        });
        on("trpc.file.FileFlashTrans/GetFileset", "0x93d3", "1", [this](const QJsonObject &b) {
            ++filesetCalls;
            if (b.value("fileset_id").toString() == QString::fromUtf8(kSoloFileset))
                return reply({{"fileset", QJsonObject{{"fileset_id", kSoloFileset}, {"name", filesetName}}}});
            if (filesetFails || b.value("fileset_id").toString() != QString::fromUtf8(kFileset))
                return reply({}, 3, "fileset unavailable");
            QJsonObject fs{{"fileset_id", QString::fromUtf8(kFileset)}, {"total_file_count", "37"}};
            if (!filesetName.isNull())
                fs.insert("name", filesetName);
            return reply({{"fileset", fs}});
        });
        on("trpc.file.FileFlashTrans/GetFileList", "0x93d4", "1", [](const QJsonObject &b) {
            const QJsonObject req = b.value("req_infos").toArray().first().toObject();
            if (b.value("fileset_id").toString() == QString::fromUtf8(kSoloFileset)) {
                const QJsonObject one{{"file_list", QJsonArray{file("solo.mp4", "sha-solo", 42)}}, {"is_end", true}};
                return reply({{"file_lists", QJsonArray{one}}});
            }
            if (b.value("fileset_id").toString() != QString::fromUtf8(kFileset) || req.value("count").toInt() != 50)
                return reply({}, 2, "bad list request");
            const QString parent = req.value("parent_id").toString();
            const QString page = req.value("pagination_info").toString();
            QJsonArray files;
            bool end = true;
            if (parent == "dir1") {
                files = {file("a.mp4", "sha-a", 100), file("b.txt", "sha-b", 200)};
            } else if (page.isEmpty()) {
                for (int i = 0; i < 30; ++i)
                    files << file(QStringLiteral("f%1.bin").arg(i, 2, 10, QLatin1Char('0')), QStringLiteral("sha%1").arg(i), 1000 + i);
                files << QJsonObject{{"name", "子目录"}, {"is_dir", true}, {"cli_fileid", "dir1"}};
                end = false;
            } else if (page == "p2") {
                for (int i = 30; i < 35; ++i)
                    files << file(QStringLiteral("f%1.bin").arg(i), QStringLiteral("sha%1").arg(i), 1000 + i);
                files << file("dup.bin", "sha0", 1);
                QJsonObject pending = file("pending.bin", "sha-p", 1);
                pending.remove("physical");
                files << pending;
            }
            const QJsonObject list{{"file_list", files}, {"is_end", end}, {"pagination_info", end ? "" : "p2"}};
            return reply({{"file_lists", QJsonArray{list}}});
        });
        on("trpc.qqntv2.richmedia.InnerProxy/BatchDownload", "0x9248", "4", [this](const QJsonObject &b) {
            const QJsonArray infos = b.value("download_info").toArray();
            batchSizes << int(infos.size());
            QJsonArray rsp;
            for (const QJsonValue &v : infos)
                rsp << QJsonObject{{"url", m_server.url("/dl/" + v.toObject().value("index_node").toObject().value("file_uuid").toString())}};
            return reply({{"download_rsp", rsp}});
        });
    }

    static QByteArray sign(const QByteArray &body, const QByteArray &nonce, const QByteArray &ts)
    {
        return QMessageAuthenticationCode::hash(body + nonce + ts, "9EB18BB9ED457684", QCryptographicHash::Sha1).toHex();
    }

private:
    using Body = std::function<TestRoute(const QJsonObject &)>;

    static QJsonObject file(const QString &name, const QString &sha1, qint64 size)
    {
        return {{"name", name}, {"is_dir", false}, {"cli_fileid", "c-" + name}, {"file_sha1", sha1},
                {"file_size", QString::number(size)}, {"physical", QJsonObject{{"id", "u-" + name}, {"status", 2}}}};
    }

    static TestRoute reply(const QJsonObject &data, qint64 code = 0, const QString &message = {})
    {
        const QJsonObject o{{"retcode", 0}, {"data", data}, {"error", QJsonObject{{"code", code}, {"message", message}}}};
        return {200, "application/json", QJsonDocument(o).toJson(QJsonDocument::Compact), {}};
    }

    void on(const QString &method, const QByteArray &cmd, const QByteArray &service, Body body)
    {
        m_server.handle(QByteArray(kPrefix) + method.toUtf8(), [this, cmd, service, body](const TestRequest &r) {
            const QByteArray oidb = R"({"uint32_command":")" + cmd + R"(", "uint32_service_type":")" + service + R"("})";
            const QByteArray sig = sign(r.body, r.headers.value("x-qq-ar-nonce"), r.headers.value("x-qq-ar-timestamp"));
            if (r.method != "POST" || r.headers.value("x-qq-ar-signature") != sig) {
                ++badSignatures;
                return TestRoute{403, "text/plain", "bad signature", {}};
            }
            const QJsonObject json = QJsonDocument::fromJson(r.body).object();
            const QByteArray dev = r.headers.value("x-device-id");
            if (r.headers.value("x-oidb") != oidb || json.value("scene_type").toInt() != 103 || dev.isEmpty()
                || r.headers.value("cookie") != "uin=9000002;p_uin=9000002;deviceId=" + dev + ";")
                return TestRoute{400, "text/plain", "bad headers", {}};
            return body(json);
        });
    }

    TestHttpServer &m_server;
};
