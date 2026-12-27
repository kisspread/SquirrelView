#requires -Version 7.2
[CmdletBinding()]
param(
    [ValidatePattern('^[A-Za-z0-9_-]+$')][string]$Take='Film',
    [ValidateRange(0,899)][int]$First=0,
    [ValidateRange(0,899)][int]$Last=899,
    [ValidateRange(320,7680)][int]$Width=3840,
    [ValidateRange(1,1024)][int]$Samples=96,
    [ValidateRange(1,16)][int]$Bounces=7,
    [ValidateRange(1,900)][int]$Batch=90,
    [int]$Workers=5,
    [float]$Gain=1,
    [float[]]$Balance=@(1,1,1),
    [float]$Aperture=1,
    [string[]]$Options=@(),
    [switch]$SkipBuild,
    [switch]$CaptureOnly,
    [switch]$FinishOnly,
    [switch]$Temporal
)
$ErrorActionPreference='Stop'
$root=Split-Path (Split-Path $PSScriptRoot)
$out="$root/Saved/Experiments/SquirrelView"
$plates="$out/$Take"
$height=[int]($Width*9/16)
if ($First -gt $Last -or ($Width%16) -or $Balance.Count -ne 3 -or ($CaptureOnly -and $FinishOnly)) {throw 'Invalid range, scale, white balance or output mode'}
New-Item -ItemType Directory -Force -Path $plates | Out-Null
$profile=[ordered]@{width=$Width; height=$height; samples=$Samples; bounces=$Bounces; aperture=$Aperture; options=$Options; autoSteps=$true; shutter=0.42}
$config=ConvertTo-Json -InputObject $profile -Compress
if(Test-Path -LiteralPath "$plates/scene.json") {
    $saved=(Get-Content -Raw -LiteralPath "$plates/scene.json").Trim()
    if ($config -cne $saved -and !$FinishOnly) { throw "Render settings differ from $plates/scene.json. Use a new -Take to preserve these frames." }
} elseif (!$FinishOnly) {
    if (Get-ChildItem -LiteralPath $plates -Filter '*.rgba16f' -File) { throw "Render settings unknown for $plates. Use a new -Take." }
    Set-Content -LiteralPath "$plates/scene.json" -Value $config -Encoding utf8NoBOM
}
function Get-WoodlandMissing([int]$Begin,[int]$End) {
    for($i=$Begin; $i -le $End; ++$i) {
        $file=Join-Path $plates ("f{0:D4}.rgba16f" -f $i)
        if(!(Test-Path -LiteralPath $file) -or (Get-Item -LiteralPath $file).Length -ne $Width*$height*8) { $i }
    }
}
if (!$FinishOnly) {
    if (!$SkipBuild) { & "$root/Scripts/Start.ps1" Build }
    $remaining=@(Get-WoodlandMissing $First $Last)
    $need=[int64]$remaining.Count*$Width*$height*8
    $drive=Get-PSDrive -Name (Get-Item -LiteralPath $out).PSDrive.Name
    if ($drive.Free -lt ($need+5GB)) {throw "Insufficient space for $need bytes of RGBA16F plus encoding and working space"}
    for ($start=$First; $start -le $Last; $start+=$Batch) {
        $end=[math]::Min($start+$Batch-1,$Last)
        if (!(Get-WoodlandMissing $start $end).Count) {continue}
        $tag='{0}-{1:D4}-{2:D4}' -f $Take,$start,$end
        Write-Host "Rendering $tag"
        & "$PSScriptRoot/Capture.ps1" -Take $Take -Frames "$start-$end" -LogName $tag -Width $Width -Steps 1 -AutoSteps -Samples $Samples -Bounces $Bounces -Aperture $Aperture -Resume -Options $Options
        $missing=@(Get-WoodlandMissing $start $end)
        if ($missing.Count) { throw "Incomplete batch $tag. Re-run to resume. Missing $missing" }
    }
}
if ($CaptureOnly) {return}
$name=if ($First -eq 0 -and $Last -eq 899 -and $Take -eq 'Film') {'SquirrelView_UE'} else {"$Take-$First-$Last"}
$movie="$out/$name.mp4"
$python="$out/Optics/venv/Scripts/python.exe"
if (!(Test-Path -LiteralPath $python)) {
    & uv venv --python 3.13 "$out/Optics/venv"
    if ($LASTEXITCODE) {throw 'Python setup failed'}
    & uv pip install --python $python -r "$PSScriptRoot/Optics/requirements.txt"
    if ($LASTEXITCODE) {throw 'Dependency installation failed'}
}
$extra=@()
if ($Temporal) { $extra+='--temporal' }
& $python -B "$PSScriptRoot/Optics/finish.py" --input $plates --frames "$First-$Last" --gain $Gain --native-aperture $Aperture --balance @Balance --workers $Workers --video $movie --crf 15 @extra
if ($LASTEXITCODE) {throw 'Finishing failed'}
& $python -B "$PSScriptRoot/Inspect.py" $movie --first $First --last $Last
if ($LASTEXITCODE) {throw 'Movie inspection failed'}
Write-Host $movie
