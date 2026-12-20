# dao-v5 路径读取（PowerShell 版）：与 paths.py 读同一份全局根变量正本 + 本机配置。
# 单一变量正本：ti/qi/private/config/<电脑名>.vars.json（可用 $env:DAO_VARS_FILE 指定）
# 本机业务流配置：qi/private/config/<电脑名>.json（可用 $env:DAO_PATHS 或 $env:VW3_PATHS 指定）
# 变量优先级：$env:DAO_VAR_<NAME> > 流配置 vars > 全局 *.vars.json
# 用法：. "$PSScriptRoot\..\paths.ps1"；然后 VW3 gpu_python、VW3 projects_root <channel>、VW3Url cutbuddy_review、VW3Vars

$script:DaoMachine = if ($env:COMPUTERNAME) { $env:COMPUTERNAME.ToUpper() } else { [System.Net.Dns]::GetHostName().ToUpper() }
$script:DaoQiDir = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$script:VW3Config = if ($env:DAO_PATHS) {
  $env:DAO_PATHS
} elseif ($env:VW3_PATHS) {
  $env:VW3_PATHS
} else {
  Join-Path $script:DaoQiDir "private\config\$($script:DaoMachine).json"
}

if (-not (Test-Path $script:VW3Config)) {
  throw "[paths] 找不到本机配置 $($script:VW3Config)：复制 qi/public/config/machine.example.json 过去并在 ti/qi/private/config/<电脑名>.vars.json 填好全局根变量"
}

function script:Find-DaoRepoRoot([string]$StartDir) {
  $cur = $StartDir
  while ($cur) {
    if ((Test-Path (Join-Path $cur "ti")) -or (Test-Path (Join-Path $cur "yong"))) { return $cur }
    $parent = Split-Path $cur -Parent
    if ($parent -eq $cur) { break }
    $cur = $parent
  }
  return $null
}

$script:VW3Cfg = Get-Content $script:VW3Config -Raw -Encoding utf8 | ConvertFrom-Json

# 合并全局根变量正本 + 流局部 vars + DAO_VAR_* 环境变量
$script:DaoRawVars = @{}
$script:DaoRepoRoot = Find-DaoRepoRoot $PSScriptRoot
$script:DaoVarsFile = if ($env:DAO_VARS_FILE) {
  $env:DAO_VARS_FILE
} elseif ($script:DaoRepoRoot) {
  Join-Path $script:DaoRepoRoot "ti\qi\private\config\$($script:DaoMachine).vars.json"
} else {
  $null
}

if ($script:DaoVarsFile -and (Test-Path $script:DaoVarsFile)) {
  $gv = Get-Content $script:DaoVarsFile -Raw -Encoding utf8 | ConvertFrom-Json
  $src = if ($gv.vars) { $gv.vars } else { $gv }
  foreach ($prop in $src.PSObject.Properties) {
    if (-not $prop.Name.StartsWith('_')) { $script:DaoRawVars[$prop.Name] = [string]$prop.Value }
  }
} elseif ($env:DAO_VARS_FILE) {
  throw "[paths] 指定的全局根变量文件不存在：$($env:DAO_VARS_FILE)"
}

if ($script:VW3Cfg.vars) {
  foreach ($prop in $script:VW3Cfg.vars.PSObject.Properties) {
    if (-not $prop.Name.StartsWith('_')) { $script:DaoRawVars[$prop.Name] = [string]$prop.Value }
  }
}

foreach ($entry in Get-ChildItem Env:DAO_VAR_* -ErrorAction SilentlyContinue) {
  $vname = $entry.Name.Substring(8)
  if ($vname) { $script:DaoRawVars[$vname] = [string]$entry.Value }
}

function script:Expand-DaoPath([string]$Text) {
  $cur = $Text
  for ($depth = 0; $depth -lt 8; $depth++) {
    if ($cur -notmatch '\$\{([A-Za-z_][A-Za-z0-9_]*)\}') { return $cur }
    $cur = [regex]::Replace($cur, '\$\{([A-Za-z_][A-Za-z0-9_]*)\}', {
      param($m)
      $k = $m.Groups[1].Value
      if (-not $script:DaoRawVars.ContainsKey($k)) {
        throw "[paths] 未定义的路径根变量：`${$k}（请在 ti/qi/private/config/<电脑名>.vars.json 或环境变量 DAO_VAR_$k 中定义）"
      }
      return $script:DaoRawVars[$k]
    })
  }
  if ($cur -match '\$\{([A-Za-z_][A-Za-z0-9_]*)\}') {
    throw "[paths] 路径模板展开超过 8 层（可能存在循环引用）：$cur"
  }
  return $cur
}

function VW3Vars() {
  $out = @{}
  foreach ($k in ($script:DaoRawVars.Keys | Sort-Object)) {
    $out[$k] = Expand-DaoPath $script:DaoRawVars[$k]
  }
  return $out
}

function VW3([string]$Key, [string]$Sub = '') {
  $e = $script:VW3Cfg.paths.$Key
  if (-not $e) { throw "[paths] 路径名 $Key 不在本机配置里" }
  $v = $e.'值'
  if ($v -isnot [string]) {
    if (-not $Sub) { throw "[paths] $Key 要指定子项" }
    $v = $v.$Sub
  }
  $expanded = Expand-DaoPath ([string]$v)
  return ($expanded -replace '/', '\')
}

function VW3Url([string]$Key, [switch]$Lan) {
  $s = $script:VW3Cfg.services.$Key
  if (-not $s) { throw "[paths] 服务名 $Key 不在本机配置里" }
  if ($Lan) {
    $v = $s.'局域网'
    if (-not $v -or $v -like '<*') { throw "[paths] 服务 $Key 没写「局域网」地址" }
    return (Expand-DaoPath ([string]$v))
  }
  $v = if ($s.'地址') { $s.'地址' } else { $s.'本机' }
  if (-not $v -or $v -like '<*') {
    throw "[paths] 本机没配服务 $Key 的地址：在本机配置 services.$Key.地址 填上（不会自动去连别的电脑）"
  }
  return (Expand-DaoPath ([string]$v))
}
