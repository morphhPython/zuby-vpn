# Installs zuby-feed as a scheduled task on Windows (runs at logon, loops every
# 15 minutes, restarts on failure). Run from the extracted release folder.
# Usage (admin PowerShell):
#   powershell -ExecutionPolicy Bypass -File scripts\install-feed-windows.ps1
# Put the GitHub token into %USERPROFILE%\.zuby-feed\token first.
param(
    [string]$AppDir = (Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)),
    [string]$TokenFile = "$env:USERPROFILE\.zuby-feed\token"
)

$ErrorActionPreference = "Stop"
$feed = Join-Path $AppDir "zuby-feed.exe"
$sources = Join-Path $AppDir "feed_sources.txt"
if (-not (Test-Path $feed)) { throw "zuby-feed.exe not found in $AppDir" }
if (-not (Test-Path $sources)) { throw "feed_sources.txt not found in $AppDir" }

New-Item -ItemType Directory -Force -Path (Join-Path $AppDir "feed"), (Split-Path -Parent $TokenFile) | Out-Null
$out = Join-Path $AppDir "feed\servers.txt"
$log = Join-Path $AppDir "feed.log"
$argLine = "--sources `"$sources`" --out `"$out`" --publish --token-file `"$TokenFile`" --interval 900 --concurrency 128 --timeout 3000 --max 400 --log `"$log`""

$action = New-ScheduledTaskAction -Execute $feed -Argument $argLine -WorkingDirectory $AppDir
$trigger = New-ScheduledTaskTrigger -AtLogOn -User $env:USERNAME
$settings = New-ScheduledTaskSettingsSet `
    -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -StartWhenAvailable `
    -RestartCount 99 -RestartInterval (New-TimeSpan -Minutes 1) `
    -ExecutionTimeLimit ([TimeSpan]::Zero) -MultipleInstances IgnoreNew
Register-ScheduledTask -TaskName "ZubyFeed" -Action $action -Trigger $trigger `
    -Settings $settings -User $env:USERNAME `
    -Description "Zuby VPN live server feed harvester (probe subscriptions, publish alive servers)" -Force | Out-Null
Start-ScheduledTask -TaskName "ZubyFeed"
Write-Host "ZubyFeed task installed. Feed: $out"
Write-Host "Log: $log"
