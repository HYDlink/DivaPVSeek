# 打包 DivaPVSeek 本地 Release ZIP，默认输出到上级工作区的 releases/ 目录。
param(
  # 默认采用已构建配置中的版本号，显式指定时必须一致。
  [string]$Version = '',
  [string]$OutDir = ''
)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path $PSScriptRoot -Parent
if (-not $OutDir) {
  $OutDir = Join-Path (Split-Path $projectRoot -Parent) 'releases'
}
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

$source = Join-Path $projectRoot 'artifacts/release/DivaPVSeek'
$required = @('DivaPVSeek.dll', 'config.toml', 'settings.ini')
foreach ($f in $required) {
  if (-not (Test-Path -LiteralPath (Join-Path $source $f))) {
    throw "发行文件缺失：$f，请先运行 scripts/build.ps1"
  }
}

$config = Get-Content -LiteralPath (Join-Path $source 'config.toml') -Raw -Encoding utf8
if ($config -notmatch '(?m)^version\s*=\s*"([0-9]+\.[0-9]+\.[0-9]+)"\s*$') {
  throw '无法读取发行配置中的版本号。'
}
if ($Version -and $Version -ne $Matches[1]) {
  throw "指定版本 $Version 与构建产物版本 $($Matches[1]) 不一致，请先重新构建。"
}
$Version = $Matches[1]

$stageRoot = Join-Path $projectRoot 'artifacts/release/.zip-stage'
if (Test-Path -LiteralPath $stageRoot) { Remove-Item -LiteralPath $stageRoot -Recurse -Force }
$modStage = Join-Path $stageRoot 'DivaPVSeek'
New-Item -ItemType Directory -Force -Path $modStage | Out-Null

try {
  foreach ($f in $required) {
    Copy-Item -LiteralPath (Join-Path $source $f) -Destination (Join-Path $modStage $f)
  }
  foreach ($extra in @('README.md', 'README.en.md', 'docs/images/pv-seek-timeline.jpg',
      'THIRD_PARTY_NOTICES.md', 'third_party/vendor/detours-source/LICENSE.md', 'third_party/vendor/imgui/LICENSE.txt')) {
    $extraPath = Join-Path $projectRoot $extra
    $dest = Join-Path $modStage $extra
    New-Item -ItemType Directory -Force -Path (Split-Path $dest -Parent) | Out-Null
    Copy-Item -LiteralPath $extraPath -Destination $dest
  }

  $zipName = "DivaPVSeek-v$Version.zip"
  $zipPath = Join-Path $OutDir $zipName
  if (Test-Path -LiteralPath $zipPath) { Remove-Item -LiteralPath $zipPath -Force }
  Compress-Archive -Path $modStage -DestinationPath $zipPath -CompressionLevel Optimal
  $hash = (Get-FileHash -LiteralPath $zipPath -Algorithm SHA256).Hash
  Set-Content -LiteralPath "$zipPath.sha256" -Value "$hash  $zipName" -Encoding ascii
  Write-Output "已生成 Release ZIP：$zipPath"
  Write-Output "已生成校验文件：$zipPath.sha256"
} finally {
  if (Test-Path -LiteralPath $stageRoot) { Remove-Item -LiteralPath $stageRoot -Recurse -Force }
}
