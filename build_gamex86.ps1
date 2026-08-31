param(
    [string]$ZigExe = "zig"
)

$ErrorActionPreference = "Stop"
$sourceRoot = $PSScriptRoot
$gameRoot = Join-Path $sourceRoot "quake2"
$cacheRoot = Join-Path $sourceRoot ".zig-cache"
$globalCache = Join-Path $cacheRoot "global"
$localCache = Join-Path $cacheRoot "local"

New-Item -ItemType Directory -Force -Path $globalCache, $localCache | Out-Null
$env:ZIG_GLOBAL_CACHE_DIR = $globalCache
$env:ZIG_LOCAL_CACHE_DIR = $localCache

$gameSources = Get-ChildItem -LiteralPath $gameRoot -File -Filter "*.c" |
    ForEach-Object { $_.FullName }
$purgeCore = Join-Path $sourceRoot "src\purge_bot.c"
$definition = Join-Path $gameRoot "game.def"
$output = Join-Path $gameRoot "gamex86.dll"

& $ZigExe cc `
    -target x86-windows-gnu `
    -shared `
    -O2 `
    -std=gnu11 `
    -fcommon `
    -Wno-error=date-time `
    -DC_ONLY `
    "-I$gameRoot" `
    "-I$(Join-Path $sourceRoot 'include')" `
    -o $output `
    @gameSources `
    $purgeCore `
    $definition `
    -lws2_32

if ($LASTEXITCODE -ne 0) {
    throw "Zig failed with exit code $LASTEXITCODE"
}

Get-Item -LiteralPath $output | Select-Object FullName, Length, LastWriteTime
