plugins {
  alias(libs.plugins.android.application)
}

android {
  namespace = "works.airos.summit.passkeytest"
  compileSdk {
    version = release(37) { minorApiLevel = 1 }
  }
  defaultConfig {
    minSdk = 34
    targetSdk = 36
  }
}

androidComponents {
  beforeVariants(selector().withBuildType("release")) { it.enable = false }
}

dependencies {
  // Match the browser's verified AndroidX versions.
  implementation(platform(libs.androidx.compose.bom))
  implementation("androidx.activity:activity:${libs.versions.androidxActivity.get()}")
  implementation("androidx.collection:collection:1.6.0")
  implementation("androidx.savedstate:savedstate:1.5.0")
  implementation(libs.androidx.annotation)
  implementation(libs.androidx.core.ktx)
  implementation(libs.androidx.credentials)
  implementation(libs.androidx.fragment)
  implementation(libs.androidx.lifecycle.process)
  implementation(libs.androidx.lifecycle.runtime.ktx)
  implementation(libs.kotlinx.coroutines.android)
}
