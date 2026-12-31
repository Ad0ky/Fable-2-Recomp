# katamari-nx: runs the code generator on app/renut_manifest.toml (the image dump to out/renut_image.bin, as
# tools/pc_env.bat sets it for the PC build). The post-codegen passes are NOT run here: the PC build runs them after
# its own codegen step (app/CMakeLists.txt), and tools/post_codegen.py can be run by hand.
#   powershell -File tools/codegen.ps1 [-Rexglue <path>] [-Log <file>]
param([string]$Rexglue = "", [string]$Log = "")
$root = Split-Path -Parent $PSScriptRoot
if (-not $Rexglue) { $Rexglue = Join-Path $root "sdk\out\win-amd64\rexglue.exe" }
if (-not $Log) { $Log = Join-Path $root "out\codegen.log" }
# Port 2312 (after lp2-nx, 2026-12-30): both from the folder the script was called in: with a relative -Log the generator wrote it below
# app and the last line looked for it here.
$Rexglue = [IO.Path]::Combine((Get-Location).Path, $Rexglue)
$Log = [IO.Path]::Combine((Get-Location).Path, $Log)
$env:REXGLUE_DUMP_IMAGE = Join-Path $root "out\renut_image.bin"
Push-Location (Join-Path $root "app")
try {
    # --ignore-stamp (port 762): without it the generator finds its configuration unchanged and leaves the old files, which
    # tools/post_codegen.py has been over, where they are.
    & $Rexglue codegen --ignore-stamp renut_manifest.toml *> $Log
    $code = $LASTEXITCODE
} finally {
    Pop-Location
}
Get-Content $Log -Tail 4
exit $code
