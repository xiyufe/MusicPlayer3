// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// Windows entry point.  Everything visual lives in QML; this file only loads
// the engine, registers the one C++ object QML talks to, and shows the window.

#include <QGuiApplication>
#include <QWindow>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QIcon>
#include <QSettings>
#include <QUrl>

#include "cover_provider.h"
#include "library_controller.h"
#include "player_controller.h"
#include "playlist_controller.h"
#include "single_instance.h"

#include <algorithm>
#include <QHash>
#include <QTimer>

namespace {

// The font engine switch.  Qt's Windows platform plugin defaults to
// DirectWrite.  When a label asks for a glyph its font lacks, DirectWrite makes
// Qt scan and register the whole font directory: one U+266F in one list row
// measured +18 MB of private working set and +400 handles, with 217 extra font
// families registered.  FreeType registers a fraction of that and rendered
// identically in side-by-side screenshots.
//
// FreeType is therefore the default.  The escape hatch exists because this
// trades one documented engine for another: if text ever renders wrong, setting
// ui/font_engine to "directwrite" in the settings store restores the old
// behaviour without a rebuild.  There is no settings UI yet; tracked in
// docs/TODOLIST.md.
//
// Sources, highest priority first:
//   MP3_FONT_ENGINE=freetype|directwrite   (diagnostics and tests)
//   QT_QPA_PLATFORM, when it already names a platform or an engine
//   settings key ui/font_engine
//   built-in default: freetype
constexpr char kFontEngineKey[] = "ui/font_engine";
constexpr char kFontEngineEnv[] = "MP3_FONT_ENGINE";

QString chosen_font_engine()
{
    const QByteArray from_env = qgetenv(kFontEngineEnv).trimmed().toLower();
    if (from_env == "freetype" || from_env == "directwrite") {
        return QString::fromLatin1(from_env);
    }
    // Explicit organisation and application rather than a default-constructed
    // QSettings: this runs before QGuiApplication exists, because the platform
    // plugin has to be picked first.
    const QSettings settings(QSettings::NativeFormat, QSettings::UserScope,
                             QStringLiteral("MusicPlayer3"),
                             QStringLiteral("MusicPlayer3"));
    const QString stored =
        settings.value(QLatin1String(kFontEngineKey)).toString().trimmed().toLower();
    if (stored == QLatin1String("directwrite")) {
        return QStringLiteral("directwrite");
    }
    return QStringLiteral("freetype");
}

void configure_font_engine()
{
    const QByteArray platform = qgetenv("QT_QPA_PLATFORM").trimmed();
    // Only the Windows platform plugin has a font engine to choose.  Leaving
    // anything else untouched keeps offscreen test runs and a future
    // non-Windows port working without special-casing this function there.
    if (!platform.isEmpty() && !platform.startsWith("windows")) {
        return;
    }
    if (platform.contains("fontengine=")) {
        return;  // spelled out by whoever launched us; that wins
    }
    const QString engine = chosen_font_engine();
    const QByteArray suffix = "fontengine=" + engine.toUtf8();
    // Preserve any options the launch already passed ("windows:darkmode=2"
    // must not lose its darkmode just because we add a font engine).
    qputenv("QT_QPA_PLATFORM",
            platform.isEmpty() ? QByteArray("windows:") + suffix
                               : platform + ':' + suffix);
}

/// Dump how many QObjects of each class the loaded scene holds, and the total.
///
/// Answers "is something being created twice, or never destroyed" without a
/// profiler: the number for a class should be stable and small.  Gated by
/// MP3_MEM_REPORT because walking the whole object tree is not something to do
/// in a release run.
void dump_object_counts(QObject* root, const char* when)
{
    if (!qEnvironmentVariableIsSet("MP3_MEM_REPORT") || root == nullptr) return;

    QHash<QByteArray, int> counts;
    int total = 0;

    // Iterative walk: three levels of QML pages are deep enough that a recursive
    // lambda is fine, but the stack here is small and QML trees can be wide.
    QList<QObject*> stack{root};
    while (!stack.isEmpty()) {
        QObject* node = stack.takeLast();
        ++total;
        counts[node->metaObject()->className()] += 1;
        const QObjectList kids = node->children();
        for (QObject* kid : kids) stack.append(kid);
    }

    qInfo("[objects] %s: %d objects", when, total);
    QList<QPair<int, QByteArray>> ranked;
    ranked.reserve(counts.size());
    for (auto it = counts.constBegin(); it != counts.constEnd(); ++it) {
        ranked.append({it.value(), it.key()});
    }
    std::sort(ranked.begin(), ranked.end(),
              [](const auto& a, const auto& b) { return a.first > b.first; });
    for (int i = 0; i < ranked.size() && i < 12; ++i) {
        qInfo("[objects]   %5d  %s", ranked[i].first, ranked[i].second.constData());
    }
}

}  // namespace

int main(int argc, char* argv[])
{
    // Before anything else, and before Qt exists: a second copy of the player
    // would open the same database and the same audio endpoint while the first
    // one is running, and would show an empty queue doing it.  When the slot is
    // taken, the running window is raised and this process exits silently --
    // there is nothing for it to do.
    if (!mp3::claim_single_instance()) {
        return 0;
    }

    // Before the application object: the platform plugin reads
    // QT_QPA_PLATFORM once, when it is created.
    configure_font_engine();

    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("MusicPlayer3"));
    app.setApplicationDisplayName(QStringLiteral("MusicPlayer3"));
    app.setOrganizationName(QStringLiteral("MusicPlayer3"));
    app.setApplicationVersion(QStringLiteral("0.1.0"));

    // Material is the shared design language of both front ends (see the
    // visual spec in docs/ARCHITECTURE.md).  Dense is the desktop variant:
    // smaller controls and tighter spacing, which is what a mouse-driven window
    // actually wants -- the touch variant looks bloated at 100% scaling.
    QQuickStyle::setStyle(QStringLiteral("Material"));
    qputenv("QT_QUICK_CONTROLS_MATERIAL_VARIANT", "Dense");

    mp3::PlayerController controller;
    QQmlApplicationEngine engine;

    // The cover is served by an image provider rather than passed around as a
    // data: URL: the artwork lives inside the audio file, so there is no image
    // file to point at, and encoding it to base64 would run on every binding
    // evaluation.  The engine takes ownership of the provider.
    auto* cover_provider = new mp3::CoverProvider();
    engine.addImageProvider(QStringLiteral("cover"), cover_provider);
    controller.setCoverProvider(cover_provider);

    engine.rootContext()->setContextProperty(QStringLiteral("player"), &controller);

    // Playlists live in their own object: it answers "what did the user build",
    // the player answers "what is playing".  They meet only when a playlist row
    // is played, and it is handed the player here rather than reaching for a
    // singleton so the split stays visible.
    mp3::PlaylistController playlist_controller;
    playlist_controller.setPlayerController(&controller);
    engine.rootContext()->setContextProperty(QStringLiteral("playlists"),
                                             &playlist_controller);

    // The library answers "what is in the folders the user chose".  It owns the
    // folder tree, the scan lifecycle and the browsing queries; the settings
    // page and the library view are its two clients.  It needs the player to
    // turn a clicked row into a queue.
    mp3::LibraryController library_controller;
    library_controller.setPlayerController(&controller);
    library_controller.start();
    engine.rootContext()->setContextProperty(QStringLiteral("library"),
                                             &library_controller);

    const QUrl url(QStringLiteral("qrc:/qt/qml/MusicPlayer3/qml/Main.qml"));
    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreated, &app,
        [url](QObject* obj, const QUrl& obj_url) {
            if (obj == nullptr && obj_url == url) {
                QCoreApplication::exit(-1);
            }
        },
        Qt::QueuedConnection);
    engine.load(url);

    if (engine.rootObjects().isEmpty()) {
        return -1;
    }

    // Two samples: one after the first paint, one after the user has had time to
    // move around.  A class that keeps growing between them is the leak.
    if (qEnvironmentVariableIsSet("MP3_MEM_REPORT")) {
        QObject* root_object = engine.rootObjects().constFirst();
        QTimer::singleShot(3000, root_object,
                           [root_object] { dump_object_counts(root_object, "after 3s"); });
        QTimer::singleShot(20000, root_object,
                           [root_object] { dump_object_counts(root_object, "after 20s"); });
    }

    // The single-instance guard needs a handle to raise when a later launch asks
    // for it.  Publishing it after load() rather than before keeps the guard
    // from ever holding a half-created window.
    if (auto* root_window = qobject_cast<QWindow*>(engine.rootObjects().constFirst())) {
        mp3::register_main_window(reinterpret_cast<void*>(root_window->winId()));
    }

    return app.exec();
}
