# Shared by the Windows launchers and developer scripts.
function Get-SquirrelEngine {
    $repo = Split-Path -Parent $PSScriptRoot
    $file = Join-Path $repo 'Saved\UE_ROOT.txt'
    $roots = @()
    if ($env:UE_ROOT) { $roots += $env:UE_ROOT }
    elseif (Test-Path -LiteralPath $file -PathType Leaf) { $roots += (Get-Content -LiteralPath $file -Raw).Trim() }
    else {
        $launcher = Get-ItemProperty -LiteralPath 'HKLM:\SOFTWARE\EpicGames\Unreal Engine\5.8' -ErrorAction SilentlyContinue
        if ($launcher.InstalledDirectory) { $roots += $launcher.InstalledDirectory }
        $roots += "$env:ProgramFiles\Epic Games\UE_5.8"
        $source = Get-ItemProperty -LiteralPath 'HKCU:\Software\Epic Games\Unreal Engine\Builds' -ErrorAction SilentlyContinue
        if ($source) {
            $roots += @($source.PSObject.Properties | Where-Object { $_.Name -notlike 'PS*' } | ForEach-Object { $_.Value })
        }
    }
    foreach ($dir in $roots) {
        if (!$dir) { continue }
        $engine = Join-Path $dir 'Engine'
        $version = Join-Path $engine 'Build\Build.version'
        if (!(Test-Path -LiteralPath $version -PathType Leaf)) { continue }
        $v = Get-Content -LiteralPath $version -Raw | ConvertFrom-Json
        if ($v.MajorVersion -eq 5 -and $v.MinorVersion -eq 8 -and
            (Test-Path -LiteralPath "$engine\Binaries\Win64\UnrealEditor.exe" -PathType Leaf)) {
            return (Resolve-Path -LiteralPath $engine).Path
        }
    }
    throw 'Unreal Engine 5.8 not found. Set UE_ROOT to its installation folder, the parent of Engine.'
}

# A second target using the same source engine can leave an otherwise built
# default plugin on an older editor ID. Only UBT may regenerate its metadata.
function Sync-SquirrelModules([string]$Engine,[string]$Repo,[string]$BuildId) {
    $metadata="$Repo\Intermediate\Build\Win64\x64\SquirrelViewEditor\Development\EngineMetadata.json"
    if (!(Test-Path -LiteralPath $metadata)) { return }
    $target=Get-Content -LiteralPath $metadata -Raw | ConvertFrom-Json
    $files=@($target.FileToManifest.PSObject.Properties.Name)
    $stale=$false
    foreach ($file in $files) {
        if (![IO.File]::Exists($file)) { throw "Missing editor manifest. Build the selected UnrealEditor first. $file" }
        if (([IO.File]::ReadAllText($file) | ConvertFrom-Json).BuildId -ne $BuildId) { $stale=$true }
    }
    if (!$stale) { return }
    if ($target.VersionFile -ne "$Engine\Binaries\Win64\UnrealEditor.version" -or $target.ReceiptFile -or
        $target.Version.BuildId -or $target.FileToLoadOrderManifest.PSObject.Properties.Name) {
        throw 'Unexpected editor metadata. Check the selected engine installation.'
    }
    foreach ($file in $files) {
        if (!$file.StartsWith("$Engine\", [StringComparison]::OrdinalIgnoreCase)) { throw "Unexpected module path $file" }
        $manifest=[IO.File]::ReadAllText($file) | ConvertFrom-Json
        $dir=[IO.Path]::GetDirectoryName($file)
        $stamp=[IO.File]::GetLastWriteTimeUtc($file)
        foreach ($name in $manifest.Modules.PSObject.Properties.Value) {
            $dll=[IO.Path]::Combine($dir,$name)
            if (![IO.File]::Exists($dll) -or [IO.File]::GetLastWriteTimeUtc($dll) -gt $stamp) {
                throw "Rebuild the source editor to update $dll"
            }
        }
    }
    Write-Host 'Refreshing source-editor plugin manifests with UnrealBuildTool.'
    & "$Engine\Build\BatchFiles\Build.bat" -Mode=WriteMetadata "-Input=$metadata" -Version=2
    if ($LASTEXITCODE) { throw 'UnrealBuildTool could not refresh the editor manifests.' }
    foreach ($file in $files) {
        if (([IO.File]::ReadAllText($file) | ConvertFrom-Json).BuildId -ne $BuildId) { throw "Editor version changed. Run the build again. $file" }
    }
}

function Build-SquirrelEditor([string]$Engine, [string]$Repo) {
    $project = Join-Path $Repo 'SquirrelView.uproject'
    $options = @('SquirrelViewEditor', 'Win64', 'Development', "-Project=$project", '-WaitMutex', '-NoHotReloadFromIDE')
    $sourceBuild = !(Test-Path -LiteralPath "$Engine\Build\InstalledBuild.txt")
    if ($sourceBuild) {
        # Reuse a built source editor without touching its modules.
        $options += @('-UsePrecompiled','-NoEngineChanges','-NoUBTMakefiles')
    }
    & "$Engine\Build\BatchFiles\Build.bat" @options
    if ($LASTEXITCODE) { throw "UnrealBuildTool failed ($LASTEXITCODE)" }
    $ed = Get-Content -LiteralPath "$Engine\Binaries\Win64\UnrealEditor.modules" -Raw | ConvertFrom-Json
    $game = Get-Content -LiteralPath "$Repo\Binaries\Win64\UnrealEditor.modules" -Raw | ConvertFrom-Json
    if (!$game.Modules.SquirrelView -or !$ed.BuildId -or $game.BuildId -ne $ed.BuildId -or
        !(Test-Path -LiteralPath "$Repo\Binaries\Win64\$($game.Modules.SquirrelView)" -PathType Leaf)) {
        throw 'SquirrelViewEditor and UnrealEditor must use the same build. Rebuild the selected editor first.'
    }
    if ($sourceBuild) { Sync-SquirrelModules -Engine $Engine -Repo $Repo -BuildId $ed.BuildId }
    Write-Host "SquirrelViewEditor $($ed.BuildId)"
}
