# rac1-native's tools on Windows, for setup.cmd: a private MSYS2 (its CLANG64 environment) in the repository's
# .toolchain\msys64 folder, with what the setup and the build need. The first run downloads MSYS2 (a fixed release,
# checked against its SHA-256) and the packages; later runs only install what is missing (after a git pull that
# adds a package). Nothing is installed outside .toolchain: deleting the folder removes it all.
# FFmpeg plays the game's movies: the build copies its DLLs beside the program (CMakeLists.txt), so the game also
# starts without MSYS2.
# shaderc (glslc) compiles the Vulkan renderer's shaders at build time; SPIRV-Cross and DXC (Microsoft's DirectXShaderCompiler,
# a fixed release in .toolchain\dxc, checked against its SHA-256) make the Direct3D 12 renderer's from them (docs/d3d12-plan.md).
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'  # (Invoke-WebRequest's progress bar makes it very slow on PowerShell 5)

$MsysRelease = '20260927'
$MsysSha256 = 'ad336cccfda47758b5e15cda993fbba421115cb0b126697daef1ee4dfe37209f'
$MsysUrl = "https://repo.msys2.org/distrib/x86_64/msys2-base-x86_64-$MsysRelease.sfx.exe"
$DxcRelease = 'v1.9.2609'
$DxcSha256 = 'ad31b1fc8443175d204f77a611fdb3ef2ec42759bdc2f1167368de24a4a7e7f1'
$DxcUrl = "https://github.com/microsoft/DirectXShaderCompiler/releases/download/$DxcRelease/dxc_2026_09_29.zip"
$Packages = @('python', 'cmake', 'clang', 'ninja', 'pkgconf', 'ffmpeg', 'shaderc', 'spirv-cross') | ForEach-Object { "mingw-w64-clang-x86_64-$_" }

$Root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$ToolDir = Join-Path $Root '.toolchain'
$Msys = Join-Path $ToolDir 'msys64'
$Bash = Join-Path $Msys 'usr\bin\bash.exe'

function Step($msg) { Write-Host "  $msg" }
function Fail($msg) { Write-Host "  ERROR  $msg" -ForegroundColor Red; exit 1 }

# A command in MSYS2's shell (CLANG64), from the repository's folder
function Invoke-Msys([string]$cmd) {
    $env:MSYSTEM = 'CLANG64'
    $env:CHERE_INVOKING = '1'
    $env:MSYS2_PATH_TYPE = 'minimal'  # (not Windows' PATH: another MSYS2, Git's tools or a Python there stay out)
    & $Bash -lc $cmd | Out-Host
    return $LASTEXITCODE
}

# CMake cannot read its certificates from a path with accents or other non-English letters (#185; tools/setup.py says it too,
# for a setup without these tools). Said before they are downloaded.
if ($Root -match '[^\x00-\x7F]') {
    Fail ("The game's folder has letters the build tools cannot handle (accents or other non-English letters):`n" +
          "    $Root`n" +
          "  Move it to a folder whose path has only plain English letters, digits and spaces, for example`n" +
          "  C:\Games\rac1-native, then run the setup again.")
}

# Characters that break the build, said before the tools are downloaded: cmd.exe takes & and ^ for its own (the command that links
# the program is cut in two), ; splits PATH, and [ is a wildcard for this script. ( , and = break it only in a path without spaces:
# CMake puts one with spaces in quotes (Program Files (x86) is fine).
if ($Root -match '[&^;\[]' -or ($Root -notmatch ' ' -and $Root -match '[(,=]')) {
    Fail ("The game's folder has a character the build tools cannot handle: $($Matches[0])`n" +
          "    $Root`n" +
          "  Move the game to a folder without it in its path, for example C:\Games\rac1-native, then run the setup again.")
}

# One setup at a time: two pacman in the same MSYS2 break each other's work (and its keyring)
$running = Get-Process pacman, gpg -ErrorAction SilentlyContinue |
    Where-Object { $_.Path -and $_.Path.StartsWith($Msys, [StringComparison]::OrdinalIgnoreCase) }
if ($running) { Fail 'Another setup is running (or its window is still open). Close it, then run the setup again.' }

# What pacman was asked to do is noted here until it is done, with the packages to install again. A run stopped in the middle
# (its window closed, the power gone) leaves the note: the next one finishes the work.
$Pending = Join-Path $ToolDir 'packages-pending.txt'
function Get-Pending { if (Test-Path $Pending) { @(Get-Content $Pending | Where-Object { $_ }) } else { @() } }
function Set-Pending([string[]]$names) {
    Set-Content -Path $Pending -Value (@(Get-Pending) + @($names) | Where-Object { $_ } | Select-Object -Unique) -Encoding ascii
}
function Clear-Pending { if (Test-Path $Pending) { Remove-Item $Pending } }

# MSYS2 stopped while it was unpacked, or while an update replaced its own programs, is started over: in the first case nothing
# else is in it yet, in the second its shell may not run any more
function Test-Shell {
    if (-not (Test-Path $Bash)) { return $false }
    try { & $Bash --noprofile --norc -c '/usr/bin/pacman --version' | Out-Null; return $LASTEXITCODE -eq 0 } catch { return $false }
}
$updated = Join-Path $Msys '.rac1-updated'
$unpacked = Join-Path $Msys '.rac1-unpacked'
$startOver = if (Test-Path $updated) { (Test-Path $Pending) -and -not (Test-Shell) }
             else { (Test-Path $Msys) -and ((Test-Path $Pending) -or -not (Test-Path $unpacked)) }
if ($startOver) {
    Step 'The last setup was stopped while it prepared MSYS2: starting it over'
    try { Remove-Item -Recurse -Force $Msys } catch {
        Fail "Could not remove $Msys ($_). Close the windows of an earlier setup (or restart the computer), then run the setup again."
    }
    Clear-Pending
}

if (-not (Test-Path $Bash)) {
    Write-Host ''
    Write-Host 'Preparing the tools that build the game (once: about 1 GB, a few minutes)'
    New-Item -ItemType Directory -Force $ToolDir | Out-Null
    $sfx = Join-Path $ToolDir "msys2-base-$MsysRelease.sfx.exe"
    if (-not (Test-Path $sfx) -or (Get-FileHash $sfx -Algorithm SHA256).Hash -ne $MsysSha256) {
        Step "Downloading MSYS2 ($MsysUrl)"
        $curl = Get-Command curl.exe -ErrorAction SilentlyContinue
        try {
            if ($curl) {
                & $curl.Source -L --fail --retry 3 --progress-bar -o $sfx $MsysUrl
                if ($LASTEXITCODE -ne 0) { throw "curl exited with $LASTEXITCODE" }
            } else {
                [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
                Invoke-WebRequest -UseBasicParsing -Uri $MsysUrl -OutFile $sfx
            }
        } catch {
            Fail "The download failed ($_). Check the internet connection, then run the setup again."
        }
        if ((Get-FileHash $sfx -Algorithm SHA256).Hash -ne $MsysSha256) {
            Remove-Item $sfx
            Fail 'The downloaded MSYS2 is not the expected file (its SHA-256 differs). Run the setup again.'
        }
    }
    Step 'Unpacking MSYS2'
    $unpack = Start-Process -FilePath $sfx -ArgumentList '-y', "-o`"$ToolDir`"" -Wait -PassThru -WindowStyle Hidden
    if ($unpack.ExitCode -ne 0 -or -not (Test-Path $Bash)) { Fail "Unpacking MSYS2 failed (exit code $($unpack.ExitCode))." }
    New-Item -ItemType File -Force $unpacked | Out-Null
}

# (a run that was stopped, its window closed, can leave pacman's lock behind)
$lock = Join-Path $Msys 'var\lib\pacman\db.lck'
function Remove-Lock { if (Test-Path $lock) { Remove-Item $lock } }
Remove-Lock

# Only the repositories the build uses: clang64 and msys (MSYS2's own tools). The others (clangarm64, mingw64,
# ucrt64, ...) would only be downloaded for nothing.
$conf = Join-Path $Msys 'etc\pacman.conf'
$text = [IO.File]::ReadAllText($conf)
$trimmed = $text -replace '(?m)^\[(clangarm64|clang32|mingw32|mingw64|ucrt64)\]\r?\nInclude = [^\r\n]*\r?\n', ''
if ($trimmed -ne $text) { [IO.File]::WriteAllText($conf, $trimmed, (New-Object Text.UTF8Encoding $false)) }

# The keys pacman checks the packages with, made by keyring.sh (not by MSYS2's first start: see there), before the
# first start and after each update (an update can bring new keys)
function Update-Keyring {
    # (run from its folder, not by its path: MSYS2's programs take an ' in an argument without spaces, C:/Users/O'Neil/...,
    # as a quote)
    Push-Location -LiteralPath $PSScriptRoot
    try { & $Bash --noprofile --norc ./keyring.sh | Out-Host } finally { Pop-Location }
    if ($LASTEXITCODE -ne 0) { Fail 'Preparing the keys that check the downloads failed.' }
}
if (-not (Test-Path (Join-Path $Msys 'etc\pacman.d\gnupg\pubring.kbx'))) { Update-Keyring }
$ring = Join-Path $Msys 'etc\pacman.d\gnupg\pubring.gpg'  # (made by an older keyring.sh: "Public keyring not found", see there)
if (-not (Test-Path $ring)) { New-Item -ItemType File $ring | Out-Null }

# The first update, after the unpacking (until it succeeds once)
if (-not (Test-Path $updated)) {
    Step 'Updating MSYS2'
    Set-Pending
    # (the first update may update pacman and MSYS2's core, and stop: the second one does the rest)
    Invoke-Msys 'pacman -Syuu --noconfirm' | Out-Null
    Update-Keyring
    $status = Invoke-Msys 'pacman -Syuu --noconfirm'
    Clear-Pending  # (it came to its end, well or not: nothing was stopped in the middle)
    if ($status -ne 0) { Fail 'Updating MSYS2 failed. Check the internet connection, then run the setup again.' }
    Update-Keyring
    New-Item -ItemType File $updated | Out-Null
    Get-ChildItem $ToolDir -Filter 'msys2-base-*.sfx.exe' | Remove-Item
}

# The packages pacman was stopped in the middle of: it makes a package's record (var\lib\pacman\local\<name>-<version>) before
# its files, and completes it (desc, files) after them. An incomplete record counts as installed for pacman -T, and makes
# pacman's other commands fail: it is removed, and the package installed again over the files that are there.
function Get-UnfinishedRecords {
    return @(Get-ChildItem -Directory (Join-Path $Msys 'var\lib\pacman\local') | Where-Object {
        $desc = Join-Path $_.FullName 'desc'
        -not ((Test-Path $desc) -and (Test-Path (Join-Path $_.FullName 'files')) -and
              [IO.File]::ReadAllText($desc) -match '(?m)^%NAME%\r?$')
    })
}
function Remove-UnfinishedRecords {
    $records = Get-UnfinishedRecords
    if (-not $records) { return }
    Set-Pending @($records | ForEach-Object { $_.Name -replace '-[^-]+-[^-]+$', '' })  # (noted first, then removed)
    $records | ForEach-Object { Remove-Item -Recurse -Force $_.FullName }
}
Remove-UnfinishedRecords

# The packages: installed when missing (pacman -T prints the missing ones; offline once everything is there), or when the last
# run was stopped before the end
function Get-MissingPackages { return @(& (Join-Path $Msys 'usr\bin\pacman.exe') -T @Packages) }
$missing = Get-MissingPackages
if ($missing -or (Test-Path $Pending)) {
    if (Test-Path $Pending) { Step 'The last setup did not finish installing the tools: finishing that' }
    if ($missing) { Step "Installing: $($missing -join ', ')" }
    # (more than once: an update of MSYS2's own core ends pacman before the packages asked for, and a damaged download is
    # removed by the run that finds it)
    $done = $false
    for ($try = 1; $try -le 3 -and -not $done; $try++) {
        Set-Pending
        Remove-Lock
        $status = Invoke-Msys "pacman -Syu --needed --noconfirm --overwrite '*' $($Packages -join ' ')"
        # (those of the note; one that MSYS2 no longer has is left out)
        $again = @(Get-Pending)
        if ($status -eq 0 -and $again) {
            Remove-Lock
            $status = Invoke-Msys ("again=`$(pacman -Slq | grep -Fx $(($again | ForEach-Object { "-e $_" }) -join ' ') | sort -u); " +
                                   "test `${#again} = 0 || pacman -S --needed --noconfirm --asdeps --overwrite '*' `$again")
        }
        Remove-UnfinishedRecords
        $done = $status -eq 0 -and -not (Get-MissingPackages) -and -not (@(Get-Pending) | Where-Object { $again -notcontains $_ })
    }
    if (-not $done) {
        Fail 'Installing the tools failed. Check the internet connection, then run the setup again.'
    }
    # (--asdeps is for the libraries: the packages asked for stay marked as such)
    Invoke-Msys "pacman -D --quiet --asexplicit $($Packages -join ' ')" | Out-Null
    Update-Keyring
    Clear-Pending
}

# The files the packages hold as hard links to another of their files (pacman unpacks them as links): the clang package's
# clang.exe, clang-cpp.exe and the two x86_64-w64-mingw32-clang*.exe are links to clang++.exe (clang picks C, C++ or the
# preprocessor by its own file name, so a copy works the same), lld's lld.exe to ld.exe, and a few tools'. A drive that is
# not NTFS (exFAT or FAT32: an external drive, a USB stick) cannot hold hard links: pacman says "Can't create" for them
# and goes on without them, so clang.exe is missing (GitHub issues #126, #88). The ones missing are copied from their
# target. (The packages' other hard links are manual pages and time zones, which the build does not use.)
$LinkedFiles = [ordered]@{
    'clang.exe' = 'clang++.exe'; 'clang-cpp.exe' = 'clang++.exe'
    'x86_64-w64-mingw32-clang.exe' = 'clang++.exe'; 'x86_64-w64-mingw32-clang++.exe' = 'clang++.exe'
    'lld.exe' = 'ld.exe'; 'llvm-cov.exe' = 'gcov.exe'; 'unzip.exe' = 'bsdunzip.exe'
    'libdeflate-gzip.exe' = 'libdeflate-gunzip.exe'
}
function Repair-LinkedFiles {
    $bin = Join-Path $Msys 'clang64\bin'
    $copied = @()
    foreach ($name in $LinkedFiles.Keys) {
        $file = Join-Path $bin $name
        $target = Join-Path $bin $LinkedFiles[$name]
        if (-not (Test-Path $file) -and (Test-Path $target)) {
            try {
                Copy-Item $target $file
                $copied += $name
            } catch { Step "Could not copy $($LinkedFiles[$name]) to $name ($_)" }
        }
    }
    if ($copied) { Step "Copied $($copied -join ', ') (the package has them as hard links, which this drive cannot hold)" }
}

# The file system of the drive the tools are on ("NTFS", "exFAT", "FAT32", ...; "" when it cannot be known: a network
# folder)
function Get-DriveFormat {
    try { return ([IO.DriveInfo]::new([IO.Path]::GetPathRoot($ToolDir))).DriveFormat } catch { return '' }
}
$driveFormat = Get-DriveFormat
$notNtfs = $driveFormat -and $driveFormat -ne 'NTFS'
if ($notNtfs) {
    Step ("Note: $ToolDir is on a $driveFormat drive, not NTFS: exFAT and FAT32 cannot hold hard links, so the files " +
          "MSYS2's packages have as hard links are copied instead (an NTFS drive avoids this)")
}
Repair-LinkedFiles

# The compilers themselves: the clang package can be installed with clang.exe missing (an antivirus that removed
# it, an unpacking stopped halfway, a drive without hard links: above), and pacman -T then says nothing is missing;
# CMake finds clang++ but not the C compiler (GitHub issue #88). The package is installed again (without --needed)
# when clang++.exe itself is missing, or clang.exe could not be copied from it.
$compilers = @('clang.exe', 'clang++.exe') | ForEach-Object { Join-Path $Msys "clang64\bin\$_" }
if ($compilers | Where-Object { -not (Test-Path $_) }) {
    Step 'Installing the compiler again (clang.exe or clang++.exe is missing)'
    Set-Pending 'mingw-w64-clang-x86_64-clang'
    $status = Invoke-Msys "pacman -S --noconfirm --overwrite '*' mingw-w64-clang-x86_64-clang"
    if ($status -eq 0) { Clear-Pending }
    if ($status -ne 0) {
        Fail 'Installing the compiler failed. Check the internet connection, then run the setup again.'
    }
    Repair-LinkedFiles
    $lost = $compilers | Where-Object { -not (Test-Path $_) }
    if ($lost) {
        $drive = ''
        if ($notNtfs) {
            $drive = " The folder is on a $driveFormat drive: if this keeps happening, move the game's folder to an NTFS " +
                     'drive (the one Windows is on is NTFS).'
        }
        Fail ("$($lost -join ', ') is still missing after installing it again. An antivirus (Windows Security too) " +
              "may be removing it: look in its protection history, allow the file (or exclude the folder $ToolDir), " +
              "then run the setup again.$drive")
    }
}

# The libraries every program is linked with (the C runtime, its headers, libc++, ...): their packages can be installed
# with files missing (an antivirus that removed one, an update or an unpacking stopped halfway), and pacman -T then says
# nothing is missing: CMake's first test program does not link ("lld: error: unable to find library -lmsvcrt", GitHub
# issue #140). pacman -Qk counts each package's missing files; a package that misses one (or is not installed) is
# installed again (without --needed). (None of these packages holds a hard link: on any drive, all their files can be
# there.)
$Runtime = @('crt', 'headers', 'winpthreads', 'libc++', 'libunwind', 'compiler-rt') | ForEach-Object { "mingw-w64-clang-x86_64-$_" }
function Get-DamagedRuntime {
    $pacman = Join-Path $Msys 'usr\bin\pacman.exe'
    # (pacman's warnings go to stderr, which PowerShell 5 turns into errors that stop the script unless the preference
    # is relaxed here; LC_ALL=C: its summary lines in English, "<package>: <n> total files, <m> missing files")
    $ErrorActionPreference = 'Continue'
    $lcAll = $env:LC_ALL
    $env:LC_ALL = 'C'
    try {
        $absent = @(& $pacman -T @Runtime 2>$null)
        $report = @(& $pacman -Qk @Runtime 2>$null) -join "`n"
    } finally { $env:LC_ALL = $lcAll }
    return @($Runtime | Where-Object {
        $m = [regex]::Match($report, '(?m)^' + [regex]::Escape($_) + ': \d+ total files?, (\d+) missing files?')
        ($absent -contains $_) -or ($m.Success -and [int]$m.Groups[1].Value -gt 0)
    })
}
$damaged = Get-DamagedRuntime
if ($damaged) {
    Step "Installing again: $($damaged -join ', ') (some of their files are missing)"
    Set-Pending $damaged
    $status = Invoke-Msys "pacman -S --noconfirm --overwrite '*' $($damaged -join ' ')"
    if ($status -eq 0) { Clear-Pending }
    if ($status -ne 0) {
        Fail 'Installing the libraries failed. Check the internet connection, then run the setup again.'
    }
    $damaged = Get-DamagedRuntime
    if ($damaged) {
        Fail ("Files of $($damaged -join ', ') are still missing after installing them again. An antivirus (Windows " +
              "Security too) may be removing them: look in its protection history, allow the files (or exclude the " +
              "folder $ToolDir), then run the setup again. If it keeps failing, delete the folder $ToolDir and run the " +
              'setup again (it downloads the tools afresh).')
    }
}

# The certificates CLANG64's programs check HTTPS with (CMake downloading GLFW, Python's update check): its
# ca-certificates package makes them with CLANG64's p11-kit, which breaks in a folder with a space in its path (it
# runs its trust tool by a path cut at the space) and leaves the files empty: "error adding trust anchors" at the
# build's first download (GitHub issues #79, #69, #63). MSYS2's own p11-kit has no such problem: the files are made
# with it when they are missing or empty (also repairing a setup made before this check).
$ssl = Join-Path $Msys 'clang64\etc\ssl'
$bundles = @((Join-Path $ssl 'cert.pem'), (Join-Path $ssl 'certs\ca-bundle.crt'),
             (Join-Path $Msys 'clang64\etc\pki\ca-trust\extracted\pem\tls-ca-bundle.pem'))
if ($bundles | Where-Object { -not (Test-Path $_) -or (Get-Item $_).Length -lt 1024 }) {
    Step 'Preparing the certificates for the downloads'
    $out = '/clang64/etc/pki/ca-trust/extracted'
    $cmd = "mkdir -p $out/pem $out/openssl /clang64/etc/ssl/certs && " +
           "/usr/bin/p11-kit extract --format=pem-bundle --filter=ca-anchors --overwrite --comment --purpose server-auth $out/pem/tls-ca-bundle.pem && " +
           "/usr/bin/p11-kit extract --format=openssl-bundle --filter=certificates --overwrite --comment $out/openssl/ca-bundle.trust.crt && " +
           "cp -f $out/pem/tls-ca-bundle.pem /clang64/etc/ssl/certs/ca-bundle.crt && " +
           "cp -f $out/pem/tls-ca-bundle.pem /clang64/etc/ssl/cert.pem && " +
           "cp -f $out/openssl/ca-bundle.trust.crt /clang64/etc/ssl/certs/ca-bundle.trust.crt"
    Invoke-Msys $cmd | Out-Null
    if ($bundles | Where-Object { -not (Test-Path $_) -or (Get-Item $_).Length -lt 1024 }) {
        # (MSYS2's own bundle, which pacman downloads with, as the last resort)
        $own = Join-Path $Msys 'usr\ssl\certs\ca-bundle.crt'
        if ((Test-Path $own) -and (Get-Item $own).Length -ge 1024) {
            foreach ($b in $bundles) {
                New-Item -ItemType Directory -Force (Split-Path -Parent $b) | Out-Null
                Copy-Item -Force $own $b
            }
        } else {
            Fail 'The certificates for the downloads could not be made. Delete the .toolchain folder, then run the setup again.'
        }
    }
}

# DXC for the Direct3D 12 renderer's shaders: a fixed release, unpacked into .toolchain\dxc (its version in dxc\release.txt). Not
# fatal: without it the game builds without that renderer (Vulkan and OpenGL as before), and the next setup tries again.
$DxcDir = Join-Path $ToolDir 'dxc'
$DxcStamp = Join-Path $DxcDir 'release.txt'
if (-not (Test-Path $DxcStamp) -or (Get-Content $DxcStamp -Raw).Trim() -ne $DxcRelease) {
    Step "Downloading DXC $DxcRelease (the Direct3D 12 renderer's shader compiler)"
    $zip = Join-Path $ToolDir "dxc-$DxcRelease.zip"
    try {
        $curl = Get-Command curl.exe -ErrorAction SilentlyContinue
        if ($curl) {
            & $curl.Source -L --fail --retry 3 --silent --show-error -o $zip $DxcUrl
            if ($LASTEXITCODE -ne 0) { throw "curl exited with $LASTEXITCODE" }
        } else {
            [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
            Invoke-WebRequest -UseBasicParsing -Uri $DxcUrl -OutFile $zip
        }
        if ((Get-FileHash $zip -Algorithm SHA256).Hash -ne $DxcSha256) { throw 'its SHA-256 differs from the expected one' }
        if (Test-Path $DxcDir) { Remove-Item -Recurse -Force $DxcDir }
        Expand-Archive -Path $zip -DestinationPath $DxcDir -Force
        Set-Content -Path $DxcStamp -Value $DxcRelease -Encoding ascii
    } catch {
        Write-Host "  WARNING  DXC could not be downloaded ($_): the game builds without the Direct3D 12 renderer." -ForegroundColor Yellow
    } finally {
        if (Test-Path $zip) { Remove-Item -Force $zip }
    }
}

# This script came to its end: tools/setup.py runs it itself when an update brought a newer one (new packages, say)
Set-Content -Path (Join-Path $ToolDir 'toolchain-done.txt') -Value (Get-FileHash $PSCommandPath -Algorithm SHA256).Hash -Encoding ascii
exit 0
