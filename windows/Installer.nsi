; Per-user offline installer. A running Summit keeps using its old engine
; until exit. The launcher reads Version on each start.
Unicode true
RequestExecutionLevel user
ManifestDPIAware true
; Compress files individually so Setup writes them straight to the version
; directory. A solid archive also unpacks the whole browser to a temp file.
SetCompressor lzma
SetCompressorDictSize 16
!include "MUI2.nsh"
!include "x64.nsh"
!include "WinVer.nsh"
!include "WordFunc.nsh"
!define KEY "Software\airOS\Summit"
!define UNINSTALL "Software\Microsoft\Windows\CurrentVersion\Uninstall\Summit"
!define CLIENT "Software\Clients\StartMenuInternet\Summit"
!define COMMAND '"$INSTDIR\Summit.exe" "%1"'
Name "Summit"
OutFile "${OUTPUT}"
InstallDir "$LOCALAPPDATA\Programs\Summit"
VIProductVersion ${VERSION}
VIAddVersionKey "ProductName" "Summit"
VIAddVersionKey "CompanyName" "air/OS"
VIAddVersionKey "FileDescription" "Summit Setup"
VIAddVersionKey "LegalCopyright" "Summit contributors"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "ProductVersion" "${VERSION}"
!define MUI_ICON "Summit.ico"
!define MUI_UNICON "Summit.ico"
!define MUI_WELCOMEPAGE_TITLE "Install Summit"
!define MUI_WELCOMEPAGE_TEXT "Summit is a native WebKit browser from air/OS.$\r$\n$\r$\nSetup installs Summit for your Windows account. Your bookmarks, history and settings are kept when you upgrade."
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN "$INSTDIR\Summit.exe"
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

; Why setup stopped, as its exit code: SetupReason() in Update.cpp has the words.
; NSIS itself uses 1 (cancelled) and 2 (stopped by the script).
!macro Stop code text
    SetErrorLevel ${code}
    Abort "${text}"
!macroend

!macro SetupLock
    SetShellVarContext current
    SetRegView 64
    System::Call 'kernel32::CreateMutexW(p 0, i 0, w "Local\SummitSetup") p.r0 ?e'
    Pop $1
    ${If} $0 == 0
    ${OrIf} $1 == 183
        MessageBox MB_ICONSTOP "Summit Setup is already running." /SD IDOK
        SetErrorLevel 10
        Abort
    ${EndIf}
!macroend

Function .onInit
    !insertmacro SetupLock
    StrCpy $INSTDIR "$LOCALAPPDATA\Programs\Summit"
    ${IfNot} ${RunningX64}
    ${OrIfNot} ${AtLeastWin10}
        MessageBox MB_ICONSTOP "Summit needs 64-bit Windows 10 or later." /SD IDOK
        SetErrorLevel 11
        Abort
    ${EndIf}
    ReadRegStr $0 HKCU "${KEY}" "Version"
    ${VersionCompare} "$0" "${VERSION}" $1
    ${If} $1 == 1
        MessageBox MB_ICONSTOP "A newer version of Summit is already installed." /SD IDOK
        SetErrorLevel 12
        Abort
    ${EndIf}
FunctionEnd

; Never remove a version while its executable is open. A subsequent install
; or uninstall collects it. User data lives outside the installation tree.
!macro CleanVersions keep
    FindFirst $0 $1 "$INSTDIR\app-*"
    ${DoWhile} $1 != ""
        ${If} $1 != "${keep}"
        ${AndIf} ${FileExists} "$INSTDIR\$1\.summit-install"
            System::Call 'kernel32::OpenMutexW(i 0x100000, i 0, w "Local\SummitUsing-$1") p.r2'
            ${If} $2 != 0
                System::Call 'kernel32::CloseHandle(p r2)'
            ${Else}
                ClearErrors
                Delete "$INSTDIR\$1\Summit.exe"
                ${IfNot} ${Errors}
                    RMDir /r "$INSTDIR\$1"
                ${EndIf}
            ${EndIf}
        ${EndIf}
        FindNext $0 $1
    ${Loop}
    FindClose $0
    ClearErrors
!macroend

Section "Summit"
    ; Reading Version on first install can leave the NSIS error flag set.
    ClearErrors
    SetOutPath "$INSTDIR\app-${VERSION}"
    SetOverwrite on
    File /r "${PAYLOAD}/*"
    ${If} ${Errors}
        !insertmacro Stop 13 "Setup could not write the browser files."
    ${EndIf}
    ; Check the actual program and its imports before switching Version.
    ; Windows can then reuse the mapped engine pages on the first launch.
    DetailPrint "Checking the new browser and its libraries..."
    ; Without Windows' own box about a missing DLL: nobody may be there to
    ; close it, and setup says itself what is wrong. ExecWait would give the
    ; program Windows' default for that; nsExec passes ours on.
    System::Call 'kernel32::SetErrorMode(i 0x8003) i.r1'
    nsExec::Exec '"$OUTDIR\Summit.exe" --check-runtime'
    Pop $0 ; the exit code, or "error"
    ${If} $0 != 0
        !insertmacro Stop 14 "Summit could not load its browser engine. Run Setup again to repair this copy."
    ${EndIf}
    System::Call 'kernel32::SetErrorMode(i r1)'
    ClearErrors
    ; A new profile starts with the default filter lists compiled. They are
    ; in the package (#802); a build that could not fetch them compiles them
    ; here once (#599), a minute or longer.
    ${IfNot} ${FileExists} "$OUTDIR\content-blocker\Prepared\settings.json"
        DetailPrint "Preparing the content blocker's lists..."
        ExecWait '"$OUTDIR\Summit.exe" --prepare-blocker' $0
        ClearErrors
    ${EndIf}
    FileOpen $0 "$OUTDIR\.summit-install" w
    FileWrite $0 "Summit"
    FileClose $0
    SetOutPath "$INSTDIR"
    File /oname=Summit.exe "${LAUNCHER}"
    WriteUninstaller "$INSTDIR\Uninstall.exe"
    ${If} ${Errors}
        !insertmacro Stop 15 "Setup could not write the browser files."
    ${EndIf}
    ; The command line tool. A script that uses it keeps the old one.
    SetOverwrite try
    File /oname=summit-cli.exe "${CLI}"
    SetOverwrite on
    ClearErrors
    WriteRegStr HKCU "${KEY}" "Version" "${VERSION}"
    ${If} ${Errors}
        !insertmacro Stop 16 "Setup could not activate this version."
    ${EndIf}
    WriteRegStr HKCU "${UNINSTALL}" "DisplayName" "Summit"
    WriteRegStr HKCU "${UNINSTALL}" "DisplayVersion" "${VERSION}"
    WriteRegStr HKCU "${UNINSTALL}" "Publisher" "air/OS"
    WriteRegStr HKCU "${UNINSTALL}" "URLInfoAbout" "https://summitbrowser.works/"
    WriteRegStr HKCU "${UNINSTALL}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "${UNINSTALL}" "DisplayIcon" "$INSTDIR\Summit.exe"
    WriteRegStr HKCU "${UNINSTALL}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
    WriteRegStr HKCU "${UNINSTALL}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
    WriteRegDWORD HKCU "${UNINSTALL}" "NoModify" 1
    WriteRegDWORD HKCU "${UNINSTALL}" "NoRepair" 1
    ; Offer HTTP(S), HTML, MHTML, SVG and PDF in Default apps (externalURL() in
    ; Browser.cpp opens them). Windows keeps the user's choice.
    WriteRegStr HKCU "Software\Classes\SummitHTML" "" "Summit HTML Document"
    WriteRegStr HKCU "Software\Classes\SummitHTML\DefaultIcon" "" '"$INSTDIR\Summit.exe",0'
    WriteRegStr HKCU "Software\Classes\SummitHTML\shell\open\command" "" '${COMMAND}'
    WriteRegStr HKCU "Software\Classes\SummitSVG" "" "SVG Image"
    WriteRegStr HKCU "Software\Classes\SummitSVG\DefaultIcon" "" '"$INSTDIR\Summit.exe",0'
    WriteRegStr HKCU "Software\Classes\SummitSVG\shell\open\command" "" '${COMMAND}'
    WriteRegStr HKCU "Software\Classes\SummitPDF" "" "PDF Document"
    WriteRegStr HKCU "Software\Classes\SummitPDF\DefaultIcon" "" '"$INSTDIR\Summit.exe",0'
    WriteRegStr HKCU "Software\Classes\SummitPDF\shell\open\command" "" '${COMMAND}'
    WriteRegStr HKCU "${CLIENT}" "" "Summit"
    WriteRegStr HKCU "${CLIENT}\DefaultIcon" "" '"$INSTDIR\Summit.exe",0'
    WriteRegStr HKCU "${CLIENT}\shell\open\command" "" '"$INSTDIR\Summit.exe"'
    WriteRegStr HKCU "${CLIENT}\Capabilities" "ApplicationName" "Summit"
    WriteRegStr HKCU "${CLIENT}\Capabilities" "ApplicationDescription" "Summit WebKit browser"
    WriteRegStr HKCU "${CLIENT}\Capabilities\URLAssociations" "http" "SummitHTML"
    WriteRegStr HKCU "${CLIENT}\Capabilities\URLAssociations" "https" "SummitHTML"
    WriteRegStr HKCU "${CLIENT}\Capabilities\FileAssociations" ".html" "SummitHTML"
    WriteRegStr HKCU "${CLIENT}\Capabilities\FileAssociations" ".htm" "SummitHTML"
    WriteRegStr HKCU "${CLIENT}\Capabilities\FileAssociations" ".xhtml" "SummitHTML"
    WriteRegStr HKCU "${CLIENT}\Capabilities\FileAssociations" ".mhtml" "SummitHTML"
    WriteRegStr HKCU "${CLIENT}\Capabilities\FileAssociations" ".mht" "SummitHTML"
    WriteRegStr HKCU "${CLIENT}\Capabilities\FileAssociations" ".svg" "SummitSVG"
    WriteRegStr HKCU "${CLIENT}\Capabilities\FileAssociations" ".pdf" "SummitPDF"
    WriteRegStr HKCU "Software\RegisteredApplications" "Summit" "${CLIENT}\Capabilities"
    CreateShortcut "$SMPROGRAMS\Summit.lnk" "$INSTDIR\Summit.exe"
    ${IfNot} ${Silent}
        CreateShortcut "$DESKTOP\Summit.lnk" "$INSTDIR\Summit.exe"
    ${EndIf}
    !insertmacro CleanVersions "app-${VERSION}"
SectionEnd

Function un.onInit
    !insertmacro SetupLock
    System::Call 'kernel32::OpenMutexW(i 0x100000, i 0, w "Local\SummitBrowser") p.r0'
    ${If} $0 != 0
        MessageBox MB_ICONSTOP "Close Summit before uninstalling." /SD IDOK
        Abort
    ${EndIf}
    System::Call 'kernel32::OpenMutexW(i 0x100000, i 0, w "Local\SummitUpdate") p.r0'
    ${If} $0 != 0
        MessageBox MB_ICONSTOP "Wait for the Summit update to finish before uninstalling." /SD IDOK
        Abort
    ${EndIf}
FunctionEnd

Section "Uninstall"
    !insertmacro CleanVersions ""
    ; Websites that were installed as apps (WebApps.cpp).
    StrCpy $0 0
    ${Do}
        EnumRegKey $1 HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall" $0
        ${If} $1 == ""
            ${ExitDo}
        ${EndIf}
        StrCpy $2 $1 10
        ${If} $2 == "SummitApp-"
            ReadRegStr $3 HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\$1" "SummitShortcut"
            ${If} $3 != ""
                Delete "$3"
            ${EndIf}
            DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\$1"
        ${Else}
            IntOp $0 $0 + 1
        ${EndIf}
    ${Loop}
    Delete "$DESKTOP\Summit.lnk"
    Delete "$SMPROGRAMS\Summit.lnk"
    Delete "$INSTDIR\Summit.exe"
    Delete "$INSTDIR\Uninstall.exe"
    Delete "$INSTDIR\summit-cli.exe"
    RMDir "$INSTDIR"
    DeleteRegKey HKCU "${KEY}"
    DeleteRegKey HKCU "${UNINSTALL}"
    DeleteRegKey HKCU "${CLIENT}"
    DeleteRegKey HKCU "Software\Classes\SummitHTML"
    DeleteRegKey HKCU "Software\Classes\SummitSVG"
    DeleteRegKey HKCU "Software\Classes\SummitPDF"
    DeleteRegKey HKCU "Software\Classes\AppUserModelId\airOS.Summit"
    DeleteRegValue HKCU "Software\Microsoft\Windows\CurrentVersion\Run" "Summit"
    DeleteRegValue HKCU "Software\RegisteredApplications" "Summit"
SectionEnd
