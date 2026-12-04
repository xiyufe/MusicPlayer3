// Root build file.  Nothing is configured here on purpose: every module owns
// its own plugins and dependencies, and a root build file that "helpfully"
// applies something to all projects is the usual source of surprises when a
// second module appears.
//
// Plugin versions are declared once, here, so the app module can apply them
// without repeating a version number.

plugins {
    id("com.android.application") version "9.4.1" apply false
    // AGP 9 compiles Kotlin itself, so there is no `org.jetbrains.kotlin.android`
    // plugin here any more -- applying it is now an error rather than a no-op.
    // The Compose compiler is still a separate plugin, and still needed.
    id("org.jetbrains.kotlin.plugin.compose") version "2.5.0" apply false
}
