#requires -Version 7.2
[CmdletBinding()]
param(
    [ValidatePattern('^[A-Za-z0-9_-]+$')][string]$Name='SquirrelLive',
    [switch]$SkipBuild,
    [switch]$Record,
    [switch]$CleanView,
    [switch]$Uncapped,
    [switch]$Offscreen,
    [ValidateRange(50,150)][int]$ScreenPercentage=100,
    [ValidateSet(30,60)][int]$VideoFPS=60
)
$ErrorActionPreference='Stop'
$root=Split-Path (Split-Path $PSScriptRoot)
$dir="$root/Saved/Experiments/SquirrelView/Gameplay"
. "$root/Scripts/Engine.ps1"
$engine=Get-SquirrelEngine
$exe=if($Offscreen){"$engine/Binaries/Win64/UnrealEditor-Cmd.exe"}else{"$engine/Binaries/Win64/UnrealEditor.exe"}
New-Item -ItemType Directory -Path $dir -Force | Out-Null
if(!$SkipBuild){& "$root/Scripts/Start.ps1" Build}
$cap=if($Uncapped){0}else{60}
$flags=@('-game','-windowed','-ForceRes','-ResX=1920','-ResY=1080','-dx12','-sm6','-NoSplash','-NoLiveCoding','-nop4','-NoAutoSave','-NoScreenMessages','-NoVSync','-WoodlandTest','-WoodlandExercise','-WoodlandTime=36',"-WoodlandReport=$Name")
if($Offscreen){$flags+=@('-RenderOffscreen','-unattended')}
else{$flags+='-ini:Engine:[/Script/Engine.UserInterfaceSettings]:bAllowHighDPIInGameMode=True'}
if($CleanView){$flags+='-WoodlandClean'}else{$flags+='-WoodlandStats'}
$settings="r.AntiAliasingMethod 2,r.MotionBlurQuality 3,r.DynamicRes.OperationMode 0,r.ScreenPercentage $ScreenPercentage,r.SecondaryScreenPercentage.GameViewport 100,r.RayTracing.NormalBias 0.01,t.MaxFPS $cap,t.IdleWhenNotForeground 0"
if($Record){
    $flags+=@('-AudioMixer',"-WoodlandRecord=$Name","-WoodlandRecordFPS=$VideoFPS")
    # Only this hidden test process needs its own game mix when not focused.
    if($Offscreen){$settings+=',au.DisableAppVolume 1'}
} elseif($Offscreen) {
    $flags+='-NoSound'
}
$log="$dir/$Name.log"
& $exe "$root/SquirrelView.uproject" /Game/Experiments/SquirrelView/L_SquirrelView @flags "-ExecCmds=$settings" "-abslog=$log" | Out-Null
if($LASTEXITCODE){throw "Runtime failed. Check $log"}
$bad='SQUIRREL_FAILED|SQUIRREL_GPU_(FAILED|FALLBACK)|Fatal error|Ensure condition failed|Dynamic ray tracing instance skipped|LogMaterial: Warning:.*SquirrelView.*Failed to compile'
if(Select-String -Quiet -LiteralPath $log -Pattern $bad){throw "Check $log"}
foreach($tag in 'SQUIRREL_MOVEMENT_TEST_OK','SQUIRREL_GPU_READY','WOODLAND_ROUTE 15 ','WOODLAND_TEST jump=1 pickup=1 climbed=1 stored=1','SQUIRREL_COMPLETE'){
    if(!(Select-String -Quiet -SimpleMatch -LiteralPath $log -Pattern $tag)){ throw "Missing $tag in $log" }
}
if(@(Select-String -LiteralPath $log -Pattern 'WOODLAND_POINT ').Count -ne 1){throw 'Unexpected position reset'}
$rows=@(Import-Csv -LiteralPath "$dir/$Name.csv")
$dt=@($rows | ForEach-Object {[double]$_.present_ms} | Sort-Object)
$gpu=@($rows | ForEach-Object {[double]$_.gpu_ms} | Sort-Object)
$slow=[math]::Max(1,[math]::Floor($dt.Count/100))
$t=[double]$rows[-1].sec
if ($dt.Count -lt 2 -or $t -lt 35.9){ throw 'Missing frame timings' }
function Get-GameMetadata([string]$Key) {
    $pattern='Metadata set : '+[regex]::Escape($Key)+'="([^"]+)"'
    $entry=Select-String -LiteralPath $log -Pattern $pattern | Select-Object -Last 1
    if(!$entry){ throw "Missing $Key in $log" }
    $entry.Matches[0].Groups[1].Value
}
$resolution=(Get-GameMetadata 'systemresolution.resx')+'x'+(Get-GameMetadata 'systemresolution.resy')
if ($resolution -ne '1920x1080'){ throw "Unexpected game resolution $resolution" }
$report=[ordered]@{
    resolution=$resolution
    gpu=Get-GameMetadata 'gpu'
    cpu=(Get-GameMetadata 'cpu').Split('|')[-1]
    gameAudio=(!$Offscreen -or [bool]$Record)
    offscreen=[bool]$Offscreen
    screenPercentage=$ScreenPercentage
    frameLimit=$cap
    seconds=$t
    frames=$dt.Count
    meanFps=[math]::Round($dt.Count/$t,2)
    onePercentLowFps=[math]::Round(1000/($dt | Select-Object -Last $slow | Measure-Object -Average).Average,2)
    medianFrameMs=$dt[[math]::Floor(.50*$dt.Count)]
    p95FrameMs=$dt[[math]::Floor(.95*$dt.Count)]
    p99FrameMs=$dt[[math]::Floor(.99*$dt.Count)]
    maxFrameMs=$dt[-1]
    gpuMedianMs=$gpu[[math]::Floor(.50*$gpu.Count)]
    gpuP95Ms=$gpu[[math]::Floor(.95*$gpu.Count)]
    framesOver33ms=@($dt | Where-Object {$_ -gt 33.333}).Count
    recorded=[bool]$Record
}
if ($Record) {
    if(!(Select-String -Quiet -LiteralPath $log -Pattern 'WOOD_RECORDED .*audio=1 success=1')){throw "Recording failed. Check $log"}
    $movie="$dir/$Name.mp4"
    $streams=(& ffprobe -v error -show_streams -of json $movie | ConvertFrom-Json).streams
    $video=$streams | Where-Object codec_type -eq video
    $audio=$streams | Where-Object codec_type -eq audio
    if ($video.width -ne 1920 -or $video.height -ne 1080 -or $video.r_frame_rate -ne "$VideoFPS/1" -or
        [math]::Abs([double]$video.duration-$t) -gt .08 -or $audio.channels -ne 2 -or
        [math]::Abs([double]$video.duration-[double]$audio.duration) -gt .003) { throw 'Unexpected recording format or timebase' }
    & ffmpeg -v error -xerror -nostdin -i $movie -f null NUL
    if ($LASTEXITCODE) {throw 'Recording decode failed'}
    $report.videoFrames=[int]$video.nb_frames
    $report.videoFPS=$VideoFPS
}
$report | ConvertTo-Json | Set-Content -LiteralPath "$dir/$Name.json" -Encoding utf8NoBOM
[pscustomobject]$report
