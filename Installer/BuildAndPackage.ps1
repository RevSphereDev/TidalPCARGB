<#
.SYNOPSIS
    Builds TidalPCARGB and makes its installer: Installer\Output\TidalPCARGB-Setup-<version>.exe.

.DESCRIPTION
    This script:
    1. Builds the app from scratch in Release mode, together with .NET and the Windows App Runtime, so
       nothing else has to be installed on the target PC.
    2. Builds everything the normal way and runs all tests (scripts\build.sh Release). The lighting service
       of the installer comes from here.
    3. Runs Inno Setup (ISCC.exe) on TidalPCARGB.iss, which packs both into one file.

    To change the version, edit src\TidalPCARGB.Client\TidalPCARGB.Client.csproj and
    src\TidalPCARGB.Core\ipc\Api.h. The installer refuses to replace the same or a newer version.

.EXAMPLE
    .\Installer\BuildAndPackage.ps1
#>
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$root      = Split-Path $PSScriptRoot -Parent
$stage     = Join-Path $root 'build\Installer'
$appDir    = Join-Path $stage 'app' # Exactly what the installer copies
$app       = Join-Path $appDir 'TidalPCARGB.Client\TidalPCARGB.exe'
$issFile   = Join-Path $PSScriptRoot 'TidalPCARGB.iss'
$outputDir = Join-Path $PSScriptRoot 'Output'

function Find-InnoSetup {
    $candidates = @(
        "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
        "${env:ProgramFiles}\Inno Setup 6\ISCC.exe",
        "${env:LOCALAPPDATA}\Programs\Inno Setup 6\ISCC.exe"
    )
    foreach ($path in $candidates) {
        if (Test-Path $path) { return $path }
    }
    $onPath = Get-Command ISCC.exe -ErrorAction SilentlyContinue
    if ($onPath) { return $onPath.Source }
    throw 'ISCC.exe (Inno Setup 6) was not found. Install it from https://jrsoftware.org/isinfo.php'
}

# Not just "bash", because that can be the one of WSL.
function Find-GitBash {
    $git = Get-Command git.exe -ErrorAction SilentlyContinue
    $folder = if ($git) { Split-Path $git.Source -Parent }
    while ($folder) {
        $bash = Join-Path $folder 'bin\bash.exe'
        if (Test-Path $bash) { return $bash }
        $folder = Split-Path $folder -Parent
    }
    throw 'Git Bash was not found. Install Git for Windows.'
}

# Better to find out now than after the build.
$iscc = Find-InnoSetup
$bash = Find-GitBash
$projectFile = Join-Path $root 'src\TidalPCARGB.Client\TidalPCARGB.Client.csproj'
$version = ([regex]'<Version>(.+?)</Version>').Match([IO.File]::ReadAllText($projectFile)).Groups[1].Value
$serviceVersion = ([regex]'kAppVersion = "(.+?)"').Match([IO.File]::ReadAllText((Join-Path $root 'src\TidalPCARGB.Core\ipc\Api.h'))).Groups[1].Value
if (-not $version -or $version -ne $serviceVersion) { throw "The app has version '$version', but the service has '$serviceVersion'." }
$running = Get-Process TidalPCARGB, TidalPCARGB.Service -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$root\build\*" }
if ($running) { throw "TidalPCARGB is running from the build folder ($($running[0].Path)). Stop it first." }

Write-Host "[1/3] Building the app $version with everything it needs..." -ForegroundColor Yellow
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
# Before step 2, because both use the same NuGet restore files, and those of a normal build should stay.
dotnet build $projectFile -c Release -nologo -v:q -p:Platform=x64 -p:SelfContained=true -p:WindowsAppSDKSelfContained=true `
    "-p:OutputPath=$appDir\TidalPCARGB.Client\" "-p:IntermediateOutputPath=$stage\obj\"
if ($LASTEXITCODE -ne 0) { throw "The build of the app failed (exit code $LASTEXITCODE)." }
if (-not (Test-Path $app)) { throw "The build is done, but there is no $app." }

Write-Host '[2/3] Building the service and running all tests...' -ForegroundColor Yellow
& $bash (Join-Path $root 'scripts\build.sh').Replace('\', '/') Release
if ($LASTEXITCODE -ne 0) { throw 'The build or a test failed.' }
$null = New-Item (Join-Path $appDir 'TidalPCARGB.Service') -ItemType Directory
Copy-Item (Join-Path $root 'build\Release\TidalPCARGB.Service\TidalPCARGB.Service.exe') (Join-Path $appDir 'TidalPCARGB.Service')
$null = New-Item (Join-Path $appDir 'TidalPCARGB.Service\devices') -ItemType Directory
Copy-Item (Join-Path $root 'devices\*.json') (Join-Path $appDir 'TidalPCARGB.Service\devices')
# The light effects that are scripts, and the program that runs them in a sandbox.
Copy-Item (Join-Path $root 'build\Release\TidalPCARGB.EffectHost\TidalPCARGB.EffectHost.exe') (Join-Path $appDir 'TidalPCARGB.Service')
Copy-Item (Join-Path $root 'effects') (Join-Path $appDir 'TidalPCARGB.Service\effects') -Recurse

# Reads the colors of the screen for the service.
Copy-Item (Join-Path $root 'build\Release\TidalPCARGB.Screen\TidalPCARGB.Screen.exe') (Join-Path $appDir 'TidalPCARGB.Service')

# The license of TidalPCARGB, and those of the parts from others.
$licenses = Join-Path $appDir 'Licenses'
$null = New-Item $licenses -ItemType Directory
Copy-Item (Join-Path $root 'LICENSE') (Join-Path $licenses 'TidalPCARGB.txt')
Copy-Item (Join-Path $root 'LICENSE-NOTES.md') $licenses
Copy-Item (Join-Path $root 'src\TidalPCARGB.Core\third_party\nlohmann\LICENSE.MIT') (Join-Path $licenses 'nlohmann-json.txt')
Copy-Item (Join-Path $root 'src\TidalPCARGB.Core\third_party\lua\LICENSE.txt') (Join-Path $licenses 'lua.txt')
$assets = Get-Content (Join-Path $root 'src\TidalPCARGB.Client\obj\project.assets.json') -Raw | ConvertFrom-Json
$used = @($assets.libraries.PSObject.Properties | Where-Object { $_.Value.type -eq 'package' } | ForEach-Object { $_.Value.path })
$used += Get-ChildItem (Join-Path $root 'packages\microsoft.netcore.app.runtime.win-x64') -Directory | Sort-Object { [version]$_.Name } |
    Select-Object -Last 1 | ForEach-Object { "microsoft.netcore.app.runtime.win-x64/$($_.Name)" }
foreach ($package in $used) {
    $name = ($package -split '/')[0]
    Get-ChildItem (Join-Path $root "packages\$package") -File | Where-Object { $_.Name -match '^(license|third-?party-?notices|notice)' } |
        ForEach-Object { Copy-Item $_.FullName (Join-Path $licenses "$name-$($_.BaseName).txt") }
}

Write-Host '[3/3] Making the installer with Inno Setup...' -ForegroundColor Yellow
& $iscc '/Qp' "/DMyAppVersion=$version" "/DAppSourceDir=$appDir" $issFile
if ($LASTEXITCODE -ne 0) { throw "Inno Setup failed (exit code $LASTEXITCODE)." }

$setup = Get-Item (Join-Path $outputDir "TidalPCARGB-Setup-$version.exe")
Write-Host ('Done: {0} ({1:N1} MB)' -f $setup.FullName, ($setup.Length / 1MB)) -ForegroundColor Green
