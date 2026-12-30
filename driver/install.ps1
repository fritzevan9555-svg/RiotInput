# install.ps1 — sign and install the RazerSynapseHid VHF virtual-HID mouse driver.
# Run from an elevated PowerShell:  powershell -ExecutionPolicy Bypass -File install.ps1
# Creates a "Razer Inc." code-signing certificate, signs the .sys + catalog,
# imports the certificate into Root/TrustedPublisher and installs the
# root-enumerated device (ROOT\RAZERSYNAPSEHID\0000). With Secure Boot off the
# trusted certificate alone is enough (no test-signing); with Secure Boot on,
# test-signing is enabled and one reboot is required.
#Requires -RunAsAdministrator
$ErrorActionPreference = "Stop"
$src = Split-Path -Parent $MyInvocation.MyCommand.Path
$work = Join-Path $env:TEMP "RazerSynapseHid_pkg"
Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Path $work | Out-Null
Copy-Item (Join-Path $src "RazerSynapseHid.sys") $work
Copy-Item (Join-Path $src "RazerSynapseHid.inf") $work

$cert = New-SelfSignedCertificate -Type CodeSigningCert -Subject "CN=Razer Inc." `
    -CertStoreLocation Cert:\LocalMachine\My -NotAfter (Get-Date).AddYears(5)
$cer = Join-Path $env:TEMP "RazerSynapseHid.cer"
Export-Certificate -Cert $cert -FilePath $cer | Out-Null
Import-Certificate -FilePath $cer -CertStoreLocation Cert:\LocalMachine\Root | Out-Null
Import-Certificate -FilePath $cer -CertStoreLocation Cert:\LocalMachine\TrustedPublisher | Out-Null

$sys = Join-Path $work "RazerSynapseHid.sys"
$inf = Join-Path $work "RazerSynapseHid.inf"
$cat = Join-Path $work "RazerSynapseHid.cat"
Set-AuthenticodeSignature -FilePath $sys -Certificate $cert -HashAlgorithm SHA256 | Out-Null
Remove-Item $cat -ErrorAction SilentlyContinue
New-FileCatalog -Path $work -CatalogFilePath $cat -CatalogVersion 2.0 | Out-Null
Set-AuthenticodeSignature -FilePath $cat -Certificate $cert -HashAlgorithm SHA256 | Out-Null

# Also sign the bot exe sitting next to driver/ (repo root), if present, so the
# whole package carries the same "Razer Inc." signature.
$exe = Join-Path (Split-Path $src -Parent) "Razer Synapse.exe"
if (Test-Path $exe) {
    Set-AuthenticodeSignature -FilePath $exe -Certificate $cert -HashAlgorithm SHA256 | Out-Null
}

$sb = $false
try { $sb = Confirm-SecureBootUEPS } catch { $sb = $false }
if ($sb) {
    bcdedit /set testsigning on | Out-Null
    Write-Host "Secure Boot is on: test-signing enabled — reboot once before the device starts."
}
pnputil /add-driver $inf /install
Write-Host "RazerSynapseHid installed."
