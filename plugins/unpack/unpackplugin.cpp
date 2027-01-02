#include "unpackplugin.h"

#include <QJsonObject>

namespace {
QJsonObject field(const char *type, const QString &title, const QJsonValue &def, bool secret = false)
{
    QJsonObject o{{QStringLiteral("type"), QString::fromLatin1(type)}, {QStringLiteral("title"), title},
                  {QStringLiteral("default"), def}};
    if (secret)
        o.insert(QStringLiteral("secret"), true);
    return o;
}
} // namespace

using namespace hxidm;
using hxidm::unpack::Settings;
using hxidm::unpack::UnpackHook;

UnpackPlugin::UnpackPlugin()
{
    connect(&m_hook, &UnpackHook::taskNote, this, &UnpackPlugin::taskNote);
}

PluginInfo UnpackPlugin::info() const
{
    PluginInfo i;
    i.id = QStringLiteral("hx.unpack");
    i.name = QStringLiteral("下载完自动解压");
    i.version = QStringLiteral("1.0.0");
    i.description = QStringLiteral("下载完成后按文件内容找压缩包 (含伪装成 mp4/txt 的、分卷、嵌套), 用 HX-Erabu 解到同名文件夹");
    i.settingsSchema = QJsonObject{
        {QStringLiteral("type"), QStringLiteral("object")},
        {QStringLiteral("properties"),
         QJsonObject{
             {QStringLiteral("passwords"), field("string", QStringLiteral("默认解压密码 (多个用空格分开)"), QString(), true)},
             {QStringLiteral("deleteArchives"), field("boolean", QStringLiteral("解压成功后删除压缩包"), false)},
             {QStringLiteral("erabuPath"),
              field("string", QStringLiteral("HX-Erabu 路径 (留空自动找 ~/Apps/HX-Erabu.AppImage 或 PATH 上的 hx-erabu)"), QString())},
         }},
    };
    return i;
}

void UnpackPlugin::configure(const QJsonObject &settings)
{
    m_hook.setSettings(Settings::fromJson(settings));
}

