#include "dbusadaptor.h"

#include "island.h"

namespace hxidm::island {

ProviderAdaptor::ProviderAdaptor(IslandProvider *provider) : QDBusAbstractAdaptor(provider), m_provider(provider)
{
    connect(provider, &IslandProvider::changed, this, &ProviderAdaptor::Changed);
}

QString ProviderAdaptor::Cards() { return m_provider->cardsJson(); }

void ProviderAdaptor::Activate(const QString &cardId, const QString &actionId)
{
    m_provider->activate(cardId, actionId);
}

} // namespace hxidm::island
