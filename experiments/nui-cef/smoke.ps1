# Smoke-test the installed runtime rather than the unbundled build directory.
param(
  [Parameter(Mandatory)][string]$PreviewDir,
  [Parameter(Mandatory)][string]$Report
)
$ErrorActionPreference = 'Stop'
$dir = (Resolve-Path -LiteralPath $PreviewDir).Path
$exe = Join-Path $dir 'vimp_nui_cef.exe'
$reportPath = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Report)
if (Test-Path -LiteralPath $reportPath) { Remove-Item -LiteralPath $reportPath }
$p = Start-Process -FilePath $exe -WorkingDirectory $dir -ArgumentList @('--smoke', ('"--smoke-report={0}"' -f $reportPath)) -PassThru
if (-not $p.WaitForExit(45000)) {
  $p.Kill($true)
  throw 'The installed CEF preview did not exit within 45 seconds.'
}
if (-not (Test-Path -LiteralPath $reportPath -PathType Leaf)) {
  throw "The installed CEF preview wrote no report (exit $($p.ExitCode))."
}
$json = Get-Content -LiteralPath $reportPath -Raw
Write-Output $json
$r = $json | ConvertFrom-Json
if ($p.ExitCode -ne 0 -or $r.pass -ne $true -or $r.marker_painted -ne $true -or
    $r.browser_closed -ne $true -or $r.frames -lt 1 -or $r.width -lt 1 -or $r.height -lt 1) {
  throw "CEF preview failed off-screen paint or clean-shutdown verification (exit $($p.ExitCode))."
}
