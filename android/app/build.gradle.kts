plugins { id("com.android.application") }

android {
    namespace = "com.shakahuang.dmc5recomp"
    compileSdk = 35
    ndkVersion = System.getenv("ANDROID_NDK")?.let { file(it).name } ?: "27.2.12479018"
    buildToolsVersion = "35.0.0"
    defaultConfig {
        applicationId = "com.shakahuang.dmc5recomp"
        minSdk = 29
        targetSdk = 35
        val ciRun = System.getenv("GITHUB_RUN_NUMBER")?.toIntOrNull() ?: 0
        versionCode = 1000 + ciRun
        versionName = "0.3.8.$ciRun"
        ndk { abiFilters += "arm64-v8a" }
        val isLazy = System.getenv("DMC5_LAZY_JIT") != "0"
        buildConfigField("boolean", "LAZY_JIT", isLazy.toString())
    }
    buildFeatures { buildConfig = true }
    packaging {
        jniLibs {
            useLegacyPackaging = true
            /* Preserve patchelf-patched .dynstr PT_LOAD alignment on prebuilt Turnip;
             * AGP's llvm-strip shifts .dynstr offset and breaks dlopen on Android 15/16. */
            keepDebugSymbols += "**/libvulkan_turnip.so"
        }
    }
    androidResources {
        noCompress += "bin"
    }
    val ks = System.getenv("DMC5_KEYSTORE")
    signingConfigs {
        if (ks != null) create("own") {
            storeFile = file(ks)
            storePassword = System.getenv("DMC5_KEYSTORE_PASSWORD")
            keyAlias = System.getenv("DMC5_KEY_ALIAS")
            keyPassword = System.getenv("DMC5_KEY_PASSWORD")
        }
    }
    buildTypes {
        getByName("debug") { isDebuggable = true }
        getByName("release") {
            isMinifyEnabled = false
            signingConfig = signingConfigs.getByName(if (ks != null) "own" else "debug")
        }
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}
