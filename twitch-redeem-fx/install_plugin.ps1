$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$SetupExe = Join-Path $Root "dist\RedeemFX-Setup.exe"

if (Test-Path $SetupExe) {
    Start-Process -FilePath $SetupExe
    exit 0
}

throw "RedeemFX-Setup.exe not found. Run .\build.ps1 first."
