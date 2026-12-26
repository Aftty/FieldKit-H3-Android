# Build FieldKit H3

On Linux x86-64, install Python 3.11+, JDK 21, Kotlin 2.3.10, Android SDK Platform 36, Platform Tools, Build Tools 36.0.0 and NDK r26d (26.3.11579264). Set `JAVA_HOME`, `KOTLIN_HOME` and `ANDROID_HOME`. Put the JDK on `PATH` and set `R8_JAR` to [R8 9.1.31](https://storage.googleapis.com/r8-releases/raw/9.1.31/r8.jar).

The offline Korean patch converter requires a current stable Rust toolchain with Cargo and Android ARM64 support. Install Rust using rustup, then run these commands from the repository root.

```sh
rustup target add aarch64-linux-android
cargo fetch --locked --manifest-path pc/korean/Cargo.toml
python3 tools/build_native.py --no-download
python3 fieldkit_build.py
```

The first APK build fetches pinned Steam dependencies. Use `--offline` for subsequent builds with a populated cache.

The APK and a local test key are written to `fieldkit-out/`. To sign with your own key, set `FIELDKIT_KEYSTORE` and `FIELDKIT_STORE_PASS`. Keep the same key for updates.
