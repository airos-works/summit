pluginManagement {
  repositories {
    google {
      content {
        includeGroupByRegex("androidx.*")
        includeGroupByRegex("com\\.android.*")
        includeGroupByRegex("com\\.google.*")
      }
    }
    mavenCentral()
    gradlePluginPortal()
  }
}

dependencyResolutionManagement {
  repositoriesMode.set(RepositoriesMode.FAIL_ON_PROJECT_REPOS)
  repositories {
    google {
      content {
        includeGroupByRegex("androidx.*")
        includeGroupByRegex("com\\.android.*")
        includeGroupByRegex("com\\.google.*")
      }
    }
    mavenCentral()
  }
}

rootProject.name = "Summit"

// The engine's Android embedding (Igalia's WPE Android "wpeview", LGPL 2.1).
include(":wpeview")
// The browser.
include(":app")

// Standalone, debug-only Credential Manager fixture for a disposable emulator.
if (providers.gradleProperty("summit.passkeyFixture").orNull == "true") {
  include(":passkeyFixture")
  project(":passkeyFixture").projectDir = file("../tests/android-passkeys")
}
