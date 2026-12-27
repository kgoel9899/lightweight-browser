# Makes the Microsoft Store package on Windows, with the tools of the Windows SDK:
#   ./store/pack.ps1 cpp/build/Feather.exe        writes store/out/Feather-<version>.msix
# It isn't signed. The Store does that; tests/store.ps1 signs a copy for a test installation.
param([string]$Exe = 'cpp/build/Feather.exe')
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot; $out = "$here/out"; $dir = "$out/files"
$sdk = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\10.*\x64\makeappx.exe" | Sort-Object { [version]$_.Directory.Parent.Name } | Select-Object -Last 1
if (-not $sdk) { throw 'The Windows SDK is needed: winget install Microsoft.WindowsSDK.10.0.26100' }
$id = Get-Content "$here/identity.json" -Raw | ConvertFrom-Json
if (Test-Path $out) { Remove-Item $out -Recurse }
New-Item "$dir/Assets" -ItemType Directory | Out-Null
Copy-Item $Exe "$dir/Feather.exe"
Copy-Item "$here/Assets/*.png" "$dir/Assets"
Copy-Item "$here/../third_party/THIRD-PARTY-NOTICES.txt" $dir
Copy-Item "$here/../LICENSE" "$dir/LICENSE.txt"
$xml = Get-Content "$here/AppxManifest.xml" -Raw
foreach ($p in $id.PSObject.Properties) { $xml = $xml.Replace("@$($p.Name)@", [Security.SecurityElement]::Escape($p.Value)) }
[IO.File]::WriteAllText("$dir/AppxManifest.xml", $xml)
function Run($tool, $arguments) { & "$($sdk.DirectoryName)\$tool.exe" @arguments | Out-Host; if ($LASTEXITCODE) { throw "$tool failed" } }
# The list of icon sizes, so that Windows can pick the right one.
Run makepri @('createconfig', '/cf', "$out/priconfig.xml", '/dq', 'en-US', '/o')
$c = [xml](Get-Content "$out/priconfig.xml"); $c.resources.RemoveChild($c.resources.packaging) | Out-Null; $c.Save("$out/priconfig.xml")  # one file for all
Run makepri @('new', '/pr', $dir, '/cf', "$out/priconfig.xml", '/of', "$dir/resources.pri", '/mn', "$dir/AppxManifest.xml", '/o')
$file = "$out/Feather-$($id.version).msix"
Run makeappx @('pack', '/d', $dir, '/p', $file, '/o')
"$file, $([math]::Round((Get-Item $file).Length / 1KB)) KB"
