param([ValidatePattern('^[a-z0-9-]+$')][string]$Label='baseline')
$ErrorActionPreference='Stop'
$root=(Resolve-Path (Join-Path $PSScriptRoot '..')).Path
Set-Location -LiteralPath $root
$docker=(Get-Command docker.exe -ErrorAction Stop).Source
& (Join-Path $PSScriptRoot 'invoke-hidden.ps1') -FilePath $docker -Arguments @(
  'run','--rm','-e',('GOLGO_TILE_PROBE_LABEL='+$Label),'-v',($root.Replace('\','/')+':/work'),'-w','/work',
  'kallistios/dc-kos-toolchain@sha256:759066b3bc0d162d7e1fec4f20107446f5df255f57a8c6b80d10b44723107b56','bash','tools/dreamcast/build-tile-probe.sh'
) -Log ('build-cycle-root/native-tile-probe-build-'+$Label)
