<#
.SYNOPSIS
Build Summit's Windows engine and shell on a Windows x64 host, for local
development, profiling and benchmarking.

.DESCRIPTION
Release builds are made on Linux by tools/windows/ci-build.sh; this script
does not replace them. It runs the same steps natively, from the same pinned
inputs:

  tools    Portable LLVM 20.1.0 (clang-cl, lld), CMake, Ninja, Strawberry
           Perl, Ruby, xwin and FFmpeg sources, each checked by SHA-256.
  sdk      The Windows SDK and MSVC runtime of tools/windows/sdk.json, via
           tools/windows/sdk-cache.py and `xwin --accept-license`. This accepts
           Microsoft's license terms for them; review those first.
  prepare  The pinned WebKit with the shared and Windows patches applied.
  deps     WebKit's vcpkg dependencies (tools/windows/triplets for a
           Windows-hosted clang-cl, tools/windows/ports as in CI).
  media    FFmpeg headers from the pinned source and import libraries for
           the FFmpeg DLLs of an installed Summit (-Runtime). CI builds
           FFmpeg itself (build-media.sh) and the DLLs are the same build.
  zip      libzip for extension packages, as build-zip.sh builds it.
  engine   WebKit, with tools/windows/engine-options.cmake as in CI.
  app      The shell (windows/CMakeLists.txt).
  stage    A runnable copy: the installed Summit's runtime with this build's
           engine and shell on top, in <Root>\run. With -StageTests, also
           build and copy the Windows tests next to this runtime.

Use a short root directory (default C:\sw): WebKit's paths exceed Windows'
260-character limit under deep folders.

.EXAMPLE
powershell -ExecutionPolicy Bypass -File tools\windows\native-build.ps1
powershell -ExecutionPolicy Bypass -File tools\windows\native-build.ps1 -Step engine,stage
#>
param(
    [string]$Root = $(if ($env:SUMMIT_WINDOWS_ROOT) { $env:SUMMIT_WINDOWS_ROOT } else { 'C:\sw' }),
    # Steps to run, in order: all, or some of the steps above. powershell -File
    # passes "engine,stage" as one string, so commas are split below.
    [string[]]$Step = 'all',
    [int]$Jobs = [Environment]::ProcessorCount,
    # An installed Summit whose third-party DLLs (FFmpeg, ICU, curl...) the
    # staged build runs with. Defaults to the newest per-user installation.
    [string]$Runtime = '',
    [string[]]$Targets = @('WebKit', 'WebProcess', 'NetworkProcess', 'GPUProcess', 'WebCore_CopyQuirkTable'),
    # Another engine build directory (default <Root>\engine) and staging
    # directory (default <Root>\run), to keep builds side by side for A/B runs.
    [string]$EngineDir = '',
    [string]$RunDir = '',
    # Profile-guided optimization (OptionsWin.cmake's SUMMIT_WINDOWS_PGO):
    # 'generate' for an instrumented engine, a .profdata path to use one, or
    # 'none' to build without. Reconfigures the engine directory.
    [string]$Pgo = '',
    # 'thin' for ThinLTO (WebKit's LTO_MODE) with -LtoJobs lld-link jobs,
    # 'none' to build without. Reconfigures the engine directory.
    [string]$Lto = '',
    [int]$LtoJobs = 2,
    # The engine's x86-64 level (OptionsWin.cmake's SUMMIT_WINDOWS_X86_LEVEL):
    # 'v2' or 'v3', or 'none' for the plain baseline. Reconfigures the engine
    # directory.
    [string]$X86Level = '',
    # A suffix such as '-Dev' gives the shell its own profile
    # (%LOCALAPPDATA%\Summit-Dev) and lets it run beside an installed Summit.
    [string]$Instance = '',
    # For a development run directory only. This does not run the tests.
    [switch]$StageTests
)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
Set-StrictMode -Version 3

$repo = (Resolve-Path "$PSScriptRoot\..\..").Path
$tools = "$Root\tools"
$dl = "$Root\dl"
$win = "$Root\win"
$src = "$Root\webkit"
$out = if ($EngineDir) { $EngineDir } else { "$Root\engine" }
$app = "$Root\app"
$media = "$Root\media"
$triplet = 'x64-windows-webkit'
$deps = "$Root\deps\$triplet"
$gperf = "$tools\gperf\gperf.exe"
$env:VCPKG_ROOT = "$win\vcpkg"
$env:VCPKG_DISABLE_METRICS = '1'
$env:SUMMIT_LLVM = "$tools\llvm"
$env:SUMMIT_WINDOWS_ROOT = $Root
$env:PKG_CONFIG_LIBDIR = "$deps\lib\pkgconfig"
$env:PKG_CONFIG_PATH = ''
# WebKit would pick up any ccache on PATH (Strawberry Perl ships one).
$env:WK_USE_CCACHE = 'NO'
foreach ($name in 'CPATH', 'C_INCLUDE_PATH', 'CPLUS_INCLUDE_PATH', 'LIBRARY_PATH', 'LDFLAGS', 'CFLAGS', 'CXXFLAGS', 'CPPFLAGS', 'INCLUDE', 'LIB') {
    Remove-Item "env:$name" -ErrorAction SilentlyContinue
}
function Find-Tool([string]$name, [string]$fallback) {
    # Skip the Microsoft Store's python.exe alias, which only opens the Store.
    $found = @(Get-Command $name -CommandType Application -ErrorAction SilentlyContinue | Where-Object { $_.Source -notmatch 'WindowsApps' })
    if ($found.Count) { return $found[0].Source }
    if (Test-Path $fallback) { return $fallback }
    throw "$name not found"
}
$python = Find-Tool python "$env:LOCALAPPDATA\Programs\Python\Python313\python.exe"
$git = Find-Tool git "$env:ProgramFiles\Git\cmd\git.exe"
$env:Path = @("$tools\llvm\bin", "$tools\cmake\bin", "$tools\ninja", "$tools\perl\perl\bin", "$tools\perl\c\bin",
    "$tools\ruby\bin", "$tools\winflexbison", (Split-Path $python), (Split-Path $git), $env:Path) -join ';'

function Invoke-Native([string]$exe, [string[]]$arguments) {
    & $exe @arguments
    if ($LASTEXITCODE) { throw "$exe exited with $LASTEXITCODE" }
}

# robocopy exits with 0-7 on success.
function Invoke-Robocopy([string[]]$arguments) {
    # Fail fast on locked files (a running Summit) instead of the default
    # million retries.
    & robocopy.exe @arguments '/R:2' '/W:1' | Out-Null
    if ($LASTEXITCODE -ge 8) { throw "robocopy exited with $LASTEXITCODE" }
    $global:LASTEXITCODE = 0
}

function Get-Verified([string]$name, [string]$url, [string]$sha256) {
    New-Item -ItemType Directory -Force $dl | Out-Null
    $file = Join-Path $dl $name
    if ((Test-Path $file) -and (Get-FileHash $file -Algorithm SHA256).Hash -eq $sha256) { return $file }
    Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile "$file.part"
    $hash = (Get-FileHash "$file.part" -Algorithm SHA256).Hash
    if ($hash -ne $sha256) { throw "Unexpected SHA-256 for $name ($hash)" }
    Move-Item -Force "$file.part" $file
    return $file
}

# Extract a .tar.xz with Python, dropping the archive's top directory.
function Expand-TarXz([string]$archive, [string]$destination) {
    # Windows PowerShell drops double quotes in native arguments: single quotes only.
    $code = "import sys,tarfile`n" +
        "with tarfile.open(sys.argv[1], 'r:xz') as t:`n" +
        "    ms = []`n" +
        "    for m in t:`n" +
        "        p = m.name.split('/', 1)`n" +
        "        if len(p) == 2 and p[1]: m.name = p[1]; ms.append(m)`n" +
        "    t.extractall(sys.argv[2], members=ms, filter='data')"
    Invoke-Native $python @('-I', '-c', $code, $archive, $destination)
}

function Step-Tools {
    New-Item -ItemType Directory -Force $tools | Out-Null
    if (-not (Test-Path "$tools\llvm\bin\clang-cl.exe")) {
        # The same archive bootstrap.sh takes the clang runtime builtins from.
        $f = Get-Verified 'llvm-20.1.0.tar.xz' 'https://github.com/llvm/llvm-project/releases/download/llvmorg-20.1.0/clang%2Bllvm-20.1.0-x86_64-pc-windows-msvc.tar.xz' '91E29416F4A0C188368F0540A5538EFC0D8A9F7134AFBA7A2160296472CE84EB'
        Expand-TarXz $f "$tools\llvm"
    }
    if (-not (Test-Path "$tools\cmake\bin\cmake.exe")) {
        $f = Get-Verified 'cmake-3.31.12.zip' 'https://github.com/Kitware/CMake/releases/download/v3.31.12/cmake-3.31.12-windows-x86_64.zip' '0C4BAA40F28B3F8225EB3FDF6946C987B4FE901403B4EAF2FBBD9378100AAA0C'
        & tar.exe -xf $f -C $tools; Rename-Item "$tools\cmake-3.31.12-windows-x86_64" cmake
    }
    if (-not (Test-Path "$tools\ninja\ninja.exe")) {
        $f = Get-Verified 'ninja-1.13.2.zip' 'https://github.com/ninja-build/ninja/releases/download/v1.13.2/ninja-win.zip' '07FC8261B42B20E71D1720B39068C2E14FFCEE6396B76FB7A795FB460B78DC65'
        Expand-Archive $f "$tools\ninja" -Force
    }
    if (-not (Test-Path "$tools\perl\perl\bin\perl.exe")) {
        $f = Get-Verified 'strawberry-perl-5.42.3.1.zip' 'https://github.com/StrawberryPerl/Perl-Dist-Strawberry/releases/download/SP_54231_64bit/strawberry-perl-5.42.3.1-64bit-portable.zip' '6A081A811781C30ACA51DBC036AFD93092AF91E3297901F02C17043795A10690'
        New-Item -ItemType Directory -Force "$tools\perl" | Out-Null; & tar.exe -xf $f -C "$tools\perl"
    }
    if (-not (Test-Path "$tools\ruby\bin\ruby.exe")) {
        $f = Get-Verified 'rubyinstaller-3.4.13-1-x64.exe' 'https://github.com/oneclick/rubyinstaller2/releases/download/RubyInstaller-3.4.13-1/rubyinstaller-3.4.13-1-x64.exe' '506D66C30CD27B704DE8587FF7E8E42BA67CB630CAA97369D4A187383AC6A008'
        $p = Start-Process $f -Wait -PassThru -ArgumentList '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/CURRENTUSER', "/DIR=$tools\ruby", '/NOICONS', '/TASKS='
        if ($p.ExitCode) { throw "Ruby installer exited with $($p.ExitCode)" }
    }
    if (-not (Test-Path "$tools\winflexbison\win_bison.exe")) {
        $f = Get-Verified 'win_flex_bison-2.5.26.zip' 'https://github.com/lexxmark/winflexbison/releases/download/v2.5.26/win_flex_bison-2.5.26.zip' 'D6B348E63EF2A1101298ACE92F70DB4CE917AF9AC85AFD4E822BEA9AA7F9E18A'
        Expand-Archive $f "$tools\winflexbison" -Force
    }
    if (-not (Test-Path "$tools\xwin\xwin.exe")) {
        $f = Get-Verified 'xwin-0.10.0.tar.gz' 'https://github.com/Jake-Shadle/xwin/releases/download/0.10.0/xwin-0.10.0-x86_64-pc-windows-msvc.tar.gz' '96E83665EF5C1406AABD0BE603A8D08E67E604F36FDA630B6807EE948A614E26'
        New-Item -ItemType Directory -Force "$tools\xwin" | Out-Null; & tar.exe -xzf $f -C "$tools\xwin" --strip-components=1
    }
    # ICU's pkgdata calls link.exe by name; lld-link acts as link.exe under that name.
    New-Item -ItemType Directory -Force "$tools\shim" | Out-Null
    Copy-Item -Force "$tools\llvm\bin\lld-link.exe" "$tools\shim\link.exe"
}

function Step-Sdk {
    New-Item -ItemType Directory -Force $win | Out-Null
    $stamp = "$win\sdk-" + (Get-FileHash "$repo\tools\windows\sdk.json" -Algorithm SHA256).Hash.ToLower() + '.done'
    if ((Test-Path $stamp) -and (Test-Path "$win\sdk\include\um\Windows.h") -and (Test-Path "$win\crt\include\vector")) { return }
    Push-Location $win
    try {
        Invoke-Native $python @('-I', "$repo\tools\windows\sdk-cache.py")
        Write-Host 'Accepting the Microsoft license terms for the Windows SDK and MSVC runtime (xwin --accept-license).'
        # xwin's usual layout needs a symbolic link (Developer Mode or an
        # administrator). The /winsysroot layout uses real directories; the
        # junctions below give it the sdk\ and crt\ layout the CI scripts use.
        Get-ChildItem sdk, crt -Recurse -Attributes ReparsePoint -ErrorAction SilentlyContinue |
            ForEach-Object { [IO.Directory]::Delete($_.FullName) }
        Remove-Item -Recurse -Force sysroot, sdk, crt -ErrorAction SilentlyContinue
        Invoke-Native "$tools\xwin\xwin.exe" @('--accept-license', '--manifest', "$repo\tools\windows\sdk.json", '--cache-dir', '.xwin',
            'splat', '--preserve-ms-arch-notation', '--include-debug-libs', '--disable-symlinks', '--use-winsysroot-style', '--output', 'sysroot')
        $vc = (Get-ChildItem "$win\sysroot\VC\Tools\MSVC" -Directory | Select-Object -First 1).FullName
        $kits = "$win\sysroot\Windows Kits\10"
        $version = (Get-ChildItem "$kits\Include" -Directory | Select-Object -First 1).Name
        $links = [ordered]@{ 'crt\include' = "$vc\include"; 'crt\lib' = "$vc\lib" }
        foreach ($part in 'ucrt', 'um', 'shared', 'winrt', 'cppwinrt') { $links["sdk\include\$part"] = "$kits\Include\$version\$part" }
        foreach ($part in 'ucrt', 'um') { $links["sdk\lib\$part"] = "$kits\Lib\$version\$part" }
        foreach ($link in $links.GetEnumerator()) {
            $path = Join-Path $win $link.Key
            New-Item -ItemType Directory -Force (Split-Path $path) | Out-Null
            New-Item -ItemType Junction -Path $path -Target $link.Value | Out-Null
        }
        New-Item -ItemType File -Force $stamp | Out-Null
    } finally { Pop-Location }
}

# The Windows overlays in prepare.sh's order.
$windowsPatches = 'port', 'sync', 'extensions', 'tor', 'webrtc', 'gpu-recovery', 'page-tools', 'first-start', 'video', 'hidden-memory', 'compositor', 'fixes', 'share', 'site-data', 'profile-folders', 'session-connections', 'new-window', 'memory', 'graphics-end', 'print', 'hsts', 'tor-process', 'connections', 'picture-window', 'flip-present', 'socket-certificate', 'site-panel', 'download-resume', 'copy-image', 'extension-menus', 'https-first', 'request-otr', 'tor-circuits', 'low-power', 'native-messaging', 'socket-tunnel', 'spelling', 'tooltips', 'touch', 'web-audio-stream', 'element-sound', 'drag', 'site-range', 'local-network', 'fingerprinting', 'hardened', 'hardened-sites', 'recorder', 'extension-data', 'secure-dns', 'own-downloads', 'key-answers', 'input-method', 'screen-sound', 'auto-proxy', 'call-trust', 'touch-events', 'protected-video'

function Step-Prepare {
    $missing = @(Get-ChildItem "$repo\engine\windows\*.patch" | Where-Object { $windowsPatches -notcontains $_.BaseName })
    if ($missing) { throw "Add $($missing.Name -join ', ') to `$windowsPatches in prepare.sh's order." }
    $fingerprint = (@('engine\sources.lock.json', 'tools\windows\native-host.patch') +
        ($windowsPatches | ForEach-Object { "engine\windows\$_.patch" }) +
        (Get-ChildItem "$repo\engine\patches\*.patch" | ForEach-Object { $_.FullName.Substring($repo.Length + 1) }) |
        ForEach-Object { (Get-FileHash "$repo\$_" -Algorithm SHA256).Hash }) -join ''
    $stamp = "$Root\source-" + [BitConverter]::ToString([Security.Cryptography.SHA256]::Create().ComputeHash([Text.Encoding]::ASCII.GetBytes($fingerprint))).Replace('-', '').Substring(0, 16).ToLower() + '.done'
    if ((Test-Path $stamp) -and (Test-Path "$src\Source\cmake\OptionsWin.cmake")) { return }
    if ((Test-Path $src) -and -not (Test-Path "$src\.git\summit-native")) {
        if (Get-ChildItem "$Root\source-*.done" -ErrorAction SilentlyContinue) { throw "$src is not this script's checkout." }
    }
    # The checkout is disposable: reset it to the pin, then apply every patch.
    if (Test-Path "$src\.git") {
        # Drop the SDK junction first, so git clean cannot reach into the SDK.
        if (Test-Path "$src\WebKitLibraries\windows") { [IO.Directory]::Delete("$src\WebKitLibraries\windows") }
        Invoke-Native $git @('-C', $src, 'reset', '-q', '--hard')
        Invoke-Native $git @('-C', $src, 'clean', '-qfd')
        # A new pin: move this checkout there (only changed blobs download).
        $pin = (Get-Content "$repo\engine\sources.lock.json" -Raw | ConvertFrom-Json).upstream.commit
        if ((& $git -C $src rev-parse HEAD) -ne $pin) {
            Invoke-Native $git @('-C', $src, 'fetch', '-q', '--depth=1', '--filter=blob:none', 'origin', $pin)
            Invoke-Native $git @('-C', $src, 'checkout', '-q', '--detach', $pin)
        }
    }
    Invoke-Native $python @('-I', "$repo\tools\prepare-webkit.py", '--destination', $src)
    New-Item -ItemType File -Force "$src\.git\summit-native" | Out-Null
    Invoke-Native $git @('-C', $src, 'sparse-checkout', 'add', 'WebKitLibraries/toolchains', 'WebKitLibraries/triplets')
    foreach ($patch in $windowsPatches) { Invoke-Native $git @('-C', $src, 'apply', "$repo\engine\windows\$patch.patch") }
    # Build-system changes for a Windows host without symbolic-link rights.
    Invoke-Native $git @('-C', $src, 'apply', "$repo\tools\windows\native-host.patch")
    Remove-Item "$Root\source-*.done" -ErrorAction SilentlyContinue
    New-Item -ItemType File -Force $stamp | Out-Null
}

function Step-Deps {
    $pin = (Get-Content "$src\vcpkg-configuration.json" -Raw | ConvertFrom-Json).'default-registry'.baseline
    if (-not (Test-Path "$env:VCPKG_ROOT\.git")) {
        Invoke-Native $git @('clone', '--no-checkout', '--filter=blob:none', 'https://github.com/microsoft/vcpkg.git', $env:VCPKG_ROOT)
    }
    if ((& $git -C $env:VCPKG_ROOT rev-parse HEAD 2>$null) -ne $pin -or -not (Test-Path "$env:VCPKG_ROOT\vcpkg.exe")) {
        Invoke-Native $git @('-C', $env:VCPKG_ROOT, 'fetch', 'origin', $pin)
        Invoke-Native $git @('-C', $env:VCPKG_ROOT, 'checkout', '--detach', $pin)
        Invoke-Native "$env:VCPKG_ROOT\bootstrap-vcpkg.bat" @('-disableMetrics')
    }
    # WebKit looks for the SDK and clang runtime under WebKitLibraries\windows.
    New-Item -ItemType Directory -Force "$src\WebKitLibraries" | Out-Null
    if (-not (Test-Path "$src\WebKitLibraries\windows")) {
        New-Item -ItemType Junction -Path "$src\WebKitLibraries\windows" -Target $win | Out-Null
    }
    Copy-Item -Force "$tools\llvm\lib\clang\20\lib\windows\clang_rt.builtins-x86_64.lib" $win
    $env:VCPKG_MAX_CONCURRENCY = "$Jobs"
    Push-Location $src
    try {
        Invoke-Native "$env:VCPKG_ROOT\vcpkg.exe" @('install', "--overlay-ports=$repo\tools\windows\ports",
            "--overlay-triplets=$repo\tools\windows\triplets", "--x-install-root=$Root\deps", "--triplet=$triplet",
            # Host tools (pkgconf...) run here: build them with the same clang-cl.
            "--host-triplet=$triplet",
            '--x-feature=web', '--x-feature=woff2', '--x-feature=skia', '--x-feature=lcms', '--x-feature=avif',
            '--x-feature=jpeg-xl', '--x-feature=summit-media')
    } finally { Pop-Location }
}

function Get-Runtime {
    if ($Runtime) { return $Runtime }
    $installed = Get-ChildItem "$env:LOCALAPPDATA\Programs\Summit" -Directory -Filter 'app-*' -ErrorAction SilentlyContinue |
        Sort-Object { [version]($_.Name.Substring(4)) } | Select-Object -Last 1
    if (-not $installed) { throw 'No installed Summit found; pass -Runtime with a folder holding its DLLs.' }
    return $installed.FullName
}

# Import libraries for an existing DLL, from its export table.
function New-ImportLibrary([string]$dll, [string]$lib) {
    $exports = & "$tools\llvm\bin\llvm-readobj.exe" --coff-exports $dll | Select-String '^\s+Name: (\S+)' | ForEach-Object { $_.Matches[0].Groups[1].Value }
    $def = [IO.Path]::ChangeExtension($lib, '.def')
    @("LIBRARY $([IO.Path]::GetFileName($dll))", 'EXPORTS') + ($exports | ForEach-Object { "    $_" }) | Set-Content $def -Encoding ascii
    Invoke-Native "$tools\llvm\bin\llvm-lib.exe" @('/nologo', '/machine:x64', "/def:$def", "/out:$lib")
}

function Step-Media {
    $prefix = "$media\prefix"
    $runtimeDir = Get-Runtime
    $f = Get-Verified 'ffmpeg-9.1.tar.xz' 'https://ffmpeg.org/releases/ffmpeg-9.1.tar.xz' '1A4D394AE63D190A526CD052EB4415C156B5C5E2DF37EFAB41A7DE0B8FDE2433'
    if (-not (Test-Path "$media\ffmpeg-9.1\libavcodec\avcodec.h")) { Expand-TarXz $f "$media\ffmpeg-9.1" }
    New-Item -ItemType Directory -Force "$prefix\include", "$prefix\lib", "$prefix\bin" | Out-Null
    foreach ($library in 'avcodec', 'avfilter', 'avformat', 'avutil', 'swresample', 'swscale') {
        $headers = "$prefix\include\lib$library"
        New-Item -ItemType Directory -Force $headers | Out-Null
        Copy-Item "$media\ffmpeg-9.1\lib$library\*.h" $headers -Force
        $dll = Get-ChildItem $runtimeDir -Filter "$library-*.dll" | Select-Object -First 1
        if (-not $dll) { throw "$runtimeDir has no $library DLL" }
        Copy-Item $dll.FullName "$prefix\bin" -Force
        New-ImportLibrary $dll.FullName "$prefix\lib\$library.lib"
    }
    # The two headers FFmpeg's configure generates for an x86-64 build.
    @('#ifndef AVUTIL_AVCONFIG_H', '#define AVUTIL_AVCONFIG_H', '#define AV_HAVE_BIGENDIAN 0', '#define AV_HAVE_FAST_UNALIGNED 1', '#endif') |
        Set-Content "$prefix\include\libavutil\avconfig.h" -Encoding ascii
    @('#ifndef AVUTIL_FFVERSION_H', '#define AVUTIL_FFVERSION_H', '#define FFMPEG_VERSION "9.1"', '#endif') |
        Set-Content "$prefix\include\libavutil\ffversion.h" -Encoding ascii
}

# libzip for extension packages, as build-zip.sh builds it.
function Step-Zip {
    $package = 'libzip-1.11.4'
    $zip = "$Root\zip"
    $stamp = "$zip\$package-" + (Get-FileHash "$repo\tools\windows\toolchain-native.cmake" -Algorithm SHA256).Hash.Substring(0, 16).ToLower() + '.done'
    if ((Test-Path $stamp) -and (Test-Path "$zip\prefix\lib\zip.lib")) { return }
    $f = Get-Verified "$package.tar.xz" "https://libzip.org/download/$package.tar.xz" '8A247F57D1E3E6F6D11413B12A6F28A9D388DE110ADC0EC608D893180ED7097B'
    Remove-Item -Recurse -Force "$zip\$package", "$zip\build", "$zip\prefix", "$zip\*.done" -ErrorAction SilentlyContinue
    Expand-TarXz $f "$zip\$package"
    $d = $deps -replace '\\', '/'
    Invoke-Native cmake @('-G', 'Ninja', '-S', "$zip\$package", '-B', "$zip\build", '-DCMAKE_BUILD_TYPE=Release',
        "-DCMAKE_MAKE_PROGRAM=$tools\ninja\ninja.exe",
        "-DCMAKE_TOOLCHAIN_FILE=$repo\tools\windows\toolchain-native.cmake", "-DCMAKE_INSTALL_PREFIX=$zip\prefix",
        "-DZLIB_INCLUDE_DIR=$d/include", "-DZLIB_LIBRARY=$d/lib/zlib.lib",
        '-DBUILD_SHARED_LIBS=OFF', '-DBUILD_TOOLS=OFF', '-DBUILD_EXAMPLES=OFF', '-DBUILD_REGRESS=OFF',
        '-DBUILD_OSSFUZZ=OFF', '-DBUILD_DOC=OFF', '-DENABLE_GNUTLS=OFF', '-DENABLE_MBEDTLS=OFF', '-DENABLE_OPENSSL=OFF',
        '-DENABLE_COMMONCRYPTO=OFF', '-DENABLE_WINDOWS_CRYPTO=OFF', '-DENABLE_LZMA=OFF', '-DENABLE_BZIP2=OFF', '-DENABLE_ZSTD=OFF')
    Invoke-Native cmake @('--build', "$zip\build", '--target', 'install', '-j', "$Jobs")
    Copy-Item "$zip\$package\LICENSE" "$zip\prefix"
    New-Item -ItemType File -Force $stamp | Out-Null
}

# gperf for WebCore's generated hash tables (Linux uses the distribution's).
# 3.1 is the last release without gnulib; it builds with clang-cl alone.
function Install-Gperf {
    if (Test-Path $gperf) { return }
    $f = Get-Verified 'gperf-3.1.tar.gz' 'https://ftp.gnu.org/gnu/gperf/gperf-3.1.tar.gz' '588546B945BBA4B70B6A3A616E80B4AB466E3F33024A352FC2198112CDBB3AE2'
    $g = "$tools\gperf\src"
    Remove-Item -Recurse -Force $g -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force $g | Out-Null
    & "$env:SystemRoot\System32\tar.exe" -xzf $f -C $g --strip-components=1
    if ($LASTEXITCODE) { throw "tar exited with $LASTEXITCODE" }
    Set-Content "$g\src\config.h" '#define HAVE_DYNAMIC_ARRAY 0' -Encoding ascii
    $sources = @(Get-ChildItem "$g\src\*.cc", "$g\lib\*.cc", "$g\lib\*.c" | ForEach-Object FullName)
    $env:LIB = "$win\crt\lib\x64;$win\sdk\lib\ucrt\x64;$win\sdk\lib\um\x64"
    try {
        Invoke-Native "$tools\llvm\bin\clang-cl.exe" (@('/nologo', '/O2', '/MD', '/EHsc', '-w', '-Wno-msvc-not-found', '-fuse-ld=lld',
            '-imsvc', "$win\crt\include", '-imsvc', "$win\sdk\include\ucrt", '-imsvc', "$win\sdk\include\um", '-imsvc', "$win\sdk\include\shared",
            "/I$g\src", "/I$g\lib", '/D_CRT_SECURE_NO_WARNINGS', "/Fo$g\", "/Fe$tools\gperf\gperf.exe") + $sources)
    } finally { Remove-Item env:LIB }
}

function Step-Engine {
    Install-Gperf
    New-Item -ItemType Directory -Force "$Root\port" | Out-Null
    Invoke-Robocopy @("$repo\engine\windows\platform", "$Root\port", '/MIR', '/NJH', '/NJS', '/NFL', '/NDL', '/NP')
    $toolchain = "$repo\tools\windows\toolchain-native.cmake" -replace '\\', '/'
    $configure = @('-G', 'Ninja', '-S', $src, '-B', $out, '-C', "$repo\tools\windows\engine-options.cmake",
        "-DCMAKE_MAKE_PROGRAM=$tools\ninja\ninja.exe",
        "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT\scripts\buildsystems\vcpkg.cmake",
        "-DVCPKG_CHAINLOAD_TOOLCHAIN_FILE=$toolchain",
        "-DVCPKG_TARGET_TRIPLET=$triplet", "-DVCPKG_INSTALLED_DIR=$Root\deps",
        '-DVCPKG_MANIFEST_INSTALL=OFF', '-DVCPKG_APPLOCAL_DEPS=OFF',
        # CMake reads a backslash in a quoted path as an escape: pass these with slashes.
        "-DSUMMIT_WINDOWS_PORT=$("$Root\port" -replace '\\', '/')", "-DSUMMIT_DEPS=$($deps -replace '\\', '/')",
        "-DSUMMIT_ZIP_ROOT=$("$Root\zip\prefix" -replace '\\', '/')", "-DSUMMIT_MEDIA_ROOT=$("$media\prefix" -replace '\\', '/')",
        "-DGPERF_EXECUTABLE=$gperf")
    if ($Pgo) { $configure += "-DSUMMIT_WINDOWS_PGO=$(if ($Pgo -eq 'none') { '' } else { $Pgo -replace '\\', '/' })" }
    if ($Lto) { $configure += "-DLTO_MODE=$(if ($Lto -eq 'none') { '' } else { $Lto })", "-DSUMMIT_LTO_JOBS=$LtoJobs" }
    if ($X86Level) { $configure += "-DSUMMIT_WINDOWS_X86_LEVEL=$(if ($X86Level -eq 'none') { '' } else { $X86Level })" }
    if ($Pgo -or $Lto -or $X86Level -or -not (Test-Path "$out\build.ninja")) { Invoke-Native cmake $configure }
    # The generator of Web Inspector's protocol runs the C preprocessor, by
    # default cl, and without one writes an empty file: no inspector.
    $env:CC = "$tools\llvm\bin\clang-cl.exe"
    Invoke-Native ninja (@('-C', $out, '-j', "$Jobs") + $Targets)
}

function Step-App {
    $commit = (& $git -C $repo rev-parse HEAD)
    # windows/CMakeLists.txt splices these into source paths: CMake reads a
    # backslash there as an escape.
    $engine = $out -replace '\\', '/'
    Invoke-Native cmake @('-G', 'Ninja', '-S', "$repo\windows", '-B', $app,
        "-DCMAKE_MAKE_PROGRAM=$tools\ninja\ninja.exe",
        "-DCMAKE_TOOLCHAIN_FILE=$repo\tools\windows\toolchain-native.cmake", '-DCMAKE_BUILD_TYPE=Release',
        "-DDEPS=$($deps -replace '\\', '/')", "-DENGINE=$engine", "-DHEADERS=$engine/WebKit/Headers",
        '-DSUMMIT_VERSION=0.1.0.1', "-DSUMMIT_COMMIT=$commit", "-DSUMMIT_INSTANCE=$Instance")
    Invoke-Native ninja @('-C', $app, '-j', "$Jobs", 'Summit')
}

# A runnable folder: the installed runtime with this build's engine and shell.
# Only one Summit runs at a time (Local\SummitBrowser): quit others first, or
# build the app with -Instance.
function Step-Stage {
    $run = if ($RunDir) { $RunDir } else { "$Root\run" }
    $runtimeDir = Get-Runtime
    # PATH alone can load an older system MSVCP140.dll before Summit's.
    # Run these executables with the same app-local DLLs as the browser.
    if ($StageTests) {
        $tests = @('summit-cli', 'CommandLineTests', 'SignatureTests', 'UpdateTests', 'HistoryTests',
            'SyncVaultTests', 'SyncRecordsTests', 'SyncServiceTests', 'SyncPanelTests', 'SavedDetailsTests',
            'ExtensionArchiveInstallTests', 'ProfileTests', 'CompactHeapTests', 'RunLoopTests',
            'MP4AudioTests', 'AudioTempoTests', 'AutoProxyTests', 'PlaybackTimerTests',
            'RecorderEncodersTest', 'ScaleTests', 'TrustTests')
        Invoke-Native ninja (@('-C', $app, '-j', "$Jobs") + $tests)
    }
    Invoke-Robocopy @($runtimeDir, $run, '/MIR', '/NJH', '/NJS', '/NFL', '/NDL', '/NP', '/XF', '.summit-install')
    foreach ($name in 'JavaScriptCore.dll', 'WebKit2.dll', 'WebKitWebProcess.exe', 'WebKitNetworkProcess.exe', 'WebKitGPUProcess.exe',
            'libEGL.dll', 'libGLESv2.dll') {
        Copy-Item "$out\bin\$name" $run -Force
        $pdb = [IO.Path]::ChangeExtension("$out\bin\$name", '.pdb')
        if (Test-Path $pdb) { Copy-Item $pdb $run -Force }
    }
    if (Test-Path "$out\bin\WebKit.resources") { Copy-Item "$out\bin\WebKit.resources" $run -Recurse -Force }
    if (Test-Path "$app\Summit.exe") { Copy-Item "$app\Summit.exe", "$app\Summit.pdb" $run -Force -ErrorAction SilentlyContinue }
    if ($StageTests) {
        foreach ($name in $tests) { Copy-Item "$app\$name.exe" $run -Force }
    }
    Write-Host "Staged $run\Summit.exe (engine from $out, other DLLs from $runtimeDir)"
}

$all = 'tools', 'sdk', 'prepare', 'deps', 'media', 'zip', 'engine', 'app', 'stage'
$Step = @($Step | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
$unknown = @($Step | Where-Object { $_ -ne 'all' -and $all -notcontains $_ })
if ($unknown) { throw "Unknown step: $($unknown -join ', '). Steps: all, $($all -join ', ')." }
$steps = if ($Step -contains 'all') { $all } else { $all | Where-Object { $Step -contains $_ } }
foreach ($s in $steps) {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    Write-Host "== $s"
    & "Step-$((Get-Culture).TextInfo.ToTitleCase($s))"
    Write-Host ("== {0} done in {1:N0} s" -f $s, $timer.Elapsed.TotalSeconds)
}
