<#
.SYNOPSIS
    Clones Volcano Client and Pincel, installs what they need through Chocolatey, and builds the client on Windows.

.DESCRIPTION
    Assumes CMake, the Vulkan SDK and Clang 22 or newer (23.1.0 is what the author uses) are already installed.
    Installs with Chocolatey, only if missing: Git, Ninja, Python, Rust (for Pincel), the Visual C++ build tools (Clang
    on Windows uses Microsoft's C++ headers and libraries) and OpenSSL. GLFW, zlib, Asio, glm and OpenAL Soft are
    fetched and built by the project's own CMake files.

    Run it from an elevated (Administrator) PowerShell. It is safe to run again: it updates the checkouts and rebuilds
    what changed. Nothing here has been tested on a clean machine, so read the output as it goes.

.PARAMETER Root
    Folder for the checkouts and the build. Pincel must sit next to the client, so both are put here.

.PARAMETER ClangDir
    The folder with clang.exe and clang++.exe. Found on PATH or in the usual places when left out.

.PARAMETER Jobs
    How many compiler processes to run at once. Each one can use several hundred MB, so the default is half the logical
    processors; lower it on a machine with 8 GB of RAM or less.

.PARAMETER SkipOpenAL
    Don't download OpenAL Soft. Without its OpenAL32.dll beside the exe, the game runs without sound.

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File tools\setup-windows.ps1 -Root D:\Volcano -Jobs 2
#>
[CmdletBinding()]
param(
    [string]$Root = (Join-Path $env:USERPROFILE 'VolcanoWork'),
    [string]$Branch = 'main',
    [string]$ClangDir = '',
    [int]$Jobs = [Math]::Max(1, [int]([Environment]::ProcessorCount / 2)),
    [ValidateSet('Release', 'Debug')][string]$BuildType = 'Release',
    [switch]$SkipOpenAL
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'   # Invoke-WebRequest is very slow in Windows PowerShell with the progress bar.

$ClientUrl = 'https://github.com/gabrieljemail/Volcano-Client.git'
$PincelUrl = 'https://github.com/gabrieljemail/Pincel.git'
# OpenAL Soft's Windows binaries; the DLL's hash is checked after the download.
$OpenALUrl = 'https://openal-soft.org/openal-binaries/openal-soft-1.25.2-bin.zip'
$OpenALDllSha256 = '3963b06e319180700be0bcc0d027336664bb3a4975876b4a5442f10746fab5b4'

function Write-Step([string]$Text)
{
    Write-Host ''
    Write-Host "==> $Text" -ForegroundColor Cyan
}

# Runs a program and stops the script when it fails, which PowerShell doesn't do on its own for native programs.
function Invoke-Native([string]$File, [string[]]$Arguments)
{
    & $File @Arguments
    if ($LASTEXITCODE -ne 0)
    {
        throw "$File failed with exit code $LASTEXITCODE."
    }
}

# Reads PATH back from the registry, so programs installed a moment ago are found without a new window.
function Update-SessionPath
{
    $machine = [Environment]::GetEnvironmentVariable('Path', 'Machine')
    $user = [Environment]::GetEnvironmentVariable('Path', 'User')
    $env:Path = "$machine;$user;$env:ProgramData\chocolatey\bin;$env:USERPROFILE\.cargo\bin"
    if ($script:ClangBin) { $env:Path = "$script:ClangBin;$env:Path" }
}

function Test-Command([string]$Name)
{
    return [bool](Get-Command $Name -ErrorAction SilentlyContinue)
}

# ---- Checks ----------------------------------------------------------------------------------------------------

$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator))
{
    throw 'Run this from an elevated PowerShell (Run as administrator): Chocolatey and the OpenSSL installer need it.'
}

Write-Step 'Checking what is already installed'
if (-not (Test-Command 'cmake')) { throw 'CMake was not found on PATH. Install it from https://cmake.org/download/ and run this again.' }
if (-not $env:VULKAN_SDK -or -not (Test-Path $env:VULKAN_SDK)) { throw 'The Vulkan SDK was not found (VULKAN_SDK is not set). Install it from https://vulkan.lunarg.com/ and open a new PowerShell.' }
Write-Host "CMake:      $((Get-Command cmake).Source)"
Write-Host "Vulkan SDK: $env:VULKAN_SDK"

# Clang: the folder given, else PATH, else the usual install folders.
$script:ClangBin = ''
if ($ClangDir)
{
    $script:ClangBin = $ClangDir
}
elseif (Test-Command 'clang++')
{
    $script:ClangBin = Split-Path (Get-Command clang++).Source
}
else
{
    foreach ($candidate in @('C:\Program Files\LLVM\bin', 'C:\Apps\Clang+LLVM\bin'))
    {
        if (Test-Path (Join-Path $candidate 'clang++.exe')) { $script:ClangBin = $candidate; break }
    }
}
if (-not $script:ClangBin -or -not (Test-Path (Join-Path $script:ClangBin 'clang++.exe')))
{
    throw 'clang++.exe was not found. Pass -ClangDir <folder with clang++.exe>, or put it on PATH.'
}
$env:Path = "$script:ClangBin;$env:Path"
$clangVersionText = (& (Join-Path $script:ClangBin 'clang++.exe') --version) -join ' '
if ($clangVersionText -notmatch 'clang version (\d+)\.(\d+)') { throw "Couldn't read the Clang version from: $clangVersionText" }
$clangMajor = [int]$Matches[1]
Write-Host "Clang:      $script:ClangBin (version $clangMajor.$($Matches[2]))"
if ($clangMajor -lt 22)
{
    throw "Clang $clangMajor is too old: current Visual C++ headers need Clang 22 or newer, and the project's C++20 modules work best on 23."
}

# ---- Chocolatey and the tools ------------------------------------------------------------------------------------

Write-Step 'Chocolatey'
if (-not (Test-Command 'choco'))
{
    Set-ExecutionPolicy Bypass -Scope Process -Force
    [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor 3072
    Invoke-Expression ((New-Object Net.WebClient).DownloadString('https://community.chocolatey.org/install.ps1'))
    Update-SessionPath
}
Write-Host "choco $(& choco --version)"

Write-Step 'Git, Ninja, Python and Rust'
$wanted = @()
if (-not (Test-Command 'git')) { $wanted += 'git' }
if (-not (Test-Command 'ninja')) { $wanted += 'ninja' }
if (-not (Test-Command 'python') -and -not (Test-Command 'py')) { $wanted += 'python' }   # tools\gen_exports.py runs at link time.
if (-not (Test-Command 'cargo')) { $wanted += 'rustup.install' }                           # Pincel's core is Rust.
if ($wanted.Count -gt 0)
{
    Invoke-Native 'choco' (@('install') + $wanted + @('-y', '--no-progress'))
    Update-SessionPath
}
if (-not (Test-Command 'cargo')) { throw 'cargo was not found after installing Rust. Open a new PowerShell and run this again.' }
if (-not (Test-Command 'git')) { throw 'git was not found after installing it. Open a new PowerShell and run this again.' }
& rustup default stable 2>&1 | Out-Null   # A no-op when it is already the default.

# ---- Microsoft's C++ headers and libraries -----------------------------------------------------------------------

Write-Step 'Visual C++ build tools (the headers and libraries Clang uses on Windows)'
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vsPath = ''
if (Test-Path $vswhere)
{
    $vsPath = (& $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath) | Select-Object -First 1
}
if (-not $vsPath)
{
    Write-Host 'Not found; installing the Visual Studio 2022 Build Tools C++ workload (several GB, this takes a while).'
    Invoke-Native 'choco' @('install', 'visualstudio2022buildtools', '-y', '--no-progress',
        '--package-parameters', '--add Microsoft.VisualStudio.Workload.VCTools --includeRecommended --passive --norestart')
    $vsPath = (& $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath) | Select-Object -First 1
}
if (-not $vsPath) { throw 'The Visual C++ build tools were not found after installing them. Install the "Desktop development with C++" workload by hand and run this again.' }
$vcvars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'
Write-Host "Using $vsPath"
# Load the compiler environment (INCLUDE, LIB, the Windows SDK) into this session.
& cmd.exe /c "`"$vcvars`" >nul && set" | ForEach-Object {
    if ($_ -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] }
}
$env:Path = "$script:ClangBin;$env:Path"   # vcvars puts its own tools first; keep the chosen Clang ahead.

# ---- OpenSSL ----------------------------------------------------------------------------------------------------

Write-Step 'OpenSSL'
function Find-OpenSSLRoot
{
    $header = Get-ChildItem -Path 'C:\Program Files\OpenSSL*', 'C:\Program Files (x86)\OpenSSL*', 'C:\OpenSSL*' -Recurse -Filter ssl.h -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($header) { return $header.Directory.Parent.Parent.FullName.Replace('\', '/') }
    return ''
}
$opensslRoot = Find-OpenSSLRoot
if (-not $opensslRoot)
{
    Write-Host 'Not found; installing it with Chocolatey (a 300 MB download).'
    Invoke-Native 'choco' @('install', 'openssl', '-y', '--no-progress')
    $opensslRoot = Find-OpenSSLRoot
}
if (-not $opensslRoot -or -not (Test-Path "$opensslRoot/lib/VC/x64/MD/libcrypto.lib"))
{
    throw "OpenSSL's headers or lib\VC\x64\MD\libcrypto.lib were not found (looked at '$opensslRoot')."
}
$env:OPENSSL_ROOT_DIR = $opensslRoot
Write-Host "OpenSSL: $opensslRoot"

# ---- Source -----------------------------------------------------------------------------------------------------

Write-Step "Source code in $Root"
New-Item -ItemType Directory -Force -Path $Root | Out-Null
$client = Join-Path $Root 'Volcano-Client'
$pincel = Join-Path $Root 'Pincel'   # The client's CMake looks for Pincel in ..\Pincel.
foreach ($repo in @(@{ Url = $PincelUrl; Path = $pincel; Branch = 'main' }, @{ Url = $ClientUrl; Path = $client; Branch = $Branch }))
{
    if (Test-Path (Join-Path $repo.Path '.git'))
    {
        Invoke-Native 'git' @('-C', $repo.Path, 'pull', '--ff-only')
    }
    else
    {
        Invoke-Native 'git' @('clone', '--branch', $repo.Branch, $repo.Url, $repo.Path)
    }
}

# ---- Pincel, then the client ---------------------------------------------------------------------------------------

$clang = (Join-Path $script:ClangBin 'clang.exe').Replace('\', '/')
$clangxx = (Join-Path $script:ClangBin 'clang++.exe').Replace('\', '/')

Write-Step 'Building Pincel (the UI library; Rust and C++)'
Invoke-Native 'cmake' @('-S', $pincel, '-B', $pincel, '-G', 'Ninja', "-DCMAKE_BUILD_TYPE=$BuildType",
    "-DCMAKE_C_COMPILER=$clang", "-DCMAKE_CXX_COMPILER=$clangxx", '-DPINCEL_BUILD_EXAMPLE=OFF')
Invoke-Native 'cmake' @('--build', $pincel, '--target', 'pincel', '--', "-j$Jobs")

Write-Step 'Configuring Volcano Client (this fetches GLFW, zlib, Asio, glm and OpenAL Soft)'
$build = Join-Path $client 'build'
Invoke-Native 'cmake' @('-S', $client, '-B', $build, '-G', 'Ninja', "-DCMAKE_BUILD_TYPE=$BuildType",
    "-DCMAKE_CXX_COMPILER=$clangxx", '-DVOLCANO_LIBS_DIR=')

Write-Step "Building Volcano Client with $Jobs parallel jobs (the first build takes a while)"
Invoke-Native 'cmake' @('--build', $build, '--', "-j$Jobs")

# ---- DLLs beside the exe --------------------------------------------------------------------------------------------

Write-Step 'Copying the runtime DLLs next to the exe'
$exe = Join-Path $build 'VolcanoClient.exe'
if (-not (Test-Path $exe)) { throw "The build finished but $exe is missing." }
$sslBin = Join-Path $opensslRoot.Replace('/', '\') 'bin'
foreach ($pattern in @('libcrypto-4-x64.dll', 'libssl-4-x64.dll'))
{
    $dll = Join-Path $sslBin $pattern
    if (Test-Path $dll) { Copy-Item $dll $build -Force; Write-Host "Copied $pattern" }
    else { Write-Warning "$pattern was not found in $sslBin; the exe may not start." }
}

if (-not $SkipOpenAL)
{
    $zip = Join-Path $env:TEMP 'openal-soft-bin.zip'
    $extract = Join-Path $env:TEMP 'openal-soft-bin'
    Write-Host "Downloading OpenAL Soft from $OpenALUrl"
    Invoke-WebRequest -Uri $OpenALUrl -OutFile $zip
    if (Test-Path $extract) { Remove-Item $extract -Recurse -Force }
    Expand-Archive -Path $zip -DestinationPath $extract
    $dll = Get-ChildItem -Path $extract -Recurse -Filter soft_oal.dll | Where-Object { $_.FullName -match 'Win64' } | Select-Object -First 1
    if (-not $dll) { throw 'soft_oal.dll (Win64) was not in the OpenAL Soft download.' }
    $hash = (Get-FileHash $dll.FullName -Algorithm SHA256).Hash.ToLower()
    if ($hash -ne $OpenALDllSha256) { throw "OpenAL Soft's DLL does not match the expected SHA-256 ($hash)." }
    # The game loads OpenAL32.dll by name, and a copy beside the exe is found before the old one in System32.
    Copy-Item $dll.FullName (Join-Path $build 'OpenAL32.dll') -Force
    $license = Get-ChildItem -Path $extract -Recurse -Filter COPYING | Select-Object -First 1
    if ($license) { Copy-Item $license.FullName (Join-Path $build 'OpenAL-Soft-LICENSE.txt') -Force }
    Write-Host 'Copied OpenAL32.dll (OpenAL Soft 1.25.2, LGPL-2.0).'
}

Write-Host ''
Write-Host "Done. The client is $exe" -ForegroundColor Green
Write-Host "Run it from that folder:  cd '$build'; .\VolcanoClient.exe"
Write-Host "The first launch asks before downloading Minecraft's textures, models and sounds from Mojang."
