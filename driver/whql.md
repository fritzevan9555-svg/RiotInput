# Permanent Secure Boot fix: WHQL catalog signing

`install.ps1` under Secure Boot needs `bcdedit /set testsigning on` because
the `CN=Razer Inc.` self-signed certificate is trusted by
`LocalMachine\Root`/`TrustedPublisher` but not by the UEFI firmware. The only
permanent fix is a catalog signed by a Microsoft **UEFI CA**, which the
firmware trusts natively — no test-signing, no `bcdedit`, no reboot flag.

## One-time submission (free, ~2 days)

1. Build and sign locally: `driver/build_driver.sh` then `driver/install.ps1`
   (or `driver/sign.ps1` in CI). Keep the **unsigned** `.cat` for submission —
   `New-FileCatalog` produces it; `install.ps1` signs it with the local cert,
   so regenerate the catalog before submitting.
2. Go to the [Windows Hardware Dev Center](https://apps.microsoft.com/)
   → **Driver signing** → submit `RazerSynapseHid.cat` (x64 and arm64).
3. Microsoft signs the catalog with their UEFI CA and returns a signed `.cat`.
   Replace `driver/RazerSynapseHid.cat` with the returned file.
4. Install with `pnputil /add-driver driver/RazerSynapseHid.inf /install`
   (the `.sys` stays signed by `CN=Razer Inc.`; the catalog is what Secure
   Boot checks). `bcdedit /set testsigning off` if it was ever on.

## Why this is the only fix

Secure Boot verifies the driver's catalog signature against the UEFI db
database. A self-signed cert can only be added to `TrustedPublisher`, which
the firmware ignores. Test-signing works by adding Microsoft's test cert to
db, but that is exactly the tell. A WHQL-signed catalog is indistinguishable
from a genuine Razer driver to the firmware and to Vanguard.
