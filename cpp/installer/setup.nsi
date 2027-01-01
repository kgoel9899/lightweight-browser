; Installer for Feather. Build with NSIS 3 on Windows or Linux (cd cpp && make installer).
; Installs for the current user only, so it needs no administrator rights.
Unicode true
SetCompressor /SOLID lzma
RequestExecutionLevel user

!ifndef APP
  !define APP "Feather"
!endif
!ifndef ID
  !define ID "Feather"            ; folder, registry names
!endif
!ifndef EXE
  !define EXE "Feather.exe"
!endif
!ifndef WNDCLASS
  !define WNDCLASS "FeatherWindow"
!endif
!ifndef VERSION
  !define VERSION "1.0.2"
!endif
!ifndef BIN
  !define BIN "../build"
!endif
!define UNINSTKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\${ID}"
!define CLIENT "Software\Clients\StartMenuInternet\${ID}"

Name "${APP}"
OutFile "${BIN}/${ID}-Setup-${VERSION}.exe"
InstallDir "$LOCALAPPDATA\Programs\${ID}"
InstallDirRegKey HKCU "${UNINSTKEY}" "InstallLocation"
BrandingText "${APP} ${VERSION}"
VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "${APP}"
VIAddVersionKey "FileDescription" "${APP} installer"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "${APP}"

!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "FileFunc.nsh"
!define MUI_ICON "../src/app.ico"
!define MUI_UNICON "../src/app.ico"
!define MUI_COMPONENTSPAGE_NODESC
!define MUI_FINISHPAGE_RUN "$INSTDIR\${EXE}"
!define MUI_FINISHPAGE_RUN_TEXT "Open ${APP} now"
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

; Ask a running copy to close first, so its file can be replaced. Its tabs come back the next time it opens.
!macro CloseRunningApp
  FindWindow $0 "${WNDCLASS}"
  ${If} $0 <> 0
    MessageBox MB_OKCANCEL|MB_ICONINFORMATION "${APP} is open. Click OK to close it and continue." /SD IDOK IDOK +2
    Abort
    ${For} $1 1 20
      FindWindow $0 "${WNDCLASS}"
      ${If} $0 = 0
        ${Break}
      ${EndIf}
      SendMessage $0 ${WM_CLOSE} 0 0 /TIMEOUT=2000
      Sleep 400
    ${Next}
    Sleep 800
  ${EndIf}
!macroend

Section "${APP}" SecMain
  SectionIn RO
  !insertmacro CloseRunningApp
  SetOutPath "$INSTDIR"
  File "/oname=${EXE}" "${BIN}/${EXE}"
  File "../../third_party/THIRD-PARTY-NOTICES.txt"
  File "/oname=LICENSE.txt" "../../LICENSE"
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  CreateShortcut "$SMPROGRAMS\${APP}.lnk" "$INSTDIR\${EXE}" "" "$INSTDIR\${EXE}" 0

  ; Lets Windows offer it under Settings > Apps > Default apps. Nothing is switched over by itself.
  WriteRegStr HKCU "Software\Classes\${ID}HTML" "" "${APP} web page"
  WriteRegStr HKCU "Software\Classes\${ID}HTML\DefaultIcon" "" "$INSTDIR\${EXE},0"
  WriteRegStr HKCU "Software\Classes\${ID}HTML\shell\open\command" "" '"$INSTDIR\${EXE}" "%1"'
  WriteRegStr HKCU "${CLIENT}" "" "${APP}"
  WriteRegStr HKCU "${CLIENT}\DefaultIcon" "" "$INSTDIR\${EXE},0"
  WriteRegStr HKCU "${CLIENT}\shell\open\command" "" '"$INSTDIR\${EXE}"'
  WriteRegStr HKCU "${CLIENT}\Capabilities" "ApplicationName" "${APP}"
  WriteRegStr HKCU "${CLIENT}\Capabilities" "ApplicationIcon" "$INSTDIR\${EXE},0"
  WriteRegStr HKCU "${CLIENT}\Capabilities" "ApplicationDescription" "A small, fast web browser that uses less memory."
  WriteRegStr HKCU "${CLIENT}\Capabilities\StartMenu" "StartMenuInternet" "${ID}"
  WriteRegStr HKCU "${CLIENT}\Capabilities\URLAssociations" "http" "${ID}HTML"
  WriteRegStr HKCU "${CLIENT}\Capabilities\URLAssociations" "https" "${ID}HTML"
  WriteRegStr HKCU "${CLIENT}\Capabilities\FileAssociations" ".html" "${ID}HTML"
  WriteRegStr HKCU "${CLIENT}\Capabilities\FileAssociations" ".htm" "${ID}HTML"
  WriteRegStr HKCU "${CLIENT}\Capabilities\FileAssociations" ".pdf" "${ID}HTML"
  WriteRegStr HKCU "Software\RegisteredApplications" "${ID}" "${CLIENT}\Capabilities"

  WriteRegStr HKCU "${UNINSTKEY}" "DisplayName" "${APP}"
  WriteRegStr HKCU "${UNINSTKEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${UNINSTKEY}" "DisplayIcon" "$INSTDIR\${EXE}"
  WriteRegStr HKCU "${UNINSTKEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNINSTKEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKCU "${UNINSTKEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
  WriteRegDWORD HKCU "${UNINSTKEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINSTKEY}" "NoRepair" 1
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  WriteRegDWORD HKCU "${UNINSTKEY}" "EstimatedSize" $0
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
SectionEnd

Section "Desktop shortcut" SecDesktop
  CreateShortcut "$DESKTOP\${APP}.lnk" "$INSTDIR\${EXE}" "" "$INSTDIR\${EXE}" 0
SectionEnd

; The engine is part of Windows 11 and up-to-date Windows 10. On a PC without it, the app says so and opens Microsoft's page.

Section "Uninstall"
  !insertmacro CloseRunningApp
  Delete "$INSTDIR\${EXE}"
  Delete "$INSTDIR\THIRD-PARTY-NOTICES.txt"
  Delete "$INSTDIR\LICENSE.txt"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\${APP}.lnk"
  Delete "$DESKTOP\${APP}.lnk"
  DeleteRegKey HKCU "Software\Classes\${ID}HTML"
  DeleteRegKey HKCU "${CLIENT}"
  DeleteRegValue HKCU "Software\RegisteredApplications" "${ID}"
  DeleteRegKey HKCU "${UNINSTKEY}"
  ; Bookmarks, history, sign-ins and settings stay in %LOCALAPPDATA%\${ID}.
SectionEnd
