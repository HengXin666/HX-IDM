#include "RegistryImpl.h"

#include <algorithm>
#include <functional>

namespace hxidm::core {

namespace {
template <typename T>
void addUnique(QList<T *> &list, T *item)
{
    if (item && !list.contains(item))
        list.append(item);
}
} // namespace

void RegistryImpl::addEngine(Engine *e) { addUnique(m_engines, e); }
void RegistryImpl::addResolver(Resolver *r) { addUnique(m_resolvers, r); }
void RegistryImpl::addAccelerator(Accelerator *a) { addUnique(m_accelerators, a); }
void RegistryImpl::addHook(Hook *h) { addUnique(m_hooks, h); }
void RegistryImpl::addCookieSource(CookieSource *c) { addUnique(m_cookieSources, c); }

void RegistryImpl::removeEngine(Engine *e) { m_engines.removeAll(e); }
void RegistryImpl::removeResolver(Resolver *r) { m_resolvers.removeAll(r); }
void RegistryImpl::removeAccelerator(Accelerator *a) { m_accelerators.removeAll(a); }
void RegistryImpl::removeHook(Hook *h) { m_hooks.removeAll(h); }
void RegistryImpl::removeCookieSource(CookieSource *c) { m_cookieSources.removeAll(c); }

QList<CookieSource *> RegistryImpl::cookieSources() const
{
    QList<CookieSource *> out = m_cookieSources;
    std::ranges::stable_sort(out, std::greater<>{}, [](CookieSource *c) { return c->priority(); });
    return out;
}

Engine *RegistryImpl::engineFor(const TaskSpec &spec) const
{
    if (!spec.engine.isEmpty()) {
        auto it = std::ranges::find_if(m_engines, [&](Engine *e) { return e->id() == spec.engine; });
        return it == m_engines.end() ? nullptr : *it;
    }
    Engine *best = nullptr;
    int bestScore = 0;
    for (Engine *e : m_engines) {
        const int s = e->score(spec);
        if (s > bestScore) {
            best = e;
            bestScore = s;
        }
    }
    return best;
}

QList<Resolver *> RegistryImpl::resolversFor(const QUrl &url) const
{
    QList<Resolver *> out;
    for (Resolver *r : m_resolvers) {
        if (r->matches(url))
            out.append(r);
    }
    std::ranges::stable_sort(out, std::greater<>{}, [](Resolver *r) { return r->priority(); });
    return out;
}

QList<Accelerator *> RegistryImpl::acceleratorsFor(const TaskSpec &spec) const
{
    QList<Accelerator *> out;
    for (Accelerator *a : m_accelerators) {
        if (a->applies(spec))
            out.append(a);
    }
    std::ranges::stable_sort(out, std::greater<>{}, [](Accelerator *a) { return a->priority(); });
    return out;
}

} // namespace hxidm::core
