#pragma once

#include <hxidm/engine.h>

#include <QEventLoop>
#include <QTimer>
#include <openssl/evp.h>

inline QByteArray aesEncrypt(const QByteArray &plain, const QByteArray &key, const QByteArray &iv)
{
    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    EVP_EncryptInit_ex(ctx, EVP_aes_128_cbc(), nullptr, reinterpret_cast<const unsigned char *>(key.constData()),
                       reinterpret_cast<const unsigned char *>(iv.constData()));
    QByteArray out(plain.size() + 16, Qt::Uninitialized);
    int a = 0, b = 0;
    EVP_EncryptUpdate(ctx, reinterpret_cast<unsigned char *>(out.data()), &a,
                      reinterpret_cast<const unsigned char *>(plain.constData()), int(plain.size()));
    EVP_EncryptFinal_ex(ctx, reinterpret_cast<unsigned char *>(out.data()) + a, &b);
    EVP_CIPHER_CTX_free(ctx);
    out.resize(a + b);
    return out;
}

inline QByteArray patternBytes(int seed, int size)
{
    QByteArray b(size, Qt::Uninitialized);
    quint32 x = 2166136261u ^ quint32(seed);
    for (int i = 0; i < size; ++i) {
        x = x * 16777619u + 12345u;
        b[i] = char(x >> 24);
    }
    return b;
}

struct JobOutcome {
    bool finished = false;
    bool failed = false;
    bool selection = false;
    hxidm::TaskError error;
    QList<hxidm::FileEntry> options;
};

// Runs the event loop until the job finishes, fails, asks for a selection, or `until` returns true.
inline JobOutcome waitJob(hxidm::Job *job, int timeoutMs = 15000, std::function<bool()> until = {})
{
    JobOutcome o;
    QEventLoop loop;
    QObject ctx;
    QObject::connect(job, &hxidm::Job::finished, &ctx, [&] { o.finished = true; loop.quit(); });
    QObject::connect(job, &hxidm::Job::failed, &ctx, [&](const hxidm::TaskError &e) { o.failed = true; o.error = e; loop.quit(); });
    QObject::connect(job, &hxidm::Job::selectionRequired, &ctx, [&](const QList<hxidm::FileEntry> &f) { o.selection = true; o.options = f; loop.quit(); });
    QTimer poll;
    if (until) {
        QObject::connect(&poll, &QTimer::timeout, &ctx, [&] { if (until()) loop.quit(); });
        poll.start(5);
    }
    QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
    loop.exec();
    return o;
}
