// Engines, resolvers, accelerators and hooks, built-in or plugin. Main thread only; does not own them.
#pragma once

#include <hxidm/services.h>

namespace hxidm::core {

class RegistryImpl final : public Registry {
public:
    void addEngine(Engine *e) override;
    void addResolver(Resolver *r) override;
    void addAccelerator(Accelerator *a) override;
    void addHook(Hook *h) override;
    void addCookieSource(CookieSource *c) override;

    void removeEngine(Engine *e);
    void removeResolver(Resolver *r);
    void removeAccelerator(Accelerator *a);
    void removeHook(Hook *h);
    void removeCookieSource(CookieSource *c);

    // spec.engine names an engine id: that engine or nullptr. Otherwise the highest positive score,
    // first registered on a tie.
    Engine *engineFor(const TaskSpec &spec) const override;
    QList<Resolver *> resolversFor(const QUrl &url) const override;
    // Applying accelerators, highest priority first (stable for equal priorities).
    QList<Accelerator *> acceleratorsFor(const TaskSpec &spec) const override;
    QList<Hook *> hooks() const override { return m_hooks; }
    QList<Engine *> engines() const override { return m_engines; }
    QList<CookieSource *> cookieSources() const override;
    QList<Resolver *> resolvers() const { return m_resolvers; }
    QList<Accelerator *> accelerators() const { return m_accelerators; }

private:
    QList<Engine *> m_engines;
    QList<Resolver *> m_resolvers;
    QList<Accelerator *> m_accelerators;
    QList<Hook *> m_hooks;
    QList<CookieSource *> m_cookieSources;
};

} // namespace hxidm::core
