param(
    [string]$Gradle = 'C:/Users/AOC/.gradle/wrapper/dists/gradle-8.12-bin/cetblhg4pflnnks72fxwobvgv/gradle-8.12/bin/gradle.bat'
)
$ErrorActionPreference='Continue'
Set-Location D:/tox/qTox-android
$env:PATH='C:/qtox_Build/android/toolchain/Qt/6.10.1/mingw_64/bin;C:/msys64/ucrt64/bin;'+$env:PATH
$taskPython='C:/Users/AOC/AppData/Local/Programs/Python/Python313/python.exe'
& $taskPython -B -X utf8 tools/workspace_guard.py --purpose build --build-cache C:/qtox_Build/android/client/CMakeCache.txt --require-clean
if($LASTEXITCODE){throw 'Android workspace guard rejected packaging'}
$env:JAVA_HOME='C:/Program Files/Eclipse Adoptium/jdk-21.0.11.10-hotspot'
$env:ANDROID_HOME='C:/qtox_Build/android/toolchain/sdk'
$env:ANDROID_SDK_ROOT=$env:ANDROID_HOME
$env:ANDROID_USER_HOME='C:/qtox_Build/android/toolchain/user'
$env:GRADLE_USER_HOME='C:/qtox_Build/android/gradle'
$env:GRADLE_OPTS='-Dorg.gradle.jvmargs=-Xmx1536m'
$taskLogs='C:/qtox_Build/maintenance/android-apk'
& C:/msys64/ucrt64/bin/cmake.exe --build C:/qtox_Build/android/client --target qtox_prepare_apk_dir --parallel 2 *> "$taskLogs/apk-stage.log"
if($LASTEXITCODE){throw 'Android native staging failed'}
# Seed Qt resource templates before androiddeployqt populates the library lists.
$taskQtTemplates='C:/qtox_Build/android/toolchain/Qt/6.10.1/android_arm64_v8a/src/android/templates/res'
$taskResRoot='C:/qtox_Build/android/client/android-build/res'
foreach($taskQtResource in @('values/libs.xml','xml/qtprovider_paths.xml')) {
    $taskQtSource=Join-Path $taskQtTemplates $taskQtResource
    $taskQtTarget=Join-Path $taskResRoot $taskQtResource
    if(!(Test-Path -LiteralPath $taskQtSource)){throw 'Required Qt Android template missing'}
    New-Item -ItemType Directory -Path ([IO.Path]::GetDirectoryName($taskQtTarget)) -Force | Out-Null
    if(!(Test-Path -LiteralPath $taskQtTarget)){Copy-Item -LiteralPath $taskQtSource -Destination $taskQtTarget -ErrorAction Stop}
}
# Let Qt generate its runtime library lists on clean builds. Its Gradle wrapper
# delegates to the already-installed, offline Gradle distribution.
$taskWrapper='C:/qtox_Build/android/client/android-build/gradlew.bat'
$taskWrapperLines=@('@echo off',('call "'+$Gradle+'" --offline --no-daemon --max-workers=2 "-Pandroid.aapt2FromMavenOverride=C:/qtox_Build/android/toolchain/sdk/build-tools/35.0.0/aapt2.exe" %*'),'exit /b %ERRORLEVEL%')
Set-Content -LiteralPath $taskWrapper -Value $taskWrapperLines -Encoding ASCII
& C:/qtox_Build/android/toolchain/Qt/6.10.1/mingw_64/bin/androiddeployqt.exe --input C:/qtox_Build/android/client/android-qtox-deployment-settings.json --output C:/qtox_Build/android/client/android-build --android-platform android-35 --release --jdk $env:JAVA_HOME *> "$taskLogs/android-deploy.log"
if($LASTEXITCODE){throw 'Android deployment preparation failed'}
$taskQtLibs=Get-Content -LiteralPath 'C:/qtox_Build/android/client/android-build/res/values/libs.xml' -Raw
if($taskQtLibs -notmatch 'Qt6Core_arm64-v8a' -or $taskQtLibs -match '%%INSERT_QT_LIBS%%'){throw 'Qt Android runtime list was not generated'}
if(!(Test-Path -LiteralPath 'C:/qtox_Build/android/client/android-build/libs/arm64-v8a/libQt6Core_arm64-v8a.so')){throw 'Qt Android runtime is missing'}
# --no-build 不同步自定义清单/Java。每次显式覆盖源码模板，保留 Qt 生成的资源。
$taskQr='C:/qtox_Build/android/maven/com/google/zxing/core/3.5.3/core-3.5.3.jar'
if(!(Test-Path -LiteralPath $taskQr) -or (Get-FileHash -LiteralPath $taskQr -Algorithm SHA256).Hash -ne '8d8064c1636fdaef7189dd9055c7d59950a8940a12f2293956446ec3c109fd82'){throw 'Verified ZXing 3.5.3 decoder is required'}
$taskTemplate='D:/tox/qTox-android/platform/android/mobile'
$taskPackage='C:/qtox_Build/android/client/android-build'
# androiddeployqt --no-build does not create gradle.properties in a clean tree.
# Derive the values from this build's deployment settings and source manifest.
$taskDeployment=Get-Content -LiteralPath 'C:/qtox_Build/android/client/android-qtox-deployment-settings.json' -Raw | ConvertFrom-Json
$taskManifest=[xml](Get-Content -LiteralPath ($taskTemplate+'/AndroidManifest.xml') -Raw)
$taskQt=($taskDeployment.qt.'arm64-v8a').Replace('\','/')
$taskGradleProperties=@(
    'qtGradlePluginType=com.android.application',
    ('androidPackageName='+$taskManifest.manifest.package),
    ('androidCompileSdkVersion=android-'+$taskDeployment.'android-target-sdk-version'),
    ('androidBuildToolsVersion='+$taskDeployment.sdkBuildToolsRevision),
    ('androidNdkVersion='+([IO.Path]::GetFileName($taskDeployment.ndk))),
    ('qtAndroidDir='+$taskQt+'/src/android/java'),
    ('qtMinSdkVersion='+$taskDeployment.'android-min-sdk-version'),
    ('qtTargetSdkVersion='+$taskDeployment.'android-target-sdk-version'),
    'qtTargetAbiList=arm64-v8a',
    'android.useAndroidX=true'
)
Set-Content -LiteralPath ($taskPackage+'/gradle.properties') -Value $taskGradleProperties -Encoding ASCII
foreach($taskFile in @('AndroidManifest.xml','build.gradle')) {
    Copy-Item -LiteralPath ($taskTemplate+'/'+$taskFile) -Destination ($taskPackage+'/'+$taskFile) -Force -ErrorAction Stop
}
foreach($taskFolder in @('src','res','assets')) {
    $taskSource=$taskTemplate+'/'+$taskFolder
    if(Test-Path -LiteralPath $taskSource) {
        $taskDestination=$taskPackage+'/'+$taskFolder
        New-Item -ItemType Directory -Path $taskDestination -Force | Out-Null
        foreach($taskChild in Get-ChildItem -LiteralPath $taskSource) {
            Copy-Item -LiteralPath $taskChild.FullName -Destination $taskDestination -Recurse -Force -ErrorAction Stop
        }
    }
}
& $Gradle --offline --no-daemon --max-workers=2 '-Pandroid.aapt2FromMavenOverride=C:/qtox_Build/android/toolchain/sdk/build-tools/35.0.0/aapt2.exe' -p C:/qtox_Build/android/client/android-build assembleRelease *> "$taskLogs/gradle-build.log"
if($LASTEXITCODE){throw 'Android APK build failed'}
Write-Output 'Unsigned APK ready; use sign-package.py with the private signing configuration before delivery.'
