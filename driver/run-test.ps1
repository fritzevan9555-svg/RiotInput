# run-test.ps1 — load RazerSynapseHid + IOCTL round-trip, logging to
# C:\driver-test.log. Run under a hard timeout by the workflow (a hung
# PnP device start must never wedge the upload step).
$log = "C:\driver-test.log"
Remove-Item $log -ErrorAction SilentlyContinue
function Log([string]$m) { "$([DateTime]::UtcNow.ToString('HH:mm:ss')) $m" | Add-Content $log; Write-Host $m }
function Run-WithTimeout([string]$file, [string[]]$a, [int]$secs) {
  # -ArgumentList must be an ARRAY: a joined string is passed as one
  # quoted argv, so pnputil/sc print usage and exit instantly.
  $p = Start-Process -FilePath $file -ArgumentList $a -PassThru -NoNewWindow -RedirectStandardOutput "$env:RUNNER_TEMP\out.txt" -RedirectStandardError "$env:RUNNER_TEMP\err.txt"
  if (-not $p.WaitForExit($secs * 1000)) { $p.Kill(); Log "$file timed out after ${secs}s"; return -1 }
  Log (Get-Content "$env:RUNNER_TEMP\out.txt" -Raw -ErrorAction SilentlyContinue)
  Log (Get-Content "$env:RUNNER_TEMP\err.txt" -Raw -ErrorAction SilentlyContinue)
  return $p.ExitCode
}
$rc = Run-WithTimeout "pnputil.exe" @("/add-driver", "$PWD\driver\RazerSynapseHid.inf", "/install") 60
Log "pnputil /install rc=$rc"
# DeviceAdd runs during PnP start; poll for the kernel log line
# before test_hid so a slow start is not mistaken for a failure.
foreach ($i in 1..10) {
  if ((Get-Content $log -Raw -ErrorAction SilentlyContinue) -match "DeviceAdd: started") { break }
  Start-Sleep -Seconds 2
}
$rc = Run-WithTimeout "sc.exe" @("query", "RazerSynapseHid") 15
Log "sc query rc=$rc"
$rc = Run-WithTimeout "pnputil.exe" @("/enum-devices", "/connected", "/class", "HIDClass") 30
Log "pnputil /enum-devices rc=$rc"
Log "running test_hid..."
$rc = Run-WithTimeout "$PWD\driver\test_hid.exe" @() 45
Log "test_hid rc=$rc"
$cc = "HKLM:\SYSTEM\CurrentControlSet\Control\CrashControl"
Log "LastBugCheck: $((Get-ItemProperty $cc -Name LastBugCheck -ErrorAction SilentlyContinue).LastBugCheck)"
try { Get-WinEvent -FilterHashtable @{LogName='System'; Id=1001} -MaxEvents 3 -ErrorAction Stop | Format-List TimeCreated, Message | Out-String | ForEach-Object { Log $_ } } catch { Log "no BugCheck events" }
