# Installs, upgrades and removes a built installer. Run only on a disposable machine.
param([Parameter(Mandatory)][string]$Setup)
$ErrorActionPreference = "Stop"
$dir = Join-Path $env:ProgramFiles "MouseLogi"
$key = "HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\MouseLogi"
function Check($condition, $what) {
    if (-not $condition) { throw "FAILED: $what" }
    Write-Host "PASS $what"
}
function Run($file, $arguments) {
    $process = Start-Process -FilePath $file -ArgumentList $arguments -PassThru -Wait
    Check ($process.ExitCode -eq 0) "$(Split-Path -Leaf $file) $arguments"
}
Run $Setup "/S"
Check (Test-Path "$dir\MouseLogiNative.exe") "program installed"
Check (Test-Path "$dir\MouseLogiNotes.exe") "Notes installed"
Check ((Get-ItemProperty $key).InstallLocation -eq $dir) "uninstall entry"
$task = Get-ScheduledTask -TaskName MouseLogiNative
Check ($task.Actions[0].Execute -eq "$dir\MouseLogiNative.exe") "startup task runs the installed program"
Check ("$($task.Principal.RunLevel)" -eq "Highest") "startup task is elevated"

Run "$dir\MouseLogiNative.exe" "--autostart-off"
Set-Content -Path "$dir\config.ini" -Value "XButton1 = Ctrl+C" -Encoding ASCII
# Wait only for the installer. The program it starts keeps running.
$process = Start-Process -FilePath $Setup -ArgumentList "/S /UPDATE /D=$dir" -PassThru
$process.WaitForExit()
Check ($process.ExitCode -eq 0) "update"
Start-Sleep 5
$running = Get-Process MouseLogiNative
Check ($running.Path -eq "$dir\MouseLogiNative.exe") "new version started after update"
Check ((Get-Content "$dir\config.ini") -eq "XButton1 = Ctrl+C") "settings kept"
Check (-not (Get-ScheduledTask -TaskName MouseLogiNative -ErrorAction SilentlyContinue)) "startup choice kept"

$process = Start-Process -FilePath $Setup -ArgumentList "/S /UPDATE /D=$dir" -PassThru
$process.WaitForExit()
Check ($process.ExitCode -eq 0) "update while running"
Check ($running.HasExited) "old process closed"
Start-Sleep 5
Check (@(Get-Process MouseLogiNative).Count -eq 1) "one instance running"

Run "$dir\MouseLogiNative.exe" "--autostart-on"
# _?= keeps the uninstaller in place so that it can be waited for.
Run "$dir\Uninstall.exe" "/S _?=$dir"
Check (-not (Get-Process MouseLogiNative -ErrorAction SilentlyContinue)) "program closed on uninstall"
Check (-not (Test-Path "$dir\MouseLogiNative.exe")) "program removed"
Check (Test-Path "$dir\config.ini") "settings kept by silent uninstall"
Check (-not (Test-Path $key)) "uninstall entry removed"
Check (-not (Get-ScheduledTask -TaskName MouseLogiNative -ErrorAction SilentlyContinue)) "startup task removed"
