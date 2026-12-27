#requires -Version 7.2
[CmdletBinding()]
param(
    [string]$VisualStudio = 'C:/Program Files/Microsoft Visual Studio/2022/Community',
    [string]$ContactFile = "$PSScriptRoot/Collision.bin"
)
$ErrorActionPreference = 'Stop'
$project = Split-Path (Split-Path (Split-Path $PSScriptRoot))
$output = Join-Path $project 'Saved/Experiments/SquirrelView/Movement'
New-Item -ItemType Directory -Force -Path $output | Out-Null
$contact = (Resolve-Path -LiteralPath $ContactFile).Path
if (!(Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    Import-Module "$VisualStudio/Common7/Tools/Microsoft.VisualStudio.DevShell.dll"
    Enter-VsDevShell -VsInstallPath $VisualStudio -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64 -no_logo' | Out-Null
}
Push-Location $output
try {
    & cl.exe /nologo /O2 /W4 /WX /EHsc /std:c++20 /permissive- "/I$PSScriptRoot" /Fe:routes.exe "$PSScriptRoot/test_routes.cpp"
    if ($LASTEXITCODE) { throw 'Movement test build failed' }
    & ./routes.exe $contact | Tee-Object -FilePath "$output/routes.log"
    if ($LASTEXITCODE) { throw 'Movement route test failed' }
} finally {
    Pop-Location
}
