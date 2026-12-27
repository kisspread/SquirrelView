param([ValidateSet('Play','Editor','Build')][string]$Mode='Play')
$ErrorActionPreference='Stop'
$repo=Split-Path -Parent $PSScriptRoot
. "$PSScriptRoot\Engine.ps1"
$engine=Get-SquirrelEngine
Build-SquirrelEditor -Engine $engine -Repo $repo
if ($Mode -eq 'Build') { return }
$flags=@('-dx12','-sm6','-NoSplash')
if ($Mode -eq 'Play') {
    $flags+=@('-game','-windowed','-ResX=1920','-ResY=1080','-ForceRes','-NoLiveCoding','-NoScreenMessages')
    $flags+='-ExecCmds=r.AntiAliasingMethod 2,r.MotionBlurQuality 3,r.DynamicRes.OperationMode 0,r.ScreenPercentage 100,r.SecondaryScreenPercentage.GameViewport 100,r.RayTracing.NormalBias 0.01,t.MaxFPS 60,t.IdleWhenNotForeground 1'
}
& "$engine\Binaries\Win64\UnrealEditor.exe" "$repo\SquirrelView.uproject" @flags @args
if ($LASTEXITCODE) { exit $LASTEXITCODE }
