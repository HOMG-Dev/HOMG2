param(
    [string]$EngineRoot = 'E:\UE_5.8',
    [string[]]$Seeds = @('318', '527'),
    [ValidateRange(30, 300)][int]$DurationSeconds = 120,
    [ValidateRange(15, 120)][int]$FrameRate = 30,
    [string]$MotionWindows = '',
    [switch]$SkipBuild,
    [switch]$SkipTests,
    [switch]$SkipReplay,
    [switch]$CleanView,
    [ValidateSet('Staging','Photography','Legacy','Shadow','StageShadow','StoriesOnly','MotionOnly')][string]$DirectorMode = 'Staging',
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
$Python = (Get-Command python -ErrorAction Stop).Source
$LogDirectory = Join-Path $RepositoryRoot 'game\Saved\Logs'
$Stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$ReplayLogs = [System.Collections.Generic.List[string]]::new()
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
        '-SnowfordDirectorDebug',
        '-TestExit=Automation Test Queue Empty',
        '-nop4', '-nullrhi', '-unattended', '-nosplash', '-NoSound',
        "-abslog=$DirectorTestLog"
    ) '运行导演自动化测试'

    $TestText = Get-Content -LiteralPath $DirectorTestLog -Raw
    foreach ($TestName in @('DirectorMotion', 'DirectorPacing', 'DirectorEditorial', 'DirectorPIE', 'DirectorPhotography')) {
        if ($TestText -notmatch "Test Completed\. Result=\{Success\} Name=\{$TestName\}") {
            throw "导演自动化测试未报告成功：$TestName。日志：$DirectorTestLog"
        }
    }

    $SupportTestLog = Join-Path $LogDirectory "DirectorAuto-$Stamp-Support.log"
    Invoke-DirectorCommand $Editor @(
        $Project, '-game', '-nullrhi', '-unattended', '-nosound', '-nop4',
        '-CombatTrace', '-CombatSupportTest', "-abslog=$SupportTestLog"
    ) '验证战斗烟雾视线'
    if (-not (Select-String -LiteralPath $SupportTestLog -Pattern 'support_test cases=[1-9]\d* failures=0\b' -Quiet)) {
        throw "烟雾与投掷物测试未通过，详见 $SupportTestLog"
    }
}

if (-not $SkipReplay) {
    foreach ($Seed in $SeedList) {
        $Location = if ($StageLayout) { "-L$StageLayout" } else { '' }
        $ReplayLog = Join-Path $LogDirectory "DirectorAuto-$Stamp$Location-Seed$Seed.log"
        $Arguments = @(
            $Project, '-game', '-RenderOffscreen', '-windowed', '-ForceRes',
            '-ResX=1280', '-ResY=720', '-CombatAutoStart', '-CombatTrace',
            "-CombatSeed=$Seed", '-benchmark', "-fps=$FrameRate",
            "-seconds=$DurationSeconds", '-unattended', '-nosplash', '-NoSound',
            '-SnowfordDirectorTrace', "-abslog=$ReplayLog"
        )
        if ($CleanView) { $Arguments += '-ExecCmds=showhud' }
        else { $Arguments += '-SnowfordDirectorDebug' }
        switch ($DirectorMode) {
            'Photography' { $Arguments += '-SnowfordDirectorV1' }
            'Legacy' { $Arguments += '-SnowfordDirectorLegacy' }
            'Shadow' { $Arguments += '-SnowfordDirectorShadow' }
            'StageShadow' { $Arguments += '-SnowfordStageShadow' }
            'StoriesOnly' { $Arguments += '-SnowfordStageStoriesOnly' }
            'MotionOnly' { $Arguments += '-SnowfordStageMotionOnly' }
        }
        if ($StageLayout) { $Arguments += "-SnowfordStageLayout=$StageLayout" }
        if (-not [string]::IsNullOrWhiteSpace($MotionWindows)) {
            $Arguments += "-SnowfordMotionWindows=$MotionWindows"
        }
        elseif (-not $NoCapture) {
            $Arguments += '-SnowfordDirectorCapture'
        }
        Invoke-DirectorCommand $Editor $Arguments "渲染固定种子 $Seed"
        if (Select-String -LiteralPath $ReplayLog -Pattern 'Fatal error:|Ensure condition failed|LogWindows: Error:' -Quiet) {
            throw "回放出现引擎错误：$ReplayLog"
        }
        if ($StageLayout -and -not (Select-String -LiteralPath $ReplayLog -Pattern "stage_layout pattern=$StageLayout placed=16 total=16" -Quiet)) {
            throw "测试阵型未完全落位：$ReplayLog"
        }
        $ReplayLogs.Add($ReplayLog)
    }
}

if ($ReplayLogs.Count -gt 0) {
    $Analyzer = Join-Path $PSScriptRoot 'analyze_director.py'
    $Check = Join-Path $PSScriptRoot 'check_director.py'
    $EditorialAudit = Join-Path $PSScriptRoot 'editorial_audit.py'
    $EditorialDirectory = Join-Path $RepositoryRoot "game\Saved\Editorial\Audit\$Stamp"
    if ($DirectorMode -in @('Staging','StoriesOnly','MotionOnly','StageShadow')) {
        $Review = @((Join-Path $PSScriptRoot 'staging_audit.py'), '--out', $EditorialDirectory, '--strict')
        if ($DirectorMode -eq 'StageShadow') { $Review += '--shadow' }
        elseif ($MotionWindows) { $Review += '--timeline' }
        Invoke-DirectorCommand $Python ($Review + $ReplayLogs) '检查实拍交接、战果与剪辑证据'
    }
    Invoke-DirectorCommand $Python (@($EditorialAudit, '--out-dir', $EditorialDirectory, '--html') + $ReplayLogs) '生成导演编辑审查报告'
    $AnalysisArguments = @($Analyzer, '--check-motion', '--save')
    if (-not $NoCapture -and [string]::IsNullOrWhiteSpace($MotionWindows)) {
        $AnalysisArguments += '--contact-sheet'
    }
    $AnalysisArguments += $ReplayLogs
    Invoke-DirectorCommand $Python $AnalysisArguments '汇总导演镜头和遮挡数据'
    Invoke-DirectorCommand $Python (@($Check) + $ReplayLogs) '核对投掷物的拍摄连续性'

    if (-not [string]::IsNullOrWhiteSpace($MotionWindows)) {
        $MotionReview = Join-Path $PSScriptRoot 'review_motion.py'
        foreach ($ReplayLog in $ReplayLogs) {
            Invoke-DirectorCommand $Python (@($MotionReview, $ReplayLog)) '生成逐帧动态复看页'
        }
    }
}

Write-Host "`n调试日志保存在 $LogDirectory"
