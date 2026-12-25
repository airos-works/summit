plugins {
  alias(libs.plugins.android.application)
  alias(libs.plugins.compose.compiler)
}

android {
  namespace = "works.airos.summit"
  compileSdk {
    version = release(37) { minorApiLevel = 1 }
  }
  ndkVersion = "30.0.16248370"

  defaultConfig {
    applicationId = "works.airos.summit"
    // Android 13; targetSdk follows Google Play's requirement
    // (https://developer.android.com/google/play/requirements/target-sdk).
    minSdk = 33
    targetSdk = 36
    // CI numbers each build from its commit (tools/android/ci-build-apk.sh), so a newer
    // published APK installs over an older one; local builds stay 1 / 0.1.0.
    versionCode = providers.environmentVariable("SUMMIT_ANDROID_VERSION_CODE").orNull?.toInt() ?: 1
    versionName = providers.environmentVariable("SUMMIT_ANDROID_VERSION_NAME").orNull ?: "0.1.0"
    externalNativeBuild {
      cmake {
        arguments += listOf("-DANDROID_STL=c++_shared", "-DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON")
      }
    }
  }

  externalNativeBuild {
    cmake {
      path = file("src/main/cpp/CMakeLists.txt")
    }
  }

  buildTypes {
    release {
      isMinifyEnabled = true
      proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "proguard-rules.pro")
    }
    // Only the downloadable APKs can ask Android to install a verified update.
    // The Play bundle stays on release, with no install permission.
    create("sideload") {
      initWith(getByName("release"))
      matchingFallbacks += "release"
    }
  }

  compileOptions {
    sourceCompatibility = JavaVersion.VERSION_17
    targetCompatibility = JavaVersion.VERSION_17
  }

  buildFeatures {
    compose = true
    buildConfig = true
  }

  packaging {
    jniLibs {
      // GStreamer and the engine find their modules on disk.
      useLegacyPackaging = true
      // Summit has 64-bit engines only. Libraries (Compose's graphics-path) also bring 32-bit
      // copies, which would let a 32-bit device install the universal APK (or Play offer the
      // bundle to one) and then fail with no engine for its ABI.
      excludes += listOf("lib/armeabi-v7a/**", "lib/x86/**")
    }
    resources {
      excludes += "/META-INF/{AL2.0,LGPL2.1}"
    }
  }

  // One APK per ABI that has a staged engine (tools/android/stage-engine.py).
  val abis = listOf("arm64-v8a", "x86_64").filter {
    rootProject.file("wpeview/src/main/jniLibs/$it").isDirectory
  }
  splits {
    abi {
      isEnable = true
      reset()
      include(*abis.toTypedArray())
      // Also one APK with every ABI, for the download page: CI asks for it
      // (-Psummit.universalApk=true), local builds skip the extra packaging.
      isUniversalApk = providers.gradleProperty("summit.universalApk").orNull == "true"
    }
  }
}

// Java 17 bytecode, compiled by the JDK that runs Gradle (no toolchain: a
// missing one would be downloaded unverified, #482).
kotlin {
  compilerOptions {
    jvmTarget.set(org.jetbrains.kotlin.gradle.dsl.JvmTarget.JVM_17)
  }
}

// The content blocker's built-in lists, scriptlets and scripts (resources/content-blocker, as air/OS's Summit.rdef
// imports them), as assets under content-blocker/ (ContentBlockerJni.cpp reads them); and link privacy's built-in lists
// (resources/link-privacy) under link-privacy/ (LinkPrivacy.kt).
abstract class ContentBlockerAssets : DefaultTask() {
  @get:InputDirectory abstract val source: DirectoryProperty
  @get:Input abstract val folder: Property<String>
  // Copied whole beside them, when there is one (the blocker's compiled lists, #747).
  @get:Optional @get:InputDirectory @get:PathSensitive(PathSensitivity.RELATIVE) abstract val prepared: DirectoryProperty
  @get:OutputDirectory abstract val output: DirectoryProperty

  @TaskAction
  fun copy() {
    val target = output.get().asFile.resolve(folder.get())
    target.deleteRecursively()
    target.mkdirs()
    source.get().asFile.listFiles { file -> file.extension in setOf("txt", "json", "js", "cnf", "wasm", "pem", "tsv", "bin") || file.name == "LICENSE" }?.forEach {
      it.copyTo(target.resolve(it.name), overwrite = true)
    }
    if (prepared.isPresent) prepared.get().asFile.copyRecursively(target.resolve("Prepared"), overwrite = true)
  }
}

val contentBlockerAssets = tasks.register<ContentBlockerAssets>("contentBlockerAssets") {
  source.set(rootProject.layout.projectDirectory.dir("../resources/content-blocker"))
  folder.set("content-blocker")
  // tools/fetch-prepared-lists.sh; without them the first start compiles the lists.
  rootProject.layout.projectDirectory.dir("../build/prepared-lists").let { if (it.asFile.resolve("settings.json").exists()) prepared.set(it) }
}
val linkPrivacyAssets = tasks.register<ContentBlockerAssets>("linkPrivacyAssets") {
  source.set(rootProject.layout.projectDirectory.dir("../resources/link-privacy"))
  folder.set("link-privacy")
}
val translationAssets = tasks.register<ContentBlockerAssets>("translationAssets") {
  source.set(rootProject.layout.projectDirectory.dir("../resources/translation"))
  folder.set("translation")
}
val bergamotAssets = tasks.register<ContentBlockerAssets>("bergamotAssets") {
  source.set(rootProject.layout.projectDirectory.dir("../resources/translation/bergamot"))
  folder.set("translation/bergamot")
}
// Brave's Request-OTR list (resources/request-otr, MPL-2.0) under request-otr/ (OffTheRecord.kt, #345).
val requestOtrAssets = tasks.register<ContentBlockerAssets>("requestOtrAssets") {
  source.set(rootProject.layout.projectDirectory.dir("../resources/request-otr"))
  folder.set("request-otr")
}
// Kagi's !bangs (resources/bangs, MIT) under bangs/ (SummitCore.useAssets, #624).
val bangsAssets = tasks.register<ContentBlockerAssets>("bangsAssets") {
  source.set(rootProject.layout.projectDirectory.dir("../resources/bangs"))
  folder.set("bangs")
}
// Copy Link with Highlight's script (TextSelection.copyLink, #644).
val textFragmentAssets = tasks.register<ContentBlockerAssets>("textFragmentAssets") {
  source.set(rootProject.layout.projectDirectory.dir("../resources/text-fragment"))
  folder.set("text-fragment")
}
// Reader view's scripts (Reader.kt, #639).
val readerAssets = tasks.register<ContentBlockerAssets>("readerAssets") {
  source.set(rootProject.layout.projectDirectory.dir("../resources/reader"))
  folder.set("reader")
}
// Certificate Transparency log list and Mozilla TLS trust anchors (resources/ct, #408)
// (CertificateTransparency.kt copies it where the network process reads it).
val ctAssets = tasks.register<ContentBlockerAssets>("ctAssets") {
  source.set(rootProject.layout.projectDirectory.dir("../resources/ct"))
  folder.set("ct")
}
// Sites that ask for https only (resources/hsts), under hsts/ (NetworkProcessService unpacks them).
val hstsAssets = tasks.register<ContentBlockerAssets>("hstsAssets") {
  source.set(rootProject.layout.projectDirectory.dir("../resources/hsts"))
  folder.set("hsts")
}

androidComponents {
  onVariants { variant ->
    // APKs generated by Play need the same nativeLibraryDir as our direct APKs.
    variant.packaging.jniLibs.useLegacyPackagingFromBundle.set(true)
    variant.sources.assets?.addGeneratedSourceDirectory(contentBlockerAssets, ContentBlockerAssets::output)
    variant.sources.assets?.addGeneratedSourceDirectory(linkPrivacyAssets, ContentBlockerAssets::output)
    variant.sources.assets?.addGeneratedSourceDirectory(translationAssets, ContentBlockerAssets::output)
    variant.sources.assets?.addGeneratedSourceDirectory(bergamotAssets, ContentBlockerAssets::output)
    variant.sources.assets?.addGeneratedSourceDirectory(requestOtrAssets, ContentBlockerAssets::output)
    variant.sources.assets?.addGeneratedSourceDirectory(ctAssets, ContentBlockerAssets::output)
    variant.sources.assets?.addGeneratedSourceDirectory(hstsAssets, ContentBlockerAssets::output)
    variant.sources.assets?.addGeneratedSourceDirectory(bangsAssets, ContentBlockerAssets::output)
    variant.sources.assets?.addGeneratedSourceDirectory(textFragmentAssets, ContentBlockerAssets::output)
    variant.sources.assets?.addGeneratedSourceDirectory(readerAssets, ContentBlockerAssets::output)
  }
}

dependencies {
  implementation(project(":wpeview"))

  val composeBom = platform(libs.androidx.compose.bom)
  implementation(composeBom)
  implementation(libs.androidx.core.ktx)
  implementation(libs.androidx.credentials)
  // Credential Manager's biometric dependency otherwise selects Fragment
  // 1.2.5, which predates Activity's result and permission contracts.
  implementation(libs.androidx.fragment)
  implementation(libs.androidx.activity.compose)
  implementation(libs.androidx.lifecycle.runtime.ktx)
  implementation(libs.androidx.lifecycle.runtime.compose)
  implementation(libs.androidx.lifecycle.process)
  implementation(libs.androidx.compose.ui)
  implementation(libs.androidx.compose.material3)
  implementation(libs.androidx.compose.ui.tooling.preview)
  implementation(libs.androidx.window)
  implementation(libs.kotlinx.coroutines.android)
  debugImplementation(libs.androidx.compose.ui.tooling)

  testImplementation(libs.junit)
  androidTestImplementation(composeBom)
  androidTestImplementation(libs.androidx.test.ext.junit)
  androidTestImplementation(libs.androidx.test.runner)
  androidTestImplementation(libs.androidx.compose.ui.test.junit4)
  debugImplementation(libs.androidx.compose.ui.test.manifest)
}
