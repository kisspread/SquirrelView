#requires -Version 7.2
[CmdletBinding()]
param(
    [string]$Take='Probe',
    [string]$Frames='600+75+140+315+525+852',
    [int]$Width=1920,
    [int]$Samples=32,
    [int]$Steps=4,
    [int]$Bounces=6,
    [float]$Aperture=1,
    [float]$Shutter=.42,
    [string]$LogName='',
    [switch]$Resume,
    [switch]$AutoSteps,
    [switch]$Raster,
    [switch]$NoDenoise,
    [string[]]$Options=@()
)
$ErrorActionPreference='Stop'
if ($Take -notmatch '^[A-Za-z0-9_-]+$' -or $Frames -notmatch '^[0-9+-]+$') { throw 'Invalid take or frame range' }
$root=Split-Path (Split-Path $PSScriptRoot)
. "$root/Scripts/Engine.ps1"
$engine=Get-SquirrelEngine
$ue="$engine/Binaries/Win64/UnrealEditor-Cmd.exe"
if (!$LogName) { $LogName=$Take }
if ($LogName -notmatch '^[A-Za-z0-9_-]+$') { throw 'Invalid log name' }
$log="$root/Saved/Experiments/SquirrelView/$LogName.log"
# A long take may be paused safely between editor processes. Never kill UE
# while it is writing the image. Removing this file resumes the same command.
$pause=Join-Path $root "Saved/Experiments/SquirrelView/$Take/Pause.txt"
if (Test-Path -LiteralPath $pause -PathType Leaf) {
    Write-Host "Paused before $LogName. Remove $pause to continue."
    while (Test-Path -LiteralPath $pause -PathType Leaf) { Start-Sleep -Seconds 2 }
}
$flags=@('-game','-windowed','-ForceRes','-ResX=640','-ResY=360','-RenderOffscreen','-dx12','-sm6','-NoSplash','-NoSound','-NoLiveCoding','-unattended','-nop4','-NoAutoSave','-NoVSync','-NoTextureStreaming','-NoScreenMessages')
$cvars='t.MaxFPS 0,t.IdleWhenNotForeground 0,Slate.bAllowThrottling 0,r.RayTracing.Culling 0,r.RayTracing.NumAlwaysResidentLODs 2,r.RayTracing.ResidentGeometryMemoryPoolSizeInMB 3072,r.RayTracing.Geometry.NaniteProxies.LODBias 0,r.RayTracing.Geometry.InstancedStaticMeshes.Culling 0,r.RayTracing.NormalBias 0.01,r.PathTracing.VisibleLights 2,r.PathTracing.ProgressDisplay 0,r.PathTracing.FilterWidth 1.65,r.PathTracing.FrameIndependentTemporalSeed 0,r.PathTracing.TemporalDenoiser 0,r.PathTracing.Denoiser -1'
if ($AutoSteps) { $flags+='-SquirrelAutoSteps' }
if ($Resume) { $flags+='-SquirrelResume' }
if ($NoDenoise) { $flags+='-SquirrelNoDenoise' }
if ($Raster) { $flags+='-SquirrelRaster' }
& $ue "$root/SquirrelView.uproject" /Game/Experiments/SquirrelView/L_SquirrelView @flags "-ExecCmds=$cvars" "-abslog=$log" -SquirrelCapture "-SquirrelTake=$Take" "-SquirrelFrames=$Frames" "-SquirrelWidth=$Width" "-SquirrelSamples=$Samples" "-SquirrelSteps=$Steps" "-SquirrelBounces=$Bounces" "-SquirrelAperture=$Aperture" "-SquirrelShutter=$Shutter" @Options | Out-Null
if ($LASTEXITCODE -or !(Select-String -Quiet 'SQUIRREL_COMPLETE' $log) -or (Select-String -Quiet 'SQUIRREL_FAILED|Fatal error|Dynamic ray tracing instance skipped|LogMaterial: Warning:.*SquirrelView.*Failed to compile' $log)) {throw "Capture failed. See $log"}
Get-Content $log | Select-String -Pattern 'SQUIRREL_FRAME|SQUIRREL_COMPLETE' | Select-Object -Last 4
