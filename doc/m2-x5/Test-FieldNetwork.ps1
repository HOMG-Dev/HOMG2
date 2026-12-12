param([string]$EngineRoot='F:/Program Files/Epic Games/UE_5.8', [int]$Port=17989, [ValidateSet('L_M2_Field','L_M2_Field_Basin')][string]$Map='L_M2_Field')
$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/../../game").Path
$exe="$EngineRoot/Engine/Binaries/Win64/UnrealEditor-Cmd.exe"
$dir="$root/Saved/FieldNet-$(Get-Date -Format yyyyMMdd-HHmmss)"
New-Item -ItemType Directory $dir | Out-Null
Write-Host "Logs: $dir"
$processes=@()
function Launch($name,$options) {
    $arguments="`"$root/HOMG2.uproject`" $options -unattended -nullrhi -nosound -nop4 -nosplash -NoSteam -abslog=`"$dir/$name.log`""
    Start-Process -WindowStyle Hidden -PassThru -FilePath $exe -ArgumentList $arguments
}
function Read-Log($name) {
    if(Test-Path "$dir/$name.log"){ return [string](Get-Content -Raw "$dir/$name.log") }
    return ''
}
try {
    $processes+=Launch server "/Game/Maps/M2/${Map}?M2SingleRound -server -port=$Port -MULTIHOME=127.0.0.1"
    $deadline=(Get-Date).AddSeconds(180)
    while((Read-Log server) -notmatch 'M2 single-round started') {
        if($processes[0].HasExited -or (Get-Date) -gt $deadline){throw 'Server failed to start'}
        Start-Sleep 2
    }
    foreach($name in 'A','B') { $processes+=Launch $name "127.0.0.1:$Port -game -FieldNetSmoke" }
    $deadline=(Get-Date).AddSeconds(240)
    do {
        Start-Sleep 3
        $clients=@((Read-Log A),(Read-Log B))
        if(($processes | Where-Object HasExited) -or (Get-Date) -gt $deadline){throw 'Network session interrupted or timed out'}
    } until(($clients | Where-Object {$_ -match 'FieldNet result'}).Count -eq 2)
    $combined=$clients -join "`n"
    if($combined -match 'FieldNet foreign|Fatal error|Assertion failed' -or $combined -notmatch 'vote side=0 before=1 proposal=0' -or $combined -notmatch 'vote side=1 before=1 proposal=2'){throw 'Isolation or single-voter check failed'}
    $rows=foreach($log in $clients){
        $positions=[regex]::Matches($log,'FieldNet sample .*?unit=(.*?) contacts=') | ForEach-Object {$_.Groups[1].Value} | Sort-Object -Unique
        if(@($positions).Count -lt 2){throw 'No movement observed'}
        if($log -notmatch 'FieldNet result (match=\w+ winner=[1-9] reason=[1-9]\d* steps=[1-9]\d* shots=[1-9]\d* speed=2) side=([01]) feed=6 ids=([\w,]+)'){throw 'Incomplete result'}
        [pscustomobject]@{summary=$Matches[1];seat=$Matches[2];ids=$Matches[3].TrimEnd(',').Split(',')}
    }
    if($rows[0].summary -ne $rows[1].summary -or $rows[0].seat -eq $rows[1].seat -or $rows[0].ids.Count -ne 6 -or $rows[1].ids.Count -ne 6 -or ($rows.ids | Sort-Object -Unique).Count -ne 12){throw 'Divergent outcome or overlapping private roster'}
    Write-Host "PASS: $($rows[0].summary); 2 seats, 12 distinct private IDs"
} finally {
    foreach($proc in $processes){if(!$proc.HasExited){Stop-Process -InputObject $proc}}
}
