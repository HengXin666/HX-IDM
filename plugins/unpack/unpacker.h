// Unpacks one finished download (a task, or every task of a group): finds the archives among its files by their
// bytes (archivesniff.h), skips later volumes, waits while a volume is missing or still downloading, and extracts
// each into <group.name or archive stem>/ beside it with HX-Erabu's CLI (`extract`; no other extractor). Passwords are
// tried in order (the task's, the defaults, "解压密码" lines in .txt files beside it); nested archives in the output
// are unpacked too, up to 3 levels, and removed once unpacked. Runs child processes one at a time on the caller's
// thread; reports each step through `note` and ends with `done`.
//
//   Unpacker::Request r{.files = {...}, .groupName = "标题", .passwords = {"pw"}, .erabu = resolveErabu(s)};
//   auto *u = new Unpacker(r, parent);
//   connect(u, &Unpacker::note, ...); connect(u, &Unpacker::finished, ...);   // deletes itself after finished
//   u->start();
#pragma once

#include <QObject>
#include <QSet>
#include <QStringList>

class QProcess;

namespace hxidm::unpack {

// HX-Erabu: the configured path (~/ allowed) when set, else ~/Apps/HX-Erabu.AppImage, else hx-erabu on PATH;
// empty = not found (every archive then ends 解压失败：…：没找到 HX-Erabu).
QString resolveErabu(const QString &configured);

// How one archive ended. The UI words: 解压中 / 已解压 / 需要密码 / 密码错误 / 等待分卷 / 解压失败.
enum class Outcome : std::uint8_t { Extracted, NeedPassword, WrongPassword, MissingVolumes, NotArchive, Failed };

struct ArchiveResult {
    QString archive;      // absolute path of the (first volume of the) archive
    Outcome outcome = Outcome::Failed;
    QString output;       // the folder it went to (Extracted)
    QString message;      // why (Failed)
    int depth = 0;        // 0 = a downloaded file, 1.. = found inside an output
};

class Unpacker : public QObject {
    Q_OBJECT
public:
    struct Request {
        QStringList files;           // absolute paths of the downloaded files
        QString groupName;           // task meta group.name; empty = name each output after its archive
        QStringList passwords;       // tried in this order, then the .txt hints beside each archive
        QString erabu;               // resolveErabu()
        bool deleteArchives = false; // remove the downloaded archive (all volumes) after it unpacked fine
        int maxDepth = 3;
    };

    explicit Unpacker(Request request, QObject *parent = nullptr);
    ~Unpacker() override;

    void start();
    QList<ArchiveResult> results() const { return m_results; }

signals:
    void note(const QString &line);
    void finished();

private:
    struct Item {
        QString path;
        int depth = 0;
        QString parent;          // folder the output goes in
        QString name;            // output folder name
        bool mergeIntoParent = false;   // a nested archive alone in its folder: its content replaces it there
        QStringList passwords;
    };

    void queueTopLevel();
    void next();
    void attempt();
    void finishAttempt(int code, bool crashed, const QString &output);
    void succeeded();
    void done(Outcome outcome, const QString &message = {});
    QStringList place();
    void queueNested(const QStringList &produced, const QString &usedPassword);

    Request m_req;
    QList<Item> m_queue;
    Item m_item;
    int m_attempt = 0;
    QString m_staging;
    QProcess *m_proc = nullptr;
    QList<ArchiveResult> m_results;
    QSet<QString> m_seen;
};

QString outcomeWord(Outcome o);

} // namespace hxidm::unpack
