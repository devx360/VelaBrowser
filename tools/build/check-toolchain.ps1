param(
    [string]$WorkRoot = (Join-Path $PSScriptRoot '..\..\toolchain'),
    [string]$Xdk = $env:XEDK,
    [string]$Python = '',
    [switch]$XdkI32Stack,
    [switch]$XdkFrame,
    [switch]$XdkAbi,
    [ValidateSet('O0','O1','O2','O3')][string]$Optimization = 'O1',
    [switch]$FramePointer
)
$ErrorActionPreference = 'Stop'
$WorkRoot = [System.IO.Path]::GetFullPath($WorkRoot)
if (-not $Python) { $Python = (Get-Command python.exe -CommandType Application -ErrorAction Stop).Source }
$projectRoot = Split-Path (Split-Path $PSScriptRoot)
$clang = Join-Path $WorkRoot 'build-msvc-clean\bin\clang.exe'
$readobj = Join-Path $WorkRoot 'build-msvc-clean\bin\llvm-readobj.exe'
$objdump = Join-Path $WorkRoot 'build-msvc-clean\bin\llvm-objdump.exe'
$cc = Join-Path $Xdk 'bin\win32\cl.exe'
$linker = Join-Path $Xdk 'bin\win32\link.exe'
$packager = Join-Path $Xdk 'bin\win32\imagexex.exe'
foreach ($file in @($clang,$readobj,$objdump,$cc,$linker,$packager,$Python)) {
    if (!(Test-Path -LiteralPath $file)) { throw "Tool not ready: $file" }
}
$output = Join-Path $WorkRoot ('probe-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $output | Out-Null
function Invoke-Checked([string]$Tool, [string[]]$ToolArgs, [string]$Log) {
    New-Item -ItemType File -Path (Join-Path $output $Log) -Force | Out-Null
    & $Tool @ToolArgs 2>&1 | Tee-Object -FilePath (Join-Path $output $Log)
    if ($LASTEXITCODE -ne 0) { throw "$Tool failed. See $output\$Log" }
}
$modern = Join-Path $projectRoot 'probes\toolchain\modern.cpp'
$bridge = Join-Path $projectRoot 'probes\toolchain\xdk_bridge.cpp'
# Generic scalar PPC32 first: this deliberately does not advertise VMX128,
# POWER7+, VSX, exceptions, or an existing compatible C++ standard library.
$flags = @('--target=ppc32-xbox360','-mcpu=ppc','-mno-altivec','-mno-vsx',
    '-std=c++14',"-$Optimization",'-fno-exceptions','-fno-rtti','-fno-stack-protector','-fno-optimize-sibling-calls',
    '-fno-unwind-tables','-fno-asynchronous-unwind-tables','-nostdinc',
    '-c',$modern,'-o',"$output\modern.obj")
Invoke-Checked $clang @('--version') 'compiler-version.txt'
if ($XdkI32Stack) { $flags = @('-mllvm','-ppc-xbox-xdk-i32-stack') + $flags }
if ($XdkFrame) { $flags = @('-mllvm','-ppc-xbox-xdk-frame') + $flags }
if ($XdkAbi) {
    $flags = @("--config=$(Join-Path $PSScriptRoot 'xbox360-clang.cfg')",'-mllvm','-verify-machineinstrs') + $flags
}
if ($FramePointer) { $flags = @('-fno-omit-frame-pointer') + $flags }
Invoke-Checked $clang $flags 'modern-compile.log'
$integer = Join-Path $projectRoot 'probes\toolchain\integer_args.cpp'
$integerFlags = $flags | ForEach-Object { if ($_ -eq $modern) { $integer } elseif ($_ -eq "$output\modern.obj") { "$output\integer.obj" } else { $_ } }
Invoke-Checked $clang $integerFlags 'integer-compile.log'
$frames = Join-Path $projectRoot 'probes\toolchain\frames.cpp'
$frameFlags = $flags | ForEach-Object { if ($_ -eq $modern) { $frames } elseif ($_ -eq "$output\modern.obj") { "$output\frames.obj" } else { $_ } }
Invoke-Checked $clang $frameFlags 'frames-compile.log'
Invoke-Checked $objdump @('-d',"$output\frames.obj") 'frames-disassembly.txt'
Invoke-Checked $cc @('/nologo','/c','/O2','/GS-','/Zl','/D_XBOX','/FAs',"/Fa$output\frames-oracle.asm", "/Fo$output\frames-oracle.obj",$frames) 'xdk-frames-compile.log'
$extraObjects = @()
$tlsCompileVerified = $false
if ($XdkAbi) {
    $tlsSource = Join-Path $projectRoot 'probes\toolchain\tls.cpp'
    $tlsFlags = $flags | ForEach-Object { if ($_ -eq $modern) { $tlsSource } elseif ($_ -eq "$output\modern.obj") { "$output\tls.obj" } else { $_ } }
    Invoke-Checked $clang $tlsFlags 'tls-compile.log'
    Invoke-Checked $readobj @('--symbols','--relocations',"$output\tls.obj") 'tls-object.txt'
    if (!(Select-String -LiteralPath "$output\tls-object.txt" -SimpleMatch '__emutls_get_address' -Quiet)) {
        throw 'Emulated TLS helper was not emitted'
    }
    $tlsCompileVerified = $true
    # Compile-only; do not link this object until a platform emutls runtime exists.
    foreach ($unit in @('signatures','varargs','stress','cross_calls')) {
        $source = Join-Path $projectRoot "probes\toolchain\$unit.cpp"
        $unitFlags = $flags | ForEach-Object { if ($_ -eq $modern) { $source } elseif ($_ -eq "$output\modern.obj") { "$output\$unit.obj" } else { $_ } }
        Invoke-Checked $clang $unitFlags "$unit-compile.log"
        Invoke-Checked $objdump @('-d',"$output\$unit.obj") "$unit-disassembly.txt"
        $defines = @()
        if ($unit -eq 'signatures') {
            $defines = @('mixed_i','mixed_f','wide','floats9','tail_i','pair_return','pair_arg','triple_return','triple_arg','byte_args','fp_live','bytes3_return','bytes3_arg','bytes5_return','bytes5_arg','triple_nested','one_return','two_return','four_return','floats14','indirect_call','type_layout','char_signed') | ForEach-Object { "/D$_=xdk_$_" }
        }
        Invoke-Checked $cc (@('/nologo','/c','/O2','/GS-','/Zl','/D_XBOX',"/I$Xdk\include\xbox",'/FAs',"/Fa$output\$unit-oracle.asm", "/Fo$output\$unit-oracle.obj",$source) + $defines) "xdk-$unit-compile.log"
        $extraObjects += "$output\$unit.obj"
        if ($unit -eq 'signatures') { $extraObjects += "$output\$unit-oracle.obj" }
    }
}
Invoke-Checked $clang @('--target=ppc32-xbox360','-c',(Join-Path $projectRoot 'probes\toolchain\relocations.s'),'-o',"$output\relocations.obj") 'relocations-compile.log'
Invoke-Checked $readobj @('--file-headers','--sections','--symbols','--relocations',"$output\modern.obj") 'modern-object.txt'
Invoke-Checked $objdump @('-d',"$output\modern.obj") 'modern-disassembly.txt'
Invoke-Checked $cc @('/nologo','/c','/O2','/GS-','/Zl','/D_XBOX','/FAs',"/Fa$output\bridge.asm", "/Fo$output\bridge.obj",$bridge) 'xdk-compile.log'
Invoke-Checked $cc @('/nologo','/c','/O2','/GS-','/Zl','/D_XBOX','/FAs',"/Fa$output\integer-oracle.asm", "/Fo$output\integer-oracle.obj",$integer) 'xdk-integer-compile.log'
# This is a packaging corpus, not a runnable UI. An image is not ABI proof.
Invoke-Checked $linker (@('/NOLOGO','/XEX:NO','/SUBSYSTEM:XBOX','/ENTRY:main','/OPT:NOREF','/OPT:NOICF',
    '/NODEFAULTLIB','/FIXED','/BASE:0x82000000','/STACK:262144,262144',
    "/MAP:$output\toolchain.map","/OUT:$output\toolchain.exe","$output\modern.obj","$output\integer.obj","$output\frames.obj","$output\relocations.obj","$output\bridge.obj","$Xdk\lib\xbox\libcMT.lib") + $extraObjects) 'link.log'
Invoke-Checked (Join-Path $Xdk 'bin\win32\dumpbin.exe') @('/headers',"$output\toolchain.exe") 'image-headers.txt'
Invoke-Checked $packager @("/out:$output\toolchain.xex","$output\toolchain.exe") 'imagexex.log'
& $Python (Join-Path $PSScriptRoot 'audit-toolchain-image.py') $output 2>&1 | Tee-Object -FilePath "$output\static-audit.log"
$auditExit = $LASTEXITCODE
& $Python (Join-Path $PSScriptRoot 'audit-frame-image.py') $output 2>&1 | Tee-Object -FilePath "$output\frame-audit.log"
$frameAuditExit = $LASTEXITCODE
$abiModelExit = $null
if ($XdkAbi) {
    & $Python (Join-Path $PSScriptRoot 'audit-abi-model.py') $output 2>&1 | Tee-Object -FilePath "$output\abi-model.log"
    $abiModelExit = $LASTEXITCODE
}
[ordered]@{
    status='compile-link-package-only'; runtime='not-executed'; abi='not-validated';
    staticAuditExit=$auditExit;
    frameAuditExit=$frameAuditExit;
    abiModelExit=$abiModelExit;
    experimentalI32Stack=[bool]$XdkI32Stack;
    experimentalFrame=[bool]$XdkFrame;
    experimentalAbi=[bool]$XdkAbi;
    effectiveFrame=([bool]$XdkFrame -or [bool]$XdkAbi);
    emulatedTlsCompileVerified=$tlsCompileVerified;
    optimization=$Optimization; framePointer=[bool]$FramePointer;
    compilerSha256=(Get-FileHash -LiteralPath $clang -Algorithm SHA256).Hash;
    output=$output; target='ppc32-xbox360'; standard='c++14';
    artifacts=@(Get-ChildItem $output -File | Get-FileHash -Algorithm SHA256 | Select-Object Path,Hash)
} | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath "$output\result.json"
Write-Output "Output: $output (no deployment; runtime and ABI not validated)"
if ($auditExit -ne 0) { throw "Static image audit failed; do not deploy: $output\static-audit.json" }
if ($frameAuditExit -ne 0) { throw "Static frame audit failed; inspect $output\frame-audit.json" }
if ($null -ne $abiModelExit -and $abiModelExit -ne 0) { throw "ABI model failed; inspect $output\abi-model.json" }
