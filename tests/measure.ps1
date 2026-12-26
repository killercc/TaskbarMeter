param(
    [ValidateRange(10, 3600)][int]$Seconds = 60
)
$ErrorActionPreference = 'Stop'
$meter = Get-Process -Name TaskbarMeter
if (@($meter).Count -ne 1) { throw 'Expected one running instance of TaskbarMeter.' }
$started = $meter.TotalProcessorTime.TotalSeconds
$timer = [System.Diagnostics.Stopwatch]::StartNew()
$sample = while ($timer.Elapsed.TotalSeconds -lt $Seconds) {
    Start-Sleep -Seconds 2
    $meter.Refresh()
    if ($meter.HasExited) { throw 'TaskbarMeter exited during the test.' }
    [pscustomobject]@{
        PrivateMiB    = $meter.PrivateMemorySize64 / 1MB
        WorkingSetMiB = $meter.WorkingSet64 / 1MB
        Threads       = $meter.Threads.Count
        Handles       = $meter.HandleCount
    }
}
$duration = $timer.Elapsed.TotalSeconds
$cpu = $meter.TotalProcessorTime.TotalSeconds - $started
[pscustomobject]@{
    ProcessId          = $meter.Id
    DurationSeconds    = [math]::Round($duration, 2)
    CpuSeconds         = $cpu
    AverageCpuPercent  = [math]::Round(100 * $cpu / $duration / [Environment]::ProcessorCount, 5)
    LogicalProcessors  = [Environment]::ProcessorCount
    PeakPrivateMiB     = ($sample | Measure-Object -Property PrivateMiB -Maximum).Maximum
    LastPrivateMiB     = $sample[-1].PrivateMiB
    PeakWorkingSetMiB  = ($sample | Measure-Object -Property WorkingSetMiB -Maximum).Maximum
    LastWorkingSetMiB  = $sample[-1].WorkingSetMiB
    InitialThreads     = $sample[0].Threads
    LastThreads        = $sample[-1].Threads
    InitialHandles     = $sample[0].Handles
    LastHandles        = $sample[-1].Handles
}
