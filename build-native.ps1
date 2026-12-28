param([switch]$Test, [string]$OutDir)
$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not $outDir) { $outDir = Join-Path $root "bin\native" }
$outDir = [IO.Path]::GetFullPath($outDir)
$exe = Join-Path $outDir "MouseLogiNative.exe"
$probeExe = Join-Path $outDir "MouseLogiProbe.exe"
$hidProbeExe = Join-Path $outDir "MouseLogiHidProbe.exe"
$sampleConfig = Join-Path $root "config.ini.sample"
$runtimeConfig = Join-Path $outDir "config.ini"

New-Item -ItemType Directory -Force -Path $outDir | Out-Null

$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
$installPath = $null
if (Test-Path $vswhere) {
    $installPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
}

if (-not $installPath) {
    $candidates = @(
        "C:\Program Files\Microsoft Visual Studio\2022\Community",
        "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools"
    )
    $installPath = $candidates | Where-Object { Test-Path (Join-Path $_ "VC\Auxiliary\Build\vcvars64.bat") } | Select-Object -First 1
}

if (-not $installPath) {
    throw "Could not find Visual Studio C++ Build Tools."
}

$vcvars = Join-Path $installPath "VC\Auxiliary\Build\vcvars64.bat"
if (-not (Test-Path $vcvars)) {
    throw "Could not find vcvars64.bat under $installPath."
}

$cmd = Join-Path $env:TEMP ("build-mouselogi-native-{0}.cmd" -f ([Guid]::NewGuid().ToString("N")))
$env:ML_VCVARS = $vcvars
$env:ML_ROOT = $root
$env:ML_OUT = $outDir
$env:ML_TEST = if ($Test) { "1" } else { "0" }
@"
@echo off
setlocal
call "%ML_VCVARS%" >nul
if errorlevel 1 exit /b 1
cd /d "%ML_ROOT%"
if errorlevel 1 exit /b 1
set "FLAGS=/nologo /std:c++17 /utf-8 /O1 /GL /Gw /MT /EHsc /W4 /DUNICODE /D_UNICODE"
rem Static C++ runtime plus the Universal CRT that ships with Windows 10 and later.
set "LINKOPTS=/LTCG /OPT:REF /OPT:ICF /NODEFAULTLIB:libucrt.lib /DEFAULTLIB:ucrt.lib"
set "LIBS=user32.lib kernel32.lib shell32.lib gdi32.lib hid.lib setupapi.lib psapi.lib advapi32.lib ole32.lib oleaut32.lib wbemuuid.lib winhttp.lib bcrypt.lib"
set "NOTESLIBS=user32.lib kernel32.lib shell32.lib gdi32.lib comctl32.lib comdlg32.lib ole32.lib winhttp.lib bcrypt.lib crypt32.lib"
rc.exe /nologo /fo "%ML_OUT%\Notes.res" assets\Notes.rc
if errorlevel 1 exit /b 1
cl.exe %FLAGS% /Fo"%ML_OUT%\MouseLogiNotes.obj" /Fe"%ML_OUT%\MouseLogiNotes.exe" MouseLogiNotes.cpp "%ML_OUT%\Notes.res" %NOTESLIBS% /link /SUBSYSTEM:WINDOWS %LINKOPTS% /MANIFEST:EMBED /MANIFESTUAC:"level='asInvoker' uiAccess='false'"
if errorlevel 1 exit /b 1
rc.exe /nologo /fo "%ML_OUT%\MouseLogi.res" assets\MouseLogi.rc
if errorlevel 1 exit /b 1
cl.exe %FLAGS% /Fo"%ML_OUT%\MouseLogiNative.obj" /Fe"%ML_OUT%\MouseLogiNative.exe" MouseLogiNative.cpp "%ML_OUT%\MouseLogi.res" %LIBS% /link /SUBSYSTEM:WINDOWS %LINKOPTS% /MANIFEST:EMBED /MANIFESTUAC:"level='requireAdministrator' uiAccess='false'"
if errorlevel 1 exit /b 1
cl.exe %FLAGS% /Fo"%ML_OUT%\MouseLogiProbe.obj" /Fe"%ML_OUT%\MouseLogiProbe.exe" MouseLogiProbe.cpp user32.lib kernel32.lib /link /SUBSYSTEM:CONSOLE %LINKOPTS%
if errorlevel 1 exit /b 1
cl.exe %FLAGS% /Fo"%ML_OUT%\MouseLogiHidProbe.obj" /Fe"%ML_OUT%\MouseLogiHidProbe.exe" MouseLogiHidProbe.cpp user32.lib kernel32.lib hid.lib setupapi.lib /link /SUBSYSTEM:CONSOLE %LINKOPTS%
if errorlevel 1 exit /b 1
if "%ML_TEST%"=="0" exit /b 0
cl.exe %FLAGS% /Fo"%ML_OUT%\NotesTests.obj" /Fe"%ML_OUT%\NotesTests.exe" tests\NotesTests.cpp "%ML_OUT%\Notes.res" %NOTESLIBS% /link /SUBSYSTEM:CONSOLE %LINKOPTS%
if errorlevel 1 exit /b 1
"%ML_OUT%\NotesTests.exe"
if not "%errorlevel%"=="0" exit /b 1
cl.exe %FLAGS% /Fo"%ML_OUT%\Tests.obj" /Fe"%ML_OUT%\Tests.exe" tests\Tests.cpp "%ML_OUT%\MouseLogi.res" %LIBS% /link /SUBSYSTEM:CONSOLE %LINKOPTS%
if errorlevel 1 exit /b 1
"%ML_OUT%\Tests.exe"
if not "%errorlevel%"=="0" exit /b 1
"@ | Set-Content -Encoding ASCII -Path $cmd

try {
    & cmd.exe /d /c "`"$cmd`""
    if ($LASTEXITCODE -ne 0) {
        throw "Native build failed with exit code $LASTEXITCODE."
    }
}
finally {
    Remove-Item Env:ML_VCVARS, Env:ML_ROOT, Env:ML_OUT, Env:ML_TEST -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $cmd -Force -ErrorAction SilentlyContinue
}

if (-not (Test-Path $runtimeConfig)) {
    Copy-Item -Path $sampleConfig -Destination $runtimeConfig
}

Remove-Item -LiteralPath (Join-Path $outDir "MouseLogiNative.obj") -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath (Join-Path $outDir "MouseLogiProbe.obj") -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath (Join-Path $outDir "MouseLogiHidProbe.obj") -Force -ErrorAction SilentlyContinue

Write-Host "Built $exe"
Write-Host "Built $(Join-Path $outDir 'MouseLogiNotes.exe')"
Write-Host "Built $probeExe"
Write-Host "Built $hidProbeExe"
Write-Host "Config: $runtimeConfig"
