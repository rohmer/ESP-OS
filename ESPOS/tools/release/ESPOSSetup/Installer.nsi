; ESP-OS owns only its setup files. Workbench and the VS Code extension are
; independently installed shared components and survive this uninstaller.
Unicode true
!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "FileFunc.nsh"
!include "x64.nsh"
!include "StrFunc.nsh"
${StrStr}
!include "${FILES_INCLUDE}"

Name "ESP-OS Tools ${RELEASE_VERSION}"
OutFile "${OUTPUT_FILE}"
InstallDir "$LOCALAPPDATA\Programs\ESP-OS Tools"
RequestExecutionLevel user
SetCompressor zlib
BrandingText "ESP-OS"
ShowInstDetails show
ShowUninstDetails show
VIProductVersion "${RELEASE_VERSION}"
VIAddVersionKey "ProductName" "ESP-OS Tools"
VIAddVersionKey "FileDescription" "ESP-OS Tools and Corpus Workbench installer"
VIAddVersionKey "FileVersion" "${RELEASE_VERSION}"
VIAddVersionKey "ProductVersion" "${RELEASE_VERSION}"
VIAddVersionKey "LegalCopyright" "ESP-OS contributors"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Var Isolated
Var CodeCLI
Var CommandProcessor
Var FailureCode
Var ComponentRoot
Var WorkbenchDirectory
Var CodeArguments
Var Parameters

Function ValidateIsolation
    ${StrStr} $2 "$INSTDIR" "%"
    StrCmp $2 "" +4
        MessageBox MB_ICONSTOP "Choose an installation path without percent characters so the VS Code command line can be passed literally." /SD IDOK
        SetErrorLevel 2
        Abort
    StrCmp $Isolated "1" 0 valid_isolation
    StrCmp $INSTDIR "$LOCALAPPDATA\Programs\ESP-OS Tools" invalid_isolation
    ; NSIS GetFullPathName may return empty for a nonexistent directory. The
    ; Win32 API resolves . and .. lexically without requiring it to exist.
    System::Call 'kernel32::GetFullPathNameW(w "$INSTDIR", i ${NSIS_MAX_STRLEN}, w .r2, p 0)i.r3'
    StrCmp $3 "0" invalid_isolation
    StrCmp $2 "$LOCALAPPDATA\Programs\ESP-OS Tools" invalid_isolation valid_isolation
invalid_isolation:
    MessageBox MB_ICONSTOP "Isolated installations require a separate /D=directory as the final argument and cannot use the normal ESP-OS Tools directory." /SD IDOK
    SetErrorLevel 2
    Abort
valid_isolation:
FunctionEnd

Function .onInit
    SetShellVarContext current
    SetRegView 64
    StrCpy $FailureCode "0"
    ${IfNot} ${RunningX64}
        MessageBox MB_ICONSTOP "ESP-OS Tools and Corpus Workbench require 64-bit Windows." /SD IDOK
        SetErrorLevel 2
        Abort
    ${EndIf}
    StrCpy $Isolated "0"
    StrCpy $CodeCLI ""
    ReadEnvStr $CommandProcessor "COMSPEC"
    IfFileExists "$CommandProcessor" +3
        SetErrorLevel 10
        Abort
    ${GetParameters} $Parameters
    ClearErrors
    ${GetOptions} $Parameters "/ISOLATED" $1
    ${IfNot} ${Errors}
        StrCpy $Isolated "1"
    ${EndIf}
    Call ValidateIsolation
    ClearErrors
    ${GetOptions} $Parameters "/CODECLI=" $CodeCLI
    ${IfNot} ${Errors}
        Goto validate_code
    ${EndIf}
    ; An invalid whole-argument quote must not silently select another CLI.
    ${StrStr} $1 "$Parameters" "/CODECLI="
    StrCmp $1 "" +2
        Goto missing_code
    StrCpy $CodeCLI "$LOCALAPPDATA\Programs\Microsoft VS Code\bin\code.cmd"
    IfFileExists "$CodeCLI" validate_code
    StrCpy $CodeCLI "$PROGRAMFILES64\Microsoft VS Code\bin\code.cmd"
    IfFileExists "$CodeCLI" validate_code
    StrCpy $CodeCLI "$PROGRAMFILES32\Microsoft VS Code\bin\code.cmd"
validate_code:
    StrCmp $CodeCLI "" missing_code
    IfFileExists "$CodeCLI" 0 missing_code
    ${GetFileExt} "$CodeCLI" $1
    StrCmp $1 "cmd" 0 missing_code
    ${StrStr} $1 "$CodeCLI" "%"
    StrCmp $1 "" code_ready
missing_code:
    MessageBox MB_ICONSTOP "Install Microsoft Visual Studio Code before running this setup, or supply /CODECLI=the-full-path-to-code.cmd. No components were installed." /SD IDOK
    SetErrorLevel 10
    Abort
code_ready:
FunctionEnd

Section "ESP-OS Tools and Corpus Workbench" Main
    Call ValidateIsolation
    ; A new directory must be empty. Existing installations need this exact
    ; ownership marker and matching mode before their old owned files are removed.
    IfFileExists "$INSTDIR\install-mode.ini" owned_directory check_empty
owned_directory:
    ReadINIStr $0 "$INSTDIR\install-mode.ini" "Installer" "Product"
    StrCmp $0 "ESPOSTools" 0 foreign_directory
    ReadINIStr $0 "$INSTDIR\install-mode.ini" "Installer" "Isolated"
    StrCmp $0 $Isolated 0 foreign_directory
    IfFileExists "$INSTDIR\Uninstall.exe" 0 foreign_directory
    ClearErrors
    ExecWait '$\"$INSTDIR\Uninstall.exe$\" /S _?=$INSTDIR' $0
    IfErrors upgrade_failed
    StrCmp $0 "0" 0 upgrade_failed
    Delete "$INSTDIR\Uninstall.exe"
    Goto install_files
check_empty:
    FindFirst $0 $1 "$INSTDIR\*"
    IfErrors install_files
next_entry:
    StrCmp $1 "." advance_entry
    StrCmp $1 ".." advance_entry
    StrCmp $1 "" empty_directory
    FindClose $0
    Goto foreign_directory
advance_entry:
    FindNext $0 $1
    IfErrors empty_directory next_entry
empty_directory:
    FindClose $0
    Goto install_files
foreign_directory:
    StrCpy $FailureCode "11"
    MessageBox MB_ICONSTOP "Choose an empty directory or a matching owned ESP-OS Tools installation. Existing files were preserved." /SD IDOK
    Abort
upgrade_failed:
    StrCpy $FailureCode "12"
    MessageBox MB_ICONSTOP "The previous ESP-OS setup files could not be removed. Close that setup and try again." /SD IDOK
    Abort
install_files:
    !insertmacro InstallOwnedFiles
    SetOutPath "$INSTDIR"
    ClearErrors
    WriteINIStr "$INSTDIR\install-mode.ini" "Installer" "Product" "ESPOSTools"
    WriteINIStr "$INSTDIR\install-mode.ini" "Installer" "Version" "${RELEASE_VERSION}"
    WriteINIStr "$INSTDIR\install-mode.ini" "Installer" "Isolated" "$Isolated"
    WriteINIStr "$INSTDIR\install-mode.ini" "Installer" "Complete" "0"
    WriteUninstaller "$INSTDIR\Uninstall.exe"
    IfErrors install_files_failed
    StrCpy $ComponentRoot "$INSTDIR\components"
    StrCpy $WorkbenchDirectory "$LOCALAPPDATA\Programs\CorpusWorkbench"
    StrCmp $Isolated "1" isolated_workbench production_workbench
isolated_workbench:
    StrCpy $WorkbenchDirectory "$ComponentRoot\CorpusWorkbench"
    nsExec::ExecToStack /TIMEOUT=600000 '$\"$INSTDIR\packages\${WORKBENCH_FILE}$\" /S /ISOLATED /D=$WorkbenchDirectory'
    Goto workbench_finished
production_workbench:
    nsExec::ExecToStack /TIMEOUT=600000 '$\"$INSTDIR\packages\${WORKBENCH_FILE}$\" /S'
workbench_finished:
    Pop $0
    Pop $1
    WriteINIStr "$INSTDIR\install-mode.ini" "Installer" "WorkbenchExitCode" "$0"
    StrCmp $0 "0" 0 workbench_failed
    IfFileExists "$WorkbenchDirectory\CorpusWorkbench.exe" 0 workbench_failed
    ReadINIStr $2 "$WorkbenchDirectory\install-mode.ini" "Installer" "Product"
    StrCmp $2 "CorpusWorkbench" 0 workbench_failed
    ReadINIStr $2 "$WorkbenchDirectory\install-mode.ini" "Installer" "Version"
    StrCmp $2 "${RELEASE_VERSION}" 0 workbench_failed
    ReadINIStr $2 "$WorkbenchDirectory\install-mode.ini" "Installer" "Isolated"
    StrCmp $2 $Isolated 0 workbench_failed
    StrCpy $CodeArguments ""
    StrCmp $Isolated "1" 0 install_extension
    StrCpy $CodeArguments '--extensions-dir $\"$ComponentRoot\VSCode\extensions$\" --user-data-dir $\"$ComponentRoot\VSCode\user-data$\"'
install_extension:
    ; code.cmd sets Electron's CLI environment. /D prevents shell AutoRun hooks,
    ; and the nested quoting preserves spaces/ampersands as literal path text.
    nsExec::ExecToStack /TIMEOUT=600000 '$\"$CommandProcessor$\" /D /V:OFF /S /C $\"$\"$CodeCLI$\" --install-extension $\"$INSTDIR\packages\${VSIX_FILE}$\" --force --do-not-sync $CodeArguments$\"'
    Pop $0
    Pop $1
    WriteINIStr "$INSTDIR\install-mode.ini" "Installer" "CodeExitCode" "$0"
    StrCmp $0 "0" 0 code_failed
    WriteINIStr "$INSTDIR\install-mode.ini" "Installer" "Complete" "1"
    StrCmp $Isolated "1" complete
    WriteRegStr HKCU "Software\ESP-OS\Setup" "InstallDir" "$INSTDIR"
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\ESPOSTools" "DisplayName" "ESP-OS Tools"
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\ESPOSTools" "DisplayVersion" "${RELEASE_VERSION}"
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\ESPOSTools" "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\ESPOSTools" "UninstallString" '$\"$INSTDIR\Uninstall.exe$\"'
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\ESPOSTools" "QuietUninstallString" '$\"$INSTDIR\Uninstall.exe$\" /S'
    WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\ESPOSTools" "NoModify" 1
    WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\ESPOSTools" "NoRepair" 1
    CreateDirectory "$SMPROGRAMS\ESP-OS Tools"
    CreateShortcut "$SMPROGRAMS\ESP-OS Tools\Corpus Workbench.lnk" "$WorkbenchDirectory\CorpusWorkbench.exe"
    CreateShortcut "$SMPROGRAMS\ESP-OS Tools\Installation details.lnk" "$INSTDIR\README.txt"
    Goto complete
install_files_failed:
    StrCpy $FailureCode "20"
    MessageBox MB_ICONSTOP "ESP-OS setup files could not be written. Close applications using these setup files and try again." /SD IDOK
    Abort
workbench_failed:
    StrCpy $FailureCode "30"
    MessageBox MB_ICONSTOP "Corpus Workbench installation failed (exit $0). ESP-OS setup did not complete. Check the destination and close Workbench before retrying." /SD IDOK
    Abort
code_failed:
    StrCpy $FailureCode "31"
    MessageBox MB_ICONSTOP "Visual Studio Code extension installation failed (exit $0). Corpus Workbench may already be installed. Fix the VS Code installation or connectivity and rerun this setup. No running editor was reloaded." /SD IDOK
    Abort
complete:
SectionEnd

Function .onInstFailed
    StrCmp $FailureCode "0" 0 have_failure
    StrCpy $FailureCode "2"
have_failure:
    SetErrorLevel $FailureCode
FunctionEnd

Function .onInstSuccess
    SetErrorLevel 0
FunctionEnd

Function un.onInit
    SetShellVarContext current
    SetRegView 64
    ReadINIStr $0 "$INSTDIR\install-mode.ini" "Installer" "Product"
    StrCmp $0 "ESPOSTools" 0 invalid_owner
    ReadINIStr $Isolated "$INSTDIR\install-mode.ini" "Installer" "Isolated"
    StrCmp $Isolated "0" valid_owner
    StrCmp $Isolated "1" valid_owner
invalid_owner:
    SetErrorLevel 11
    Abort
valid_owner:
FunctionEnd

Section "Uninstall"
    !insertmacro UninstallOwnedFiles
    StrCmp $Isolated "1" unregister_done
    ReadRegStr $0 HKCU "Software\ESP-OS\Setup" "InstallDir"
    StrCmp $0 "$INSTDIR" 0 unregister_done
    Delete "$SMPROGRAMS\ESP-OS Tools\Corpus Workbench.lnk"
    Delete "$SMPROGRAMS\ESP-OS Tools\Installation details.lnk"
    RMDir "$SMPROGRAMS\ESP-OS Tools"
    DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\ESPOSTools"
    DeleteRegValue HKCU "Software\ESP-OS\Setup" "InstallDir"
    DeleteRegKey /ifempty HKCU "Software\ESP-OS\Setup"
unregister_done:
    Delete "$INSTDIR\install-mode.ini"
    Delete "$INSTDIR\Uninstall.exe"
    RMDir "$INSTDIR"
    SetErrorLevel 0
    Goto uninstall_done
uninstall_files_failed:
    MessageBox MB_ICONSTOP "ESP-OS setup files could not be removed. Close applications using these setup files and retry. Shared components and user files were preserved." /SD IDOK
    SetErrorLevel 5
    Abort
uninstall_done:
SectionEnd
