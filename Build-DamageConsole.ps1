param(
    [ValidateSet('debug', 'release', 'releasedbg')]
    [string]$Mode = 'releasedbg',
    [ValidateRange(1, 64)]
    [int]$Jobs = 8,
    [string]$F4seSrc = $env:F4SE_SRC,
    [string]$PapyrusCompiler = $env:PAPYRUS_COMPILER,
    [string]$PapyrusImports = $env:PAPYRUS_IMPORTS,
    [string]$OutDir = '',
    [switch]$SkipPapyrus
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$script:Author = 'kcissicknasty'

if (-not (Get-Command xmake -ErrorAction SilentlyContinue)) {
    throw 'xmake is missing from PATH.'
}
if (-not $F4seSrc -or -not (Test-Path -LiteralPath $F4seSrc -PathType Container)) {
    throw 'Set -F4seSrc or F4SE_SRC to the F4SE SDK src directory.'
}
$env:F4SE_SRC = $F4seSrc

Push-Location -LiteralPath $PSScriptRoot
try {
    & xmake f -y -p windows -a x64 -m $Mode --runtimes=MT
    if ($LASTEXITCODE -ne 0) {
        throw "xmake configure failed with exit code $LASTEXITCODE."
    }
    & xmake -y -j $Jobs DamageConsole
    if ($LASTEXITCODE -ne 0) {
        throw "xmake build failed with exit code $LASTEXITCODE."
    }

    $stage = Join-Path $PSScriptRoot 'build/package'
    $plugins = Join-Path $stage 'F4SE/Plugins'
    $docs = Join-Path $stage 'Docs/DamageConsole'
    $packagesDir = if ($OutDir) { $OutDir } else { Join-Path $PSScriptRoot 'Packages' }
    New-Item -ItemType Directory -Force -Path $plugins, $docs, $packagesDir | Out-Null

    Copy-Item -LiteralPath 'dist/F4SE/Plugins/DamageConsole.dll' -Destination $plugins -Force
    Copy-Item -LiteralPath 'vendor/commonlibf4/LICENSE', 'vendor/commonlibf4/EXCEPTIONS', 'README.md' -Destination $docs -Force
    Copy-Item -LiteralPath 'vendor/commonlibf4/lib/commonlib-shared/LICENSE' -Destination (Join-Path $docs 'CommonLib-Shared-LICENSE') -Force
    Copy-Item -LiteralPath 'vendor/commonlibf4/lib/commonlib-shared/EXCEPTIONS' -Destination (Join-Path $docs 'CommonLib-Shared-EXCEPTIONS') -Force

    if (-not $SkipPapyrus) {
        if (-not $PapyrusCompiler -or -not $PapyrusImports) {
            throw 'Set -PapyrusCompiler / PAPYRUS_COMPILER and -PapyrusImports / PAPYRUS_IMPORTS, or pass -SkipPapyrus.'
        }
        $csc = Join-Path $env:WINDIR 'Microsoft.NET\Framework\v4.0.30319\csc.exe'
        if (-not (Test-Path -LiteralPath $csc -PathType Leaf)) {
            throw "csc.exe not found at $csc"
        }
        $scriptsStage = Join-Path $stage 'Scripts'
        New-Item -ItemType Directory -Force -Path $scriptsStage | Out-Null

        Push-Location -LiteralPath 'Source/DamageConsole'
        try {
            & $csc /nologo /platform:x86 "/reference:$PapyrusCompiler\PCompiler.dll" Compile.cs
            if ($LASTEXITCODE -ne 0) {
                throw "Compile.cs build failed with exit code $LASTEXITCODE."
            }
            foreach ($scriptName in 'DamageConsole') {
                & .\Compile.exe $PapyrusCompiler "$PWD;$PapyrusImports" $scriptName
                if ($LASTEXITCODE -ne 0) {
                    throw "Papyrus compile failed for $scriptName with exit code $LASTEXITCODE."
                }
                $pasPath = Join-Path $PWD "$scriptName.pas"
                $asm = [IO.File]::ReadAllText($pasPath)
                $asm = $asm -replace '(?m)^  \.source "[^"]*"', ('  .source "' + $scriptName + '.psc"')
                $asm = $asm -replace '(?m)^  \.user "[^"]*"', '  .user "kcissicknasty"'
                $asm = $asm -replace '(?m)^  \.computer "[^"]*"', '  .computer "CommonLibF4"'
                [IO.File]::WriteAllText($pasPath, $asm)
                & (Join-Path $PapyrusCompiler 'PapyrusAssembler.exe') $scriptName
                if ($LASTEXITCODE -ne 0) {
                    throw "PapyrusAssembler failed for $scriptName with exit code $LASTEXITCODE."
                }
                Copy-Item -LiteralPath "$scriptName.pex" -Destination $scriptsStage -Force
            }
        } finally {
            Pop-Location
        }
    }

    $docFiles = Get-ChildItem -Path (Join-Path $PSScriptRoot 'Docs/DamageConsole') -Filter '*.md' -File -ErrorAction SilentlyContinue
    if ($docFiles) {
        Copy-Item -LiteralPath $docFiles.FullName -Destination $docs -Force
    }

    $archive = Join-Path $packagesDir 'DamageConsole-0.1.8-CommonLibF4-1.10.163.zip'
    Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $archive -Force
    Get-FileHash -LiteralPath $archive -Algorithm SHA256
} finally {
    Pop-Location
}
