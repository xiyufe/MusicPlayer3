plugins {
    id("com.android.application")
    // No `org.jetbrains.kotlin.android`: AGP 9 has Kotlin support built in and
    // rejects the old plugin outright.  The Compose compiler plugin remains.
    id("org.jetbrains.kotlin.plugin.compose")
}

android {
    namespace = "com.musicplayer3"

    // androidx.core 1.19 and compose-ui 1.13 both require 37.1, so the minor
    // version has to be named: a bare 37 resolves to 37.0 and fails the
    // dependency check.  targetSdk stays at 36 -- compiling against newer APIs is
    // separate from opting in to their runtime behaviour, and 36 is the last
    // release whose edge-to-edge rules this UI was written against.
    compileSdk = 37
    compileSdkMinor = 2

    defaultConfig {
        applicationId = "com.musicplayer3"
        // 26 is AAudio's floor (Android 8.0) and the oldest version the audio
        // path in docs/Architecture.md commits to supporting.
        minSdk = 26
        targetSdk = 36
        versionCode = 1
        versionName = "0.1.0"

        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"

        // arm64 only.  The vendored FFmpeg is an arm64 cross build, so an
        // x86_64 slice could not link against it; adding one would mean a second
        // FFmpeg build for an emulator this project does not use for testing.
        // 32-bit ARM is out for the older reason: it would double native build
        // time for devices that cannot run the Compose UI comfortably anyway.
        ndk {
            abiFilters += listOf("arm64-v8a")
        }

        // The FFmpeg shared objects are prebuilt, not produced by CMake, so they
        // are packaged the way any other prebuilt jniLib is: a source directory
        // shaped like jniLibs/<abi>/*.so.  The vendored tree is already in that
        // shape, which is also what core/CMakeLists.txt links against.
        // rootProject.projectDir is apps/android, so the repository root is two
        // levels up, not one.
        sourceSets["main"].jniLibs.srcDir(
            rootProject.file("../../third_party/ffmpeg-audio/android-arm64/lib"),
        )

        externalNativeBuild {
            cmake {
                // The core is C++20 and uses std::chrono's time zone database,
                // which needs libc++ with the platform's tzdata.  Android's
                // default stdlib is already libc++, so only the standard has to
                // be stated.
                cppFlags += listOf("-std=c++20")
                arguments += listOf(
                    "-DCMAKE_BUILD_TYPE=Release",
                    // The tests and the desktop front end have no business in an
                    // APK; they would also fail to link, having no Qt and no
                    // gtest.
                    "-DMP3_BUILD_TESTS=OFF",
                    "-DMP3_BUILD_WINDOWS_APP=OFF",
                    // Vendored arm64 FFmpeg.  Same switch the desktop build uses
                    // for its win64 copy, so both read the same feature set out
                    // of the same configure options (see
                    // D:/Existent/DSH_TOOL/build-ffmpeg-android.sh).
                    "-DMP3_FFMPEG_ROOT=${rootProject.projectDir}/../../third_party/" +
                        "ffmpeg-audio/android-arm64",
                )
            }
        }
    }

    externalNativeBuild {
        cmake {
            // The CMakeLists.txt here is a thin wrapper: it points at the same
            // core/ directory the desktop build uses, so there is exactly one
            // copy of the engine source in the tree.
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.24.0+"
        }
    }

    buildTypes {
        debug {
            isMinifyEnabled = false
            // Native crash stack traces need symbols, but putting them in the
            // APK costs 6.7 MB on this module (7.8 MB -> 1.2 MB stripped) and
            // the `packaging.jniLibs.keepDebugSymbols` that used to do it was
            // applied to every build type, not just this one.  AGP's own
            // mechanism is a separate symbols zip, which is what a crash
            // reporter consumes anyway.
            ndk {
                debugSymbolLevel = "FULL"
            }
        }
        release {
            isMinifyEnabled = false
            // Symbols go to app-release-unsigned-symbols.zip, not into the
            // APK.  See the note in the debug block: keeping them inline was
            // 6.7 MB of the 20 MB budget (docs/Dependencise.md 6).
            ndk {
                debugSymbolLevel = "FULL"
            }
            proguardFiles(
                getDefaultProguardFile("proguard-android-optimize.txt"),
                "proguard-rules.pro",
            )
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    kotlin {
        compilerOptions {
            jvmTarget.set(org.jetbrains.kotlin.gradle.dsl.JvmTarget.JVM_17)
        }
    }

    buildFeatures {
        compose = true
    }

    packaging {
        resources {
            excludes += "/META-INF/{AL2.0,LGPL2.1}"
        }
    }
}

dependencies {
    // Compose BOM pins every androidx.compose.* artifact to one consistent set,
    // so the individual dependencies below carry no version.
    val composeBom = platform("androidx.compose:compose-bom:2026.12.00")
    implementation(composeBom)

    implementation("androidx.core:core-ktx:1.19.1")
    implementation("androidx.lifecycle:lifecycle-runtime-ktx:2.11.1")
    // viewModel() inside a composable lives here, not in lifecycle-runtime.
    implementation("androidx.lifecycle:lifecycle-viewmodel-compose:2.11.1")
    implementation("androidx.activity:activity-compose:1.13.0")

    implementation("androidx.compose.ui:ui")
    implementation("androidx.compose.ui:ui-graphics")
    implementation("androidx.compose.ui:ui-tooling-preview")
    implementation("androidx.compose.material3:material3")
    implementation("androidx.compose.material:material-icons-core")

    // Media session, notification, lock screen, headset buttons.  The engine
    // stays the C++ core: Media3 only learns about playback through the
    // SimpleBasePlayer implementation in PlaybackService, which forwards
    // play/pause/seek to NativePlayer.  What it buys is everything around that
    // -- the media notification, the lock screen scrubber, bluetooth AVRCP,
    // pausing when the headset is unplugged, and the foreground service that
    // keeps the process alive with the screen off.  Writing that by hand is
    // several hundred lines of MediaSessionCompat plus a pile of SDK-level
    // branches; this is the one place where not reinventing the wheel is worth
    // a dependency (docs/Dependencise.md 3.2).
    implementation("androidx.media3:media3-session:1.11.1")

    debugImplementation("androidx.compose.ui:ui-tooling")
}
