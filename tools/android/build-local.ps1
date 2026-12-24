$ErrorActionPreference='Continue'
Set-Location D:/tox/qTox-android
& C:/Users/AOC/AppData/Local/Programs/Python/Python313/python.exe -B -X utf8 tools/workspace_guard.py --purpose feature --require-clean
if($LASTEXITCODE){throw 'Android source identity rejected'}
$env:PATH='C:/qtox_Build/android/toolchain/Qt/6.10.1/mingw_64/bin;C:/msys64/ucrt64/bin;'+$env:PATH
$env:ANDROID_SDK_ROOT='C:/qtox_Build/android/toolchain/sdk'
$env:ANDROID_HOME=$env:ANDROID_SDK_ROOT
$env:ANDROID_NDK_ROOT=$env:ANDROID_SDK_ROOT+'/ndk/27.2.12479018'
$env:ANDROID_USER_HOME='C:/qtox_Build/android/toolchain/user'
$env:GRADLE_USER_HOME='C:/qtox_Build/android/gradle'
$env:PKG_CONFIG_LIBDIR='C:/qtox_Build/android/toxcore-install/lib/pkgconfig'
$env:PKG_CONFIG_PATH=$env:PKG_CONFIG_LIBDIR
$taskLogs='C:/qtox_Build/maintenance/android-apk'
$taskNdkToolchain=$env:ANDROID_NDK_ROOT+'/build/cmake/android.toolchain.cmake'
$taskCmake=@('-G','Ninja','-DCMAKE_BUILD_TYPE=Release',('-DCMAKE_TOOLCHAIN_FILE='+$taskNdkToolchain),'-DANDROID_ABI=arm64-v8a','-DANDROID_PLATFORM=android-29','-DCMAKE_POSITION_INDEPENDENT_CODE=ON','-DCMAKE_INSTALL_PREFIX=C:/qtox_Build/android/toxcore-install','-DCMAKE_INSTALL_LIBDIR=lib','-DCMAKE_PREFIX_PATH=C:/qtox_Build/android/toxcore-install','-DPKG_CONFIG_EXECUTABLE=C:/msys64/ucrt64/bin/pkgconf.exe','-DENABLE_SHARED=OFF','-DENABLE_STATIC=ON','-DBUILD_TOXAV=ON','-DMUST_BUILD_TOXAV=ON','-DUNITTEST=OFF','-DDHT_BOOTSTRAP=OFF','-DBOOTSTRAP_DAEMON=OFF')
& cmake -S _build-deps/toxcore-src -B C:/qtox_Build/android/toxcore-build @taskCmake *> "$taskLogs/core-configure.log"
if($LASTEXITCODE){throw 'Android core configure failed'}
& cmake --build C:/qtox_Build/android/toxcore-build --parallel 2 *> "$taskLogs/core-build.log"
if($LASTEXITCODE){throw 'Android core build failed'}
& cmake --install C:/qtox_Build/android/toxcore-build *> "$taskLogs/core-install.log"
if($LASTEXITCODE){throw 'Android core install failed'}
$taskBuildId=Get-Date -Format yyyyMMddHHmmss
& cmake -S . -B C:/qtox_Build/android/client -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=C:/qtox_Build/android/toolchain/Qt/6.10.1/android_arm64_v8a/lib/cmake/Qt6/qt.toolchain.cmake -DQT_HOST_PATH=C:/qtox_Build/android/toolchain/Qt/6.10.1/mingw_64 -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 ("-DANDROID_SDK_ROOT="+$env:ANDROID_SDK_ROOT) ("-DANDROID_NDK_ROOT="+$env:ANDROID_NDK_ROOT) ("-DQT_CHAINLOAD_TOOLCHAIN_FILE="+$taskNdkToolchain) -DQTOX_TOXCORE_PREFIX=C:/qtox_Build/android/toxcore-install -DOPENSSL_ROOT_DIR=C:/qtox_Build/android/toxcore-install -DOPENSSL_INCLUDE_DIR=C:/qtox_Build/android/toxcore-install/include -DOPENSSL_CRYPTO_LIBRARY=C:/qtox_Build/android/toxcore-install/lib/libcrypto.a -DOPENSSL_SSL_LIBRARY=C:/qtox_Build/android/toxcore-install/lib/libssl.a -DPKG_CONFIG_EXECUTABLE=C:/msys64/ucrt64/bin/pkgconf.exe -DBUILD_TESTING=OFF -DSPELL_CHECK=OFF -DPLATFORM_EXTENSIONS=OFF -DSMILEYS=ON ("-DQTOX_BUILD_ID="+$taskBuildId) *> "$taskLogs/client-configure.log"
if($LASTEXITCODE){throw 'Android client configure failed'}
& C:/Users/AOC/AppData/Local/Programs/Python/Python313/python.exe -B -X utf8 tools/android/verify-resource-map.py res.qrc C:/qtox_Build/android/client/android-res.qrc
if($LASTEXITCODE){throw 'Android resource identities changed'}
& C:/Users/AOC/AppData/Local/Programs/Python/Python313/python.exe -B -X utf8 tools/workspace_guard.py --purpose build --build-cache C:/qtox_Build/android/client/CMakeCache.txt --require-clean
if($LASTEXITCODE){throw 'Android build identity rejected'}
& cmake --build C:/qtox_Build/android/client --target qtox --parallel 2 *> "$taskLogs/client-build.log"
if($LASTEXITCODE){throw 'Android client build failed'}
Write-Output 'Android client compiled successfully'
