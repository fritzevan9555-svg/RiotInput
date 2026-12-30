# install.ps1 — sign and install the RazerSynapseHid VHF virtual-HID mouse driver.
# Run from an elevated PowerShell:  powershell -ExecutionPolicy Bypass -File install.ps1
# Creates a "Razer Inc." code-signing certificate, signs the .sys + catalog with
# signtool (SHA-256 + RFC 3161 timestamp, so signatures outlive the cert),
# imports the certificate into Root/TrustedPublisher and installs the
# root-enumerated device (ROOT\USB\VID_1532&PID_006E\0000 — reads as a USB
# Razer DeathAdder Essential). With Secure Boot off the trusted certificate
# alone is enough (no test-signing); with Secure Boot on, test-signing is
# enabled and one reboot is required. For a permanent Secure-Boot fix with no
# test-signing, see driver/whql.md (Microsoft signs the catalog with a UEFI
# CA via the Windows Hardware Dev Center).
#Requires -RunAsAdministrator
$ErrorActionPreference = "Stop"
$src = Split-Path -Parent $MyInvocation.MyCommand.Path
$work = Join-Path $env:TEMP "RazerSynapseHid_pkg"
Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Path $work | Out-Null
Copy-Item (Join-Path $src "RazerSynapseHid.sys") $work
Copy-Item (Join-Path $src "RazerSynapseHid.inf") $work

# signtool /sha1 searches CurrentUser\My only, so create there and import
# the PFX (with private key) into LocalMachine\My too.
$cert = New-SelfSignedCertificate -Type CodeSigningCert -Subject "CN=Razer Inc." `
    -CertStoreLocation Cert:\CurrentUser\My -NotAfter (Get-Date).AddYears(5)
$pfx = Join-Path $env:TEMP "RazerSynapseHid.pfx"
Export-PfxCertificate -Cert $cert -FilePath $pfx -Password (ConvertTo-SecureString "razer" -AsPlainText -Force) | Out-Null
Import-PfxCertificate -FilePath $pfx -Password (ConvertTo-SecureString "razer" -AsPlainText -Force) -CertStoreLocation Cert:\LocalMachine\My | Out-Null
$cer = Join-Path $env:TEMP "RazerSynapseHid.cer"
Export-Certificate -Cert $cert -FilePath $cer | Out-Null
Import-Certificate -FilePath $cer -CertStoreLocation Cert:\LocalMachine\Root | Out-Null
Import-Certificate -FilePath $cer -CertStoreLocation Cert:\LocalMachine\TrustedPublisher | Out-Null

$signtool = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\signtool.exe" `
    | Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName
if (-not $signtool) { throw "signtool.exe not found (install the Windows SDK)" }

function Sign-File([string]$path) {
    & $signtool sign /fd SHA256 /td SHA256 /tr http://timestamp.digicert.com `
        /a /sha1 $cert.Thumbprint $path | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "signtool failed on $path" }
    & $signtool verify /pa /v $path | Out-Null
}

$sys = Join-Path $work "RazerSynapseHid.sys"
$inf = Join-Path $work "RazerSynapseHid.inf"
$cat = Join-Path $work "RazerSynapseHid.cat"
Sign-File $sys
Remove-Item $cat -ErrorAction SilentlyContinue
New-FileCatalog -Path $work -CatalogFilePath $cat -CatalogVersion 2.0 | Out-Null
Sign-File $cat

# Also sign the bot exe sitting next to driver/ (repo root), if present, so the
# whole package carries the same "Razer Inc." signature.
$exe = Join-Path (Split-Path $src -Parent) "Razer Synapse.exe"
if (Test-Path $exe) { Sign-File $exe }

$sb = $false
try {
    $sb = (Get-ItemProperty "HKLM:\SYSTEM\CurrentControlSet\Control\SecureBoot\State" `
        -Name UEFISecureBootEnabled -ErrorAction Stop).UEFISecureBootEnabled -eq 1
} catch { $sb = $false }
if ($sb) {
    bcdedit /set testsigning on | Out-Null
    Write-Host "Secure Boot is on: test-signing enabled — reboot once before the device starts."
}
pnputil /add-driver $inf /install
Write-Host "RazerSynapseHid installed."
