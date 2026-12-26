# Installs a copy of the Store package signed with a throwaway certificate, tries it as people would get it, removes it.
# Run it as administrator on a test machine: it trusts the certificate for as long as the test runs.
param([string]$Package)
$ErrorActionPreference = 'Stop'; $bad = 0; $root = Split-Path $PSScriptRoot
function Check($name, $ok, $got) { if ($ok) { "  ok    $name" } else { "  FAIL  $name   $got"; $script:bad++ } }
$id = Get-Content "$root/store/identity.json" -Raw | ConvertFrom-Json
$sdk = (Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\10.*\x64\signtool.exe" | Select-Object -Last 1).FullName
$cert = New-SelfSignedCertificate -Type Custom -Subject $id.publisher -KeyUsage DigitalSignature -FriendlyName 'Feather test' -CertStoreLocation Cert:\CurrentUser\My -NotAfter (Get-Date).AddDays(2) `
  -TextExtension @('2.5.29.37={text}1.3.6.1.5.5.7.3.3', '2.5.29.19={text}')
Export-Certificate -Cert $cert -FilePath "$env:TEMP\feather-test.cer" | Out-Null
Import-Certificate -FilePath "$env:TEMP\feather-test.cer" -CertStoreLocation Cert:\LocalMachine\TrustedPeople | Out-Null
$copy = "$env:TEMP\feather-test.msix"; Copy-Item (Resolve-Path $Package) $copy -Force
& $sdk sign /q /fd SHA256 /sha1 $cert.Thumbprint $copy; if ($LASTEXITCODE) { throw 'signing failed' }
try {
  Add-AppxPackage $copy
  $app = Get-AppxPackage $id.name; $alias = "$env:LOCALAPPDATA\Microsoft\WindowsApps\feather.exe"
  $data = "$env:LOCALAPPDATA\Packages\$($app.PackageFamilyName)\LocalState"
  Check 'installs' ($null -ne $app)
  Check 'is in the Start menu' ($null -ne (Get-StartApps | Where-Object AppID -eq "$($app.PackageFamilyName)!Feather")) ((Get-StartApps).AppID -join ', ')
  Check 'can be chosen for web pages' ((Get-AppxPackageManifest $app).Package.Applications.Application.Extensions.Extension.Protocol.Name -contains 'https')
  $before = Test-Path "$env:LOCALAPPDATA\Feather"
  Start-Process "shell:AppsFolder\$($app.PackageFamilyName)!Feather"; Start-Sleep 5
  $p = Get-Process Feather -ErrorAction SilentlyContinue
  Check 'opens from the Start menu' ($p -and $p.MainWindowHandle -ne 0)
  Start-Process $alias 'https://example.com/'
  for ($i = 0; $i -lt 30 -and $p.MainWindowTitle -notmatch 'Example'; $i++) { Start-Sleep 1; $p.Refresh() }   # the engine's first start sets it up
  Check 'a second start opens a page in the same window' (@(Get-Process Feather).Count -eq 1 -and $p.MainWindowTitle -match 'Example') $p.MainWindowTitle
  $p.CloseMainWindow() | Out-Null; $p.WaitForExit(8000) | Out-Null
  Check 'closes cleanly' $p.HasExited
  Check 'keeps its data in its own folder' ((Test-Path "$data\profiles.json") -and (Test-Path "$data\Engine") -and $before -eq (Test-Path "$env:LOCALAPPDATA\Feather")) ((Get-ChildItem $data).Name -join ', ')
  # The usual tests, with the installed app and a folder inside its own.
  $env:FEATHER = $alias; $env:FEATHER_CLASS = 'FeatherWindow'; $env:FEATHER_DATA = "$data\test"
  foreach ($s in 'shortcuts', 'windows-and-pages', 'menus-and-session', 'import-and-extensions', 'web-store', 'memory-saver') {
    node "$PSScriptRoot/run.mjs" $s; if ($LASTEXITCODE) { $bad++ }
  }
  Start-Sleep 3
  $app | Remove-AppxPackage; Start-Sleep 3
  Check 'uninstalls completely' (-not (Get-AppxPackage $id.name) -and -not (Test-Path $data))
} finally {
  Get-AppxPackage $id.name | Remove-AppxPackage
  Remove-Item "Cert:\LocalMachine\TrustedPeople\$($cert.Thumbprint)", "Cert:\CurrentUser\My\$($cert.Thumbprint)", $copy, "$env:TEMP\feather-test.cer" -ErrorAction SilentlyContinue
}
exit $bad
