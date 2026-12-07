param(
    [string]$LogPath = (Join-Path $PSScriptRoot "knomi-soak-$(Get-Date -Format 'yyyyMMdd-HHmmss').jsonl"),
    [ValidateRange(-1, 2147483647)]
    [int]$DurationSeconds = -1
)

$url = 'http://192.168.0.74/api/status'
$log = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($LogPath)
Write-Host "Writing log to: $log"
$clock = [Diagnostics.Stopwatch]::StartNew()
$next = 0

do {
    $sample = [ordered]@{
        utc = (Get-Date).ToUniversalTime().ToString('o')
        elapsed_s = [math]::Round($clock.Elapsed.TotalSeconds, 1)
    }
    try {
        $sample['status'] = Invoke-RestMethod -Uri $url -TimeoutSec 10 -ErrorAction Stop
    } catch {
        $sample['error'] = $_.Exception.Message
    }

    $sample | ConvertTo-Json -Depth 10 -Compress |
        Add-Content -LiteralPath $log -Encoding UTF8 -ErrorAction Stop

    $elapsed = [TimeSpan]::FromSeconds($sample.elapsed_s).ToString('d\.hh\:mm\:ss')
    if ($sample.Contains('error')) {
        Write-Warning "[$elapsed elapsed] Status unavailable: $($sample.error)"
    } else {
        $status = $sample.status
        $uptime = [TimeSpan]::FromSeconds($status.uptime).ToString('d\.hh\:mm\:ss')
        $link = if ($status.printer.link) { 'linked' } else { 'disconnected' }
        Write-Host ('[{0} elapsed] Uptime {1} | Printer {2} ({3}) | Heap free/largest {4}/{5} KiB | Reconnects {6} | JSON errors {7}' -f
            $elapsed, $uptime, $status.printer.state, $link, [math]::Round($status.heap.free / 1KB, 1),
            [math]::Round($status.heap.largest / 1KB, 1), $status.printer.reconnects, $status.printer.json_errors)
    }

    if ($DurationSeconds -ge 0 -and $next -ge $DurationSeconds) { break }
    $next += 30
    if ($DurationSeconds -ge 0) { $next = [math]::Min($next, $DurationSeconds) }
    $wait = [math]::Max(0, $next - $clock.Elapsed.TotalSeconds)
    Start-Sleep -Milliseconds ([int][math]::Ceiling($wait * 1000))
} while ($true)

Write-Host "Log: $log"