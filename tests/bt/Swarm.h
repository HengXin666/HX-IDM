// Real local swarm for the bt tests: payload files on disk, a .torrent built with lt::create_torrent and a
// seeding lt::session on 127.0.0.1 with DHT/LSD/UPnP off.
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

#include <libtorrent/session.hpp>

#include <memory>

struct PayloadFile {
    QString path;    // relative to the content root's parent
    qint64 size;
};

class Swarm {
public:
    // Writes files under <dir>/seed/<root>/..., builds <dir>/<root>.torrent (16 KiB pieces).
    Swarm(const QString &dir, const QString &root, const QList<PayloadFile> &files);
    ~Swarm();

    void seed();                        // start the seeding session
    quint16 port() const;
    QString torrentPath() const { return m_torrent; }
    QString seedDir() const { return m_seedDir; }
    QString magnet() const;             // with x.pe pointing at the seeder
    QByteArray bytes(const QString &relPath) const;

private:
    QString m_seedDir;
    QString m_torrent;
    std::unique_ptr<lt::session> m_session;
};

// Pass the engine settings that keep it on localhost and off DHT/LSD/UPnP.
QVariantMap localEngineSettings();

// True when the file at path equals expected byte for byte.
bool sameBytes(const QString &path, const QByteArray &expected);
