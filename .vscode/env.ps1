# Runs a command inside the toolchain environment this project builds with, so VS Code tasks, the debugger's
# preLaunchTask and a plain terminal all see the same thing.
#   usage: powershell -NoProfile -File .vscode\env.ps1 <command> [args...]
#
# Why this exists:
#  - ninja, clang and cargo are not on PATH, and VULKAN_SDK isn't set in terminals opened before the SDK install.
#  - clang's driver finds the MSVC STL and Windows SDK itself, but running vcvars first makes the choice explicit and
#    identical in tasks, the debugger's preLaunchTask and a terminal. The STL must be one the installed clang accepts:
#    VS 2026's (14.51) needs clang 20+, VS 2022's (14.44) needs 19+ (clang 18 only with the mismatch define).
param([Parameter(Mandatory = $true, ValueFromRemainingArguments = $true)][string[]]$ZzCmd)

$ErrorActionPreference = 'Stop'

$vcvars = @(
    'C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat',
    'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
) | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $vcvars) { throw 'No vcvars64.bat found (install Visual Studio or the Build Tools with the C++ workload).' }
cmd /c "`"$vcvars`" >nul 2>&1 && set" | ForEach-Object {
    if ($_ -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] }
}

if (-not $env:VULKAN_SDK -or -not (Test-Path $env:VULKAN_SDK)) {
    $sdk = Get-ChildItem 'C:\Apps\VulkanSDK' -Directory -ErrorAction SilentlyContinue | Sort-Object Name -Descending | Select-Object -First 1
    if ($sdk) { $env:VULKAN_SDK = $sdk.FullName }
}

# Our tools first, so clang is C:\Apps\Clang+LLVM's and not something MSVC or VS put on PATH.
$env:Path = "C:\Apps\Ninja;C:\Apps\Clang+LLVM\bin;$env:USERPROFILE\.cargo\bin;$env:VULKAN_SDK\Bin;$env:Path"

if ($ZzCmd.Count -gt 1) { & $ZzCmd[0] @($ZzCmd[1..($ZzCmd.Count - 1)]) } else { & $ZzCmd[0] }
exit $LASTEXITCODE
