<#
.SYNOPSIS
    Build this repo with the native Windows toolchain.

.DESCRIPTION
    Two independent pieces, one script:

      plugin/  hz120.prx    GoldHEN per-game patch plugin (clang + ld.lld direct,
                            no make: the GoldHEN plugin SDK is compiled in from
                            its own checkout)
      app/     hz120cfg     the settings app: per-title hz120 / cap switches
                            (.pkg, via make)

    Run from anywhere:  .\build.ps1                # plugin + the settings app
                        .\build.ps1 -Target plugin # just hz120.prx
                        .\build.ps1 -Target cfg    # just the settings app (.pkg)
                        .\build.ps1 -Target clean

.PARAMETER Target
    all (default), plugin, cfg, clean.

.PARAMETER Toolchain
    OpenOrbis PS4 toolchain dir. Defaults to $env:OO_PS4_TOOLCHAIN, then to
    %USERPROFILE%\ps4build\OpenOrbis\PS4Toolchain (the layout docs/build.md uses).

.PARAMETER GoldHEN
    GoldHEN_Plugins_SDK checkout (include/, source/, crt/). Defaults to
    $env:GOLDHEN_SDK, then to %USERPROFILE%\ps4build\GoldHEN_Plugins_SDK.

.NOTES
    Exit code is 0 only if every requested step succeeded.
#>
[CmdletBinding()]
param(
    [ValidateSet('all', 'plugin', 'cfg', 'clean')]
    [string]$Target = 'all',

    [string]$Toolchain,
    [string]$GoldHEN
)

$ErrorActionPreference = 'Stop'
$repo = $PSScriptRoot

function Fail([string]$msg) {
    Write-Host "error: $msg" -ForegroundColor Red
    exit 1
}

function Step([string]$msg) {
    Write-Host ">> $msg" -ForegroundColor Cyan
}

function Find-Bin([string]$name, [string]$preferredDir) {
    if ($preferredDir) {
        $p = Join-Path $preferredDir "$name.exe"
        if (Test-Path $p) { return $p }
    }
    $cmd = Get-Command "$name.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($cmd) { return $cmd.Source }
    return $null
}

function Find-Make {
    $cmd = Get-Command make.exe, make -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($cmd) { return $cmd.Source }
    $glob = Join-Path $env:LOCALAPPDATA 'Microsoft\WinGet\Packages\ezwinports.make_*\bin\make.exe'
    $hit = Get-ChildItem $glob -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($hit) { return $hit.FullName }
    return $null
}

# Where the tools live: an explicit -Toolchain / -GoldHEN argument wins, then the
# environment, then the %USERPROFILE%\ps4build layout docs/build.md describes, so a
# clone works with nothing exported as long as the toolchain sits where the docs
# put it. LLVM is taken from $env:LLVM_BIN, the same layout, or PATH.
if (-not $Toolchain) { $Toolchain = $env:OO_PS4_TOOLCHAIN }
if (-not $Toolchain) { $Toolchain = Join-Path $HOME 'ps4build\OpenOrbis\PS4Toolchain' }
if (-not $GoldHEN) { $GoldHEN = $env:GOLDHEN_SDK }
if (-not $GoldHEN) { $GoldHEN = Join-Path $HOME 'ps4build\GoldHEN_Plugins_SDK' }

$Toolchain = $Toolchain -replace '\\', '/'
$GoldHEN = $GoldHEN -replace '\\', '/'

$llvmPreferred = $env:LLVM_BIN
if (-not $llvmPreferred) {
    $llvmDir = Get-ChildItem (Join-Path $HOME 'ps4build') -Directory -Filter 'clang+llvm-*' -ErrorAction SilentlyContinue |
        Sort-Object Name -Descending | Select-Object -First 1
    if ($llvmDir) { $llvmPreferred = Join-Path $llvmDir.FullName 'bin' }
}
$clang = Find-Bin 'clang' $llvmPreferred
$lld = Find-Bin 'ld.lld' $llvmPreferred
$make = Find-Make
$sh = 'C:\Program Files\Git\usr\bin\sh.exe'

if (-not $clang) { Fail 'clang not found - install LLVM 18+ and add its bin dir to PATH (docs/build.md)' }
if (-not $lld) { Fail 'ld.lld not found - install LLVM 18+ and add its bin dir to PATH (docs/build.md)' }
if (-not (Test-Path (Join-Path $Toolchain 'include'))) { Fail "not an OpenOrbis toolchain: $Toolchain (pass -Toolchain <path> or set OO_PS4_TOOLCHAIN, docs/build.md)" }
if (-not (Test-Path (Join-Path $GoldHEN 'include'))) { Fail "GoldHEN plugin SDK not found: $GoldHEN (git clone https://github.com/GoldHEN/GoldHEN_Plugins_SDK, then pass -GoldHEN <path> or set GOLDHEN_SDK)" }

$env:Path = @('C:\Program Files\Git\usr\bin', (Split-Path $clang), (Split-Path $make), $env:Path) -join ';'
$env:DOTNET_ROLL_FORWARD = 'LatestMajor'
$env:OO_PS4_TOOLCHAIN = $Toolchain

Write-Host "clang : $clang"
Write-Host "lld   : $lld"
Write-Host "oolib : $Toolchain"
Write-Host "ghsdk : $GoldHEN"
Write-Host ''

# --- plugin: hz120.prx ------------------------------------------------------
# No makefile on purpose: the whole build is four commands, and the GoldHEN SDK
# sources are compiled in from their checkout (its README recommends building
# from source with the plugin rather than linking a prebuilt archive).
function Invoke-Tool([string]$exe, [string[]]$arguments, [string]$what) {
    & $exe @arguments
    if ($LASTEXITCODE -ne 0) { Fail "$what failed (exit $LASTEXITCODE)" }
}

function Build-Plugin {
    $bld = Join-Path $repo 'plugin\build'
    New-Item -ItemType Directory -Force -Path $bld | Out-Null
    $bldFwd = ($bld -replace '\\', '/')

    $cflags = @(
        '--target=x86_64-pc-freebsd12-elf', '-fPIC', '-funwind-tables', '-c',
        '-isysroot', $Toolchain, '-isystem', "$Toolchain/include",
        "-I$GoldHEN/include", "-I$($repo -replace '\\', '/')/common",
        '-Wall', '-Wextra', '-Wno-unused-parameter', '-Wno-sign-compare'
    )

    # crt/crtprx.c: the prx entry (_init -> module_start, _fini -> module_stop)
    # plus the sce_module_param block the loader wants. Built as freestanding
    # x86_64-pc-linux-gnu, exactly as the SDK makefile does it.
    $crtOut = "$bldFwd/crtprx.o"
    Step 'plugin: crtprx.o'
    Invoke-Tool $clang (@('-target', 'x86_64-pc-linux-gnu', '-ffreestanding', '-nostdlib',
        '-fno-builtin', '-fPIC', '-isysroot', $Toolchain, '-isystem', "$Toolchain/include",
        '-c', "$GoldHEN/crt/crtprx.c", '-o', $crtOut) ) 'crtprx.o'

    $objs = @($crtOut)
    $sdkSrc = Get-ChildItem (Join-Path $GoldHEN 'source') -Filter *.c | Sort-Object Name
    foreach ($f in $sdkSrc) {
        $o = "$bldFwd/sdk_$($f.BaseName).o"
        $objs += $o
        Step "plugin: sdk/$($f.Name)"
        Invoke-Tool $clang ($cflags + @('-o', $o, ($f.FullName -replace '\\', '/'))) "sdk/$($f.Name)"
    }

    Step 'plugin: main.c'
    Invoke-Tool $clang ($cflags + @('-o', "$bldFwd/main.o", "$($repo -replace '\\', '/')/plugin/main.c")) 'plugin/main.c'
    $objs += "$bldFwd/main.o"

    # The prx imports only the kernel and the internal libc (for vsnprintf).
    # libSceAvSetting / libSceVideoOut are opened at run time with dlsym.
    # --export-dynamic is what puts plugin_load / plugin_unload into .dynsym:
    # without it the module loads and GoldHEN's lookup of plugin_load finds
    # nothing, so the plugin would load into the game and do nothing at all.
    Step 'plugin: link'
    $elf = "$bldFwd/hz120.elf"
    Invoke-Tool $lld (@($objs) + @('-o', $elf, '-m', 'elf_x86_64', '-pie', '-e', '_init',
        '--script', "$Toolchain/link.x", '--eh-frame-hdr', '--export-dynamic',
        "-L$Toolchain/lib", '-lSceLibcInternal', '-lkernel', '-lSceSysmodule')) 'link hz120.elf'

    # create-fself writes BOTH outputs relative to the current directory: the
    # fself (-out) and the plugin file itself, named after -lib (hz120.prx).
    Step 'plugin: create-fself'
    Push-Location $bld
    try {
        Invoke-Tool "$Toolchain/bin/windows/create-fself.exe" @('-in=hz120.elf',
            '-out=hz120.oelf', '-lib=hz120.prx', '--paid', '0x3800000000000011') 'create-fself'
    } finally { Pop-Location }
}

# --- app: hz120cfg, the settings app (make) ---------------------------------
function Build-Cfg {
    if (-not $make) { Fail 'GNU make not found - winget install ezwinports.make (docs/build.md)' }
    if (-not (Test-Path $sh)) { Fail "sh.exe not found at $sh - install Git for Windows" }
    Step 'cfg: make -C app\hz120cfg clean pkg'
    Push-Location $repo
    try {
        & $make -C 'app\hz120cfg' 'clean'
        & $make -C 'app\hz120cfg' 'pkg'
        if ($LASTEXITCODE -ne 0) { Fail "make -C app\hz120cfg failed (exit $LASTEXITCODE)" }
    } finally { Pop-Location }
}

switch ($Target) {
    'plugin' { Build-Plugin }
    'cfg' { Build-Cfg }
    'clean' {
        Step 'plugin: clean'
        $bld = Join-Path $repo 'plugin\build'
        if (Test-Path $bld) { Remove-Item -LiteralPath $bld -Recurse -Force }
        if ($make) {
            Step 'cfg: clean'
            Push-Location $repo
            try { & $make -C 'app\hz120cfg' 'clean' } finally { Pop-Location }
        }
    }
    'all' {
        Build-Plugin
        Build-Cfg
    }
}

# --- report what exists -----------------------------------------------------
Write-Host ''
Write-Host '== artifacts ==' -ForegroundColor Green
foreach ($f in @('plugin\build\hz120.prx',
        'app\hz120cfg\eboot.bin',
        'app\hz120cfg\IV0000-HZCF00001_00-HZ120CFG00000000.pkg')) {
    $full = Join-Path $repo $f
    if (Test-Path $full) {
        Write-Host ("  {0,-52} {1,10:N0} B" -f $f, (Get-Item $full).Length)
    }
}
Write-Host ''
Write-Host 'Install:  install the .pkg on the console, copy plugin\build\hz120.prx to'
Write-Host '          /data/GoldHEN/plugins/hz120.prx, then launch PS4 120Hz Unlock - it edits'
Write-Host '          plugins.ini and writes /data/hz120/<TITLE_ID>.ini'
