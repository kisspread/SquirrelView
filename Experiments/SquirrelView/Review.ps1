#requires -Version 7.2
[CmdletBinding()]
param(
    [string]$Take='Live',
    [string]$Frames='75+115+315+525+600+682+838',
    [int]$FurStep=3,
    [float]$FurWidth=0.96
)
$ErrorActionPreference='Stop'
if ($Take -notmatch '^[A-Za-z0-9_-]+$' -or $Frames -notmatch '^[0-9+-]+$') { throw 'Invalid take or frame range' }
$root=Split-Path (Split-Path $PSScriptRoot)
. "$root/Scripts/Engine.ps1"
$engine=Get-SquirrelEngine
$ue="$engine/Binaries/Win64/UnrealEditor-Cmd.exe"
$log="$root/Saved/Experiments/SquirrelView/$Take.log"
$flags=@('-game','-windowed','-ForceRes','-ResX=1920','-ResY=1080','-RenderOffscreen','-dx12','-sm6','-NoSplash','-NoSound','-NoLiveCoding','-unattended','-nop4','-NoAutoSave','-NoVSync','-NoScreenMessages')
$cvars='r.AntiAliasingMethod 2,r.MotionBlurQuality 3,r.ScreenPercentage 100,r.SecondaryScreenPercentage.GameViewport 100,r.RayTracing.NormalBias 0.01,t.MaxFPS 0,t.IdleWhenNotForeground 0'
& $ue "$root/SquirrelView.uproject" /Game/Experiments/SquirrelView/L_SquirrelView @flags "-ExecCmds=$cvars" "-abslog=$log" -SquirrelReview "-SquirrelFurStep=$FurStep" "-SquirrelFurWidth=$FurWidth" "-SquirrelTake=$Take" "-SquirrelFrames=$Frames" | Out-Null
if ($LASTEXITCODE -or !(Select-String -Quiet 'SQUIRREL_COMPLETE' $log) -or (Select-String -Quiet 'SQUIRREL_FAILED|Fatal error|Dynamic ray tracing instance skipped|LogMaterial: Warning:.*SquirrelView.*Failed to compile' $log)) {throw "Review failed. See $log"}
Get-Content $log | Select-String -Pattern 'SQUIRREL_REVIEW|SQUIRREL_COMPLETE'
