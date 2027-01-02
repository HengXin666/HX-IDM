// Async calls to pan.baidu.com, one method per step of the share flow, answered on the caller's thread. Every JSON
// call carries the login cookie (plus BDCLND once the 提取码 is verified), the API UA and a pan.baidu.com Referer,
// and the web client's channel=chunlei&web=1&app_id=250528&clienttype=0. Errors are classified (baiducommon.h).
// Requests go through Qt's network stack like the other C++ plugins' APIs; payload bytes go through the http engine.
#pragma once

#include "baiducommon.h"

#include <QNetworkAccessManager>
#include <functional>

namespace hxidm::baidu {

struct Item {                 // a share entry or a drive entry
    QString fsId;
    QString name;
    QString path;             // server path (share: the sharer's path, used as dir= for its children)
    qint64 size = 0;
    bool dir = false;
};

struct Account {
    QString bdstoken;
    bool svip = false;
};

struct ShareListing {
    QList<Item> items;
    QString shareId;
    QString uk;
    QString title;
};

struct Sign {
    QString sign;
    QString timestamp;
};

template<class T>
struct Result {
    T value{};
    Error error;
};

class Api : public QObject {
    Q_OBJECT
public:
    Api(QString base, Credentials creds, QString accessToken = {}, QObject *parent = nullptr);

    template<class T>
    using Done = std::function<void(Result<T>)>;

    // GET /api/gettemplatevariable: bdstoken and membership. Also the login check (-6 = not logged in).
    void account(Done<Account> done);
    // POST /share/verify: checks the 提取码; the randsk it returns is sent as BDCLND from then on.
    void verify(const ShareLink &link, Done<bool> done);
    // GET /share/list, every page: the share's top (dir empty) or one of its folders.
    void list(const ShareLink &link, const QString &shareId, const QString &uk, const QString &dir,
              Done<ShareListing> done);
    // GET /s/1<surl>: the share page; the jsToken its scripts carry, "" when none is found (never an error).
    void jsToken(const ShareLink &link, Done<QString> done);
    // GET /share/tplconfig?fields=sign,timestamp
    void sign(const ShareLink &link, Done<Sign> done);
    // POST /api/sharedownload: one share file's dlink without saving it.
    void direct(const Sign &sign, const QString &bdstoken, const QString &jsToken, const QString &shareId,
                const QString &uk, const QString &fsId, Done<QString> done);
    // POST /api/create: a folder (parents made as needed); the path Baidu gave it.
    void mkdir(const QString &path, const QString &bdstoken, Done<QString> done);
    // POST /share/transfer {fsidlist, path}, then /share/taskquery until done.
    void transfer(const QString &shareId, const QString &uk, const QStringList &fsIds, const QString &toPath,
                  const QString &bdstoken, int pollMs, Done<bool> done);
    // GET /api/list, every page, of a drive folder.
    void driveList(const QString &dir, Done<QList<Item>> done);
    // xpan filemetas dlink=1 by fs_id; falls back to /api/filemetas by path. The url to download (with access_token).
    void dlink(const QString &fsId, const QString &path, Done<QString> done);
    // POST /api/filemanager?opera=delete
    void remove(const QStringList &paths, const QString &bdstoken, Done<bool> done);

    void abortAll();
    const Credentials &credentials() const { return m_creds; }
    QString cookieHeader() const;            // login cookie + BDCLND after verify
    QString sekey() const;                   // randsk, decoded

private:
    using Json = std::function<void(Result<QJsonObject>)>;
    void call(ApiStep step, const QString &path, const QByteArray *form, Json done, bool hadPasscode = false,
              const QString &referer = {});
    void listPage(const ShareLink &link, const QString &shareId, const QString &uk, const QString &dir, int page,
                  ShareListing acc, Done<ShareListing> done);
    void drivePage(const QString &dir, int page, QList<Item> acc, Done<QList<Item>> done);
    void pollTask(const QString &taskId, int left, int pollMs, Done<bool> done);
    QString withToken(const QString &url) const;

    QString m_base;
    Credentials m_creds;
    QString m_accessToken;
    QString m_randsk;
    QNetworkAccessManager m_net;
};

} // namespace hxidm::baidu
