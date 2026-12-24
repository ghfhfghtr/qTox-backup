Unicode True

!define APP_NAME "qTox"
!define COMP_NAME "TokTok team"
!define WEB_SITE "https://github.com/TokTok/qTox"
!define VERSION "2612.19"
!define DESCRIPTION "qTox Installer"
!define COPYRIGHT "The TokTok team"
!ifndef INSTALLER_NAME
!define INSTALLER_NAME "Win-qtox-v2612.19-64.exe"
!endif
!define MAIN_APP_EXE "qtox.exe"
; 图标：安装包 exe / 安装器窗口 / 进度页 / 卸载器统一用 qTox 的 tox 图标（与 qtox.exe 同款）
!define INSTALLER_ICON "qtox.ico"
Icon "${INSTALLER_ICON}"
!define MUI_ICON "${INSTALLER_ICON}"
!define MUI_UNICON "${INSTALLER_ICON}"
!define REG_ROOT "HKLM"
!define REG_APP_PATH "Software\Microsoft\Windows\CurrentVersion\App Paths\qtox.exe"
!define UNINSTALL_PATH "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}"
!define REG_START_MENU "Start Menu Folder"
var SM_Folder

Name "${APP_NAME}"
Caption "${APP_NAME} v${VERSION}"
!ifndef INSTALLER_OUTPUT
!define INSTALLER_OUTPUT "${INSTALLER_NAME}"
!endif
!ifndef INSTALLER_PAYLOAD_DIR
!define INSTALLER_PAYLOAD_DIR "..\..\deploy\bin"
!endif
!ifndef INSTALLER_DIR
!define INSTALLER_DIR "$PROGRAMFILES64\${APP_NAME}"
!endif
OutFile "${INSTALLER_OUTPUT}"
BrandingText "${APP_NAME} ${VERSION}"
InstallDir "${INSTALLER_DIR}"
InstallDirRegKey ${REG_ROOT} "${UNINSTALL_PATH}" "InstallLocation"

; 安装器必须以管理员运行(写 Program Files + icacls 授权), 否则 UAC 弹窗 + 提权
RequestExecutionLevel admin

; Maximum LZMA compression
SetCompressor /SOLID lzma
SetCompressorDictSize 64
SetDatablockOptimize ON

VIProductVersion "26.12.19.0"
VIAddVersionKey "ProductName" "${APP_NAME}"
VIAddVersionKey "CompanyName" "${COMP_NAME}"
VIAddVersionKey "LegalCopyright" "${COPYRIGHT}"
VIAddVersionKey "FileDescription" "${DESCRIPTION}"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "ProductVersion" "${VERSION}"

; Uninstall log macros
!define UninstLog "uninstall.log"
Var UninstLog
; [修复 B] 完整性校验用: 累积缺失文件名(空串 = 全部齐全)
; 不能用 $R0-$R9, 那些是内建寄存器; 也不能 Var R9, 会与寄存器名冲突。
Var MissingFiles
Var FailLog

!macro AddItem Path
  FileWriteUTF16LE $UninstLog "${Path}$\r$\n"
!macroend
!define AddItem "!insertmacro AddItem"

; [修复 A-1] 原来这里有 IfFileExists "$OUTDIR\${FileName}" +2 跳过已存在的文件。
; 那会导致"文件残留 -> 新版同路径文件不写 -> DLL 缺失"。静默自更新尤其致命:
; 新 NSIS 先卸载旧版, 旧 DLL 被占用删不掉而残留, 新包同路径的 DLL 就被跳过。
; 现在一律无条件覆写 (SetOverwrite on), 残留文件也会被新版内容顶掉。
!macro File FileName
   FileWriteUTF16LE $UninstLog "$OUTDIR\${FileName}$\r$\n"
   File "${FileName}"
!macroend
!define File "!insertmacro File"

!macro CreateShortcut FilePath FilePointer Pamameters Icon IconIndex
  FileWriteUTF16LE $UninstLog "${FilePath}$\r$\n"
  CreateShortcut "${FilePath}" "${FilePointer}" "${Pamameters}" "${Icon}" "${IconIndex}"
!macroend
!define CreateShortcut "!insertmacro CreateShortcut"

!macro CreateDirectory Path
  CreateDirectory "${Path}"
  FileWriteUTF16LE $UninstLog "${Path}$\r$\n"
!macroend
!define CreateDirectory "!insertmacro CreateDirectory"

!macro SetOutPath Path
  SetOutPath "${Path}"
  FileWriteUTF16LE $UninstLog "${Path}$\r$\n"
!macroend
!define SetOutPath "!insertmacro SetOutPath"

!macro WriteUninstaller Path
  WriteUninstaller "${Path}"
  FileWriteUTF16LE $UninstLog "${Path}$\r$\n"
!macroend
!define WriteUninstaller "!insertmacro WriteUninstaller"

!macro WriteRegStr RegRoot UnInstallPath Key Value
   FileWriteUTF16LE $UninstLog "${RegRoot} ${UnInstallPath}$\r$\n"
   WriteRegStr "${RegRoot}" "${UnInstallPath}" "${Key}" "${Value}"
!macroend
!define WriteRegStr "!insertmacro WriteRegStr"

!macro WriteRegDWORD RegRoot UnInstallPath Key Value
   FileWriteUTF16LE $UninstLog "${RegRoot} ${UnInstallPath}$\r$\n"
   WriteRegDWORD "${RegRoot}" "${UnInstallPath}" "${Key}" "${Value}"
!macroend
!define WriteRegDWORD "!insertmacro WriteRegDWORD"

; Modern UI
!include "MUI2.nsh"
!include "x64.nsh"
!include "FileFunc.nsh"
!include "LogicLib.nsh"   ; [修复 B] ${If}/${IfNot}/${Silent} 需要它

!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_NOAUTOCLOSE

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY

!define MUI_STARTMENUPAGE_DEFAULTFOLDER "qTox"
!define MUI_STARTMENUPAGE_REGISTRY_ROOT "${REG_ROOT}"
!define MUI_STARTMENUPAGE_REGISTRY_KEY "${UNINSTALL_PATH}"
!define MUI_STARTMENUPAGE_REGISTRY_VALUENAME "${REG_START_MENU}"
!insertmacro MUI_PAGE_STARTMENU Application $SM_Folder

!insertmacro MUI_PAGE_INSTFILES

; Finish page: run qTox checkbox
!define MUI_FINISHPAGE_RUN "$INSTDIR\bin\${MAIN_APP_EXE}"
!define MUI_FINISHPAGE_RUN_TEXT $(RunText)
!define MUI_FINISHPAGE_RUN_FUNCTION Launch_qTox

; Desktop shortcut checkbox
!define MUI_FINISHPAGE_SHOWREADME ""
!define MUI_FINISHPAGE_SHOWREADME_TEXT $(DesktopShortcutText)
!define MUI_FINISHPAGE_SHOWREADME_FUNCTION CreateDesktopShortcut

!insertmacro MUI_PAGE_FINISH

Function Launch_qTox
  SetOutPath "$INSTDIR\bin"
  ; 通过 explorer.exe 以普通用户权限拉起 qtox.exe，避免继承安装器管理员权限导致 Windows UIPI 拦截文件拖放
  Exec '"$WINDIR\explorer.exe" "$INSTDIR\bin\${MAIN_APP_EXE}"'
FunctionEnd

Function CreateDesktopShortcut
  Delete "$DESKTOP\qTox.lnk"
  ${CreateShortcut} "$DESKTOP\qTox.lnk" "$INSTDIR\bin\${MAIN_APP_EXE}" "" "" ""
FunctionEnd

; Uninstall pages
!define MUI_UNABORTWARNING
!define MUI_UNFINISHPAGE_NOAUTOCLOSE
!insertmacro MUI_UNPAGE_WELCOME
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_UNPAGE_FINISH

!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "SimpChinese"

; Chinese language strings
LangString WelcomePageText ${LANG_SIMPCHINESE} "安装向导将引导您完成 qTox 的安装过程。$\r$\n$\r$\n点击$\"下一步$\"继续。"
LangString DirectoryPageText ${LANG_SIMPCHINESE} "选择安装目录"
LangString DirectoryPageTitle ${LANG_SIMPCHINESE} "选择安装位置"
LangString StartMenuPageText ${LANG_SIMPCHINESE} "选择开始菜单文件夹"
LangString StartMenuPageTitle ${LANG_SIMPCHINESE} "选择开始菜单文件夹"
LangString RunText ${LANG_ENGLISH} "Run qTox"
LangString RunText ${LANG_SIMPCHINESE} "运行 qTox"
LangString DesktopShortcutText ${LANG_ENGLISH} "Create Desktop Shortcut"
LangString DesktopShortcutText ${LANG_SIMPCHINESE} "创建桌面快捷方式"
LangString UninstWelcomeText ${LANG_SIMPCHINESE} "此向导将卸载 qTox。$\r$\n$\r$\n点击$\"卸载$\"继续。"
LangString UninstConfirmText ${LANG_SIMPCHINESE} "确定要完全卸载 qTox 及其所有组件吗？"

; Install section
!include "installupgrade.nsh"

Section -openlogfile
  Call QtoxPrepareUpgrade
  CreateDirectory "$INSTDIR"
  FileOpen $UninstLog "$INSTDIR\${UninstLog}" w
SectionEnd

Section "Install"
  SetShellVarContext all

  ; 手动安装和静默更新统一原位覆盖，不再启动旧卸载器。
  ; NSIS旧卸载器可能复制到TEMP后异步继续运行，ExecWait并不代表删除已结束；
  ; 并行释放新文件会造成首次安装缺失、重试正常。也不能先删除现有程序。

  SetOverwrite on

  ${SetOutPath} "$INSTDIR"
  ${WriteUninstaller} "uninstall.exe"

  ${CreateDirectory} "$INSTDIR\bin"
  ${SetOutPath} "$INSTDIR\bin"
  File /r "${INSTALLER_PAYLOAD_DIR}\*.*"

  ; 授予当前机器 Users 组(标准用户)对该目录的修改权限, 使其可在线自更新 (写临时文件/替换 exe)
  ; SID *S-1-5-32-545 是内置 Users 组, 避免非英文系统文本匹配问题
  ; 若失败(非 NTFS/无 icacls)则忽略, 自更新需管理员运行
  nsExec::ExecToLog 'icacls "$INSTDIR\bin" /grant:r *S-1-5-32-545:(OI)(CI)M'

  ; Start menu shortcuts
  ${CreateDirectory} "$SMPROGRAMS\qTox"
  ClearErrors
  ${CreateShortCut} "$SMPROGRAMS\qTox\qTox.lnk" "$INSTDIR\bin\${MAIN_APP_EXE}" "" "" ""
  IfErrors shortcut_current_user
  IfFileExists "$SMPROGRAMS\qTox\qTox.lnk" shortcut_ready shortcut_current_user
  shortcut_current_user:
    ; 公共开始菜单无法写入时，至少为当前用户恢复启动入口。
    SetShellVarContext current
    CreateDirectory "$SMPROGRAMS\qTox"
    ClearErrors
    ${CreateShortcut} "$SMPROGRAMS\qTox\qTox.lnk" "$INSTDIR\bin\${MAIN_APP_EXE}" "" "" ""
    IfErrors shortcut_failed
    IfFileExists "$SMPROGRAMS\qTox\qTox.lnk" shortcut_ready shortcut_failed
  shortcut_failed:
    SetErrorLevel 1
    Quit
  shortcut_ready:
  SetShellVarContext all
  ${CreateShortCut} "$SMPROGRAMS\qTox\Uninstall qTox.lnk" "$INSTDIR\uninstall.exe" "" "" ""

  ; Registry: App Paths
  ${WriteRegStr} "${REG_ROOT}" "${REG_APP_PATH}" "" "$INSTDIR\bin\${MAIN_APP_EXE}"
  ${WriteRegStr} "${REG_ROOT}" "${REG_APP_PATH}" "Path" "$INSTDIR\bin\"

  ; Registry: Add/Remove Programs
  ${WriteRegStr} "${REG_ROOT}" "${UNINSTALL_PATH}" "DisplayName" "qTox ${VERSION}"
  ${WriteRegStr} "${REG_ROOT}" "${UNINSTALL_PATH}" "DisplayVersion" "${VERSION}"
  ${WriteRegStr} "${REG_ROOT}" "${UNINSTALL_PATH}" "DisplayIcon" "$INSTDIR\bin\${MAIN_APP_EXE}"
  ${WriteRegStr} "${REG_ROOT}" "${UNINSTALL_PATH}" "Publisher" "TokTok team"
  ${WriteRegStr} "${REG_ROOT}" "${UNINSTALL_PATH}" "InstallLocation" "$INSTDIR"
  ${WriteRegStr} "${REG_ROOT}" "${UNINSTALL_PATH}" "UninstallString" "$INSTDIR\uninstall.exe"
  ${WriteRegStr} "${REG_ROOT}" "${UNINSTALL_PATH}" "QuietUninstallString" "$INSTDIR\uninstall.exe /S"
  ${WriteRegStr} "${REG_ROOT}" "${UNINSTALL_PATH}" "URLInfoAbout" "https://github.com/TokTok/qTox"
  ${WriteRegStr} "${REG_ROOT}" "${UNINSTALL_PATH}" "URLUpdateInfo" "https://github.com/TokTok/qTox/releases"
  ${WriteRegStr} "${REG_ROOT}" "${UNINSTALL_PATH}" "HelpLink" "https://github.com/TokTok/qTox/wiki"
  ${WriteRegDWORD} "${REG_ROOT}" "${UNINSTALL_PATH}" "NoModify" 1
  ${WriteRegDWORD} "${REG_ROOT}" "${UNINSTALL_PATH}" "NoRepair" 1
  ${WriteRegDWORD} "${REG_ROOT}" "${UNINSTALL_PATH}" "EstimatedSize" 120000

  ; Register tox: protocol
  ${WriteRegStr} HKCR "tox" "" "URL:tox Protocol"
  ${WriteRegStr} HKCR "tox" "URL Protocol" ""
  ${WriteRegStr} HKCR "tox\DefaultIcon" "" "$INSTDIR\bin\${MAIN_APP_EXE},0"
  ${WriteRegStr} HKCR "tox\shell\open\command" "" "$\"$INSTDIR\bin\${MAIN_APP_EXE}$\" $\"%1$\""

; Register .tox file association
  ${WriteRegStr} "HKCR" "Applications\qtox.exe\SupportedTypes" ".tox" ""
  ${WriteRegStr} HKCR ".tox" "" "toxsave"
  ${WriteRegStr} HKCR "toxsave" "" "Tox save file"
  ${WriteRegStr} HKCR "toxsave\DefaultIcon" "" "$INSTDIR\bin\${MAIN_APP_EXE},1"
  ${WriteRegStr} HKCR "toxsave\shell\open\command" "" "$\"$INSTDIR\bin\${MAIN_APP_EXE}$\" $\"%1$\""

  ; ---------------------------------------------------------------
  ; [修复 B] 安装后完整性校验
  ;
  ; 背景: 静默自更新失败时, 旧行为是"留下一个半残的安装目录, 退出码仍为 0"。
  ; updater.c 只看退出码, 会认为更新成功并重启主程序 -> 用户重启电脑后
  ; 才发现程序起不来, 提示缺少一堆 DLL, 只能手动重装。
  ;
  ; 现在: 解压完成后逐个核对运行时必需文件(核心 exe / Qt / 插件 / 编解码库 /
  ; updater 三件套), 任何一个缺失就以退出码 1 结束。
  ; updater.c 见到非 0 会明确报"更新失败"而不是假装成功。
  ; ---------------------------------------------------------------
  StrCpy $MissingFiles ""   ; 空串 = 全部齐全

  ; ---- 完整性校验 ----
; 直接在 Section 里顺序判断, 不用宏/函数: NSIS 的 ${If} 不能在 Function
; 体内使用(编译报 "Error in script ... line N"), 拆函数反而更绕。
; 缺失文件累积进 $MissingFiles, 最后统一判断。
; 注: 检查项覆盖主程序 / Qt 核心与插件 / avcodec 依赖链 / ICU /
;     updater 三件套 —— 后者缺了下次在线更新会直接失效。
  ; --- 主程序与核心运行库 ---
  ${IfNot} ${FileExists} "$INSTDIR\bin\${MAIN_APP_EXE}"
    StrCpy $MissingFiles "${MAIN_APP_EXE}"
  ${EndIf}
  ${IfNot} ${FileExists} "$INSTDIR\bin\Qt6Core.dll"
    StrCpy $MissingFiles "$MissingFiles, Qt6Core.dll"
  ${EndIf}
  ${IfNot} ${FileExists} "$INSTDIR\bin\Qt6Gui.dll"
    StrCpy $MissingFiles "$MissingFiles, Qt6Gui.dll"
  ${EndIf}
  ${IfNot} ${FileExists} "$INSTDIR\bin\Qt6Widgets.dll"
    StrCpy $MissingFiles "$MissingFiles, Qt6Widgets.dll"
  ${EndIf}
  ${IfNot} ${FileExists} "$INSTDIR\bin\Qt6Network.dll"
    StrCpy $MissingFiles "$MissingFiles, Qt6Network.dll"
  ${EndIf}
  ${IfNot} ${FileExists} "$INSTDIR\bin\libtoxcore.dll"
    StrCpy $MissingFiles "$MissingFiles, libtoxcore.dll"
  ${EndIf}
  ; 平台插件: 缺了程序根本起不来
  ${IfNot} ${FileExists} "$INSTDIR\bin\platforms\qwindows.dll"
    StrCpy $MissingFiles "$MissingFiles, platforms\qwindows.dll"
  ${EndIf}
  ; updater 三件套 + 版本标记: 缺了下次在线更新直接失效
  ${IfNot} ${FileExists} "$INSTDIR\bin\updater.exe"
    StrCpy $MissingFiles "$MissingFiles, updater.exe"
  ${EndIf}
  ${IfNot} ${FileExists} "$INSTDIR\bin\bspatch.exe"
    StrCpy $MissingFiles "$MissingFiles, bspatch.exe"
  ${EndIf}
  ${IfNot} ${FileExists} "$INSTDIR\bin\updater.ver"
    StrCpy $MissingFiles "$MissingFiles, updater.ver"
  ${EndIf}
  ; --- Qt 模块与图像格式插件 ---
  ${IfNot} ${FileExists} "$INSTDIR\bin\Qt6Svg.dll"
    StrCpy $MissingFiles "$MissingFiles, Qt6Svg.dll"
  ${EndIf}
  ${IfNot} ${FileExists} "$INSTDIR\bin\Qt6Xml.dll"
    StrCpy $MissingFiles "$MissingFiles, Qt6Xml.dll"
  ${EndIf}
  ${IfNot} ${FileExists} "$INSTDIR\bin\Qt6DBus.dll"
    StrCpy $MissingFiles "$MissingFiles, Qt6DBus.dll"
  ${EndIf}
  ${IfNot} ${FileExists} "$INSTDIR\bin\imageformats\qjpeg.dll"
    StrCpy $MissingFiles "$MissingFiles, imageformats\qjpeg.dll"
  ${EndIf}
  ${IfNot} ${FileExists} "$INSTDIR\bin\imageformats\qsvg.dll"
    StrCpy $MissingFiles "$MissingFiles, imageformats\qsvg.dll"
  ${EndIf}
  ${IfNot} ${FileExists} "$INSTDIR\bin\styles\qmodernwindowsstyle.dll"
    StrCpy $MissingFiles "$MissingFiles, styles\qmodernwindowsstyle.dll"
  ${EndIf}
  ; --- avcodec 依赖链 + ICU ---
  ; 这批正是现场截图报缺的 DLL(avcodec 直接引用它们), 一个都不能少
  ${IfNot} ${FileExists} "$INSTDIR\bin\avcodec-63.dll"
    StrCpy $MissingFiles "$MissingFiles, avcodec-63.dll"
  ${EndIf}
  ${IfNot} ${FileExists} "$INSTDIR\bin\avutil-61.dll"
    StrCpy $MissingFiles "$MissingFiles, avutil-61.dll"
  ${EndIf}
  ${IfNot} ${FileExists} "$INSTDIR\bin\swscale-10.dll"
    StrCpy $MissingFiles "$MissingFiles, swscale-10.dll"
  ${EndIf}
  ${IfNot} ${FileExists} "$INSTDIR\bin\swresample-7.dll"
    StrCpy $MissingFiles "$MissingFiles, swresample-7.dll"
  ${EndIf}
  ${IfNot} ${FileExists} "$INSTDIR\bin\libvpx-1.dll"
    StrCpy $MissingFiles "$MissingFiles, libvpx-1.dll"
  ${EndIf}
  ${IfNot} ${FileExists} "$INSTDIR\bin\libvorbis-0.dll"
    StrCpy $MissingFiles "$MissingFiles, libvorbis-0.dll"
  ${EndIf}
  ${IfNot} ${FileExists} "$INSTDIR\bin\libopus-0.dll"
    StrCpy $MissingFiles "$MissingFiles, libopus-0.dll"
  ${EndIf}
  ${IfNot} ${FileExists} "$INSTDIR\bin\libdav1d-7.dll"
    StrCpy $MissingFiles "$MissingFiles, libdav1d-7.dll"
  ${EndIf}
  ${IfNot} ${FileExists} "$INSTDIR\bin\libopencore-amrwb-0.dll"
    StrCpy $MissingFiles "$MissingFiles, libopencore-amrwb-0.dll"
  ${EndIf}
  ${IfNot} ${FileExists} "$INSTDIR\bin\libicuuc78.dll"
    StrCpy $MissingFiles "$MissingFiles, libicuuc78.dll"
  ${EndIf}
  ${IfNot} ${FileExists} "$INSTDIR\bin\libicudt78.dll"
    StrCpy $MissingFiles "$MissingFiles, libicudt78.dll"
  ${EndIf}
  ${IfNot} ${FileExists} "$INSTDIR\bin\libicuin78.dll"
    StrCpy $MissingFiles "$MissingFiles, libicuin78.dll"
  ${EndIf}

  ${If} $MissingFiles != ""
    ; 静默更新时不能弹窗, 写日志让 updater/用户能查; 非静默则弹窗告知
    ; 注意: NSIS 的 "\" 续行会吞掉后续内容, 长文本必须写单行。
    ${If} ${Silent}
      DetailPrint "[完整性校验] 安装不完整, 缺少: $MissingFiles"
      ; 用 FileOpen/FileWrite 而非 FileWriteUTF16LE: 后者在本机 makensis 3.12
      ; 上对含中文的长字符串直接编译报错 (line 305)。
      FileOpen $FailLog "$TEMP\qtox-install-failed.txt" w
      FileWrite $FailLog "qTox ${VERSION} install incomplete. Missing: $MissingFiles$\r$\nRun the full installer manually.$\r$\n"
      FileWrite $FailLog "qTox ${VERSION} 安装不完整, 缺失: $MissingFiles$\r$\n请手动运行完整安装包。$\r$\n"
      FileClose $FailLog
      SetErrorLevel 1
      Quit
    ${Else}
      MessageBox MB_ICONEXCLAMATION|MB_OK "安装未完全成功, 以下必要文件缺失:$\r$\n$MissingFiles$\r$\n$\r$\n请重新运行安装包, 或手动解压完整文件。"
      SetErrorLevel 1
      Abort
    ${EndIf}
  ${EndIf}
SectionEnd

; Uninstall section
Section Uninstall
  SetShellVarContext all

  IfFileExists "$INSTDIR\${UninstLog}" +3
    Goto noLog

  Push $R0
  Push $R1
  Push $R2
  SetFileAttributes "$INSTDIR\${UninstLog}" NORMAL
  FileOpen $UninstLog "$INSTDIR\${UninstLog}" r
  StrCpy $R1 -1

  GetLineCount:
    ClearErrors
    FileRead $UninstLog $R0
    IntOp $R1 $R1 + 1
    StrCpy $R0 $R0 -2
    Push $R0
    IfErrors 0 GetLineCount

  Pop $R0

  LoopRead:
    StrCmp $R1 0 LoopDone
    Pop $R0

    IfFileExists "$R0\*.*" 0 +3
      RMDir $R0
    Goto +9
    IfFileExists $R0 0 +3
      Delete $R0
    Goto +6
    StrCmp $R0 "${REG_ROOT} ${REG_APP_PATH}" 0 +3
      DeleteRegKey ${REG_ROOT} "${REG_APP_PATH}"
    Goto +3
    StrCmp $R0 "${REG_ROOT} ${UNINSTALL_PATH}" 0 +2
      DeleteRegKey ${REG_ROOT} "${UNINSTALL_PATH}"

    IntOp $R1 $R1 - 1
    Goto LoopRead
  LoopDone:
  FileClose $UninstLog
  Delete "$INSTDIR\${UninstLog}"

  noLog:
  ; [修复 A-4] 原来这里是 Delete /REBOOTOK + RMDir /r /REBOOTOK。
  ; /REBOOTOK 会把删不掉的 DLL 登记到 PendingFileRenameOperations,
  ; 之后任何人重装 qTox, 新版文件写到同一路径, 都会被这次"待重启删除"抹掉 ——
  ; 这就是"重装完当时好用, 重启后提示缺少好几个依赖"的成因。
  ; 现在不用 /REBOOTOK: 删不掉的文件保留原地, 用户重装时被覆写即可。
  ; 宁可残留几个文件, 也不能留下"重启删文件"的定时炸弹。
  Delete "$INSTDIR\uninstall.exe"
  RMDir /r "$INSTDIR\bin"
  Delete "$DESKTOP\qTox.lnk"
  RMDir "$SMPROGRAMS\qTox"
  RMDir "$INSTDIR"

  ; Clean registry
  DeleteRegKey ${REG_ROOT} "${REG_APP_PATH}"
  DeleteRegKey ${REG_ROOT} "${UNINSTALL_PATH}"
  DeleteRegKey HKCR "Applications\qtox.exe"
  DeleteRegKey HKCR ".tox"
  DeleteRegKey HKCR "tox"
  DeleteRegKey HKCR "toxsave"
SectionEnd


