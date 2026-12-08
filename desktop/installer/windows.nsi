; Homebrew Sender for Windows.
;   makensis -DARCH=x86_64|x86|aarch64 -DVERSION=1.2.0 -DSRC=dist\x86_64-windows-gnu \
;            -DOUTFILE=HomebrewSender-x86_64-windows-setup.exe installer/windows.nsi

Unicode true
!include "MUI2.nsh"
!include "x64.nsh"
!include "LogicLib.nsh"

!ifndef ARCH | VERSION | SRC | OUTFILE
  !error "define ARCH, VERSION, SRC and OUTFILE"
!endif

!define UNINST_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\HomebrewSender"

Name "Homebrew Sender"
Caption "Homebrew Sender ${VERSION} Setup"
OutFile "${OUTFILE}"
RequestExecutionLevel admin
SetCompressor /SOLID lzma
!if "${ARCH}" == "x86"
  InstallDir "$PROGRAMFILES\Homebrew Sender"
!else
  InstallDir "$PROGRAMFILES64\Homebrew Sender"
!endif
InstallDirRegKey HKLM "Software\quatric\HomebrewSender" "InstallDir"
BrandingText "Homebrew Sender ${VERSION}"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN "$INSTDIR\HomebrewSender.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Start Homebrew Sender"
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Function .onInit
!if "${ARCH}" == "x86_64"
  ${IfNot} ${IsNativeAMD64}
    MessageBox MB_ICONSTOP "This installer is for 64-bit Intel/AMD Windows.$\nUse the x86 installer on 32-bit Windows, or the aarch64 one on Windows on Arm."
    Abort
  ${EndIf}
  SetRegView 64
!else if "${ARCH}" == "aarch64"
  ${IfNot} ${IsNativeARM64}
    MessageBox MB_ICONSTOP "This installer is for Windows on Arm. Use the x86_64 installer on Intel/AMD PCs."
    Abort
  ${EndIf}
  SetRegView 64
!endif
FunctionEnd

Function un.onInit
!if "${ARCH}" != "x86"
  SetRegView 64
!endif
FunctionEnd

Section "Homebrew Sender" SecApp
  SectionIn RO
  SetOutPath "$INSTDIR"
  File /r "${SRC}\*.*"
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  CreateShortcut "$SMPROGRAMS\Homebrew Sender.lnk" "$INSTDIR\HomebrewSender.exe"
  WriteRegStr HKLM "Software\quatric\HomebrewSender" "InstallDir" "$INSTDIR"
  WriteRegStr HKLM "${UNINST_KEY}" "DisplayName" "Homebrew Sender"
  WriteRegStr HKLM "${UNINST_KEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKLM "${UNINST_KEY}" "Publisher" "quatric software"
  WriteRegStr HKLM "${UNINST_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "${UNINST_KEY}" "DisplayIcon" "$INSTDIR\HomebrewSender.exe"
  WriteRegStr HKLM "${UNINST_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegDWORD HKLM "${UNINST_KEY}" "NoModify" 1
  WriteRegDWORD HKLM "${UNINST_KEY}" "NoRepair" 1
SectionEnd

Section /o "Desktop shortcut" SecDesktop
  CreateShortcut "$DESKTOP\Homebrew Sender.lnk" "$INSTDIR\HomebrewSender.exe"
SectionEnd

!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${SecApp} "Homebrew Sender, which sends homebrew to a Wii, Wii U, 3DS or Switch over your network."
  !insertmacro MUI_DESCRIPTION_TEXT ${SecDesktop} "A shortcut to Homebrew Sender on the desktop."
!insertmacro MUI_FUNCTION_DESCRIPTION_END

Section "Uninstall"
  Delete "$INSTDIR\HomebrewSender.exe"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\Homebrew Sender.lnk"
  Delete "$DESKTOP\Homebrew Sender.lnk"
  DeleteRegKey HKLM "${UNINST_KEY}"
  DeleteRegKey HKLM "Software\quatric\HomebrewSender"
SectionEnd
