# MusicPlayer3 -- Windows desktop front end.
#
# QML on top of the pure C++ core.  The core knows nothing about Qt: this
# directory is thin on purpose, and everything it does with the player goes
# through a single PlayerController object exposed to QML as `player`.

set(MP3_WINDOWS_QML_DIR "${CMAKE_CURRENT_SOURCE_DIR}/qml")

# Qt 6.5 changed the default qrc prefix for QML modules; state the policy
# explicitly so the build does not warn and does not depend on defaults.
qt_policy(SET QTP0001 NEW)
# The .qml files live in a subdirectory, so Qt wants an explicit qmldir there.
# NEW makes CMake generate them instead of asking us to hand-write them.
qt_policy(SET QTP0004 NEW)

# Enables moc for the Q_OBJECT classes below.  PlayerController is exposed to
# QML as a context property rather than as a registered QML type, so it does not
# need to be listed in the qml module -- only moc'd.
set(CMAKE_AUTOMOC ON)

qt_add_executable(mp3_windows_app
    main.cpp
    single_instance.cpp
    single_instance.h
    app_storage.cpp
    app_storage.h
    player_controller.cpp
    player_controller.h
    queue_model.cpp
    queue_model.h
    cover_provider.cpp
    cover_provider.h
    playlist_controller.cpp
    playlist_controller.h
    library_controller.cpp
    library_controller.h
)

# Theme.qml is the design-token layer and is declared `pragma Singleton`, so it
# has to be registered as a singleton rather than as a plain type -- otherwise
# the module exports both a singleton and a creatable type of the same name and
# the QML engine refuses to resolve it.  This property has to be set BEFORE
# qt_add_qml_module runs: the module reads it while generating the qmldir, and
# setting it afterwards produces a plain `Theme 1.0` line instead of
# `singleton Theme 1.0` with no warning.
set_source_files_properties(qml/Theme.qml
    PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_qml_module(mp3_windows_app
    URI MusicPlayer3
    VERSION 1.0
    QML_FILES
        qml/LibraryNav.qml
        qml/GroupTree.qml
        qml/FolderHierarchy.qml
        qml/RecentPlays.qml
        qml/StatsPage.qml
        qml/Main.qml
        qml/NowPlayingBar.qml
        qml/TrackTable.qml
        qml/PlaylistPanel.qml
        qml/QueuePanel.qml
        qml/SeekSlider.qml
        qml/SettingsPage.qml
        qml/SettingsRow.qml
        qml/Theme.qml
)

target_link_libraries(mp3_windows_app PRIVATE
    MusicPlayer3::core
    Qt6::Quick
    Qt6::QuickControls2
    Qt6::QuickDialogs2
    Qt6::Gui
)

target_compile_options(mp3_windows_app PRIVATE ${MP3_WARNING_FLAGS})

# Qt's headers are included as SYSTEM (Qt6 sets that up itself), which silences
# diagnostics raised in the header directly -- but GCC still reports the ones it
# finds after inlining into the generated QML cache loader
# (qhash.h::valueImpl on a null `d`).  That file is machine-generated from our
# QML, so there is nothing for us to fix in it; disable the single check for it
# rather than for the whole target.
set_source_files_properties(
    "${CMAKE_CURRENT_BINARY_DIR}/.rcc/qmlcache/mp3_windows_app_qmlcache_loader.cpp"
    PROPERTIES COMPILE_OPTIONS "-Wno-null-dereference")

# The QML module is compiled into the binary (qrc), so there is nothing to
# install beside the executable for a self-contained build.
set_target_properties(mp3_windows_app PROPERTIES
    WIN32_EXECUTABLE FALSE
    MACOSX_BUNDLE FALSE
)
