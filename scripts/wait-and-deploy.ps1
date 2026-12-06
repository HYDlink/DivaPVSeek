# 等待游戏正常退出后再部署（不结束游戏进程）。最多等待 MaxMinutes 分钟；退出后需连续 20 秒未运行才部署。
param(
  # 游戏安装目录。
  [Parameter(Mandatory=$true)][string]$GameDirectory,
  # 最长等待分钟数。
  [int]$MaxMinutes=240
)
$deadline=(Get-Date).AddMinutes($MaxMinutes)
while((Get-Date) -lt $deadline){
  if(-not (Get-Process DivaMegaMix -ErrorAction SilentlyContinue)){
    Start-Sleep -Seconds 20
    if(-not (Get-Process DivaMegaMix -ErrorAction SilentlyContinue)){
      Write-Output "$(Get-Date -Format 'HH:mm:ss') 游戏已退出，开始部署"
      & pwsh -NoProfile -File (Join-Path $PSScriptRoot 'deploy.ps1') -GameDirectory $GameDirectory
      exit $LASTEXITCODE
    }
  }
  Start-Sleep -Seconds 30
}
Write-Output '等待超时，未部署'
exit 3
