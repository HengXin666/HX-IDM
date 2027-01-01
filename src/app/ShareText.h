// Netdisk share text -> links: what a share button copies ("我用夸克网盘分享了「…」\n链接：https://pan.quark.cn/s/…
// \n提取码：<code>") becomes "https://pan.quark.cn/s/…?pwd=<code>", so a paste, a clipboard hit or a drop goes to the
// share's plugin with its code. Text that is already one link per line comes back unchanged.
//   normalizeShareText(clip)                          -> links, one per line
//   withPasscode(batch, code, {"https://pan.quark.cn/s/x"}) -> those lines carry ?pwd=<code>
#pragma once

#include <QString>
#include <QStringList>

namespace hxidm::app {

QString normalizeShareText(const QString &text);
QString withPasscode(const QString &batch, const QString &passcode, const QStringList &sources);

} // namespace hxidm::app
