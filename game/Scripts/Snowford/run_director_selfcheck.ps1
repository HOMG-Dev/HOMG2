param(
    [string]$EngineRoot = 'F:\Program Files\Epic Games\UE_5.8',
    [string[]]$Seeds = @('323'),
    [ValidateRange(30, 300)][int]$DurationSeconds = 45,
    [ValidateRange(15, 120)][int]$FrameRate = 30,
    [string]$MotionWindows = '',
    [switch]$SkipBuild,
    [switch]$SkipTests,
    [switch]$SkipReplay,
    [switch]$CleanView,
    [ValidateRange(0,3)][int]$StageLayout = 0,
    [switch]$NoCapture
)

$ErrorActionPreference = 'Stop'
$env:PYTHONIOENCODING = 'utf-8'
[Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false)
$OutputEncoding = [System.Text.UTF8Encoding]::new($false)

$RepositoryRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$Project = (Resolve-Path (Join-Path $RepositoryRoot 'game\HOMG2.uproject')).Path
Set-Location -LiteralPath $RepositoryRoot
$BuildTool = Join-Path $EngineRoot 'Engine\Build\BatchFiles\Build.bat'
$Editor = Join-Path $EngineRoot 'Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
$LogDirectory = Join-Path $RepositoryRoot 'game\Saved\Logs'
$Stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
if ($NoCapture -and -not [string]::IsNullOrWhiteSpace($MotionWindows)) {
    throw '指定 -MotionWindows 时请去掉 -NoCapture。'
}
$SeedText = $Seeds -join ','
if ($SeedText -notmatch '^\s*\d+(?:\s*[,;]\s*\d+)*\s*$') {
    throw "种子列表格式无效：$SeedText。请使用 318,527 这样的逗号分隔值。"
}
$SeedList = @($SeedText -split '[,;]' | ForEach-Object { [int]$_.Trim() })

if (-not (Test-Path -LiteralPath $BuildTool)) {
    throw "找不到 Unreal Build Tool：$BuildTool"
}
if (-not (Test-Path -LiteralPath $Editor)) {
    throw "找不到 UnrealEditor-Cmd：$Editor"
}

function Invoke-DirectorCommand {
    param(
        [Parameter(Mandatory)][string]$Executable,
        [Parameter(Mandatory)][string[]]$Arguments,
        [Parameter(Mandatory)][string]$Label
    )
    Write-Host "`n[$Label]"
    & $Executable @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$Label 失败，退出码 $LASTEXITCODE"
    }
}

if (-not $SkipBuild) {
    Invoke-DirectorCommand $BuildTool @(
        'HOMG2Editor', 'Win64', 'Development', "-Project=$Project",
        '-WaitMutex', '-NoHotReloadFromIDE', '-NoUBTMakefiles', '-MaxParallelActions=5'
    ) '编译编辑器目标'
}

if (-not $SkipTests) {
    $DirectorTestLog = Join-Path $LogDirectory "DirectorAuto-$Stamp-Tests.log"
    Invoke-DirectorCommand $Editor @(
        $Project,
        '-ExecCmds=Automation RunTests HOMG2.Snowford.Director',
        '-SnowfordDirectorDebug', '-DisablePlugins=UnrealAgentLink',
        '-TestExit=Automation Test Queue Empty',
        '-nop4', '-nullrhi', '-unattended', '-nosplash', '-NoSound',
        "-abslog=$DirectorTestLog"
    ) '运行导演自动化测试'

    $TestText = Get-Content -LiteralPath $DirectorTestLog -Raw
    if (!$TestText.Contains('Result={Success} Name={DirectorPIE}')) {
        throw "观战相机接管检查未通过。日志 $DirectorTestLog"
    }
}

if (-not $SkipReplay) {
    foreach ($Seed in $SeedList) {
        $Location = if ($StageLayout) { "-L$StageLayout" } else { '' }
        $ReplayLog = Join-Path $LogDirectory "DirectorAuto-$Stamp$Location-Seed$Seed.log"
        $Arguments = @(
            $Project, '-game', '-RenderOffscreen', '-windowed', '-ForceRes',
            '-ResX=1280', '-ResY=720', '-CombatAutoStart', '-DisablePlugins=UnrealAgentLink',
            "-CombatSeed=$Seed", '-UseFixedTimeStep', "-fps=$FrameRate",
            "-SnowfordDirectorAudit=$DurationSeconds", '-unattended', '-nosplash', '-NoSound',
            '-SnowfordDirectorTrace', "-abslog=$ReplayLog"
        )
        if ($CleanView) { $Arguments += '-ExecCmds=showhud' }
        else { $Arguments += '-SnowfordDirectorDebug' }
        if ($StageLayout) { $Arguments += "-SnowfordStageLayout=$StageLayout" }
        if (-not [string]::IsNullOrWhiteSpace($MotionWindows)) {
            $Arguments += "-SnowfordMotionWindows=$MotionWindows"
        }

        Invoke-DirectorCommand $Editor $Arguments "渲染固定种子 $Seed"
        if (Select-String -LiteralPath $ReplayLog -Pattern 'Fatal error:|Ensure condition failed|LogWindows: Error:' -Quiet) {
            throw "回放出现引擎错误：$ReplayLog"
        }
        if ($StageLayout -and -not (Select-String -LiteralPath $ReplayLog -Pattern "stage_layout pattern=$StageLayout placed=16 total=16" -Quiet)) {
            throw "测试阵型未完全落位：$ReplayLog"
        }
        if (!(Select-String -LiteralPath $ReplayLog -Pattern 'SnowfordDirector camera .*phase=overview ' -Quiet)) {
            throw "没有收到全景相机记录。日志 $ReplayLog"
        }
        if ($MotionWindows -and !(Select-String -LiteralPath $ReplayLog -Pattern 'SnowfordDirector motion_frame ' -Quiet)) {
            throw "指定时段没有录到画面。日志 $ReplayLog"
        }
        Write-Host "本局日志 $ReplayLog"
    }
}
