# Hidden test runs of ATV Offroad Fury's tracks through the real menus, some at a time; one picture sheet per track (recomp\run_<track>\).
param([string[]]$Tracks, [int]$Together = 4, [int]$Seconds = 110, [int]$From = 3500, [int]$Every = 120, [string]$Env = '', [switch]$Wait,
    [string]$Log = '\[g1\]|unknown op|fatal|not found|bad ')
$root = Split-Path $PSScriptRoot
$iso = 'ATV_G1ISO=C:\re-work\ATV Offroad Fury\disc\ATV Offroad Fury (USA) (v3.01).iso'
foreach ($g in $Tracks | Group-Object { if ($_ -match '^nat') { 'nat' } elseif ($_ -match '^sx') { 'sx' } elseif ($_ -match '^free') { 'free' } elseif ($_ -match '^env(43|46|49|53|56)') { 'lend' } else { 'send' } }) {
    $rights = @{ nat = 0; sx = 2; send = 4; lend = 5; free = 0 }[$g.Name]
    $in = @('2260-2264:cross', '2500-2504:cross')
    if ($g.Name -eq 'free') { $in += '2600-2604:down' }
    $in += '2700-2704:cross'
    for ($k = 0; $k -lt $rights; $k++) { $in += "$(2800 + 50 * $k)-$(2804 + 50 * $k):right" }
    # -Wait: let the cameras before the race run; otherwise cross skips them
    $in += if ($Wait) { '3150-3154:cross', '3400-3404:cross', '5200-20000:cross' } else { '3150-3154:cross', '3350-3354:cross', '3550-3554:cross', '3750-3754:cross', '3900-3904:cross', '4050-4054:cross', '4250-20000:cross' }
    for ($k = 0; $k -lt $g.Count; $k += $Together) {
        $v = @($g.Group | Select-Object -Skip $k -First $Together | ForEach-Object { "$_|$iso;ATV_G1FIRST=$_;$Env" })
        Push-Location
        & "$PSScriptRoot\partest.ps1" -Variants $v -Inputs $in -Seconds $Seconds -From $From -Every $Every
        Pop-Location
    }
}
foreach ($t in $Tracks) { "== $t"; Select-String "$root\recomp\run_$t\atv.log" -Pattern $Log | ForEach-Object Line | Where-Object { $_ -notmatch ' 0 unknown|tracks are in the menus' } | Select-Object -Unique -First 12 }
