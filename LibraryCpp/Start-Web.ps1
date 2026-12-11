param([switch]$SeedDemo)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot

$packaged = Get-ChildItem -LiteralPath $root -Directory | ForEach-Object {
    if (Test-Path -LiteralPath (Join-Path $_.FullName 'Qt6Core.dll')) { $_.FullName }
} | Select-Object -First 1
if (-not $packaged) { throw '未找到包含 Qt6Core.dll 的打包目录。' }

$busy = Get-NetTCPConnection -LocalPort 8765 -State Listen -ErrorAction SilentlyContinue
if ($busy) {
    Write-Host '端口 8765 已被占用：请先关闭正在运行的 LibraryServer 窗口，再运行本脚本。' -ForegroundColor Yellow
    exit 1
}

function Deploy($source, $target, $label) {
    if (-not (Test-Path -LiteralPath $source)) { return }
    if (-not (Test-Path -LiteralPath $target) -or (Get-Item $source).LastWriteTime -gt (Get-Item $target).LastWriteTime) {
        try {
            Copy-Item -LiteralPath $source -Destination $target -Force
            Write-Host "已更新$label：$target"
        } catch {
            Write-Host "$label 正在运行或被占用，请先关闭再重试。" -ForegroundColor Yellow
        }
    }
}

Deploy (Join-Path $root 'build-http\LibraryServer.exe') (Join-Path $packaged 'LibraryServer-Web.exe') '服务端'
Deploy (Join-Path $root 'build-http\LibraryClient.exe') (Join-Path $packaged 'LibraryClient.exe') '客户端'

$exe = Join-Path $packaged 'LibraryServer-Web.exe'
if (-not (Test-Path -LiteralPath $exe)) { throw '缺少 build-http\LibraryServer.exe，请先编译。' }

$env:QT_FORCE_STDERR_LOGGING = '1'
$env:DB_USER = 'root'
$env:LIB_BIND = 'any'
$secure = Read-Host '请输入 MySQL root 密码' -AsSecureString
$env:DB_PASSWORD = [System.Net.NetworkCredential]::new('', $secure).Password

Write-Host '正在检查数据库结构…'
& $exe --init
if ($LASTEXITCODE -ne 0) { throw '数据库初始化失败，请检查 MySQL 连接。' }
if ($SeedDemo) {
    & $exe --seed
    if ($LASTEXITCODE -ne 0) { throw '演示书目导入失败。' }
}

Write-Host ''
Write-Host 'HTTP API : http://127.0.0.1:8766/api'
Write-Host 'Web 页面 : 打开 LibraryWeb\index.html，点右上角「连接服务器」'
Write-Host 'Qt 客户端: 打开打包目录下的 LibraryClient.exe'
Write-Host '账号密码 : 服务端首次 --init 时打印的 reader1 / admin 密码'
Write-Host '保持本窗口打开，Ctrl+C 停止。'
Write-Host ''
& $exe
exit $LASTEXITCODE
