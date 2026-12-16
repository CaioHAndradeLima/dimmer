# Installs over a running older copy and checks the result. CI only: it stops dimmer
# and writes to the current user's profile.
param([string] $Setup, [string] $Exe)
$ErrorActionPreference = 'Stop'
$installed = "$env:LOCALAPPDATA\Programs\dimmer\dimmer.exe"
$config = "$env:APPDATA\dimmer\config.json"

function Check($ok, $what) {
    if (-not $ok) { throw "FAIL  $what" }
    Write-Host "PASS  $what"
}
function Install {
    $p = Start-Process $Setup '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART' -PassThru -Wait:$false
    Check ($p.WaitForExit(60000) -and $p.ExitCode -eq 0) 'installer finishes'
    Start-Sleep 2
}

Install
Check ((Get-FileHash $installed).Hash -eq (Get-FileHash $Exe).Hash) 'first install copies dimmer.exe'

# pretend an older version is installed and running, with a profile saved
Get-Process dimmer | Stop-Process -Force
Start-Sleep 1
[IO.File]::WriteAllBytes($installed, [IO.File]::ReadAllBytes($Exe) + [byte[]](1, 2, 3))
New-Item -ItemType Directory -Force (Split-Path $config) | Out-Null
'{"profiles": {"Mine": {"dim": 0.5}}}' | Set-Content $config
$old = Start-Process $installed -PassThru
Start-Sleep 2
Check (-not $old.HasExited) 'old version is running'

Install
Check $old.HasExited 'the old version was closed'
Check ((Get-FileHash $installed).Hash -eq (Get-FileHash $Exe).Hash) 'the old version was replaced'
Check (@(Get-Process dimmer).Count -eq 1) 'the new version was started once'
Start-Process $installed
Start-Sleep 2
Check (@(Get-Process dimmer).Count -eq 1) 'starting it twice keeps one copy'
Check ((Get-Content $config -Raw) -match '"Mine"') 'profiles are kept'

$u = Start-Process "$env:LOCALAPPDATA\Programs\dimmer\unins000.exe" '/VERYSILENT' -PassThru
$u.WaitForExit(60000) | Out-Null
Start-Sleep 3
Check (-not (Test-Path $installed)) 'uninstall removes the program'
Check (Test-Path $config) 'uninstall keeps the profiles'
