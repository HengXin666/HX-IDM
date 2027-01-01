// AppSettings: the app's persisted preferences (QSettings, organisation HX / application HX-IDM) with defaults.
//   settings.value("download/connections") -> 16;  settings.setValue("appearance/theme", "light")
// Keys are listed in defaults(); an unknown key falls back to the caller's default.
#pragma once

#include <QObject>
#include <QSettings>
#include <QVariantMap>

namespace hxidm::app {

class AppSettings : public QObject {
    Q_OBJECT
public:
    explicit AppSettings(QObject *parent = nullptr);
    // A settings file of its own (tests, screenshot runs) instead of the user's.
    AppSettings(const QString &file, QObject *parent);

    QVariant value(const QString &key, const QVariant &fallback = {}) const;
    void setValue(const QString &key, const QVariant &value);
    static const QVariantMap &defaults();

signals:
    void changed(const QString &key, const QVariant &value);

private:
    QSettings store_;
};

} // namespace hxidm::app
