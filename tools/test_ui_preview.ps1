# Render two existing, deterministic sample scenes. This is an offline HUD
# smoke test, not evidence that the real game or an HTML NUI composited a frame.
param([Parameter(Mandatory = $true)][string]$Exe)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$exePath = (Resolve-Path -LiteralPath $Exe).Path
$dir = Join-Path ([System.IO.Path]::GetTempPath()) ("vimp-hud-" + [guid]::NewGuid())
[void][IO.Directory]::CreateDirectory($dir)
$w = 960
$h = 540
$background = [Drawing.Color]::FromArgb(255, 110, 93, 73)
$oldTemp = $env:TEMP
$oldTmp = $env:TMP
$oldTheme = $env:VIMP_PREVIEW_THEME
try {
    # The kit caches rasterized strings in TEMP. Share nothing with other runs.
    $env:TEMP = $dir
    $env:TMP = $dir
    Remove-Item Env:VIMP_PREVIEW_THEME -ErrorAction SilentlyContinue
    $base = Join-Path $dir 'background.png'
    $bitmap = [Drawing.Bitmap]::new($w, $h)
    try {
        $graphics = [Drawing.Graphics]::FromImage($bitmap)
        try { $graphics.Clear($background) } finally { $graphics.Dispose() }
        $bitmap.Save($base, [Drawing.Imaging.ImageFormat]::Png)
    } finally { $bitmap.Dispose() }

    $samples = @{}
    foreach ($scene in @(4,17)) {
        $path = Join-Path $dir "scene-$scene.png"
        & $exePath $base $path $w $h $scene
        if ($LASTEXITCODE -ne 0) { throw "ui_preview failed for scene $scene ($LASTEXITCODE)" }
        $frame = [Drawing.Bitmap]::new($path)
        try {
            if ($frame.Width -ne $w -or $frame.Height -ne $h) { throw "Wrong size: scene $scene" }
            # F2: centred settings panel. F8: wide console at the top. A flat
            # dim overlay must fail; do not compare exact font rasterization.
            $roi = if ($scene -eq 4) { @(335,95,625,425) } else { @(10,10,945,230) }
            $colors = [Collections.Generic.HashSet[int]]::new()
            for ($y=$roi[1]; $y -lt $roi[3]; $y+=3) {
                for ($x=$roi[0]; $x -lt $roi[2]; $x+=3) {
                    [void]$colors.Add($frame.GetPixel($x,$y).ToArgb())
                }
            }
            if ($colors.Count -lt 12) { throw "Scene $scene is blank or has no expected panel content" }
            $grid = [Collections.Generic.List[int]]::new()
            for ($y=10; $y -lt $h; $y+=10) {
                for ($x=10; $x -lt $w; $x+=10) { $grid.Add($frame.GetPixel($x,$y).ToArgb()) }
            }
            $samples[$scene] = $grid
        } finally { $frame.Dispose() }
    }
    $different = 0
    for ($i=0; $i -lt $samples[4].Count; ++$i) {
        if ($samples[4][$i] -ne $samples[17][$i]) { ++$different }
    }
    if ($different -lt $samples[4].Count * 0.10) { throw 'F2 and F8 unexpectedly rendered alike' }
    Write-Output 'F2 and F8 HUD previews: expected dimensions, visible details, distinct scenes.'
} finally {
    $env:TEMP = $oldTemp
    $env:TMP = $oldTmp
    $env:VIMP_PREVIEW_THEME = $oldTheme
    if (Test-Path -LiteralPath $dir) { Remove-Item -LiteralPath $dir -Recurse -Force }
}
