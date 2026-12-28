; Windows installer. Built by package.sh, which passes VERSION, BIN and OUTPUT.
; Options: /S silent, /UPDATE used by the online update, /D=folder (must come last).
Unicode true
!include MUI2.nsh
!include FileFunc.nsh
!include LogicLib.nsh
!include WinVer.nsh
!include x64.nsh

!define APP "MouseLogi"
!define KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\MouseLogi"

Name "${APP}"
OutFile "${OUTPUT}"
BrandingText "${APP} ${VERSION}"
RequestExecutionLevel admin
SetCompressor /SOLID lzma
AllowSkipFiles off
ShowInstDetails nevershow
ShowUninstDetails nevershow
InstallDir ""

VIProductVersion "${VERSION}.0"
VIAddVersionKey /LANG=2052 ProductName "${APP}"
VIAddVersionKey /LANG=2052 FileDescription "${APP} 安装程序"
VIAddVersionKey /LANG=2052 FileVersion "${VERSION}"
VIAddVersionKey /LANG=2052 ProductVersion "${VERSION}"
VIAddVersionKey /LANG=2052 LegalCopyright ""

Var Update   ; Started by the online update.
Var Existing ; Replacing an installed version.

!define MUI_ICON "..\..\assets\MouseLogi.ico"
!define MUI_UNICON "..\..\assets\MouseLogi.ico"
!define MUI_WELCOMEFINISHPAGE_BITMAP "${NSISDIR}/Contrib/Graphics/Wizard/nsis3-metro.bmp"
!define MUI_ABORTWARNING
!define MUI_COMPONENTSPAGE_NODESC
!define MUI_PAGE_CUSTOMFUNCTION_PRE SkipIfExisting
!insertmacro MUI_PAGE_COMPONENTS
!define MUI_PAGE_CUSTOMFUNCTION_PRE SkipIfExisting
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN "$INSTDIR\MouseLogiNative.exe"
!define MUI_FINISHPAGE_RUN_TEXT "立即运行 MouseLogi"
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "SimpChinese"

Function .onInit
    ${IfNot} ${RunningX64}
    ${OrIfNot} ${AtLeastWin10}
        MessageBox MB_ICONSTOP "MouseLogi 需要 64 位 Windows 10 或更高版本。"
        SetErrorLevel 2
        Quit
    ${EndIf}
    SetRegView 64
    SetShellVarContext all
    ${GetParameters} $0
    ClearErrors
    ${GetOptions} $0 "/UPDATE" $1
    ${IfNot} ${Errors}
        StrCpy $Update 1
    ${EndIf}
    ReadRegStr $0 HKLM "${KEY}" InstallLocation
    ${If} $INSTDIR == ""
        StrCpy $INSTDIR $0
        ${If} $INSTDIR == ""
            StrCpy $INSTDIR "$PROGRAMFILES64\${APP}"
        ${EndIf}
    ${EndIf}
    ${If} ${FileExists} "$INSTDIR\Uninstall.exe"
        StrCpy $Existing 1
    ${EndIf}
FunctionEnd

; An upgrade keeps the folder and the startup choice.
Function SkipIfExisting
    ${If} $Existing == 1
        Abort
    ${EndIf}
FunctionEnd

Section "MouseLogi 和云写字板"
    SectionIn RO
    InitPluginsDir
    SetOutPath $PLUGINSDIR
    File "${BIN}/MouseLogiNative.exe"
    ExecWait '"$PLUGINSDIR\MouseLogiNative.exe" --stop' $0
    ${If} $0 != 0
        MessageBox MB_ICONSTOP "MouseLogi 或云写字板仍在运行。请先退出它们，再重新安装。"
        SetErrorLevel 3
        Abort
    ${EndIf}

    SetOutPath $INSTDIR
    File "${BIN}/MouseLogiNative.exe"
    File "${BIN}/MouseLogiNotes.exe"
    WriteUninstaller "$INSTDIR\Uninstall.exe"
    CreateDirectory "$SMPROGRAMS\${APP}"
    CreateShortCut "$SMPROGRAMS\${APP}\MouseLogi 鼠标设置.lnk" "$INSTDIR\MouseLogiNative.exe"
    CreateShortCut "$SMPROGRAMS\${APP}\云写字板.lnk" "$INSTDIR\MouseLogiNotes.exe"

    WriteRegStr HKLM "${KEY}" DisplayName "${APP}"
    WriteRegStr HKLM "${KEY}" DisplayVersion "${VERSION}"
    WriteRegStr HKLM "${KEY}" DisplayIcon "$INSTDIR\MouseLogiNative.exe"
    WriteRegStr HKLM "${KEY}" Publisher "${APP}"
    WriteRegStr HKLM "${KEY}" URLInfoAbout "https://github.com/mactea/mouselogi"
    WriteRegStr HKLM "${KEY}" InstallLocation "$INSTDIR"
    WriteRegStr HKLM "${KEY}" UninstallString '"$INSTDIR\Uninstall.exe"'
    WriteRegStr HKLM "${KEY}" QuietUninstallString '"$INSTDIR\Uninstall.exe" /S'
    WriteRegDWORD HKLM "${KEY}" NoModify 1
    WriteRegDWORD HKLM "${KEY}" NoRepair 1
    ${GetSize} "$INSTDIR" "/M=*.exe /S=0K /G=0" $0 $1 $2
    WriteRegDWORD HKLM "${KEY}" EstimatedSize $0
SectionEnd

Section "登录 Windows 时自动启动"
    ${If} $Existing != 1
        ExecWait '"$INSTDIR\MouseLogiNative.exe" --autostart-on' $0
        ${If} $0 != 0
            MessageBox MB_ICONEXCLAMATION "无法设置开机自动启动。安装完成后，可以在托盘菜单中重试。" /SD IDOK
        ${EndIf}
    ${EndIf}
SectionEnd

Function .onInstSuccess
    ${If} $Update == 1
        Exec '"$INSTDIR\MouseLogiNative.exe" --background --updated'
    ${EndIf}
FunctionEnd

; The update may already have closed the old version. Start whichever is there.
Function .onInstFailed
    ${If} $Update == 1
    ${AndIf} ${FileExists} "$INSTDIR\MouseLogiNative.exe"
        Exec '"$INSTDIR\MouseLogiNative.exe" --background'
    ${EndIf}
FunctionEnd

Function un.onInit
    SetRegView 64
    SetShellVarContext all
FunctionEnd

Section Uninstall
    ExecWait '"$INSTDIR\MouseLogiNative.exe" --stop' $0
    ${If} $0 != 0
        MessageBox MB_ICONSTOP "MouseLogi 或云写字板仍在运行。请先退出它们，再重新卸载。"
        SetErrorLevel 3
        Abort
    ${EndIf}
    ExecWait '"$INSTDIR\MouseLogiNative.exe" --autostart-off'
    Delete "$INSTDIR\MouseLogiNative.exe"
    Delete "$INSTDIR\MouseLogiNotes.exe"
    Delete "$INSTDIR\MouseLogiNative.log"
    Delete "$INSTDIR\update\setup.exe"
    RMDir "$INSTDIR\update"
    ${If} ${FileExists} "$INSTDIR\config.ini"
        MessageBox MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2 "是否同时删除鼠标按键设置？$\r$\n$\r$\n云写字板的笔记不受影响。" /SD IDNO IDNO keep
        Delete "$INSTDIR\config.ini"
        keep:
    ${EndIf}
    Delete "$SMPROGRAMS\${APP}\MouseLogi 鼠标设置.lnk"
    Delete "$SMPROGRAMS\${APP}\云写字板.lnk"
    RMDir "$SMPROGRAMS\${APP}"
    DeleteRegKey HKLM "${KEY}"
    DeleteRegKey HKCU "Software\MouseLogi"
    Delete "$INSTDIR\Uninstall.exe"
    RMDir "$INSTDIR"
SectionEnd
