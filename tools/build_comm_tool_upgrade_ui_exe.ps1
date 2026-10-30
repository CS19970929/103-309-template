param(
    [string]$PythonVersion = "3.9",
    [switch]$Clean
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$Py = (Get-Command py.exe -ErrorAction Stop).Source
$AppName = "BMS_CommTool_Upgrade_UI"
$BuildRoot = Join-Path $env:LOCALAPPDATA ("CodexTemp\d009\comm-tool-upgrade-ui\" + [Guid]::NewGuid().ToString("N"))
$WorkPath = Join-Path $BuildRoot "work"
$SpecPath = Join-Path $BuildRoot "spec"
$DistPath = Join-Path $RepoRoot "dist"
$PreviousPycachePrefix = $env:PYTHONPYCACHEPREFIX

Push-Location $RepoRoot
try {
    & $Py "-$PythonVersion" -c "import serial; import tkinter; import PyInstaller; print('Build Python OK:', __import__('sys').executable)"
    if ($LASTEXITCODE -ne 0) {
        Write-Host "Installing PyInstaller for Python $PythonVersion..."
        & $Py "-$PythonVersion" -m pip install pyinstaller
        if ($LASTEXITCODE -ne 0) {
            throw "PyInstaller install failed"
        }
    }

    $Running = Get-Process -Name $AppName -ErrorAction SilentlyContinue
    if ($Running) {
        throw "请先关闭正在运行的 $AppName.exe 后再打包，否则 Windows 会锁定 dist\$AppName.exe"
    }

    # Only the final EXE belongs in the repository; all intermediates are external.
    New-Item -ItemType Directory -Force -Path $WorkPath, $SpecPath, $DistPath | Out-Null
    $env:PYTHONPYCACHEPREFIX = Join-Path $BuildRoot "pycache"
    $CleanArgs = @()
    if ($Clean) { $CleanArgs = @("--clean") }

    & $Py "-$PythonVersion" -m PyInstaller `
        --noconfirm `
        @CleanArgs `
        --windowed `
        --onefile `
        --name $AppName `
        --workpath $WorkPath `
        --specpath $SpecPath `
        --distpath $DistPath `
        --paths (Join-Path $RepoRoot "tools") `
        --hidden-import serial `
        --hidden-import serial.tools.list_ports `
        (Join-Path $RepoRoot "tools\comm_tool_upgrade_ui.py")
    if ($LASTEXITCODE -ne 0) {
        throw "PyInstaller build failed"
    }

    $ExePath = Join-Path $RepoRoot "dist\$AppName.exe"
    if (!(Test-Path -LiteralPath $ExePath)) {
        throw "EXE not found: $ExePath"
    }
    Write-Host "comm tool upgrade UI EXE built:"
    Write-Host $ExePath
}
finally {
    $env:PYTHONPYCACHEPREFIX = $PreviousPycachePrefix
    Pop-Location
}
