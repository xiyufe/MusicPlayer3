// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// CoverProvider: serves the current track's embedded cover art to QML.
//
// Why an image provider rather than handing QML a file URL or a data: URL:
//
//   * the cover lives *inside* the audio file, so there is no file to point at;
//   * a data: URL would re-encode the JPEG as base64 into every binding
//     evaluation, and QML re-evaluates bindings often;
//   * a provider decodes exactly once per track, and QML caches the result
//     itself, so resizing the window does not re-decode an 42 KB JPEG.
//
// Scope note: this holds *one* image -- the track that is playing.  The cache
// for a scrolling library grid is a different problem (T-B08) and is not
// pretended here.
//
// The picture is decoded at the size QML asks for, never at source size: a
// 3000x3000 cover is 36 MB of ARGB32 and would be allocated once per request.

#ifndef MP3_COVER_PROVIDER_H_
#define MP3_COVER_PROVIDER_H_

#include <QImage>
#include <QQuickImageProvider>
#include <QString>

namespace mp3 {

class CoverProvider : public QQuickImageProvider {
public:
    CoverProvider();

    /// Replace the current cover.  `jpeg_or_png` may be empty (no cover in the
    /// file), in which case requestImage() returns a null image and QML falls
    /// back to whatever it shows for "no artwork".
    void setCover(const QByteArray& encoded_bytes);

    /// Forget the current cover.
    void clear();

    QImage requestImage(const QString& id, QSize* size,
                        const QSize& requested_size) override;

private:
    QImage source_;  ///< decoded once, at source size
    bool loaded_ = false;
};

}  // namespace mp3

#endif  // MP3_COVER_PROVIDER_H_
