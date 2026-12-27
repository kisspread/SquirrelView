#requires -Version 7.2
[CmdletBinding()]
param(
    [string]$Source=(Join-Path $PSScriptRoot '../../../squirrel-view-opus-5-6'),
    [string]$Blender='blender',
    [switch]$SkipBuild,
    [switch]$SkipExport,
    [switch]$VerifyOnly,
    [switch]$RebuildMeshes
)
$ErrorActionPreference='Stop'
$root=Split-Path (Split-Path $PSScriptRoot)
. "$root/Scripts/Engine.ps1"
$engine=Get-SquirrelEngine
$ue="$engine/Binaries/Win64/UnrealEditor-Cmd.exe"
$out="$root/Saved/Experiments/SquirrelView"
$env:SQUIRREL_SOURCE=$Source
$env:PYTHONDONTWRITEBYTECODE='1'
New-Item -ItemType Directory -Force -Path $out | Out-Null
function Invoke-WoodlandTool([string]$Command,[string[]]$Params) {
    & $Command @Params
    if($LASTEXITCODE){ throw "Execution failed for $Command $Params" }
}
function Invoke-WoodlandEditor([string]$File,[string]$Tag,[string]$Marker,[string[]]$Options=@()) {
    $log="$out/$Tag.log"
    & $ue "$root/SquirrelView.uproject" /Engine/Maps/Entry "-ExecutePythonScript=$PSScriptRoot/$File.py" -RenderOffscreen -dx12 -sm6 -NoSplash -NoSound -NoLiveCoding -unattended -nop4 -NoAutoSave "-abslog=$log" @Options | Out-Null
    if($LASTEXITCODE -or !(Select-String -Quiet -LiteralPath $log -Pattern $Marker) -or (Select-String -Quiet -LiteralPath $log -Pattern 'LogPython: Error:|Fatal error|Ensure condition failed:.*[Rr]ay[Tt]racing')){
        throw "Check $log"
    }
    Select-String -LiteralPath $log -Pattern $Marker
}
if(!$SkipBuild){ & "$root/Scripts/Start.ps1" Build }
if($VerifyOnly) {
    Invoke-WoodlandEditor Map Verify SQUIRREL_MAP_READY @('-SquirrelVerifyOnly')
    Invoke-WoodlandEditor Sequence Timeline SQUIRREL_SEQUENCE_READY @('-SquirrelVerifyOnly')
    return
}
if(!$SkipExport){
    if (!(Test-Path -LiteralPath "$Source/build/geo/") -or !(Test-Path -LiteralPath "$Source/build/track.npz")) {
        throw 'The upstream geometry and motion caches are required only for export. Supply -Source or run -VerifyOnly.'
    }
    $Source=(Resolve-Path -LiteralPath $Source).Path
    $env:SQUIRREL_SOURCE=$Source
    $python="$Source/.venv/Scripts/python.exe"
    if (!(Test-Path -LiteralPath $python)) { $python='python' }
    $background=@('-b','--factory-startup','--python-exit-code','1','-P')
    Invoke-WoodlandTool $Blender ($background+@("$PSScriptRoot/Sky.py",'--',$Source,"$out/T_WoodlandSky.hdr"))
    Invoke-WoodlandTool $Blender ($background+@("$PSScriptRoot/Forest/export_forest.py",'--','--source',$Source))
    Invoke-WoodlandTool $python @('-B',"$PSScriptRoot/Movement/build_contact.py",'--source',$Source)
    Invoke-WoodlandTool $Blender ($background+@("$PSScriptRoot/Animal/export_animal.py",'--',$Source))
    Invoke-WoodlandTool $python @('-B',"$PSScriptRoot/Optics/make_live_audio.py")
    Invoke-WoodlandTool $python @('-B',"$PSScriptRoot/Forest/prepare_textures.py",'--source',$Source)
    Invoke-WoodlandTool $python @('-B',"$PSScriptRoot/Optics/export_camera.py",'--source',$Source)
}
Invoke-WoodlandEditor BuildLook Look SQUIRREL_LOOK_READY
Invoke-WoodlandEditor Forest/build_materials Foliage SQUIRREL_FOREST_MATERIALS_READY
Invoke-WoodlandEditor Forest/seed_finish Seed SQUIRREL_SEED_READY @('-SeedFinishOn')
Invoke-WoodlandEditor FinishLook FinishLook SQUIRREL_FINISH_READY
Invoke-WoodlandEditor Animal/build_skin Skin SQUIRREL_SKIN_READY
Invoke-WoodlandEditor Animal/build_live LiveCoat SQUIRREL_LIVE_COAT_READY
Invoke-WoodlandEditor Optics/create_eye_live LiveLens SQUIRREL_LIVE_EYE_READY
Invoke-WoodlandEditor Optics/import_live_audio AudioGame SQUIRREL_LIVE_AUDIO_READY
$extra=@()
if($RebuildMeshes){ $extra+='-WoodRebuild' }
Invoke-WoodlandEditor Map Map SQUIRREL_MAP_READY $extra
Invoke-WoodlandEditor Sequence Sequence SQUIRREL_SEQUENCE_READY
