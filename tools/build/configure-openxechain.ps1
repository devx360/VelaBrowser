param(
    [string]$WorkRoot = (Join-Path $PSScriptRoot '..\..\toolchain'),
    [string]$VisualStudio = 'C:\Program Files (x86)\Microsoft Visual Studio\2019\Professional',
    [string]$Python = '',
    [switch]$Compile
)
$ErrorActionPreference = 'Stop'
$WorkRoot = [System.IO.Path]::GetFullPath($WorkRoot)
if (-not $Python) { $Python = (Get-Command python.exe -CommandType Application -ErrorAction Stop).Source }
$pin = '890b83f6c8259a8899e182a5f7d9cf39c64131cc'
$source = Join-Path $WorkRoot 'llvm'
$build = Join-Path $WorkRoot 'build-msvc-clean'
$vc = Join-Path $VisualStudio 'VC\Tools\MSVC\14.29.30133'
$cmake = Join-Path $VisualStudio 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
$ninja = Join-Path $VisualStudio 'Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe'
$sdk = Join-Path $WorkRoot 'host-sdk\microsoft.windows.sdk.cpp.10.0.22621.3233\c'
$sdkLib = Join-Path $WorkRoot 'host-sdk\microsoft.windows.sdk.cpp.x64.10.0.22621.3233\c'
$sdkBin = Join-Path $sdk 'bin\10.0.22621.0\x64'
$cc = Join-Path $vc 'bin\Hostx64\x64\cl.exe'
# CMake cache compiler paths must use forward slashes on this bundled version.
$cc = $cc.Replace('\','/')
$ninja = $ninja.Replace('\','/')
$Python = $Python.Replace('\','/')
$rc = (Join-Path $sdkBin 'rc.exe').Replace('\','/')
$mt = (Join-Path $sdkBin 'mt.exe').Replace('\','/')
foreach ($file in @($cmake,$ninja,$Python,$cc,(Join-Path $sdkBin 'rc.exe'),(Join-Path $sdkLib 'ucrt\x64\ucrt.lib'))) {
    if (!(Test-Path -LiteralPath $file)) { throw "Missing local dependency: $file" }
}
$head = & git -C $source rev-parse HEAD
if ($LASTEXITCODE -ne 0 -or $head.Trim() -ne $pin) { throw 'Unexpected LLVM revision.' }
$saved = @{}
foreach ($name in @('PATH','INCLUDE','LIB','LIBPATH')) { $saved[$name] = [Environment]::GetEnvironmentVariable($name,'Process') }
try {
    $env:PATH = "$(Join-Path $vc 'bin\Hostx64\x64');$sdkBin;$(Split-Path $ninja);$env:PATH"
    $env:INCLUDE = "$(Join-Path $vc 'include');$sdk\Include\10.0.22621.0\ucrt;$sdk\Include\10.0.22621.0\shared;$sdk\Include\10.0.22621.0\um;$sdk\Include\10.0.22621.0\winrt"
    $env:LIB = "$vc\lib\x64;$sdkLib\um\x64;$sdkLib\ucrt\x64"
    $env:LIBPATH = "$vc\lib\x64"
    New-Item -ItemType Directory -Force -Path $build | Out-Null
    # A relocated compiler can run without CMake, but its old generated build
    # metadata cannot be reused at a different absolute source/build location.
    $cache = Join-Path $build 'CMakeCache.txt'
    if (Test-Path -LiteralPath $cache) {
        $oldHome = (Select-String -LiteralPath $cache -Pattern '^CMAKE_HOME_DIRECTORY:INTERNAL=(.*)$').Matches.Groups[1].Value
        $oldBuild = (Select-String -LiteralPath $cache -Pattern '^CMAKE_CACHEFILE_DIR:INTERNAL=(.*)$').Matches.Groups[1].Value
        $newHome = [System.IO.Path]::GetFullPath((Join-Path $source 'llvm')).Replace('\','/')
        $newBuild = [System.IO.Path]::GetFullPath($build).Replace('\','/')
        if ($oldHome.Replace('\','/') -ne $newHome -or $oldBuild.Replace('\','/') -ne $newBuild) {
            Write-Output 'Relocated toolchain: resetting generated CMake/Ninja metadata; compiler binaries are retained.'
            foreach ($name in @('CMakeCache.txt','CMakeFiles','build.ninja','.ninja_deps','.ninja_log')) {
                $generated = [System.IO.Path]::GetFullPath((Join-Path $build $name))
                if ([System.IO.Path]::GetDirectoryName($generated) -ne [System.IO.Path]::GetFullPath($build)) {
                    throw 'Generated metadata path escaped the compiler build directory.'
                }
                if (Test-Path -LiteralPath $generated) { Remove-Item -LiteralPath $generated -Recurse -Force }
            }
        }
    }
    & $cmake -S "$source\llvm" -B $build -G Ninja `
        "-DCMAKE_MAKE_PROGRAM=$ninja" "-DCMAKE_C_COMPILER=$cc" "-DCMAKE_CXX_COMPILER=$cc" `
        "-DCMAKE_RC_COMPILER=$rc" "-DCMAKE_MT=$mt" `
        "-DPython3_EXECUTABLE=$Python" '-DCMAKE_BUILD_TYPE=Release' `
        '-DLLVM_ENABLE_PROJECTS=clang' '-DLLVM_TARGETS_TO_BUILD=PowerPC' `
        '-DLLVM_DEFAULT_TARGET_TRIPLE=ppc32-xbox360' '-DLLVM_INCLUDE_TESTS=OFF' `
        '-DLLVM_INCLUDE_BENCHMARKS=OFF' '-DLLVM_INCLUDE_EXAMPLES=OFF' `
        '-DLLVM_ENABLE_ZLIB=OFF' '-DLLVM_ENABLE_ZSTD=OFF' '-DLLVM_ENABLE_LIBXML2=OFF' `
        '-DLLVM_ENABLE_ASSERTIONS=ON' `
        2>&1 | Tee-Object -FilePath "$build\configure.log"
    if ($LASTEXITCODE -ne 0) { throw "CMake failed; inspect $build\configure.log" }
    if ($Compile) {
        & $ninja -C $build clang llvm-readobj llvm-objdump 2>&1 | Tee-Object -FilePath "$build\build.log"
        if ($LASTEXITCODE -ne 0) { throw "Build failed; inspect $build\build.log" }
    }
} finally {
    foreach ($name in $saved.Keys) { [Environment]::SetEnvironmentVariable($name,$saved[$name],'Process') }
}
