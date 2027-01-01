# run-test.ps1 — load RazerSynapseHid + IOCTL round-trip, logging to
# C:\driver-test.log. Deliberately NO Kill(): TerminateProcess blocks
# forever when a thread spins in kernel, wedging this script forever.
# Every blocking call below is either plain & (PnP itself) or a
# WaitForExit that is simply abandoned on timeout.
$log = "C:\driver-test.log"
Remove-Item $log -ErrorAction SilentlyContinue
function Log([string]$m) { "$([DateTime]::UtcNow.ToString('HH:mm:ss')) $m" | Add-Content $log; Write-Host $m }
# BISECT: trivial run-test (log only, exit 0).
# If step 9 completes, hang is in pnputil/sc/test_hid below.
Log "run-test trivial (bisect)"
exit 0
Log "run-test start"
# Bugcheck-loop breaker: if a previous boot already ran pnputil (and the
# machine bugchecked), skip it and just report LastBugCheck. The flag
# persists across reboots, so step 9 finally completes.
if (Test-Path "C:\driver-test.done") {
  $cc = "HKLM:\SYSTEM\CurrentControlSet\Control\CrashControl"
  Log "second boot: skipping pnputil; LastBugCheck: $((Get-ItemProperty $cc -Name LastBugCheck -ErrorAction SilentlyContinue).LastBugCheck)"
  Log "run-test done"
  exit 0
}
New-Item "C:\driver-test.done" -ItemType File -Force | Out-Null
$pp = Start-Process -FilePath pnputil.exe -ArgumentList @("/add-driver", "$PWD\driver\RazerSynapseHid.inf", "/install") -PassThru -NoNewWindow -RedirectStandardOutput "$env:RUNNER_TEMP\pn.txt" -RedirectStandardError "$env:RUNNER_TEMP\pn-err.txt"
if ($pp.WaitForExit(60000)) { Log "pnputil /install rc=$($pp.ExitCode)"; Get-Content "$env:RUNNER_TEMP\pn.txt" -ErrorAction SilentlyContinue | ForEach-Object { Log $_ }; Get-Content "$env:RUNNER_TEMP\pn-err.txt" -ErrorAction SilentlyContinue | ForEach-Object { Log $_ } } else { Log "pnputil /install still running after 60s (abandoned)" }
foreach ($i in 1..10) {
  if ((Get-Content $log -Raw -ErrorAction SilentlyContinue) -match "DeviceAdd: started") { break }
  Start-Sleep -Seconds 2
}
Log "sc query:"
& sc.exe query RazerSynapseHid 2>&1 | ForEach-Object { Log $_ }
Log "running test_hid..."
$p = Start-Process -FilePath "$PWD\driver\test_hid.exe" -PassThru -NoNewWindow -RedirectStandardOutput "$env:RUNNER_TEMP\th.txt" -RedirectStandardError "$env:RUNNER_TEMP\th-err.txt"
if ($p.WaitForExit(45000)) {
  Log "test_hid rc=$($p.ExitCode)"
  Get-Content "$env:RUNNER_TEMP\th.txt" -ErrorAction SilentlyContinue | ForEach-Object { Log $_ }
  Get-Content "$env:RUNNER_TEMP\th-err.txt" -ErrorAction SilentlyContinue | ForEach-Object { Log $_ }
} else { Log "test_hid still running after 45s (abandoned)" }
$cc = "HKLM:\SYSTEM\CurrentControlSet\Control\CrashControl"
Log "LastBugCheck: $((Get-ItemProperty $cc -Name LastBugCheck -ErrorAction SilentlyContinue).LastBugCheck)"
Log "run-test done"
