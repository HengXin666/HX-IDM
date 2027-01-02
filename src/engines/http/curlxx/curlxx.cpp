#include "curlxx.h"

#include <openssl/crypto.h>
#include <openssl/ssl.h>
#include <openssl/x509_vfy.h>

#include <array>
#include <cstring>
#include <map>
#include <mutex>
#include <sys/stat.h>

namespace hxidm::http::curlxx {

std::string CurlError::message() const
{
    return detail.empty() ? std::string(curl_easy_strerror(code)) : detail;
}

Result<void> check(CURLcode code, const char *detail)
{
    if (code == CURLE_OK)
        return {};
    return fail(CurlError{code, detail && *detail ? std::string(detail) : std::string()});
}

void globalInit()
{
    static std::once_flag once;
    std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

bool isHttpUrl(std::string_view url)
{
    return url.starts_with("http://") || url.starts_with("https://");
}

// ---- Headers -------------------------------------------------------------------------------------------------

void Headers::Free::operator()(curl_slist *l) const
{
    curl_slist_free_all(l);
}

Headers &Headers::add(std::string_view line)
{
    const std::string s(line);   // libcurl needs a terminated string and copies it
    curl_slist *r = curl_slist_append(tail_, s.c_str());
    if (!r) {
        ok_ = false;
        return *this;
    }
    if (!tail_) {
        list_.reset(r);
        tail_ = r;
    } else {
        tail_ = tail_->next;
    }
    return *this;
}

// ---- Share ---------------------------------------------------------------------------------------------------

struct Share::State {
    CURLSH *h = nullptr;
    std::array<std::mutex, CURL_LOCK_DATA_LAST> locks;

    ~State()
    {
        if (h)
            curl_share_cleanup(h);
    }
    static void lock(CURL *, curl_lock_data data, curl_lock_access, void *user)
    {
        static_cast<State *>(user)->locks[size_t(data) % CURL_LOCK_DATA_LAST].lock();
    }
    static void unlock(CURL *, curl_lock_data data, void *user)
    {
        static_cast<State *>(user)->locks[size_t(data) % CURL_LOCK_DATA_LAST].unlock();
    }
};

Share::Share(std::unique_ptr<State> s) : s_(std::move(s)) {}
Share::Share(Share &&) noexcept = default;
Share &Share::operator=(Share &&) noexcept = default;
Share::~Share() = default;

Result<Share> Share::create(std::initializer_list<ShareData> what)
{
    globalInit();
    auto s = std::make_unique<State>();
    s->h = curl_share_init();
    if (!s->h)
        return fail(CurlError{CURLE_OUT_OF_MEMORY, {}});
    auto setopt = [&](CURLSHoption o, auto v) -> Result<void> {
        const CURLSHcode rc = curl_share_setopt(s->h, o, v);
        if (rc == CURLSHE_OK)
            return {};
        return fail(CurlError{CURLE_FAILED_INIT, curl_share_strerror(rc)});
    };
    if (auto r = setopt(CURLSHOPT_LOCKFUNC, &State::lock); !r)
        return fail(r.error());
    if (auto r = setopt(CURLSHOPT_UNLOCKFUNC, &State::unlock); !r)
        return fail(r.error());
    if (auto r = setopt(CURLSHOPT_USERDATA, static_cast<void *>(s.get())); !r)
        return fail(r.error());
    for (ShareData d : what) {
        const curl_lock_data data = d == ShareData::Dns ? CURL_LOCK_DATA_DNS : CURL_LOCK_DATA_SSL_SESSION;
        if (auto r = setopt(CURLSHOPT_SHARE, data); !r)
            return fail(r.error());
    }
    return Share(std::move(s));
}

// ---- Easy ----------------------------------------------------------------------------------------------------

struct Easy::State {
    struct Callback {
        void *obj = nullptr;
        void (*destroy)(void *) = nullptr;
        ~Callback()
        {
            if (obj)
                destroy(obj);
        }
    };
    // destroyed in reverse order: the handle first, then what it pointed at
    Headers headers;
    std::array<Callback, 3> callbacks;
    std::string range;
    std::shared_ptr<X509_STORE> caStore;   // handed to each connection's SSL_CTX, which takes its own reference
    void *user = nullptr;
    CURLM *multi = nullptr;   // set while added to a Multi
    CurlError setupError;     // first failed setopt
    char error[CURL_ERROR_SIZE] = {};
    struct FreeEasy {
        void operator()(CURL *c) const { curl_easy_cleanup(c); }
    };
    std::unique_ptr<CURL, FreeEasy> h;

    ~State()
    {
        if (multi && h)
            curl_multi_remove_handle(multi, h.get());
    }
};

Easy::Easy() : s_(std::make_unique<State>())
{
    globalInit();
    s_->h.reset(curl_easy_init());
    if (!s_->h) {
        s_->setupError = {CURLE_OUT_OF_MEMORY, {}};
        return;
    }
    curl_easy_setopt(raw(), CURLOPT_ERRORBUFFER, s_->error);
    curl_easy_setopt(raw(), CURLOPT_PRIVATE, static_cast<void *>(s_.get()));
}

Easy::Easy(Easy &&) noexcept = default;
Easy &Easy::operator=(Easy &&) noexcept = default;
Easy::~Easy() = default;

CURL *Easy::raw() const
{
    return s_ ? s_->h.get() : nullptr;
}

bool Easy::valid() const
{
    return raw() != nullptr;
}

namespace {
void remember(CurlError &slot, CURLcode rc, CURLoption o)
{
    if (rc != CURLE_OK && slot.code == CURLE_OK)
        slot = {rc, "setopt " + std::to_string(int(o)) + ": " + curl_easy_strerror(rc)};
}
} // namespace

void Easy::setOpt(CURLoption o, long v)
{
    if (raw())
        remember(s_->setupError, curl_easy_setopt(raw(), o, v), o);
}
void Easy::setOpt(CURLoption o, const char *v)
{
    if (raw())
        remember(s_->setupError, curl_easy_setopt(raw(), o, v), o);
}
void Easy::setOpt(CURLoption o, void *v)
{
    if (raw())
        remember(s_->setupError, curl_easy_setopt(raw(), o, v), o);
}
void Easy::setStr(CURLoption o, std::string_view v)
{
    const std::string s(v);
    setOpt(o, s.c_str());
}

Easy &Easy::url(std::string_view u) { setStr(CURLOPT_URL, u); return *this; }
Easy &Easy::range(std::int64_t first, std::int64_t last)
{
    return range(std::to_string(first) + '-' + std::to_string(last));
}
Easy &Easy::range(std::string_view spec) { setStr(CURLOPT_RANGE, spec); return *this; }
Easy &Easy::userAgent(std::string_view ua) { setStr(CURLOPT_USERAGENT, ua); return *this; }
Easy &Easy::proxy(std::string_view p) { setStr(CURLOPT_PROXY, p); return *this; }
namespace {

struct CaDefaults {
    std::string file, dir;   // libcurl's built-in CA bundle and directory
    bool openssl = false;    // libcurl's TLS is the OpenSSL this is linked against: an SSL_CTX is ours to touch
};

const CaDefaults &caDefaults()
{
    static const CaDefaults d = [] {
        CaDefaults r;
        const curl_version_info_data *v = curl_version_info(CURLVERSION_NOW);
        r.openssl = v && v->ssl_version
                    && std::string_view(v->ssl_version) == std::string("OpenSSL/") + OpenSSL_version(OPENSSL_VERSION_STRING);
        if (CURL *h = curl_easy_init()) {
            char *file = nullptr, *dir = nullptr;
            if (curl_easy_getinfo(h, CURLINFO_CAINFO, &file) == CURLE_OK && file)
                r.file = file;
            if (curl_easy_getinfo(h, CURLINFO_CAPATH, &dir) == CURLE_OK && dir)
                r.dir = dir;
            curl_easy_cleanup(h);
        }
        return r;
    }();
    return d;
}

// One store per (bundle, directory), rebuilt when the bundle's size or mtime changes. Handles keep the store they
// were given alive; connections hold their own reference through SSL_CTX_set1_cert_store.
std::shared_ptr<X509_STORE> sharedCaStore(const std::string &file, const std::string &dir)
{
    struct Entry {
        off_t size = -1;
        timespec mtime{};
        std::shared_ptr<X509_STORE> store;
    };
    static std::mutex lock;
    static std::map<std::pair<std::string, std::string>, Entry> stores;
    struct stat st{};
    if (file.empty() || ::stat(file.c_str(), &st) != 0)
        return {};
    const std::lock_guard guard(lock);
    Entry &e = stores[{file, dir}];
    if (e.store && e.size == st.st_size && e.mtime.tv_sec == st.st_mtim.tv_sec && e.mtime.tv_nsec == st.st_mtim.tv_nsec)
        return e.store;
    std::shared_ptr<X509_STORE> store(X509_STORE_new(), X509_STORE_free);
    if (!store || X509_STORE_load_file(store.get(), file.c_str()) != 1)
        return {};
    if (!dir.empty())
        (void)X509_STORE_load_path(store.get(), dir.c_str());   // looked up by hash on demand, as libcurl does
    // libcurl's defaults for the stores it builds (no CRL file, partial chains allowed)
    X509_STORE_set_flags(store.get(), X509_V_FLAG_TRUSTED_FIRST | X509_V_FLAG_PARTIAL_CHAIN);
    e = Entry{st.st_size, st.st_mtim, store};
    return store;
}

CURLcode useCaStore(CURL *, void *sslCtx, void *store)
{
    SSL_CTX_set1_cert_store(static_cast<SSL_CTX *>(sslCtx), static_cast<X509_STORE *>(store));
    return CURLE_OK;
}

} // namespace

Easy &Easy::caInfo(std::string_view path)
{
    if (!s_)
        return *this;
    if (s_->caStore) {   // undo caBundle()
        setOpt(CURLOPT_SSL_CTX_FUNCTION, static_cast<void *>(nullptr));
        setOpt(CURLOPT_SSL_CTX_DATA, static_cast<void *>(nullptr));
        if (!caDefaults().dir.empty())
            setStr(CURLOPT_CAPATH, caDefaults().dir);
        s_->caStore.reset();
    }
    setStr(CURLOPT_CAINFO, path);
    return *this;
}

Easy &Easy::caBundle(std::string_view path)
{
    if (!s_)
        return *this;
    const CaDefaults &d = caDefaults();
    const std::string file = path.empty() ? d.file : std::string(path);
    std::shared_ptr<X509_STORE> store = d.openssl ? sharedCaStore(file, d.dir) : nullptr;
    if (!store)
        return path.empty() ? *this : caInfo(path);
    // nothing for libcurl to load itself: no bundle, no directory; the store comes from the callback
    setOpt(CURLOPT_CAINFO, static_cast<const char *>(nullptr));
    setOpt(CURLOPT_CAPATH, static_cast<const char *>(nullptr));
    setOpt(CURLOPT_SSL_CTX_FUNCTION, reinterpret_cast<void *>(&useCaStore));
    setOpt(CURLOPT_SSL_CTX_DATA, static_cast<void *>(store.get()));
    s_->caStore = std::move(store);
    return *this;
}
Easy &Easy::noBody(bool on) { setOpt(CURLOPT_NOBODY, long(on)); return *this; }
Easy &Easy::fileTime(bool on) { setOpt(CURLOPT_FILETIME, long(on)); return *this; }
Easy &Easy::followRedirects(long maxRedirects)
{
    setOpt(CURLOPT_FOLLOWLOCATION, long(maxRedirects > 0));
    if (maxRedirects > 0)
        setOpt(CURLOPT_MAXREDIRS, maxRedirects);
    return *this;
}
Easy &Easy::failOnError(bool on) { setOpt(CURLOPT_FAILONERROR, long(on)); return *this; }
Easy &Easy::noSignal(bool on) { setOpt(CURLOPT_NOSIGNAL, long(on)); return *this; }
Easy &Easy::connectTimeout(std::chrono::seconds t) { setOpt(CURLOPT_CONNECTTIMEOUT, long(t.count())); return *this; }
Easy &Easy::lowSpeed(long bytesPerSecond, std::chrono::seconds time)
{
    setOpt(CURLOPT_LOW_SPEED_LIMIT, bytesPerSecond);
    setOpt(CURLOPT_LOW_SPEED_TIME, long(time.count()));
    return *this;
}
Easy &Easy::tcpKeepAlive(bool on) { setOpt(CURLOPT_TCP_KEEPALIVE, long(on)); return *this; }
Easy &Easy::bufferSize(long bytes) { setOpt(CURLOPT_BUFFERSIZE, bytes); return *this; }
Easy &Easy::user(void *p)
{
    if (s_)
        s_->user = p;
    return *this;
}

Easy &Easy::httpVersion(HttpVersion v)
{
    long value = CURL_HTTP_VERSION_NONE;
    switch (v) {
    case HttpVersion::Default: value = CURL_HTTP_VERSION_NONE; break;
    case HttpVersion::Http1_1: value = CURL_HTTP_VERSION_1_1; break;
    case HttpVersion::Http2: value = CURL_HTTP_VERSION_2TLS; break;
    }
    setOpt(CURLOPT_HTTP_VERSION, value);
    return *this;
}

Easy &Easy::headers(Headers h)
{
    if (!s_)
        return *this;
    if (!h.ok())
        remember(s_->setupError, CURLE_OUT_OF_MEMORY, CURLOPT_HTTPHEADER);
    s_->headers = std::move(h);
    setOpt(CURLOPT_HTTPHEADER, static_cast<void *>(s_->headers.list_.get()));
    return *this;
}

Easy &Easy::share(const Share &s)
{
    setOpt(CURLOPT_SHARE, static_cast<void *>(s.s_->h));
    return *this;
}

void Easy::setCallback(int kind, void *obj, void (*destroy)(void *), void *trampoline)
{
    if (!s_) {
        destroy(obj);
        return;
    }
    State::Callback &slot = s_->callbacks[size_t(kind)];
    State::Callback old;
    std::swap(old.obj, slot.obj);
    std::swap(old.destroy, slot.destroy);
    slot.obj = obj;
    slot.destroy = destroy;
    switch (kind) {
    case detail::Write:
        setOpt(CURLOPT_WRITEFUNCTION, trampoline);
        setOpt(CURLOPT_WRITEDATA, obj);
        break;
    case detail::Header:
        setOpt(CURLOPT_HEADERFUNCTION, trampoline);
        setOpt(CURLOPT_HEADERDATA, obj);
        break;
    case detail::Progress:
        setOpt(CURLOPT_XFERINFOFUNCTION, trampoline);
        setOpt(CURLOPT_XFERINFODATA, obj);
        setOpt(CURLOPT_NOPROGRESS, 0L);
        break;
    }
}

Result<void> Easy::perform()
{
    if (!raw())
        return fail(CurlError{CURLE_OUT_OF_MEMORY, {}});
    if (s_->setupError.code != CURLE_OK)
        return fail(s_->setupError);
    s_->error[0] = '\0';
    return check(curl_easy_perform(raw()), s_->error);
}

Result<void> Easy::pauseReceive()
{
    if (!raw())
        return fail(CurlError{CURLE_OUT_OF_MEMORY, {}});
    return check(curl_easy_pause(raw(), CURLPAUSE_RECV), s_->error);
}

Result<void> Easy::resume()
{
    if (!raw())
        return fail(CurlError{CURLE_OUT_OF_MEMORY, {}});
    return check(curl_easy_pause(raw(), CURLPAUSE_CONT), s_->error);
}

Result<long> Easy::responseCode() const
{
    long v = 0;
    if (auto r = check(curl_easy_getinfo(raw(), CURLINFO_RESPONSE_CODE, &v)); !r)
        return fail(r.error());
    return v;
}

Result<std::string_view> Easy::effectiveUrl() const
{
    char *v = nullptr;
    if (auto r = check(curl_easy_getinfo(raw(), CURLINFO_EFFECTIVE_URL, &v)); !r)
        return fail(r.error());
    return std::string_view(v ? v : "");
}

Result<std::int64_t> Easy::contentLength() const
{
    curl_off_t v = -1;
    if (auto r = check(curl_easy_getinfo(raw(), CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &v)); !r)
        return fail(r.error());
    return std::int64_t(v);
}

Result<long> Easy::remoteFileTime() const
{
    long v = -1;
    if (auto r = check(curl_easy_getinfo(raw(), CURLINFO_FILETIME, &v)); !r)
        return fail(r.error());
    return v;
}

Result<TlsHandle> Easy::tls() const
{
    curl_tlssessioninfo *info = nullptr;
    if (auto r = check(curl_easy_getinfo(raw(), CURLINFO_TLS_SSL_PTR, &info)); !r)
        return fail(r.error());
    if (!info)
        return TlsHandle{};
    return TlsHandle{info->backend, info->internals};
}

std::string_view Easy::errorText() const
{
    return s_ ? std::string_view(s_->error) : std::string_view();
}

// ---- Multi ---------------------------------------------------------------------------------------------------

void Multi::Free::operator()(CURLM *m) const
{
    curl_multi_cleanup(m);
}

Multi::Multi(CURLM *m) : m_(m) {}
Multi::Multi(Multi &&) noexcept = default;
Multi &Multi::operator=(Multi &&) noexcept = default;
Multi::~Multi() = default;

namespace {
Result<void> checkM(CURLMcode rc)
{
    if (rc == CURLM_OK)
        return {};
    return fail(CurlError{CURLE_FAILED_INIT, curl_multi_strerror(rc)});
}
} // namespace

Result<Multi> Multi::create()
{
    globalInit();
    CURLM *m = curl_multi_init();
    if (!m)
        return fail(CurlError{CURLE_OUT_OF_MEMORY, {}});
    return Multi(m);
}

Result<void> Multi::pipelining(Pipelining p)
{
    return checkM(curl_multi_setopt(m_.get(), CURLMOPT_PIPELINING,
                                    long(p == Pipelining::Nothing ? CURLPIPE_NOTHING : CURLPIPE_MULTIPLEX)));
}

Result<void> Multi::maxConnects(long n)
{
    return checkM(curl_multi_setopt(m_.get(), CURLMOPT_MAXCONNECTS, n));
}

Result<void> Multi::add(Easy &e)
{
    if (!e.raw())
        return fail(CurlError{CURLE_OUT_OF_MEMORY, {}});
    if (e.s_->setupError.code != CURLE_OK)
        return fail(e.s_->setupError);
    e.s_->error[0] = '\0';
    if (auto r = checkM(curl_multi_add_handle(m_.get(), e.raw())); !r)
        return r;
    e.s_->multi = m_.get();
    return {};
}

Result<void> Multi::remove(Easy &e)
{
    if (!e.raw() || e.s_->multi != m_.get())
        return {};
    e.s_->multi = nullptr;
    return checkM(curl_multi_remove_handle(m_.get(), e.raw()));
}

Result<int> Multi::perform()
{
    int running = 0;
    if (auto r = checkM(curl_multi_perform(m_.get(), &running)); !r)
        return fail(r.error());
    return running;
}

Result<int> Multi::poll(std::chrono::milliseconds timeout)
{
    int n = 0;
    if (auto r = checkM(curl_multi_poll(m_.get(), nullptr, 0, int(timeout.count()), &n)); !r)
        return fail(r.error());
    return n;
}

void *Multi::userOf(CURL *easy)
{
    void *state = nullptr;
    curl_easy_getinfo(easy, CURLINFO_PRIVATE, &state);
    return state ? static_cast<Easy::State *>(state)->user : nullptr;
}

void Multi::Waker::wake() const
{
    if (m_)
        curl_multi_wakeup(m_);
}

Multi::Waker Multi::waker() const
{
    return Waker(m_.get());
}

void Multi::Completions::iterator::next()
{
    if (!m_)
        return;
    int left = 0;
    while (CURLMsg *msg = curl_multi_info_read(m_, &left)) {
        if (msg->msg != CURLMSG_DONE)
            continue;
        cur_ = Completed{Multi::userOf(msg->easy_handle), msg->data.result};
        return;
    }
    m_ = nullptr;
}

// ---- SegmentPolicy -------------------------------------------------------------------------------------------

Result<Multi> SegmentPolicy::multi()
{
    auto m = Multi::create();
    if (!m)
        return m;
    if (auto r = m->pipelining(Pipelining::Nothing); !r)
        return fail(r.error());
    return m;
}

void SegmentPolicy::apply(Easy &e, std::string_view url)
{
    if (isHttpUrl(url))
        e.httpVersion(HttpVersion::Http1_1);
    e.bufferSize(kBufferSize);
}

} // namespace hxidm::http::curlxx
