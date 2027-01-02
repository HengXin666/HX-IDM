// Plain Registry over lists, standing in for core's so the host can be tested alone.
#pragma once

#include <hxidm/services.h>

#include <algorithm>

class TestRegistry final : public hxidm::Registry {
public:
    void addEngine(hxidm::Engine *e) override { m_engines << e; }
    void addResolver(hxidm::Resolver *r) override { m_resolvers << r; }
    void addAccelerator(hxidm::Accelerator *a) override { m_accelerators << a; }
    void addHook(hxidm::Hook *h) override { m_hooks << h; }
    hxidm::Engine *engineFor(const hxidm::TaskSpec &spec) const override
    {
        hxidm::Engine *best = nullptr;
        for (hxidm::Engine *e : m_engines) {
            if (e->score(spec) > 0 && (!best || e->score(spec) > best->score(spec)))
                best = e;
        }
        return best;
    }
    QList<hxidm::Resolver *> resolversFor(const QUrl &url) const override
    {
        QList<hxidm::Resolver *> out;
        std::copy_if(m_resolvers.begin(), m_resolvers.end(), std::back_inserter(out),
                     [&](hxidm::Resolver *r) { return r->matches(url); });
        std::stable_sort(out.begin(), out.end(), [](auto *a, auto *b) { return a->priority() > b->priority(); });
        return out;
    }
    QList<hxidm::Accelerator *> acceleratorsFor(const hxidm::TaskSpec &spec) const override
    {
        QList<hxidm::Accelerator *> out;
        std::copy_if(m_accelerators.begin(), m_accelerators.end(), std::back_inserter(out),
                     [&](hxidm::Accelerator *a) { return a->applies(spec); });
        std::stable_sort(out.begin(), out.end(), [](auto *a, auto *b) { return a->priority() > b->priority(); });
        return out;
    }
    QList<hxidm::Hook *> hooks() const override { return m_hooks; }
    QList<hxidm::Engine *> engines() const override { return m_engines; }
    void addCookieSource(hxidm::CookieSource *c) override { m_cookies << c; }
    QList<hxidm::CookieSource *> cookieSources() const override { return m_cookies; }
    // By id, whatever the url: fake servers live on 127.0.0.1, which no site plugin's matches cover
    hxidm::Resolver *resolver(const QString &id) const
    {
        for (hxidm::Resolver *r : m_resolvers)
            if (r->id() == id)
                return r;
        return nullptr;
    }
    hxidm::Accelerator *accelerator(const QString &id) const
    {
        for (hxidm::Accelerator *a : m_accelerators)
            if (a->id() == id)
                return a;
        return nullptr;
    }

private:
    QList<hxidm::Engine *> m_engines;
    QList<hxidm::Resolver *> m_resolvers;
    QList<hxidm::Accelerator *> m_accelerators;
    QList<hxidm::Hook *> m_hooks;
    QList<hxidm::CookieSource *> m_cookies;
};
