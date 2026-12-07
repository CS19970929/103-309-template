$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$header = Join-Path $root "103 + 309\Project\Source\conf\BuildId.h"
$id = "00000000"
$dirty = 1
if (Get-Command git -ErrorAction SilentlyContinue) {
    $commit = (& git -C $root rev-parse --verify HEAD 2>$null)
    if ($LASTEXITCODE -eq 0 -and $commit -match '^[0-9a-f]{40}$') {
        $diff = (& git -C $root diff --binary HEAD -- "103 + 309/Project" "tools/generate_build_id.ps1") -join "`n"
        if ($LASTEXITCODE -ne 0) { throw "Cannot calculate Git build identity" }
        $dirty = [int](-not [string]::IsNullOrEmpty($diff))
        if ($dirty -eq 0) {
            $id = $commit.Substring(0,8)
        } else {
            $sha = [Security.Cryptography.SHA256]::Create()
            try {
                $bytes = [Text.Encoding]::UTF8.GetBytes($commit + "`n" + $diff)
                $id = ([BitConverter]::ToString($sha.ComputeHash($bytes))).Replace("-","").Substring(0,8)
            } finally { $sha.Dispose() }
        }
    }
}
if ($id -eq "00000000" -and $commit) { $id = "00000001" }
$content = "#ifndef C073_BUILD_ID_H`n#define C073_BUILD_ID_H`n#define C073_BUILD_ID 0x${id}UL`n#define C073_BUILD_DIRTY ${dirty}U`n#endif`n"
if (!(Test-Path -LiteralPath $header) -or [IO.File]::ReadAllText($header) -ne $content) {
    [IO.File]::WriteAllText($header,$content,[Text.Encoding]::ASCII)
}
Write-Host "C073 build ID: $id (dirty=$dirty)"
