; 原位升级共用入口：禁止启动旧卸载器或预先删除已安装文件。
; 旧卸载器复制到临时目录后可能异步删除，不能依赖ExecWait建立安装顺序。
!ifndef QTOX_INSTALL_UPGRADE
!define QTOX_INSTALL_UPGRADE
!include "FileFunc.nsh"
!include "LogicLib.nsh"

; 测试构建可指定隔离目录，正式安装器始终使用固定的在线更新目录。
!ifndef QTOX_UPDATE_INSTALL_DIR
!define QTOX_UPDATE_INSTALL_DIR "C:\Program Files\qTox"
!endif

Function .onInit
  Push $R0
  Push $R1
  Push $R2
  SetRegView 64
  ; 已发布的旧更新器可能带 /D=，静默更新也必须忽略该参数和注册表目录。
  IfSilent 0 interactive_directory
    StrCpy $INSTDIR "${QTOX_UPDATE_INSTALL_DIR}"
    Goto directory_ready
  interactive_directory:
  ; NSIS 会从 $CMDLINE 移除特殊 /D 参数，必须读取原始 Unicode 命令行。
  Push $0
  System::Call 'kernel32::GetCommandLineW() w .r0'
  StrCpy $R0 $0
  Pop $0
  ClearErrors
  ${GetOptions} "$R0" "/D=" $R1
  ${IfNot} ${Errors}
    ${If} $R1 != ""
      StrCpy $INSTDIR $R1
      Goto directory_ready
    ${EndIf}
  ${EndIf}
  ; 兼容两种注册表视图，恢复真实存在的原安装目录。
  ReadRegStr $R1 ${REG_ROOT} "${UNINSTALL_PATH}" "InstallLocation"
  IfFileExists "$R1\bin\qtox.exe" use_registered
  IfFileExists "$R1\qtox.exe" use_registered
  SetRegView 32
  ReadRegStr $R1 ${REG_ROOT} "${UNINSTALL_PATH}" "InstallLocation"
  IfFileExists "$R1\bin\qtox.exe" use_registered
  IfFileExists "$R1\qtox.exe" use_registered
  SetRegView 64
  ReadRegStr $R2 ${REG_ROOT} "${REG_APP_PATH}" ""
  IfFileExists "$R2" derive_registered
  SetRegView 32
  ReadRegStr $R2 ${REG_ROOT} "${REG_APP_PATH}" ""
  IfFileExists "$R2" derive_registered directory_ready
  derive_registered:
    ${GetParent} "$R2" $R1
    ${GetFileName} "$R1" $R2
    ${If} $R2 == "bin"
      ${GetParent} "$R1" $R1
    ${EndIf}
  use_registered:
    ${If} $R1 != ""
      StrCpy $INSTDIR $R1
    ${EndIf}
  directory_ready:
    SetRegView 64
    DetailPrint "安装目录：$INSTDIR"
    Pop $R2
    Pop $R1
    Pop $R0
FunctionEnd

Function QtoxCheckInstalledFile
  Exch $R4
  Push $R5
  retry_file:
    IfFileExists "$R4" 0 file_ready
    ClearErrors
    ; 仅打开现有文件检查写权限，不写入、不截断，也不创建缺失文件。
    FileOpen $R5 "$R4" a
    IfErrors file_busy
    FileClose $R5
    Goto file_ready
  file_busy:
    DetailPrint "安装前检查失败：文件正被占用或不可写：$R4"
    IfSilent cancel_install
    MessageBox MB_ICONEXCLAMATION|MB_RETRYCANCEL "请先从托盘正常退出 qTox，再点击重试。若已退出，请检查安装目录的写入权限。$\r$\n$R4" IDRETRY retry_file
  cancel_install:
    SetErrorLevel 1
    Quit
  file_ready:
    Pop $R5
    Pop $R4
FunctionEnd

Function QtoxPrepareUpgrade
  Push "$INSTDIR\bin\qtox.exe"
  Call QtoxCheckInstalledFile
  Push "$INSTDIR\bin\updater.exe"
  Call QtoxCheckInstalledFile
  Push "$INSTDIR\bin\Qt6Core.dll"
  Call QtoxCheckInstalledFile
  Push "$INSTDIR\bin\swscale-9.dll"
  Call QtoxCheckInstalledFile
  Push "$INSTDIR\bin\swresample-6.dll"
  Call QtoxCheckInstalledFile
  SetRegView 32
  DeleteRegKey HKLM "${UNINSTALL_PATH}"
  DeleteRegKey HKLM "${REG_APP_PATH}"
  SetRegView 64
  DeleteRegKey HKLM "${UNINSTALL_PATH}"
  DeleteRegKey HKLM "${REG_APP_PATH}"
FunctionEnd
!endif
