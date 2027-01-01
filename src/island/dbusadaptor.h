// org.hx.Island1.Provider exported on the provider object (Linux only).
#pragma once

#include <QDBusAbstractAdaptor>

namespace hxidm::island {

class IslandProvider;

class ProviderAdaptor : public QDBusAbstractAdaptor {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.hx.Island1.Provider")
public:
    explicit ProviderAdaptor(IslandProvider *provider);

public slots:
    QString Cards();
    void Activate(const QString &cardId, const QString &actionId);

signals:
    void Changed();

private:
    IslandProvider *m_provider;
};

} // namespace hxidm::island
