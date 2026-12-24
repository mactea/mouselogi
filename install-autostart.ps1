# Configure boot autostart for the admin-only MouseLogiNative.
# The native build now embeds a requireAdministrator manifest, so a plain Run-key
# autostart would pop UAC at every logon. This registers a "highest privileges +
# at-logon" scheduled task instead, which starts the app elevated and silently at
# logon (no UAC), and removes the old Run-key entry that would otherwise pop UAC.
#
# Usage (self-elevates once via UAC):
#   .\install-autostart.ps1            # install autostart
#   .\install-autostart.ps1 -Uninstall # remove autostart
[CmdletBinding()]
param([switch]$Uninstall)

$ErrorActionPreference = "Stop"
$taskName = "MouseLogiNative"
$exe = Join-Path $PSScriptRoot "bin\native\MouseLogiNative.exe"
$runKey = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run"

# Creating a "highest privileges" task requires admin; relaunch elevated if needed.
$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) {
    Write-Host "Requesting administrator privileges..."
    $argList = "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`""
    if ($Uninstall) { $argList += " -Uninstall" }
    Start-Process powershell -Verb RunAs -ArgumentList $argList
    return
}

if ($Uninstall) {
    Unregister-ScheduledTask -TaskName $taskName -Confirm:$false -ErrorAction SilentlyContinue
    Write-Host "Removed scheduled task $taskName."
    return
}

if (-not (Test-Path $exe)) {
    throw "Not found: $exe. Run build-native.ps1 first."
}

# 1) Remove the old Run-key autostart that would pop UAC under the admin build.
if (Get-ItemProperty -Path $runKey -Name $taskName -ErrorAction SilentlyContinue) {
    Remove-ItemProperty -Path $runKey -Name $taskName
    Write-Host "Removed old Run-key autostart (it would pop UAC at every logon)."
}

# 2) Register a task that starts the app elevated and silently at logon.
$action    = New-ScheduledTaskAction -Execute $exe -Argument "--background"
$trigger   = New-ScheduledTaskTrigger -AtLogOn -User "$env:USERDOMAIN\$env:USERNAME"
$principal = New-ScheduledTaskPrincipal -UserId "$env:USERDOMAIN\$env:USERNAME" -LogonType Interactive -RunLevel Highest
$settings  = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -StartWhenAvailable -ExecutionTimeLimit ([TimeSpan]::Zero)
Register-ScheduledTask -TaskName $taskName -Action $action -Trigger $trigger -Principal $principal -Settings $settings -Force | Out-Null

Write-Host "Registered scheduled task ${taskName}: starts elevated and silently at logon, no UAC."
Write-Host "Start it now with: Start-ScheduledTask -TaskName $taskName"
