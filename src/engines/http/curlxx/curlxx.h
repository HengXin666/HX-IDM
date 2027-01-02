// curlxx: a thin C++20/23 layer over libcurl for the http engine (#26). Not an HTTP stack: every byte still
// goes through libcurl (work/bench/REPORT.md: keep libcurl, wrap it properly).
//
// - RAII: Easy, Multi, Share and Headers own their handle through std::unique_ptr with a custom deleter.
// - Typed setters: call sites never pass a CURLOPT_* and a vararg. A failed setopt is remembered and returned by
//   the next perform() / Multi::add(), so setup code reads as a plain chain.
// - Errors: Result<T> is std::expected<T, CurlError> where the library has it (C++23), else a small stand-in
//   with the same surface used here (has_value, operator bool, value, error, operator*, operator->).
// - Callbacks: any callable, stored once per handle (one allocation at setup, none per chunk) and called
//   through a trampoline instantiated for its exact type (no std::function on the hot path). Body bytes
//   arrive as std::span<const std::byte>.
// - Multi: perform / poll / wakeup, and completed() as an input range over finished transfers.
// - Share: DNS cache + TLS sessions across handles, jobs and threads (lock callbacks are built in).
// - caBundle: one parsed CA store per bundle for the whole process, handed to every TLS connection.
// - SegmentPolicy: the one place the transport for ranged segments is set (HTTP/1.1, no multiplexing).
//
// Only this directory includes <curl/curl.h> or calls curl_*; ctest `http_curl_confined` checks src/.
#pragma once

#include <curl/curl.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#if __has_include(<expected>)
#include <expected>
#endif

namespace hxidm::http::curlxx {

struct CurlError {
    CURLcode code = CURLE_OK;
    std::string detail;   // libcurl's error buffer when it said more than the code

    std::string message() const;   // detail, else curl_easy_strerror(code)
};

#if defined(__cpp_lib_expected) && __cpp_lib_expected >= 202202L
template <class T>
using Result = std::expected<T, CurlError>;
inline std::unexpected<CurlError> fail(CurlError e) { return std::unexpected<CurlError>(std::move(e)); }
#else
struct Unexpected {
    CurlError error;
};
inline Unexpected fail(CurlError e) { return {std::move(e)}; }

template <class T>
class Result {
public:
    Result(T v) : ok_(true), value_(std::move(v)) {}
    Result(Unexpected u) : error_(std::move(u.error)) {}
    bool has_value() const { return ok_; }
    explicit operator bool() const { return ok_; }
    T &value() { return value_; }
    const T &value() const { return value_; }
    T &operator*() { return value_; }
    const T &operator*() const { return value_; }
    T *operator->() { return &value_; }
    const T *operator->() const { return &value_; }
    const CurlError &error() const { return error_; }
    template <class U>
    T value_or(U &&u) const { return ok_ ? value_ : T(std::forward<U>(u)); }

private:
    bool ok_ = false;
    T value_{};
    CurlError error_;
};

template <>
class Result<void> {
public:
    Result() = default;
    Result(Unexpected u) : ok_(false), error_(std::move(u.error)) {}
    bool has_value() const { return ok_; }
    explicit operator bool() const { return ok_; }
    void value() const {}
    const CurlError &error() const { return error_; }

private:
    bool ok_ = true;
    CurlError error_;
};
#endif

// CURLE_OK -> success, anything else -> error with that code.
Result<void> check(CURLcode code, const char *detail = nullptr);

// curl_global_init once per process; every constructor below calls it.
void globalInit();

// ---- Headers (curl_slist) ----------------------------------------------------------------------------------

class Headers {
public:
    Headers() = default;
    Headers(Headers &&o) noexcept : list_(std::move(o.list_)), tail_(std::exchange(o.tail_, nullptr)), ok_(o.ok_) {}
    Headers &operator=(Headers &&o) noexcept
    {
        list_ = std::move(o.list_);
        tail_ = std::exchange(o.tail_, nullptr);
        ok_ = o.ok_;
        return *this;
    }
    Headers &add(std::string_view line);   // "Name: value"
    bool empty() const { return !list_; }
    bool ok() const { return ok_; }        // false after an allocation failure

private:
    friend class Easy;
    struct Free {
        void operator()(curl_slist *l) const;
    };
    std::unique_ptr<curl_slist, Free> list_;
    curl_slist *tail_ = nullptr;   // append in O(1); curl_slist_append walks the whole list
    bool ok_ = true;
};

// ---- Share ---------------------------------------------------------------------------------------------------

enum class ShareData : std::uint8_t { Dns, SslSession };

// A share handle used by handles on several threads at once: one std::mutex per curl_lock_data.
class Share {
public:
    static Result<Share> create(std::initializer_list<ShareData> what);
    Share(Share &&) noexcept;
    Share &operator=(Share &&) noexcept;
    ~Share();

private:
    friend class Easy;
    struct State;
    explicit Share(std::unique_ptr<State> s);
    std::unique_ptr<State> s_;
};

// ---- Easy ----------------------------------------------------------------------------------------------------

enum class Flow : std::uint8_t { Continue, Pause, Abort };
enum class HttpVersion : std::uint8_t { Default, Http1_1, Http2 };

struct Progress {
    std::int64_t downloadTotal = 0;
    std::int64_t downloaded = 0;
    std::int64_t uploadTotal = 0;
    std::int64_t uploaded = 0;
};

struct TlsHandle {
    curl_sslbackend backend = CURLSSLBACKEND_NONE;
    void *ssl = nullptr;   // OpenSSL: SSL *, valid while the transfer runs
};

class Easy {
public:
    Easy();   // a handle that failed to allocate reports CURLE_OUT_OF_MEMORY from perform() / Multi::add()
    Easy(Easy &&) noexcept;
    Easy &operator=(Easy &&) noexcept;
    ~Easy();

    // request
    Easy &url(std::string_view u);
    Easy &range(std::int64_t first, std::int64_t last);   // bytes first-last, inclusive
    Easy &range(std::string_view spec);                   // raw "a-b" / "0-0"
    Easy &headers(Headers h);                             // owned by the handle from now on
    Easy &userAgent(std::string_view ua);
    Easy &proxy(std::string_view p);
    Easy &caInfo(std::string_view path);   // libcurl's own loading: the bundle is parsed for every connection
    // Verify peers against this CA bundle (empty: libcurl's built-in bundle), with libcurl's CA directory as well.
    // The bundle is parsed once per process (again only when the file changes) and that one X509_STORE is shared
    // by every connection through CURLOPT_SSL_CTX_FUNCTION. libcurl's own CA cache is per multi handle and is off
    // whenever a CA directory is set (Debian / Ubuntu builds), so it parsed ~220 KiB of PEM per connection (#30).
    // Same as caInfo() when libcurl is not on the OpenSSL this is built with, or the bundle cannot be read.
    // Not with an HTTPS proxy: the callback would give the proxy connection this store too.
    Easy &caBundle(std::string_view path = {});
    Easy &noBody(bool on = true);
    Easy &fileTime(bool on = true);
    Easy &httpVersion(HttpVersion v);

    // behaviour
    Easy &followRedirects(long maxRedirects);   // 0 = off
    Easy &failOnError(bool on);
    Easy &noSignal(bool on = true);
    Easy &connectTimeout(std::chrono::seconds t);
    Easy &lowSpeed(long bytesPerSecond, std::chrono::seconds time);
    Easy &tcpKeepAlive(bool on = true);
    Easy &bufferSize(long bytes);
    Easy &share(const Share &s);

    // Callbacks: F(std::span<const std::byte>) -> Flow, F(std::string_view header line) -> Flow,
    // F(const Progress &) -> bool (false aborts). Stored in the handle; captured references must outlive it.
    template <class F>
    Easy &onWrite(F f);
    template <class F>
    Easy &onHeader(F f);
    template <class F>
    Easy &onProgress(F f);

    // Opaque pointer handed back by Multi::Completed::user<T>().
    Easy &user(void *p);

    Result<void> perform();
    // Stops reading the socket after the data delivered so far, which the caller has taken: call it from the write
    // callback after taking the chunk (it returns Flow::Continue) or outside libcurl. At most the rest of the
    // current read is held back. (Flow::Pause makes libcurl keep the refused chunk and, on every resume that is
    // refused again, another receive buffer: hundreds of MiB under a speed limit, #28.)
    Result<void> pauseReceive();
    Result<void> resume();   // after Flow::Pause or pauseReceive(); may call the write callback at once

    Result<long> responseCode() const;
    Result<std::string_view> effectiveUrl() const;   // valid until the next request on this handle
    Result<std::int64_t> contentLength() const;       // -1 when unknown
    Result<long> remoteFileTime() const;              // -1 when unknown
    Result<TlsHandle> tls() const;

    // The error buffer of the last transfer (empty when libcurl added nothing to the code).
    std::string_view errorText() const;

    bool valid() const;

private:
    friend class Multi;
    struct State;
    using Thunk = void (*)(void *);
    void setOpt(CURLoption o, long v);
    void setOpt(CURLoption o, const char *v);   // libcurl copies string options
    void setOpt(CURLoption o, void *v);
    void setStr(CURLoption o, std::string_view v);
    void setCallback(int kind, void *obj, void (*destroy)(void *), void *trampoline);
    CURL *raw() const;

    template <class F>
    static size_t writeThunk(char *data, size_t size, size_t n, void *obj);
    template <class F>
    static size_t headerThunk(char *data, size_t size, size_t n, void *obj);
    template <class F>
    static int progressThunk(void *obj, curl_off_t dt, curl_off_t dn, curl_off_t ut, curl_off_t un);

    std::unique_ptr<State> s_;
};

// ---- Multi ---------------------------------------------------------------------------------------------------

enum class Pipelining : std::uint8_t { Nothing, Multiplex };

class Multi {
public:
    static Result<Multi> create();
    Multi(Multi &&) noexcept;
    Multi &operator=(Multi &&) noexcept;
    ~Multi();

    Result<void> pipelining(Pipelining p);
    // Connections kept open, busy or idle: when one more goes idle, the oldest idle one is closed.
    Result<void> maxConnects(long n);
    Result<void> add(Easy &e);      // e must stay at its address until remove() (or its destruction)
    Result<void> remove(Easy &e);
    Result<int> perform();          // running transfers
    Result<int> poll(std::chrono::milliseconds timeout);   // file descriptors with activity

    // Thread-safe, non-owning: wakes a poll() from another thread. Valid while the Multi lives.
    class Waker {
    public:
        Waker() = default;
        void wake() const;
        explicit operator bool() const { return m_ != nullptr; }

    private:
        friend class Multi;
        explicit Waker(CURLM *m) : m_(m) {}
        CURLM *m_ = nullptr;
    };
    Waker waker() const;

    // One finished transfer. The Easy is still in the Multi: remove() it (or destroy it) when done.
    struct Completed {
        void *userPointer = nullptr;   // Easy::user()
        CURLcode code = CURLE_OK;
        template <class T>
        T *user() const { return static_cast<T *>(userPointer); }
        Result<void> result() const { return check(code); }
    };

    // Input range over curl_multi_info_read's DONE messages, read lazily: removing or destroying handles
    // while iterating is allowed (libcurl drops their pending messages).
    class Completions {
    public:
        class iterator {
        public:
            using value_type = Completed;
            using difference_type = std::ptrdiff_t;
            iterator() = default;
            const Completed &operator*() const { return cur_; }
            const Completed *operator->() const { return &cur_; }
            iterator &operator++() { next(); return *this; }
            void operator++(int) { next(); }
            friend bool operator==(const iterator &a, std::default_sentinel_t) { return a.m_ == nullptr; }

        private:
            friend class Completions;
            explicit iterator(CURLM *m) : m_(m) { next(); }
            void next();
            CURLM *m_ = nullptr;
            Completed cur_;
        };
        iterator begin() const { return iterator(m_); }
        std::default_sentinel_t end() const { return {}; }

    private:
        friend class Multi;
        explicit Completions(CURLM *m) : m_(m) {}
        CURLM *m_;
    };
    Completions completed() const { return Completions(m_.get()); }

private:
    struct Free {
        void operator()(CURLM *m) const;
    };
    explicit Multi(CURLM *m);
    static void *userOf(CURL *easy);
    std::unique_ptr<CURLM, Free> m_;
};

// ---- Transport policy for ranged segments (#24, bench §4) ----------------------------------------------------
// Every running segment must be its own TCP connection. libcurl >= 7.62 multiplexes transfers to one host onto a
// single HTTP/2 connection; a CDN that limits each connection then gives N segments the speed of one, and a split
// truncates a stream whose in-flight bytes are lost on the shared connection.
struct SegmentPolicy {
    static constexpr long kBufferSize = 256 * 1024;   // fewer write callbacks per file write (bench §4: −2..8 % CPU)
    static Result<Multi> multi();                      // Multi with Pipelining::Nothing
    static void apply(Easy &e, std::string_view url);  // HTTP/1.1 for http(s), kBufferSize
};

bool isHttpUrl(std::string_view url);

// ---- template definitions ------------------------------------------------------------------------------------

namespace detail {
enum Kind : int { Write = 0, Header = 1, Progress = 2 };
template <class F>
void destroy(void *p) { delete static_cast<F *>(p); }
inline size_t flowResult(Flow f, size_t bytes)
{
    switch (f) {
    case Flow::Continue: return bytes;
    case Flow::Pause: return CURL_WRITEFUNC_PAUSE;
    case Flow::Abort: break;
    }
    return bytes == 0 ? 1 : 0;   // any count != bytes aborts; 0 bytes only arrive for an empty body
}
} // namespace detail

template <class F>
size_t Easy::writeThunk(char *data, size_t size, size_t n, void *obj)
{
    const size_t bytes = size * n;
    return detail::flowResult((*static_cast<F *>(obj))(std::span<const std::byte>(reinterpret_cast<const std::byte *>(data), bytes)), bytes);
}

template <class F>
size_t Easy::headerThunk(char *data, size_t size, size_t n, void *obj)
{
    const size_t bytes = size * n;
    return detail::flowResult((*static_cast<F *>(obj))(std::string_view(data, bytes)), bytes);
}

template <class F>
int Easy::progressThunk(void *obj, curl_off_t dt, curl_off_t dn, curl_off_t ut, curl_off_t un)
{
    return (*static_cast<F *>(obj))(Progress{dt, dn, ut, un}) ? 0 : 1;
}

template <class F>
Easy &Easy::onWrite(F f)
{
    using Fn = std::decay_t<F>;
    static_assert(std::is_invocable_r_v<Flow, Fn &, std::span<const std::byte>>, "F(std::span<const std::byte>) -> Flow");
    setCallback(detail::Write, new Fn(std::move(f)), &detail::destroy<Fn>, reinterpret_cast<void *>(&writeThunk<Fn>));
    return *this;
}

template <class F>
Easy &Easy::onHeader(F f)
{
    using Fn = std::decay_t<F>;
    static_assert(std::is_invocable_r_v<Flow, Fn &, std::string_view>, "F(std::string_view) -> Flow");
    setCallback(detail::Header, new Fn(std::move(f)), &detail::destroy<Fn>, reinterpret_cast<void *>(&headerThunk<Fn>));
    return *this;
}

template <class F>
Easy &Easy::onProgress(F f)
{
    using Fn = std::decay_t<F>;
    static_assert(std::is_invocable_r_v<bool, Fn &, const Progress &>, "F(const Progress &) -> bool");
    setCallback(detail::Progress, new Fn(std::move(f)), &detail::destroy<Fn>, reinterpret_cast<void *>(&progressThunk<Fn>));
    return *this;
}

} // namespace hxidm::http::curlxx
