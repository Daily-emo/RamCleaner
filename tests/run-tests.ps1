param(
    [string] $Executable
)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false

$compiler = Get-Command cl.exe -CommandType Application -ErrorAction SilentlyContinue
if (!$compiler) {
    throw 'Run this script from a Visual Studio 2022 x64 developer shell.'
}

$project = Split-Path -Parent $PSScriptRoot
$sourceDir = Join-Path $project 'src'
$routineDir = Join-Path $project 'vendor\routine\src'
$outputDir = [IO.Directory]::CreateDirectory((Join-Path $project 'artifacts\tests')).FullName
$tests = @(
    @{ Name = 'engine_test'; Libraries = @('ntdll.lib') }
    @{ Name = 'silent_entry_test'; Libraries = @('advapi32.lib') }
    @{ Name = 'result_popup_test'; Libraries = @() }
)
foreach ($test in $tests) {
    $testName = $test.Name
    $source = Join-Path $PSScriptRoot "$testName.c"
    $object = Join-Path $outputDir "$testName.obj"
    $exe = Join-Path $outputDir "$testName.exe"
    $libraries = $test.Libraries

    & $compiler.Source /nologo /W3 /WX /TC /O2 /MT /DUNICODE /D_UNICODE "/I$sourceDir" "/I$routineDir" "/Fo:$object" "/Fe:$exe" $source /link /WX /SUBSYSTEM:CONSOLE /MACHINE:X64 @libraries
    if ($LASTEXITCODE -ne 0) {
        throw "$testName build failed with exit code $LASTEXITCODE."
    }
    & $exe
    if ($LASTEXITCODE -ne 0) {
        throw "$testName failed with exit code $LASTEXITCODE."
    }
}

if ($Executable) {
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    $principal = [Security.Principal.WindowsPrincipal]::new($identity)
    if ($principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw 'Run the manifest check from a non-elevated shell.'
    }

    $startInfo = [Diagnostics.ProcessStartInfo]::new()
    $startInfo.FileName = (Resolve-Path -LiteralPath $Executable).Path
    $startInfo.UseShellExecute = $false
    try {
        $launched = [Diagnostics.Process]::Start($startInfo)
        $launched.Dispose()
        throw 'Windows launched the executable directly from a non-elevated shell.'
    } catch {
        $cause = $_.Exception.GetBaseException()
        if ($cause -isnot [ComponentModel.Win32Exception] -or $cause.NativeErrorCode -ne 740) {
            throw
        }
        Write-Output 'PASS: Windows denied the direct non-elevated executable launch (ERROR_ELEVATION_REQUIRED, 740).'
    }
}
