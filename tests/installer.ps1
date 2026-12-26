# Installs quietly, checks what the installer promises, starts the installed copy, then removes it.
param([string]$Setup, [string]$Id)
$ErrorActionPreference = 'Stop'; $bad = 0
function Check($name, $ok) { if ($ok) { "  ok    $name" } else { "  FAIL  $name"; $script:bad++ } }
Start-Process (Resolve-Path $Setup) '/S' -Wait
$dir = "$env:LOCALAPPDATA\Programs\$Id"; $exe = Get-ChildItem "$dir\*.exe" | Where-Object Name -ne 'Uninstall.exe' | Select-Object -First 1
Check 'installs without administrator rights' ($null -ne $exe)
Check 'is in the Start menu' ((Get-ChildItem "$env:APPDATA\Microsoft\Windows\Start Menu\Programs\*.lnk").Name -match $Id.Substring(0, 7))
Check 'shows in Apps with an uninstaller' (Test-Path "HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\$Id")
Check 'can be chosen as the default browser' ((Get-ItemProperty 'HKCU:\Software\RegisteredApplications').$Id -ne $null)
$p = Start-Process $exe.FullName -PassThru; Start-Sleep 6; $p.Refresh()
Check 'the installed copy opens a window' (-not $p.HasExited -and $p.MainWindowHandle -ne 0)
$p.CloseMainWindow() | Out-Null; Start-Sleep 3; Check 'it closes cleanly' ($p.HasExited -and $p.ExitCode -eq 0); if (-not $p.HasExited) { $p.Kill() }
Start-Process "$dir\Uninstall.exe" '/S' -Wait; Start-Sleep 3
Check 'uninstalls completely' (-not (Test-Path $exe.FullName) -and -not (Test-Path "HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\$Id"))
exit $bad
