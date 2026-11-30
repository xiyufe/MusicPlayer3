# Core tests.  Plain executables registered with CTest -- no test framework
# dependency, because the core is meant to build on a bare toolchain.

add_executable(mp3_smoke_test smoke_test.cpp)
target_link_libraries(mp3_smoke_test PRIVATE mp3_core)
target_compile_options(mp3_smoke_test PRIVATE ${MP3_WARNING_FLAGS})

add_test(NAME core.smoke COMMAND mp3_smoke_test)

# The null-output test renders for ~300 ms of wall clock; give it room on a
# loaded CI machine without hiding a genuine hang.
set_tests_properties(core.smoke PROPERTIES TIMEOUT 60)

# Decoder backend.  Compiles to a "skipped" exit when no backend is wired in,
# so the suite stays green on a bare toolchain.
add_executable(mp3_decoder_test decoder_test.cpp)
target_link_libraries(mp3_decoder_test PRIVATE mp3_core)
target_compile_options(mp3_decoder_test PRIVATE ${MP3_WARNING_FLAGS})
add_test(NAME core.decoder COMMAND mp3_decoder_test)
set_tests_properties(core.decoder PROPERTIES TIMEOUT 120)

# The decoder test writes its fixture into the working directory; keep that out
# of the source tree regardless of who invokes ctest.
set_tests_properties(core.decoder PROPERTIES
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

# Audio output backend.  Every device-dependent assertion is skipped with a
# printed reason when the machine has no sound card, so this is safe to run
# anywhere; a real device is only ever opened at its own native format and the
# render callback writes silence, so the test makes no noise.
add_executable(mp3_output_test output_test.cpp)
target_link_libraries(mp3_output_test PRIVATE mp3_core)
target_compile_options(mp3_output_test PRIVATE ${MP3_WARNING_FLAGS})
add_test(NAME core.output COMMAND mp3_output_test)

# Opening and flushing a real device involves driver round trips; a few seconds
# of headroom is plenty and still catches a hang.
set_tests_properties(core.output PROPERTIES TIMEOUT 90)

# Metadata reader.  Skips itself when TagLib is absent; the two real files in
# test_music/ are optional too, so the suite passes on a machine without the
# sample set.
add_executable(mp3_metadata_test metadata_test.cpp)
target_link_libraries(mp3_metadata_test PRIVATE mp3_core)
target_compile_options(mp3_metadata_test PRIVATE ${MP3_WARNING_FLAGS})
add_test(NAME core.metadata COMMAND mp3_metadata_test)
set_tests_properties(core.metadata PROPERTIES TIMEOUT 60)

# Fixtures are written into the working directory (a temp folder inside the
# build tree), never into the source tree.  The sample path is absolute so the
# test finds test_music/ no matter where ctest is invoked from.
set_tests_properties(core.metadata PROPERTIES
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_definitions(mp3_metadata_test PRIVATE
    MP3_TEST_MUSIC_DIR="${PROJECT_SOURCE_DIR}/test_music")

# Gain / gain ramp.  Pure arithmetic on a buffer, so no device and no audio file
# is needed; it is here because the volume slider is the one place where an
# off-by-one is inaudible to a casual listener but corrupts a decoder test.
add_executable(mp3_gain_test gain_test.cpp)
target_link_libraries(mp3_gain_test PRIVATE mp3_core)
target_compile_options(mp3_gain_test PRIVATE ${MP3_WARNING_FLAGS})
add_test(NAME core.gain COMMAND mp3_gain_test)
set_tests_properties(core.gain PROPERTIES TIMEOUT 30)

# Play queue.  Pure bookkeeping -- no decoder, no device, no files.  The cases
# that matter are the ones a two-track demo hides: shuffle has to be a saved
# order (previous() then retraces what you heard) and repeat-one must not eat an
# explicit "next" press.
add_executable(mp3_play_queue_test play_queue_test.cpp)
target_link_libraries(mp3_play_queue_test PRIVATE mp3_core)
target_compile_options(mp3_play_queue_test PRIVATE ${MP3_WARNING_FLAGS})
add_test(NAME core.queue COMMAND mp3_play_queue_test)
set_tests_properties(core.queue PROPERTIES TIMEOUT 30)

# Playback timing.  The only test that compares wall clock against content
# length, and therefore the only one that can catch a lost or duplicated slice
# of the stream.  It plays a one second file through the real device at a very
# low volume and skips itself when no device exists.
add_executable(mp3_playback_test playback_test.cpp)
target_link_libraries(mp3_playback_test PRIVATE mp3_core)
target_compile_options(mp3_playback_test PRIVATE ${MP3_WARNING_FLAGS})
add_test(NAME core.playback COMMAND mp3_playback_test)
set_tests_properties(core.playback PROPERTIES TIMEOUT 90)
set_tests_properties(core.playback PROPERTIES
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

# Playlist storage.  Runs against a real SQLite file in the build tree: nothing
# is faked behind the interface, and a fake would only prove the fake works.
# The interesting cases are ordering across a reopen, the renumber path that a
# closed order_key gap forces, and the cascade on delete.
add_executable(mp3_playlist_test playlist_test.cpp)
target_link_libraries(mp3_playlist_test PRIVATE mp3_core)
target_compile_options(mp3_playlist_test PRIVATE ${MP3_WARNING_FLAGS})
add_test(NAME core.playlist COMMAND mp3_playlist_test)
set_tests_properties(core.playlist PROPERTIES TIMEOUT 60)
set_tests_properties(core.playlist PROPERTIES
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

# Play queue storage.  Also a real SQLite file, because the queue is saved by
# rewriting it wholesale and the bug that hides in a happy path is the previous
# contents surviving the rewrite.  The entry uid matters more than it looks: it
# is how "which entry was playing" is expressed, and an index would point at a
# different song as soon as anything before it was removed.
add_executable(mp3_play_queue_store_test play_queue_store_test.cpp)
target_link_libraries(mp3_play_queue_store_test PRIVATE mp3_core)
target_compile_options(mp3_play_queue_store_test PRIVATE ${MP3_WARNING_FLAGS})
# The migration case builds an old-shaped database with raw SQL, so the test
# needs the SQLite headers and library that mp3_core keeps to itself.  core/
# already found it; the variable is not inherited across sibling directories, so
# look it up again rather than plumbing a cache variable through.
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(TEST_SQLITE3 QUIET IMPORTED_TARGET sqlite3)
    if(TEST_SQLITE3_FOUND)
        target_link_libraries(mp3_play_queue_store_test PRIVATE PkgConfig::TEST_SQLITE3)
    endif()
endif()
add_test(NAME core.queue_store COMMAND mp3_play_queue_store_test)
set_tests_properties(core.queue_store PROPERTIES TIMEOUT 60)
set_tests_properties(core.queue_store PROPERTIES
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

# Derived keys and the content fingerprint.  These values are a contract, not an
# implementation detail: if normalize_name() changes its mind about an artist,
# existing play counts stop lining up with the rows they were counted against.
# The fingerprint half checks the other promise -- re-tagging a file must not
# make it look like a different track -- by building container-shaped fixtures
# whose metadata area changes while the audio bytes do not.
add_executable(mp3_text_test text_test.cpp)
target_link_libraries(mp3_text_test PRIVATE mp3_core)
target_compile_options(mp3_text_test PRIVATE ${MP3_WARNING_FLAGS})
# sha256.h is a private core header; the known-answer vectors live in the test.
target_include_directories(mp3_text_test PRIVATE
    "${PROJECT_SOURCE_DIR}/core/src")
add_test(NAME core.text COMMAND mp3_text_test)
set_tests_properties(core.text PROPERTIES TIMEOUT 60)
set_tests_properties(core.text PROPERTIES
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

# Media library registration.  Real SQLite file, real fixture files: the
# fingerprint is the library's primary key, so a test that stubs it would be
# testing nothing.  The cases that matter are "same path twice", "same content
# under two paths" (one track) and "different content" (two tracks) -- the
# three ways a library can get the track count wrong.
add_executable(mp3_library_test library_test.cpp)
target_link_libraries(mp3_library_test PRIVATE mp3_core)
target_compile_options(mp3_library_test PRIVATE ${MP3_WARNING_FLAGS})
add_test(NAME core.library COMMAND mp3_library_test)
set_tests_properties(core.library PROPERTIES TIMEOUT 120)
set_tests_properties(core.library PROPERTIES
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

# Folder selection, settings and the directory scanner.  Also a real database
# and a real directory tree: every interesting failure here is a disagreement
# between the database and the filesystem, which a stub cannot reproduce.
# The cases are chosen for what a happy path would hide -- a second scan that
# changes nothing, a rename that keeps its track id, an unchecked subtree that
# is not walked, and a deleted file that keeps its row.
add_executable(mp3_library_scanner_test library_scanner_test.cpp)
target_link_libraries(mp3_library_scanner_test PRIVATE mp3_core)
target_compile_options(mp3_library_scanner_test PRIVATE ${MP3_WARNING_FLAGS})
add_test(NAME core.library_scanner COMMAND mp3_library_scanner_test)
set_tests_properties(core.library_scanner PROPERTIES TIMEOUT 120)
set_tests_properties(core.library_scanner PROPERTIES
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

# Play statistics.  Real SQLite file: the interesting behaviour lives in SQL --
# the v_stats view, the additive per-device rows, and the local_day() function
# registered on the connection -- so a stubbed store would test nothing.  The
# cases are the ones a happy path hides: a threshold changed after the fact, a
# hidden work that comes back with only its new plays, and history rows deleted
# without shrinking the totals.
add_executable(mp3_play_stats_test play_stats_test.cpp)
target_link_libraries(mp3_play_stats_test PRIVATE mp3_core)
target_compile_options(mp3_play_stats_test PRIVATE ${MP3_WARNING_FLAGS})
add_test(NAME core.play_stats COMMAND mp3_play_stats_test)
set_tests_properties(core.play_stats PROPERTIES TIMEOUT 60)
set_tests_properties(core.play_stats PROPERTIES
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
