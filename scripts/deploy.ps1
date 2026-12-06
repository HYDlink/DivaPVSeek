# 部署 DivaPVSeek 到游戏 mods 目录：只写本 Mod 目录，并在加载列表末尾追加本 Mod（已存在则不改）。
# 游戏运行中拒绝部署；旧版本与加载器配置均先备份到 artifacts/deployment/<时间>。
param(
  # 游戏安装目录（含 DivaMegaMix.exe）。
  [Parameter(Mandatory=$true)]
  [string]$GameDirectory
)
$ErrorActionPreference='Stop'
$projectRoot=Split-Path $PSScriptRoot -Parent
Set-Location -LiteralPath $projectRoot
if(Get-Process DivaMegaMix -ErrorAction SilentlyContinue){ throw '游戏正在运行，已停止部署（未结束游戏进程）。' }
$gameRoot=[IO.Path]::GetFullPath($GameDirectory)
if(-not (Test-Path -LiteralPath (Join-Path $gameRoot 'DivaMegaMix.exe'))){ throw '指定目录没有游戏可执行文件。' }
$modsRoot=Join-Path $gameRoot 'mods'
$target=[IO.Path]::GetFullPath((Join-Path $modsRoot 'DivaPVSeek'))
if([IO.Path]::GetDirectoryName($target) -ne [IO.Path]::GetFullPath($modsRoot)){ throw '目标目录校验失败。' }
$source=Join-Path $projectRoot 'artifacts/release/DivaPVSeek'
$files=@('DivaPVSeek.dll','config.toml','settings.ini')
foreach($f in $files){ if(-not (Test-Path -LiteralPath (Join-Path $source $f))){ throw "发行文件缺失：$f，请先运行 scripts/build.ps1" } }

$timestamp=Get-Date -Format 'yyyyMMdd-HHmmss'
$backup=Join-Path $projectRoot "artifacts/deployment/$timestamp"
New-Item -ItemType Directory -Force $backup | Out-Null

# 1. 加载器配置：仅在缺少本 Mod 时追加到 priority 末尾。
$configPath=Join-Path $gameRoot 'config.toml'
$original=[IO.File]::ReadAllText($configPath,[Text.Encoding]::UTF8)
$originalHash=(Get-FileHash -LiteralPath $configPath -Algorithm SHA256).Hash
Copy-Item -LiteralPath $configPath -Destination (Join-Path $backup 'config.toml.before')
$updated=$null
$matchesFound=[regex]::Matches($original,'(?ms)^priority\s*=\s*\[(?<items>.*?)\]')
if($matchesFound.Count -gt 1){ throw '加载器 priority 数组不唯一，已停止部署。' }
if($matchesFound.Count -eq 1){
  $match=$matchesFound[0]
  $items=$match.Groups['items'].Value
  if($items -notmatch '"DivaPVSeek"'){
    $newItems=$items.TrimEnd()
    if($newItems.Trim().Length -gt 0){ $newItems+=', ' }
    $newItems+='"DivaPVSeek"'
    $updated=$original.Substring(0,$match.Index)+'priority = ['+$newItems+']'+$original.Substring($match.Index+$match.Length)
  }
}

# 2. 旧版本备份；保留用户已修改的 settings.ini。
$keepSettings=$false
if(Test-Path -LiteralPath $target){
  Copy-Item -Recurse -LiteralPath $target -Destination (Join-Path $backup 'DivaPVSeek.before')
  $keepSettings=Test-Path -LiteralPath (Join-Path $target 'settings.ini')
}
$stage=Join-Path $modsRoot "DivaPVSeek.deploy-$timestamp"
New-Item -ItemType Directory -Path $stage | Out-Null
try{
  foreach($f in $files){
    $in=Join-Path $source $f
    $out=Join-Path $stage $f
    if($f -eq 'settings.ini' -and $keepSettings){ Copy-Item -LiteralPath (Join-Path $target 'settings.ini') -Destination $out }
    else { Copy-Item -LiteralPath $in -Destination $out
      if((Get-FileHash -LiteralPath $in).Hash -ne (Get-FileHash -LiteralPath $out).Hash){ throw "部署文件校验失败：$f" } }
  }
  if((Get-FileHash -LiteralPath $configPath -Algorithm SHA256).Hash -ne $originalHash){ throw '加载器配置在部署过程中发生变化，已停止。' }
  if(Test-Path -LiteralPath $target){
    foreach($f in $files){ $p=Join-Path $target $f; if(Test-Path -LiteralPath $p){ Remove-Item -LiteralPath $p -Force } }
    foreach($f in $files){ Move-Item -LiteralPath (Join-Path $stage $f) -Destination (Join-Path $target $f) }
    Remove-Item -LiteralPath $stage -Force
  } else {
    Move-Item -LiteralPath $stage -Destination $target
  }
  if($updated){ [IO.File]::WriteAllText($configPath,$updated,[Text.UTF8Encoding]::new($false)) }
  $record=[ordered]@{ 时间=(Get-Date -Format 'yyyy-MM-dd HH:mm:ss'); 游戏目录=$gameRoot; Mod目录=$target; 加载列表已追加=[bool]$updated
    部署前配置哈希=$originalHash; 部署后配置哈希=(Get-FileHash -LiteralPath $configPath -Algorithm SHA256).Hash
    DLL哈希=(Get-FileHash (Join-Path $target 'DivaPVSeek.dll')).Hash; 保留旧settings=$keepSettings; 状态='已部署，尚未实机验收' }
  $record | ConvertTo-Json -Depth 4 | Set-Content -Encoding utf8 (Join-Path $backup 'deployment.json')
  Write-Output "已部署：$target"
  Write-Output "备份与部署记录：$backup"
  if($updated){ Write-Output '已在加载列表末尾追加 DivaPVSeek，原有顺序不变。' } else { Write-Output '加载列表无需修改。' }
}catch{
  if(Test-Path -LiteralPath $stage){ Remove-Item -Recurse -Force -LiteralPath $stage }
  throw
}
