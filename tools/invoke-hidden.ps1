param(
    [Parameter(Mandatory=$true)][string]$FilePath,
    [string[]]$Arguments = @(),
    [string]$Log = 'build-cycle-root/hidden-command'
)
$ErrorActionPreference = 'Stop'
$logBase = if ([IO.Path]::IsPathRooted($Log)) { $Log } else { Join-Path (Get-Location).Path $Log }
$logBase = [IO.Path]::GetFullPath($logBase)
[void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($logBase))
$info = New-Object System.Diagnostics.ProcessStartInfo
$info.FileName = $FilePath
# Windows argument quoting, including trailing backslashes before a quote.
$quoted = foreach ($arg in $Arguments) {
    '"' + [regex]::Replace([regex]::Replace($arg, '(\\*)"', '$1$1\"'), '(\\+)$', '$1$1') + '"'
}
$info.Arguments = $quoted -join ' '
$info.WorkingDirectory = (Get-Location).Path
$info.UseShellExecute = $false
$info.CreateNoWindow = $true
$info.WindowStyle = [System.Diagnostics.ProcessWindowStyle]::Hidden
$info.RedirectStandardOutput = $true
$info.RedirectStandardError = $true
$process = New-Object System.Diagnostics.Process
$process.StartInfo = $info
[void]$process.Start()
$stdout = $process.StandardOutput.ReadToEndAsync()
$stderr = $process.StandardError.ReadToEndAsync()
$process.WaitForExit()
$stdout.Result | Set-Content -LiteralPath "$logBase.out.log"
$stderr.Result | Set-Content -LiteralPath "$logBase.err.log"
Write-Output "Exit code: $($process.ExitCode). Logs: $Log.out.log, $Log.err.log"
if ($process.ExitCode -ne 0) { Write-Output $stderr.Result; Write-Output $stdout.Result }
exit $process.ExitCode
