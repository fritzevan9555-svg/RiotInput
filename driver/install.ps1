# install.ps1 — sign and install the RazerVHid VHF virtual-HID mouse driver.
# Run from an elevated PowerShell:  powershell -ExecutionPolicy Bypass -File install.ps1
# Creates a "Razer Inc." self-signed test certificate, signs the .sys + catalog,
# imports the certificate into Root/TrustedPublisher, enables test-signing and
# installs the root-enumerated device (ROOT\RAZERHID\0000). Reboot if
# test-signing was previously off.
#Requires -RunAsAdministrator
$ErrorActionPreference = "Stop"
$src = Split-Path -Parent $MyInvocation.MyCommand.Path
$work = Join-Path $env:TEMP "RazerVHid_pkg"
Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Path $work | Out-Null
Copy-Item (Join-Path $src "RazerVHid.sys") $work
Copy-Item (Join-Path $src "RazerVHid.inf") $work

$cert = New-SelfSignedCertificate -Type CodeSigningCert -Subject "CN=Razer Inc." `
    -CertStoreLocation Cert:\LocalMachine\My -NotAfter (Get-Date).AddYears(5)
$cer = Join-Path $env:TEMP "RazerVHid.cer"
Export-Certificate -Cert $cert -FilePath $cer | Out-Null
Import-Certificate -FilePath $cer -CertStoreLocation Cert:\LocalMachine\Root | Out-Null
Import-Certificate -FilePath $cer -CertStoreLocation Cert:\LocalMachine\TrustedPublisher | Out-Null

$sys = Join-Path $work "RazerVHid.sys"
$inf = Join-Path $work "RazerVHid.inf"
$cat = Join-Path $work "RazerVHid.cat"
Set-AuthenticodeSignature -FilePath $sys -Certificate $cert -HashAlgorithm SHA256 | Out-Null
Remove-Item $cat -ErrorAction SilentlyContinue
New-FileCatalog -Path $work -CatalogFilePath $cat -CatalogVersion 2.0 | Out-Null
Set-AuthenticodeSignature -FilePath $cat -Certificate $cert -HashAlgorithm SHA256 | Out-Null

bcdedit /set testsigning on | Out-Null
pnputil /add-driver $inf /install
Write-Host "RazerVHid installed. Reboot once if test-signing was previously off."
