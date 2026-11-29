// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

#include "cover_provider.h"

#include <QBuffer>
#include <QImageReader>
#include <QSize>

namespace mp3 {

CoverProvider::CoverProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}

void CoverProvider::setCover(const QByteArray& encoded_bytes)
{
    loaded_ = false;
    source_ = QImage();

    if (encoded_bytes.isEmpty()) return;

    // The bytes must go through a QIODevice, not straight into QImageReader:
    // QImageReader has no QByteArray overload, and a QByteArray converts
    // implicitly to QString, so `QImageReader reader(bytes)` silently picks the
    // *file name* constructor and tries to open a path made of binary garbage
    // (QImageReader then reports "File not found").  QBuffer pins down the
    // QIODevice overload.
    QBuffer buffer;
    buffer.setData(encoded_bytes);
    if (!buffer.open(QIODevice::ReadOnly)) return;

    QImageReader reader(&buffer);
    reader.setAutoTransform(true);

    // Decoding a 3000x3000 JPEG at full size costs tens of milliseconds and
    // 36 MB of ARGB32.  We only ever paint it into a 220x220 box, so ask the
    // decoder for something in that neighbourhood; Qt picks the closest DCT
    // scaling factor, which is far cheaper than a full decode plus a smooth
    // downscale.  512 leaves headroom for a 2x DPI screen.
    const QSize source_size = reader.size();
    if (source_size.isValid())
        reader.setScaledSize(source_size.scaled(QSize(512, 512), Qt::KeepAspectRatio));

    source_ = reader.read();
    loaded_ = !source_.isNull();
}

void CoverProvider::clear()
{
    source_ = QImage();
    loaded_ = false;
}

QImage CoverProvider::requestImage(const QString& id, QSize* size,
                                   const QSize& requested_size)
{
    Q_UNUSED(id);

    if (!loaded_ || source_.isNull()) {
        // Null image, not an error: QML's Image item then reports status Error
        // and we show the placeholder.  Returning an error string here would
        // only produce console noise for the common "file has no cover" case.
        if (size != nullptr) *size = QSize();
        return {};
    }

    QImage out = source_;
    if (requested_size.isValid() && !requested_size.isEmpty()) {
        out = source_.scaled(requested_size, Qt::KeepAspectRatio,
                             Qt::SmoothTransformation);
    }

    if (size != nullptr) *size = out.size();
    return out;
}

}  // namespace mp3
