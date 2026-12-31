// Typed get/set over the Store's settings table. Values are JSON; T is converted through QVariant.
#pragma once

#include "Store.h"

#include <QVariant>

namespace hxidm::core {

class Settings {
public:
    explicit Settings(Store &store) : m_store(store) {}

    template <typename T>
    T get(const QString &key, const T &fallback = T{}) const
    {
        const QJsonValue v = m_store.setting(key);
        if (v.isUndefined() || v.isNull())
            return fallback;
        const QVariant var = v.toVariant();
        return var.canConvert<T>() ? var.value<T>() : fallback;
    }

    template <typename T>
    bool set(const QString &key, const T &value)
    {
        return m_store.setSetting(key, QJsonValue::fromVariant(QVariant::fromValue(value)));
    }

    QJsonValue raw(const QString &key) const { return m_store.setting(key); }
    bool setRaw(const QString &key, const QJsonValue &v) { return m_store.setSetting(key, v); }

private:
    Store &m_store;
};

} // namespace hxidm::core
