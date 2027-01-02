// curlxx, the http engine's C++ layer over libcurl (#26): RAII handles, typed setters with errors as Result,
// typed callbacks, the Multi completion range, pause/resume, and the shared TLS session cache (the next job's
// handshake resumes instead of starting over).
#include "Curl.h"
#include "RangeServer.h"
#include "curlxx/curlxx.h"

#include <openssl/ssl.h>

#include <QElapsedTimer>
#include <QProcess>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QTest>

using namespace hxidm;
namespace cx = hxidm::http::curlxx;

namespace {

QByteArray randomBytes(qint64 n, quint32 seed)
{
    QByteArray b(n, Qt::Uninitialized);
    QRandomGenerator gen(seed);
    gen.fillRange(reinterpret_cast<quint32 *>(b.data()), n / 4);
    return b;
}

void append(QByteArray &to, std::span<const std::byte> data)
{
    to.append(reinterpret_cast<const char *>(data.data()), qsizetype(data.size()));
}

// Drives a Multi while the Qt test server answers on this thread.
template <class Done>
bool drive(cx::Multi &multi, Done done, int timeoutMs = 20000)
{
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < timeoutMs) {
        if (!multi.perform())
            return false;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        (void)multi.poll(std::chrono::milliseconds(2));
    }
    return done();
}

// `openssl s_server -www` on a free port: one SSL_CTX for every connection, so a TLS 1.3 ticket it issued
// resumes on the next connection.
class TlsServer {
public:
    TlsServer()
    {
        const QString dir = QStringLiteral(HXIDM_TEST_TLS_DIR);
        proc_.setProcessChannelMode(QProcess::MergedChannels);
        proc_.start(QStringLiteral(HXIDM_TEST_OPENSSL),
                    {QStringLiteral("s_server"), QStringLiteral("-www"),
                     QStringLiteral("-accept"), QStringLiteral("127.0.0.1:0"), QStringLiteral("-cert"),
                     dir + QStringLiteral("/cert.pem"), QStringLiteral("-key"), dir + QStringLiteral("/key.pem")});
        QByteArray out;
        static const QRegularExpression accept(QStringLiteral("ACCEPT .*:(\\d+)"));
        for (int i = 0; i < 100 && port_ == 0 && proc_.state() != QProcess::NotRunning; ++i) {
            proc_.waitForReadyRead(100);
            out += proc_.readAll();
            if (auto m = accept.match(QString::fromUtf8(out)); m.hasMatch())
                port_ = m.captured(1).toInt();
        }
    }
    ~TlsServer()
    {
        proc_.kill();
        proc_.waitForFinished(2000);
    }
    int port() const { return port_; }
    std::string url() const { return "https://127.0.0.1:" + std::to_string(port_) + "/"; }

private:
    QProcess proc_;
    int port_ = 0;
};

struct TlsFetch {
    bool ok = false;
    bool reused = false;
    QString error;
};

// One GET on a fresh easy handle (its own connection cache, like a new job); reports whether the TLS session
// was resumed. setup() adds the share or the engine's common options.
template <class Setup>
TlsFetch tlsFetch(const std::string &url, Setup setup)
{
    TlsFetch r;
    cx::Easy easy;
    setup(easy);
    easy.url(url).caInfo(HXIDM_TEST_TLS_DIR "/cert.pem").failOnError(true);
    cx::Easy *self = &easy;
    bool asked = false;
    easy.onWrite([&](std::span<const std::byte>) {
        if (!asked) {
            asked = true;
            if (auto tls = self->tls(); tls && tls->backend == CURLSSLBACKEND_OPENSSL && tls->ssl)
                r.reused = SSL_session_reused(static_cast<SSL *>(tls->ssl)) == 1;
        }
        return cx::Flow::Continue;
    });
    const auto done = easy.perform();
    r.ok = bool(done);
    if (!done)
        r.error = QString::fromStdString(done.error().message());
    return r;
}

} // namespace

class TstCurlxx : public QObject {
    Q_OBJECT
private slots:
    void initTestCase()
    {
        qputenv("NO_PROXY", "127.0.0.1,localhost");
        qputenv("no_proxy", "127.0.0.1,localhost");
    }

    void headersAppendInOrder()
    {
        cx::Headers h;
        QVERIFY(h.empty());
        h.add("A: 1").add("B: 2").add("C: 3");
        QVERIFY(!h.empty());
        QVERIFY(h.ok());
        cx::Headers moved = std::move(h);
        QVERIFY(!moved.empty());
        QVERIFY(h.empty());
    }

    void setupErrorIsReturnedByPerform()
    {
        cx::Easy easy;
        easy.url("http://127.0.0.1:9/").lowSpeed(-1, std::chrono::seconds(1));   // libcurl rejects a negative limit
        const auto r = easy.perform();
        QVERIFY(!r);
        QCOMPARE(r.error().code, CURLE_BAD_FUNCTION_ARGUMENT);
        QVERIFY(!r.error().message().empty());
    }

    void transferErrorCarriesCodeAndText()
    {
        cx::Easy easy;
        easy.url("nosuchproto://x/");
        const auto r = easy.perform();
        QVERIFY(!r);
        QCOMPARE(r.error().code, CURLE_UNSUPPORTED_PROTOCOL);
        QVERIFY(!r.error().message().empty());
    }

    void multiYieldsEachCompletedTransferOnce()
    {
        RangeServer server(randomBytes(64 * 1024, 7));
        auto multi = cx::SegmentPolicy::multi();
        QVERIFY(multi);
        struct Job {
            cx::Easy easy;
            QByteArray body;
            int completions = 0;
            CURLcode code = CURLE_FAILED_INIT;
        };
        std::vector<std::unique_ptr<Job>> jobs;
        const std::string url = server.url().toStdString();
        for (int i = 0; i < 4; ++i) {
            auto j = std::make_unique<Job>();
            Job *raw = j.get();
            j->easy.url(url).range(i * 1000, i * 1000 + 999).user(raw).onWrite([raw](std::span<const std::byte> d) {
                append(raw->body, d);
                return cx::Flow::Continue;
            });
            cx::SegmentPolicy::apply(j->easy, url);
            QVERIFY(multi->add(j->easy));
            jobs.push_back(std::move(j));
        }
        int finished = 0;
        QVERIFY(drive(*multi, [&] {
            for (const cx::Multi::Completed &c : multi->completed()) {
                Job *j = c.user<Job>();
                ++j->completions;
                j->code = c.result().has_value() ? CURLE_OK : c.code;
                (void)multi->remove(j->easy);
                ++finished;
            }
            return finished == 4;
        }));
        for (int i = 0; i < 4; ++i) {
            QCOMPARE(jobs[i]->completions, 1);
            QCOMPARE(jobs[i]->code, CURLE_OK);
            QCOMPARE(jobs[i]->easy.responseCode().value_or(0), 206L);
            QCOMPARE(jobs[i]->body, server.body.mid(i * 1000, 1000));
        }
    }

    void pauseThenResumeDeliversEveryByte()
    {
        RangeServer server(randomBytes(256 * 1024, 8));
        auto multi = cx::Multi::create();
        QVERIFY(multi);
        cx::Easy easy;
        QByteArray body;
        int pauses = 0;
        bool paused = false;
        CURLcode code = CURLE_FAILED_INIT;
        easy.url(server.url().toStdString()).onWrite([&](std::span<const std::byte> d) {
            if (pauses < 3 && !paused) {
                ++pauses;
                paused = true;
                return cx::Flow::Pause;   // libcurl keeps these bytes and hands them again after resume()
            }
            append(body, d);
            return cx::Flow::Continue;
        });
        QVERIFY(multi->add(easy));
        bool done = false;
        QVERIFY(drive(*multi, [&] {
            if (paused) {
                paused = false;
                (void)easy.resume();
            }
            for (const auto &c : multi->completed()) {
                code = c.code;
                done = true;
            }
            return done;
        }));
        QCOMPARE(code, CURLE_OK);
        QCOMPARE(pauses, 3);
        QCOMPARE(body, server.body);
    }

    void abortIsAWriteError()
    {
        RangeServer server(randomBytes(64 * 1024, 9));
        auto multi = cx::Multi::create();
        QVERIFY(multi);
        cx::Easy easy;
        easy.url(server.url().toStdString()).onWrite([](std::span<const std::byte>) { return cx::Flow::Abort; });
        QVERIFY(multi->add(easy));
        CURLcode code = CURLE_OK;
        bool done = false;
        QVERIFY(drive(*multi, [&] {
            for (const auto &c : multi->completed()) {
                code = c.code;
                done = true;
            }
            return done;
        }));
        QCOMPARE(code, CURLE_WRITE_ERROR);
    }

    void destroyingAnAddedEasyLeavesTheMulti()
    {
        RangeServer server(randomBytes(64 * 1024, 10));
        auto multi = cx::Multi::create();
        QVERIFY(multi);
        {
            cx::Easy easy;
            easy.url(server.url().toStdString());
            QVERIFY(multi->add(easy));
            QVERIFY(multi->perform());
        }
        QCOMPARE(multi->perform().value_or(-1), 0);
    }

    void tlsSessionResumesOnlyWithTheShare()
    {
        TlsServer server;
        if (server.port() == 0)
            QSKIP("openssl s_server did not start");
        auto share = cx::Share::create({cx::ShareData::Dns, cx::ShareData::SslSession});
        QVERIFY(share);
        const auto plain = [](cx::Easy &) {};
        const auto shared = [&](cx::Easy &e) { e.share(*share); };

        const TlsFetch a = tlsFetch(server.url(), plain);
        const TlsFetch b = tlsFetch(server.url(), plain);
        QVERIFY2(a.ok && b.ok, qPrintable(a.error + b.error));
        QVERIFY2(!b.reused, "a handle without the share resumed a session");

        const TlsFetch c = tlsFetch(server.url(), shared);
        const TlsFetch d = tlsFetch(server.url(), shared);
        QVERIFY2(c.ok && d.ok, qPrintable(c.error + d.error));
        QVERIFY(!c.reused);
        QVERIFY2(d.reused, "the second handle on the share did a full handshake");
    }

    // The shared CA store still verifies: a peer signed by a CA outside the bundle is refused, one inside is
    // accepted, and a handle set back to caInfo() loads the bundle itself again (#30).
    void caBundleVerifiesPeers()
    {
        TlsServer server;
        if (server.port() == 0)
            QSKIP("openssl s_server did not start");
        const auto fetch = [&](auto setup) {
            cx::Easy easy;
            easy.url(server.url()).failOnError(true).onWrite([](std::span<const std::byte>) { return cx::Flow::Continue; });
            setup(easy);
            return easy.perform();
        };
        const auto system = fetch([](cx::Easy &e) { e.caBundle(); });
        QVERIFY(!system);
        QCOMPARE(system.error().code, CURLE_PEER_FAILED_VERIFICATION);
        QVERIFY(fetch([](cx::Easy &e) { e.caBundle(HXIDM_TEST_TLS_DIR "/cert.pem"); }));
        QVERIFY(fetch([](cx::Easy &e) { e.caBundle(); e.caBundle(HXIDM_TEST_TLS_DIR "/cert.pem"); }));
        QVERIFY(fetch([](cx::Easy &e) { e.caBundle(); e.caInfo(HXIDM_TEST_TLS_DIR "/cert.pem"); }));
        const auto back = fetch([](cx::Easy &e) { e.caBundle(HXIDM_TEST_TLS_DIR "/cert.pem"); e.caInfo({}); });
        QVERIFY(!back);

        // TLS sessions still resume across handles with the store handed in by the callback
        auto share = cx::Share::create({cx::ShareData::SslSession});
        QVERIFY(share);
        bool reused[2] = {};
        for (bool &r : reused) {
            cx::Easy easy;
            cx::Easy *self = &easy;
            easy.url(server.url()).failOnError(true).share(*share).caBundle(HXIDM_TEST_TLS_DIR "/cert.pem");
            easy.onWrite([&r, self](std::span<const std::byte>) {
                if (auto tls = self->tls(); tls && tls->backend == CURLSSLBACKEND_OPENSSL && tls->ssl)
                    r = SSL_session_reused(static_cast<SSL *>(tls->ssl)) == 1;
                return cx::Flow::Continue;
            });
            QVERIFY(easy.perform());
        }
        QVERIFY(!reused[0]);
        QVERIFY2(reused[1], "the second handle with the shared CA store did a full handshake");
    }

    // The engine's setup (probe and every segment) uses the process-wide share: a later job to the same host
    // resumes TLS instead of a full handshake.
    void engineHandlesShareTlsSessionsAcrossJobs()
    {
        TlsServer server;
        if (server.port() == 0)
            QSKIP("openssl s_server did not start");
        http::JobOptions opts;
        const QByteArray url = QByteArray::fromStdString(server.url());
        const auto common = [&](cx::Easy &e) { http::applyCommon(e, url, opts, {}); };
        const TlsFetch first = tlsFetch(server.url(), common);
        const TlsFetch next = tlsFetch(server.url(), common);
        QVERIFY2(first.ok && next.ok, qPrintable(first.error + next.error));
        QVERIFY2(next.reused, "the next job's handshake did not resume");
    }
};

QTEST_GUILESS_MAIN(TstCurlxx)
#include "tst_curlxx.moc"
