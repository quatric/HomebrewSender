plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
    id("org.jetbrains.kotlin.plugin.compose")
}

// Set by the release workflow from the tag (1.2.3); local builds are 1.0.
val releaseVersion: String? = System.getenv("VERSION")
// The release signing key, which only CI and the maintainer have.
val keystorePath: String? = System.getenv("ANDROID_KEYSTORE_FILE")

android {
    namespace = "com.quatricsoftware.homebrewsender"
    compileSdk = 35

    defaultConfig {
        applicationId = "com.quatricsoftware.homebrewsender"
        minSdk = 24
        targetSdk = 35
        // 1.2.3 -> 10203, so each release installs over the one before.
        versionCode = releaseVersion?.split(".")?.fold(0) { code, part -> code * 100 + part.toInt() } ?: 1
        versionName = releaseVersion ?: "1.0"
    }

    signingConfigs {
        if (keystorePath != null) {
            create("release") {
                storeFile = file(keystorePath)
                storePassword = System.getenv("ANDROID_KEYSTORE_PASSWORD")
                keyAlias = "homebrewsender"
                keyPassword = System.getenv("ANDROID_KEYSTORE_PASSWORD")
            }
        }
    }

    buildTypes {
        debug {
            // Only the released app reports crashes, not test runs.
            manifestPlaceholders["sentryEnabled"] = "false"
        }
        release {
            manifestPlaceholders["sentryEnabled"] = "true"
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "proguard-rules.pro")
            // Without the release key (forks, local builds) the debug key still gives an installable APK.
            signingConfig = signingConfigs.findByName("release") ?: signingConfigs.getByName("debug")
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions {
        jvmTarget = "17"
    }
    buildFeatures {
        compose = true
    }
}

dependencies {
    val composeBom = platform("androidx.compose:compose-bom:2024.12.01")
    implementation(composeBom)
    implementation("androidx.core:core-ktx:1.15.0")
    implementation("androidx.activity:activity-compose:1.9.3")
    implementation("androidx.lifecycle:lifecycle-viewmodel-compose:2.8.7")
    implementation("androidx.lifecycle:lifecycle-runtime-compose:2.8.7")
    implementation("androidx.compose.ui:ui")
    implementation("androidx.compose.material3:material3")
    implementation("androidx.compose.material:material-icons-core")
    implementation("org.jetbrains.kotlinx:kotlinx-coroutines-android:1.9.0")
    implementation("io.sentry:sentry-android:8.68.0")
    testImplementation("junit:junit:4.13.2")
}
