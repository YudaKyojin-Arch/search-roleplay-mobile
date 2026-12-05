# SearchRP Client (Android)

Android client & launcher untuk server **Search Roleplay** (`104.234.180.159:7777`, package `com.searchroleplay.mobile`).

## Ringkasan
- Base native GTA SA 2.10 (`armeabi-v7a` + `arm64-v8a`, minSdk 24) dengan dukungan SA-MP 0.3.DL custom models.
- Launcher bawaan dengan status server UDP, deteksi password server, pengaturan `SAMP/settings.ini`, dan bahasa EN/ID.
- Unduhan data GTA SA 2.10 dan sinkronisasi cache model 0.3.DL langsung ke `Android/data/com.searchroleplay.mobile/files/`.
- Auto-update APK dan konfigurasi remote lewat [manifest_mobile.json](manifest_mobile.json).

## Build
Build release dijalankan lewat GitHub Actions (`.github/workflows/build-apk.yml`) setiap push ke `main` atau tag `v*`, atau lokal dengan Android SDK 34 + NDK 26.2 + JDK 17:

```bash
./gradlew assembleRelease
```

Untuk rilis baru dengan auto-update:
1. Perbarui `versionCode` / `versionName` di `app/build.gradle` dan versi di `manifest_mobile.json`.
2. Push tag (misalnya `git tag v1.0.20 && git push origin v1.0.20`).
