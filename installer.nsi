; ---------------------------------------------------------------
;  ScreenCast — NSIS Installer
;  Style: one-click, no admin, LocalAppData install
;  Matches the electron-builder NSIS config of the original app
; ---------------------------------------------------------------

Unicode True

!define APP_NAME        "ScreenCast"
!define APP_VERSION     "1.1.0"
!define APP_PUBLISHER   "ScreenMirror"
!define APP_EXE         "ScreenMirror.exe"
!define APP_DESC        "Cast your screen to any TV on WiFi"
!define APP_REGKEY      "Software\${APP_NAME}"
!define UNINSTALL_KEY   "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}"
; Install into %LocalAppData% — no admin rights needed
!define INSTALL_DIR     "$LOCALAPPDATA\${APP_NAME}"

; ---- MUI2 (Modern UI) ----
!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "FileFunc.nsh"

Name          "${APP_NAME} ${APP_VERSION}"
OutFile       "ScreenCast-${APP_VERSION}-Setup.exe"
InstallDir    "${INSTALL_DIR}"
RequestExecutionLevel user   ; no UAC prompt

; Branding
BrandingText  "${APP_NAME} ${APP_VERSION}"

; Icons
!define MUI_ICON   "assets\icon.ico"
!define MUI_UNICON "assets\icon.ico"

; --- One-click: skip welcome/finish pages ---
!define MUI_WELCOMEPAGE_TITLE   "Installing ${APP_NAME}…"
!define MUI_FINISHPAGE_RUN      "$INSTDIR\${APP_EXE}"
!define MUI_FINISHPAGE_RUN_TEXT "Launch ${APP_NAME}"

; Only show a minimal progress page (no directory chooser)
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"

; ---------------------------------------------------------------
;  Install section
; ---------------------------------------------------------------
Section "Install" SecMain
    SetOutPath "$INSTDIR"

    ; --- App binary ---
    File "build\${APP_EXE}"

    ; --- Qt + FFmpeg runtime DLLs ---
    File /nonfatal "build\*.dll"

    ; --- Qt plugins ---
    File /nonfatal /r "build\generic"
    File /nonfatal /r "build\iconengines"
    File /nonfatal /r "build\imageformats"
    File /nonfatal /r "build\networkinformation"
    File /nonfatal /r "build\platforms"
    File /nonfatal /r "build\styles"
    File /nonfatal /r "build\tls"

    ; --- App icon ---
    File "assets\icon.ico"

    ; --- Write uninstaller ---
    WriteUninstaller "$INSTDIR\Uninstall.exe"

    ; --- Registry: uninstall entry (matches electron-builder output) ---
    WriteRegStr   HKCU "${UNINSTALL_KEY}" "DisplayName"          "${APP_NAME}"
    WriteRegStr   HKCU "${UNINSTALL_KEY}" "DisplayVersion"       "${APP_VERSION}"
    WriteRegStr   HKCU "${UNINSTALL_KEY}" "Publisher"            "${APP_PUBLISHER}"
    WriteRegStr   HKCU "${UNINSTALL_KEY}" "InstallLocation"      "$INSTDIR"
    WriteRegStr   HKCU "${UNINSTALL_KEY}" "UninstallString"      '"$INSTDIR\Uninstall.exe"'
    WriteRegStr   HKCU "${UNINSTALL_KEY}" "DisplayIcon"          "$INSTDIR\icon.ico"
    WriteRegStr   HKCU "${UNINSTALL_KEY}" "URLInfoAbout"         "https://github.com/odina101/screenshare-windows"
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoModify"             1
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoRepair"             1

    ; Estimate install size for Add/Remove Programs
    ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
    IntFmt $0 "0x%08X" $0
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "EstimatedSize" "$0"

    ; --- Desktop shortcut ---
    CreateShortcut "$DESKTOP\${APP_NAME}.lnk" \
                   "$INSTDIR\${APP_EXE}" "" \
                   "$INSTDIR\icon.ico" 0 \
                   SW_SHOWNORMAL "" "${APP_DESC}"

    ; --- Start Menu shortcut ---
    CreateDirectory "$SMPROGRAMS\${APP_NAME}"
    CreateShortcut  "$SMPROGRAMS\${APP_NAME}\${APP_NAME}.lnk" \
                    "$INSTDIR\${APP_EXE}" "" \
                    "$INSTDIR\icon.ico" 0 \
                    SW_SHOWNORMAL "" "${APP_DESC}"
    CreateShortcut  "$SMPROGRAMS\${APP_NAME}\Uninstall ${APP_NAME}.lnk" \
                    "$INSTDIR\Uninstall.exe"

SectionEnd

; ---------------------------------------------------------------
;  Uninstall section
; ---------------------------------------------------------------
Section "Uninstall"
    ; Remove shortcuts
    Delete "$DESKTOP\${APP_NAME}.lnk"
    Delete "$SMPROGRAMS\${APP_NAME}\${APP_NAME}.lnk"
    Delete "$SMPROGRAMS\${APP_NAME}\Uninstall ${APP_NAME}.lnk"
    RMDir  "$SMPROGRAMS\${APP_NAME}"

    ; Remove installed files
    RMDir /r "$INSTDIR"

    ; Remove registry entries
    DeleteRegKey HKCU "${UNINSTALL_KEY}"
    DeleteRegKey HKCU "${APP_REGKEY}"

SectionEnd

; ---------------------------------------------------------------
;  Auto-close installer after a few seconds (one-click feel)
; ---------------------------------------------------------------
Function .onInstSuccess
    ; Launch the app immediately after install (like electron-builder oneClick)
    Exec '"$INSTDIR\${APP_EXE}"'
FunctionEnd
