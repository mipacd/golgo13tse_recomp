param([string]$Image='kallistios/dc-kos-toolchain@sha256:759066b3bc0d162d7e1fec4f20107446f5df255f57a8c6b80d10b44723107b56',
      [switch]$Demo,
      [switch]$Diagnostics,
      [switch]$SideScrollProbeOnly,
      [switch]$ScalarQuadProbe,
      [switch]$SkipGpuProbes,
      [switch]$ActorAimProbe,
      [string]$Destination='dist/Golgo13-Dreamcast-Native')
$ErrorActionPreference='Stop'
if($SideScrollProbeOnly -and $SkipGpuProbes){throw 'Cannot skip a specifically requested GPU probe.'}
if($SideScrollProbeOnly -and $ActorAimProbe){throw 'Actor aiming and side-scroll-only probes require separate invocations.'}
$root=(Resolve-Path (Join-Path $PSScriptRoot '..')).Path
Set-Location -LiteralPath $root
$artifactPath=[IO.Path]::GetFullPath((Join-Path $root $Destination))
if(-not $artifactPath.StartsWith($root+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)) {
  throw 'Dreamcast output must stay inside this workspace.'
}
$artifactRelative=$artifactPath.Substring($root.Length+1).Replace('\','/')
$docker=(Get-Command docker.exe -ErrorAction Stop).Source
$buildLog=if($SideScrollProbeOnly){if($ScalarQuadProbe){'build-cycle-root/native-dreamcast-sidescroll-scalar-build'}else{'build-cycle-root/native-dreamcast-sidescroll-build'}}else{'build-cycle-root/native-dreamcast-build'}
& (Join-Path $PSScriptRoot 'invoke-hidden.ps1') -FilePath $docker -Arguments @(
  'run','--rm','-e',('GOLGO_NATIVE_DC_DEMO='+[int]$Demo.IsPresent),
  '-e',('GOLGO_NATIVE_DC_DIAGNOSTICS='+[int]$Diagnostics.IsPresent),
  '-e',('GOLGO_NATIVE_DC_SIDESCROLL_ONLY='+[int]$SideScrollProbeOnly.IsPresent),'-v',($root.Replace('\','/')+':/work'),'-w','/work',
  '-e',('GOLGO_NATIVE_DC_SCALAR_QUADS='+[int]$ScalarQuadProbe.IsPresent),
  '-e',('GOLGO_NATIVE_DC_SKIP_GPU_PROBES='+[int]$SkipGpuProbes.IsPresent),
  '-e',('GOLGO_NATIVE_DC_ACTOR_AIM_PROBE='+[int]$ActorAimProbe.IsPresent),
  '-e',('GOLGO_NATIVE_DC_OUTPUT='+$artifactRelative),
  $Image,'bash','tools/dreamcast/build-native.sh'
) -Log $buildLog
