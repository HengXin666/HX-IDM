// Async calls to a Quark-family drive API (drive.quark.cn or pc-api.uc.cn /1/clouddrive), one method per step of the
// flow. Every call carries pr=<profile pr>, the cookie, UA, Referer and Origin of the profile's web host and answers
// on the caller's thread. Cookies the API sets (a guest session's __pugs) are kept for this Api's later calls and
// its downloads. Errors are classified (quarkcommon.h): 未登录夸克 / 提取码错误 / 分享失效 / 容量不足.
#pragma once

#include "credentials.h"

#include <QJsonArray>
#include <QNetworkAccessManager>
#include <QPointer>
#include <functional>

namespace hxidm::quark {

struct ShareItem {
    QString fid;
    QString name;
    QString token;           // share_fid_token, needed by save
    QString pdirFid;
    qint64 size = 0;
    bool dir = false;
};

struct DriveItem {
    QString fid;
    QString name;
    qint64 size = 0;
    bool dir = false;
};

template<class T>
struct Result {
    T value{};
    Error error;
};

class Api : public QObject {
    Q_OBJECT
public:
    Api(QString base, Credentials creds, Profile profile = Profile::quark(), QObject *parent = nullptr);

    template<class T>
    using Done = std::function<void(Result<T>)>;

    // POST /share/sharepage/token -> {stoken, title}
    void token(const QString &pwdId, const QString &passcode, Done<std::pair<QString, QString>> done);
    // GET /share/sharepage/detail (every page) -> the items of one share folder (pdir "0" = top), share title
    void detail(const QString &pwdId, const QString &stoken, Done<std::pair<QList<ShareItem>, QString>> done,
                const QString &pdirFid = QStringLiteral("0"));
    // GET /file/sort, every page
    void list(const QString &dirFid, Done<QList<DriveItem>> done);
    // POST /file: a folder under the drive root
    void mkdir(const QString &name, Done<QString> done);
    // POST /share/sharepage/save, then /task until done: the new top-level fids (save_as_top_fids)
    void save(const QString &pwdId, const QString &stoken, const QString &toFid, const QString &pdirFid,
              const QList<ShareItem> &items, int pollMs, Done<QStringList> done);
    // GET /file/info, retried until it appears (a fresh save can lag)
    void info(const QString &fid, int pollMs, Done<DriveItem> done);
    // POST /file/download -> direct url
    void link(const QString &fid, Done<QString> done);
    // POST /file/download {fids, fids_token, pwd_id, stoken}: a share file's direct url without saving it
    void direct(const QString &pwdId, const QString &stoken, const ShareItem &item, Done<QString> done);
    // POST /file/delete in batches of 50
    void remove(const QStringList &fids, Done<bool> done);
    // GET /file/sort, one item of the drive root: is the login good (health check of the upstream card)
    void probe(Done<bool> done);

    void abortAll();
    const Credentials &credentials() const { return m_creds; }
    const Profile &profile() const { return m_profile; }
    QString cookieHeader() const;   // the login cookie plus what the API set since (guest __pugs)

private:
    using Json = std::function<void(Result<QJsonObject>)>;
    void call(ApiStep step, const QString &path, const QJsonObject *body, Json done, bool hadPasscode = false);
    void detailPage(const QString &pwdId, const QString &stoken, const QString &pdirFid, int page, QList<ShareItem> acc,
                    QString title,
                    Done<std::pair<QList<ShareItem>, QString>> done);
    void listPage(const QString &dirFid, int page, QList<DriveItem> acc, Done<QList<DriveItem>> done);
    void pollTask(const QString &taskId, int index, int pollMs, QStringList found, Done<QStringList> done);
    void infoTry(const QString &fid, int left, int pollMs, Done<DriveItem> done);
    void removeBatch(QStringList fids, Done<bool> done);

    QString m_base;
    Credentials m_creds;
    Profile m_profile;
    QList<std::pair<QString, QString>> m_session;   // Set-Cookie pairs the login cookie does not have
    QNetworkAccessManager m_net;
};

void collectSaveFids(const QJsonValue &v, QStringList &out);   // save_as_top_fids anywhere in a response

} // namespace hxidm::quark
