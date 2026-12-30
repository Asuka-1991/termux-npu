# Gradle build script executed directly with local gradle 8.9 (no wrapper).
# Usage: .\build_apk.ps1 [-Install]
param([switch]$Install)
$env:JAVA_HOME = "D:\Development\JDK\jdk-17.0.21+9"
$env:ANDROID_HOME = "$env:LOCALAPPDATA\Android\Sdk"
$env:PATH = "$env:JAVA_HOME\bin;$env:PATH"
$gradle = "C:\Users\zhou\.gradle\wrapper\dists\gradle-8.9-bin\90cnw93cvbtalezasaz0blq0a\gradle-8.9\bin\gradle.bat"
$adb = "$env:LOCALAPPDATA\Android\Sdk\platform-tools\adb.exe"

Set-Location $PSScriptRoot
& $gradle assembleDebug --no-daemon -q
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$apk = "app\build\outputs\apk\debug\app-debug.apk"
if (Test-Path $apk) {
    Write-Host "APK built: $apk ($([math]::Round((Get-Item $apk).Length/1MB,1)) MB)"
    $check = Join-Path $PSScriptRoot "..\tools\check_16kb_apk.py"
    if (Test-Path $check) {
        python $check $apk
        if ($LASTEXITCODE -ne 0) {
            Write-Error "APK contains native libraries that are not 16 KB page-size aligned."
            exit $LASTEXITCODE
        }
    }
    if ($Install) {
        & $adb install -r $apk
    }
}
