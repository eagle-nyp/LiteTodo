Unicode true
RequestExecutionLevel user
ManifestDPIAware true
!include MUI2.nsh
!include x64.nsh
!include LogicLib.nsh
!define VER "1.0.1"
!define APP "LiteTodo-${VER}.exe"
!define REMOVE "Uninstall-LiteTodo-${VER}.exe"
!define LINK "轻待办 LiteTodo ${VER}.lnk"
!define KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\LiteTodo-${VER}"
Name "轻待办 LiteTodo ${VER}"
Caption "轻待办 ${VER} 安装向导"
InstallDir "$LOCALAPPDATA\Programs\LiteTodo"
!ifdef TEST_PACKAGE
  OutFile "..\bin\test-setup.exe"
  !define MENU "$INSTDIR"
!else
  OutFile "..\bin\LiteTodo-${VER}-Setup-win64.exe"
  !define MENU "$SMPROGRAMS"
!endif
VIProductVersion "${VER}.0"
VIAddVersionKey "ProductName" "LiteTodo"
VIAddVersionKey "FileDescription" "轻待办安装向导"
VIAddVersionKey "FileVersion" "${VER}"
VIAddVersionKey "LegalCopyright" "eagle-nyp"
!define MUI_ICON "..\Clipboard.ico"
!define MUI_ABORTWARNING
!define MUI_DIRECTORYPAGE_TEXT_TOP "请选择你有写入权限的安装位置。待办和历史保存在程序旁。升级前请从托盘退出旧版，选择原数据目录可沿用清单。换目录不会自动迁移数据。"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN "$INSTDIR\${APP}"
!define MUI_FINISHPAGE_RUN_TEXT "立即打开轻待办"
!define MUI_FINISHPAGE_TEXT "轻待办已安装到：$\r$\n$INSTDIR$\r$\n$\r$\n可以从开始菜单打开。首次运行后，可将安装目录中的“轻待办”快捷方式拖到桌面。"
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "SimpChinese"

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_OK|MB_ICONSTOP "本程序需要 64 位 Windows。" /SD IDOK
    Abort
  ${EndIf}
  SetShellVarContext current
  !ifndef TEST_PACKAGE
    ReadRegStr $0 HKCU "${KEY}" "InstallLocation"
    ${If} $0 != ""
      StrCpy $INSTDIR $0
    ${EndIf}
  !endif
FunctionEnd

Section
  StrLen $0 $INSTDIR
  ${If} $0 > 215
    MessageBox MB_OK|MB_ICONSTOP "路径过长，请选择更短的文件夹。" /SD IDOK
    Abort
  ${EndIf}
  ${If} ${FileExists} "$INSTDIR\${APP}"
  ${OrIf} ${FileExists} "$INSTDIR\${REMOVE}"
  ${OrIf} ${FileExists} "${MENU}\${LINK}"
    MessageBox MB_OK|MB_ICONSTOP "已存在同版本程序或同名快捷方式。请先检查开始菜单和安装目录。为保护已有文件，本次未覆盖。" /SD IDOK
    Abort
  ${EndIf}
  ClearErrors
  SetOutPath "$INSTDIR"
  IfErrors failed
  SetOverwrite off
  File "..\bin\${APP}"
  IfErrors failed
  WriteUninstaller "$INSTDIR\${REMOVE}"
  IfErrors failed
  CreateShortcut "${MENU}\${LINK}" "$INSTDIR\${APP}" "" "$INSTDIR\${APP}"
  IfErrors failed
  !ifndef TEST_PACKAGE
    WriteRegStr HKCU "${KEY}" "DisplayName" "轻待办 LiteTodo ${VER}"
    WriteRegStr HKCU "${KEY}" "DisplayVersion" "${VER}"
    WriteRegStr HKCU "${KEY}" "Publisher" "eagle-nyp"
    WriteRegStr HKCU "${KEY}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "${KEY}" "DisplayIcon" "$INSTDIR\${APP}"
    WriteRegStr HKCU "${KEY}" "UninstallString" '$\"$INSTDIR\${REMOVE}$\"'
    WriteRegDWORD HKCU "${KEY}" "NoModify" 1
    WriteRegDWORD HKCU "${KEY}" "NoRepair" 1
    IfErrors failed
  !endif
  Goto done
  failed:
    MessageBox MB_OK|MB_ICONSTOP "安装未完成，请检查目录写入权限和可用空间。" /SD IDOK
    Abort
  done:
SectionEnd

Section "Uninstall"
  SetShellVarContext current
  ClearErrors
  Delete "$INSTDIR\${APP}"
  IfErrors 0 +3
    MessageBox MB_OK|MB_ICONSTOP "请从托盘退出轻待办后再卸载。" /SD IDOK
    Abort
  Delete "${MENU}\${LINK}"
  !ifndef TEST_PACKAGE
    DeleteRegKey HKCU "${KEY}"
  !endif
  Delete "$INSTDIR\${REMOVE}"
  RMDir "$INSTDIR"
SectionEnd
