#include "Aes128.h"
#include "MediaPlan.h"

#include <openssl/evp.h>

#include <memory>

namespace hxidm::media {

std::optional<QByteArray> aes128CbcDecrypt(const QByteArray &cipher, const QByteArray &key, const QByteArray &iv)
{
    if (key.size() != 16 || iv.size() != 16)
        return std::nullopt;
    std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    if (!ctx || EVP_DecryptInit_ex(ctx.get(), EVP_aes_128_cbc(), nullptr,
                                   reinterpret_cast<const unsigned char *>(key.constData()),
                                   reinterpret_cast<const unsigned char *>(iv.constData())) != 1)
        return std::nullopt;
    QByteArray out(cipher.size() + 16, Qt::Uninitialized);
    int len = 0;
    int total = 0;
    if (EVP_DecryptUpdate(ctx.get(), reinterpret_cast<unsigned char *>(out.data()), &len,
                          reinterpret_cast<const unsigned char *>(cipher.constData()), int(cipher.size())) != 1)
        return std::nullopt;
    total = len;
    if (EVP_DecryptFinal_ex(ctx.get(), reinterpret_cast<unsigned char *>(out.data()) + total, &len) != 1)
        return std::nullopt;
    out.resize(total + len);
    return out;
}

QByteArray ivFromSequence(qint64 sequence)
{
    QByteArray iv(16, '\0');
    for (int i = 0; i < 8; ++i)
        iv[15 - i] = char((quint64(sequence) >> (8 * i)) & 0xff);
    return iv;
}

QByteArray ByteRange::header() const
{
    const QByteArray end = length < 0 ? QByteArray() : QByteArray::number(offset + length - 1);
    return "bytes=" + QByteArray::number(offset) + '-' + end;
}

int Plan::fragmentCount() const
{
    int n = 0;
    for (const Track &t : tracks)
        n += int(t.fragments.size()) + (t.init ? 1 : 0);
    return n;
}

} // namespace hxidm::media
