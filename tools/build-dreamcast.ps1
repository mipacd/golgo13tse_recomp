# Default Dreamcast entry point: the independent native game, without NESRecomp.
param([string]$Image='kallistios/dc-kos-toolchain@sha256:759066b3bc0d162d7e1fec4f20107446f5df255f57a8c6b80d10b44723107b56',
      [switch]$Demo,
      [switch]$Diagnostics,
      [switch]$SideScrollProbeOnly,
      [switch]$ScalarQuadProbe,
      [switch]$SkipGpuProbes,
      [switch]$ActorAimProbe,
      [string]$Destination='dist/Golgo13-Dreamcast-Native')
$ErrorActionPreference='Stop'
$PSBoundParameters['Destination']=$Destination
& (Join-Path $PSScriptRoot 'build-dreamcast-native.ps1') @PSBoundParameters
if($LASTEXITCODE -ne 0){exit $LASTEXITCODE}
