param(
    [ValidateSet('stable','development')][string]$Workspace='stable',
    [switch]$Apply
)
$ErrorActionPreference='Stop'
# 只处理固定根目录中的可重建产物；源码、交付包和账号数据必须放在构建目录之外。
$taskRoot=[IO.Path]::GetFullPath(('C:\qtox_Build\'+$Workspace))
foreach($taskAncestor in @('C:\qtox_Build',$taskRoot)) {
    if((Test-Path -LiteralPath $taskAncestor) -and ((Get-Item -LiteralPath $taskAncestor -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)){throw '构建根目录不能是链接'}
}
$taskTargets=@()
foreach($taskName in @('client','toxcore-build','toxcore-install','staging','tests','temp')) {
    $taskPath=Join-Path $taskRoot $taskName
    if(!(Test-Path -LiteralPath $taskPath)){continue}
    $taskResolved=(Resolve-Path -LiteralPath $taskPath).Path
    if([IO.Path]::GetDirectoryName($taskResolved) -ne $taskRoot){throw '构建清理路径越界'}
    $taskEntries=@(Get-Item -LiteralPath $taskResolved -Force)+@(Get-ChildItem -LiteralPath $taskResolved -Recurse -Force)
    if($taskEntries | Where-Object {$_.Attributes -band [IO.FileAttributes]::ReparsePoint}){throw '构建目录内存在链接，停止清理'}
    if($taskEntries | Where-Object {!$_.PSIsContainer -and $_.Extension -in '.tox','.db','.ini','.bundle'}){throw '发现账号、配置或备份文件，停止清理并先核对来源'}
    $taskTargets+=$taskResolved
}
$taskProcesses=Get-CimInstance Win32_Process | Where-Object {
    ($_.ExecutablePath -and $_.ExecutablePath.StartsWith($taskRoot+'\',[StringComparison]::OrdinalIgnoreCase)) -or
    ($_.Name -match '^(cmake|ninja|cc1plus|g\+\+|qtox|test_.*)\.exe$' -and $_.CommandLine -and $_.CommandLine.Contains($taskRoot))
}
if($taskProcesses){throw '构建或预览仍在运行，停止清理'}
foreach($taskPath in $taskTargets) {
    if($Apply){Remove-Item -LiteralPath $taskPath -Recurse -Force}
    [pscustomobject]@{Path=$taskPath;Removed=[bool]$Apply}
}
