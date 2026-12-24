---
name: build-windows
description: 编译和打包 qTox Windows 版本（UCRT64 + NSIS）。用户说"打个 Windows 包"、"打包 Windows"时使用。
---

# Build qTox for Windows (UCRT64 + NSIS)

> **2026-12-03:** 系统和盘符迁移后，以本记录和实际缓存核对为准。旧手册中的 `C:\msys64`、`C:\qtox_Build`、`C:\toxcore`、`C:\Program Files (x86)\NSIS` 和旧源码盘符属于历史环境，不能直接执行其命令；旧记录保留供追溯。其他平台路径必须在各自环境中重新核实。

## 环境

- MSYS2 UCRT64: `C:\msys64\ucrt64\bin`
- toxcore: `C:\toxcore`（include/lib/bin）
- NSIS: `C:\Program Files (x86)\NSIS\makensis.exe`
- 构建目录: `C:\qtox_Build\build\windows`（**独立目录，不与其他平台共用**）
- 打包目录: `C:\qtox_Build\deploy\staging`
- DLL 依赖清单: `.opencode/DLL依赖清单.md`
- DLL 复制脚本: `.opencode/复制DLL.ps1`
- 工作区总览与踩坑记录: `C:\qtox_Build\README.md`

> 2026-09-28 路径变更：原 `C:\qtox_build_desktop` / `C:\qtox_deploy` 已归并到
> `C:\qtox_Build\` 统一管理，旧路径**已失效**，本文件所有命令均已更新。

> ⚠️ **构建目录被移动过，`CMakeCache.txt` 里的绝对路径已失效。**
> 直接 `ninja` 会自动触发 re-run CMake，但 **autogen 目录仍指向旧路径**，导致：
> `cc1plus.exe: fatal error: C:/qtox_build_desktop/.../mocs_compilation.cpp: No such file or directory`
> 遇到此错误**必须清缓存重新 configure**（见步骤 0），不要试图增量修复。
> 本目录已于 2026-09-30 完整重配并通过全量编译 + NSIS 打包 + 静默安装冒烟测试。

## 步骤

### 0. 首次配置 / 移动目录后必须重配（不要跳过）
```powershell
$env:Path = "C:\msys64\ucrt64\bin;C:\msys64\usr\bin;$env:Path"
$B = "C:\qtox_Build\build\windows"
# 移动过目录 / 报 autogen No such file 时执行
Remove-Item "$B\CMakeCache.txt" -Force -ErrorAction SilentlyContinue
Remove-Item "$B\build.ninja" -Force -ErrorAction SilentlyContinue
Remove-Item "$B\CMakeFiles\pkgRedirects" -Recurse -Force -ErrorAction SilentlyContinue
Get-ChildItem $B -Recurse -Directory -Filter '*_autogen' | Remove-Item -Recurse -Force -ErrorAction SilentlyContinue

cmake -S D:/tox/qTox-master/qTox-master -B $B -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_PREFIX_PATH=C:/toxcore `
  -DUPDATE_CHECK=ON `
  -DSPELL_CHECK=OFF
```
校验点：`CMakeCache.txt` 里 `qTox_BINARY_DIR:STATIC=C:/qtox_Build/build/windows`、
`UPDATE_CHECK:BOOL=ON`。**不要传 `-DUPDATE_CHECK=OFF`**——`CMakeLists.txt:73` 用
`set(... FORCE)` 强制开启，命令行传值会被覆盖，且阶段二更新通道依赖它。

### 1. 编译（-j2，不要 -j4）
```powershell
$env:Path = "C:\msys64\ucrt64\bin;C:\msys64\usr\bin;$env:Path"
cd C:\qtox_Build\build\windows
ninja -j 2
```

### 2. 部署 DLL ⚠️ 必须用 UTF-8 方式调用，否则报 `Test-Path ... 为 null`
`.opencode\复制DLL.ps1` **文件是 UTF-8 无 BOM**。Windows PowerShell 5.1 读无 BOM 文件按
GBK 解码，脚本内中文注释/字符串变乱码，导致 `Join-Path` 产物非法 → 抛
`ParameterArgumentValidationErrorNullNotAllowed`。
（实测：日志停在 `Qt 插件: 复制 12 / 13` 后报错，且 UCRT 一行完全没输出。）

**正确调用**（用 UTF-8 显式读入再执行，绕开 PS5.1 的编码判定）：
```powershell
$ps1 = "D:\tox\qTox-master\qTox-master\.opencode\复制DLL.ps1"
$enc = [Convert]::ToBase64String([System.Text.Encoding]::Unicode.GetBytes(
          [System.IO.File]::ReadAllText($ps1, [System.Text.Encoding]::UTF8)))
$wrapper = "`$c=[System.Text.Encoding]::Unicode.GetString([Convert]::FromBase64String('$enc')); " +
           "& ([ScriptBlock]::Create(`$c)) -Dest 'C:\qtox_Build\deploy\staging\deploy\bin'"
$tmp = "$env:TEMP\run_dll_utf8.ps1"
Set-Content $tmp $wrapper -Encoding UTF8
powershell -ExecutionPolicy Bypass -File $tmp
```
**成功标志**：输出末尾须有
`UCRT 运行时: 复制 16 (C:\Program Files (x86)\Windows Kits\10\Redist\10.0.26100.0\ucrt\DLLs\x64)`。
没有这行就是失败了，别往下走。

脚本**不在** DLL 清单里的 `libtoxcore.dll` 需手动补（历史已知项）：
```powershell
Copy-Item "C:\toxcore\bin\libtoxcore.dll" `
  "C:\qtox_Build\deploy\staging\deploy\bin" -Force   # 1102694 B
```

### 2b. 放入本轮编译的 qtox.exe
```powershell
Copy-Item "C:\qtox_Build\build\windows\qtox.exe" `
  "C:\qtox_Build\deploy\staging\deploy\bin\qtox.exe" -Force
```
同时确认 `updater.exe`（144878 B）、`bspatch.exe` 在 staging 里。

### 3. 清理 test 文件
```powershell
Remove-Item "C:\qtox_Build\deploy\staging\deploy\bin\test_*.exe" -Force
```

### 4. 打 NSIS 安装包
```powershell
$env:Path = "C:\msys64\ucrt64\bin;C:\msys64\usr\bin;$env:Path"
cd C:\qtox_Build\deploy\staging\platform\windows
& "C:\Program Files (x86)\NSIS\makensis.exe" installer.nsi
```

> **BOM 要求（2026-09-28 实测确认：必须带 UTF-8 BOM）**
> NSIS 3 读 `installer.nsi` 时，中文注释/字符串要求 UTF-8 **带 BOM** 才能正确识别。
> 无 BOM 时首行中文注释被吞 → 报 `!include` 附近的语法错误，打包直接失败。
> PowerShell 5.1 的 `Set-Content -Encoding UTF8` **恰好会写 BOM**，所以用它写这个文件是对的；
> 反之 `-Encoding utf8NoBOM`（PS7 默认）会写无 BOM 而失败。
> 仓库里的 `platform/windows/installer.nsi` 与 staging 里的副本**均已带 BOM**（提交 `9c3f783`）。
>
> 成功标志：末尾出现
> `Total size: 74917303 / 292616728 bytes (25.6%)` 一行且 `makensis` 返回 0。

### 5. 冒烟测试（交付前必做，5 秒验证整包可用）
```powershell
$pkg = (Get-ChildItem "C:\qtox_Build\deploy\staging\platform\windows" -Filter 'Win-*.exe')[0].FullName
$td  = "$env:TEMP\qtox_smoketest"
Remove-Item $td -Recurse -Force -ErrorAction SilentlyContinue
$p = Start-Process $pkg -ArgumentList "/S /D=$td" -Wait -PassThru
"install ExitCode = $($p.ExitCode)"          # 必须 0
"qtox.exe 装出     = $(Test-Path "$td\bin\qtox.exe")"   # 必须 True
Start-Process "$td\bin\qtox.exe" -ArgumentList '--version' -NoNewWindow -Wait
Remove-Item $td -Recurse -Force
```
`--version` 应输出 `qTox version-2609.28-*-g<hash>, git commit <hash> (stable)`。

### 6. 复制到桌面
```powershell
# 产物文件名去掉 x86，只保留 -64（不是 x86-64）
Copy-Item "C:\qtox_Build\deploy\staging\platform\windows\Win-qtox-v2609.28-64.exe" `
  "$env:USERPROFILE\Desktop" -Force
```

## 注意事项

- **构建目录必须独立**，不能与 Android 或 Linux 共用，否则 CMake 缓存互相污染
- 构建目录必须英文路径，否则 moc 崩溃
- 并发必须 `-j 2`，最多 -j2；-j4 会 moc 写文件竞争崩溃
- NSIS 脚本期望文件在 `..\..\deploy\bin\`（相对脚本位置）
- Windows 不需要打包 emoji 字体（系统自带）
- TLS 使用 Windows 原生 schannel，无需 openssl 插件
- CMakeLists.txt 末尾需 `AUTOMOC_PARALLEL 1` + `AUTORCC_PARALLEL 1`
- **切换平台前必须清理构建目录或使用独立目录**
