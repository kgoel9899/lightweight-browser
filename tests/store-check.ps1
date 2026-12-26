# Runs the Windows App Certification Kit, the check that Microsoft asks for before an app is sent to the Store.
param([string]$Package)
$kit = "${env:ProgramFiles(x86)}\Windows Kits\10\App Certification Kit\appcert.exe"
if (-not (Test-Path $kit)) { 'The App Certification Kit is not on this machine, so nothing was checked.'; exit 0 }
$report = "$PSScriptRoot\out\store-check.xml"; New-Item (Split-Path $report) -ItemType Directory -Force | Out-Null
if (Test-Path $report) { Remove-Item $report }
& $kit reset | Out-Null
& $kit test -appxpackagepath (Resolve-Path $Package).Path -reportoutputpath $report | Select-Object -Last 15
if (-not (Test-Path $report)) { 'no report was written'; exit 1 }
$r = [xml](Get-Content $report)
"Overall: $($r.REPORT.OVERALL_RESULT)"
foreach ($t in $r.SelectNodes('//TEST')) { "  {0,-8} {1}" -f $t.RESULT.InnerText.Trim(), $t.NAME; foreach ($m in $t.SelectNodes('MESSAGES/MESSAGE')) { "             $($m.TEXT)" } }
exit [int]($r.REPORT.OVERALL_RESULT -eq 'FAIL')
