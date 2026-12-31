#pragma once

#include <QByteArray>
#include <optional>

namespace hxidm::media {

// AES-128-CBC with PKCS#7 padding (HLS EXT-X-KEY METHOD=AES-128). nullopt on a bad key, iv or padding.
std::optional<QByteArray> aes128CbcDecrypt(const QByteArray &cipher, const QByteArray &key, const QByteArray &iv);

// IV from the media sequence number when EXT-X-KEY has no IV attribute (RFC 8216 §5.2).
QByteArray ivFromSequence(qint64 sequence);

} // namespace hxidm::media
