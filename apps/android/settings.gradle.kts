// Android front end of MusicPlayer3.
//
// The Gradle build only knows about the Kotlin/Compose shell.  The audio engine
// is the same C++ core the Windows build uses (core/ at the repository root),
// compiled for each Android ABI through CMake -- see app/build.gradle.kts.

pluginManagement {
    repositories {
        google {
            // Restrict this repository to the artifacts that actually live in
            // it.  Without the filter Gradle asks google for every Kotlin and
            // Compose artifact as well, which doubles the number of HTTP
            // requests for a dependency graph this size.
            content {
                includeGroupByRegex("com\\.android.*")
                includeGroupByRegex("com\\.google.*")
                includeGroupByRegex("androidx.*")
            }
        }
        mavenCentral()
        gradlePluginPortal()
    }
}

dependencyResolutionManagement {
    repositoriesMode.set(RepositoriesMode.FAIL_ON_PROJECT_REPOS)
    repositories {
        google()
        mavenCentral()
    }
}

rootProject.name = "MusicPlayer3"
include(":app")
