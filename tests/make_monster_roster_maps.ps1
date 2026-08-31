param(
    [Parameter(Mandatory = $true)]
    [string]$InputMap,
    [Parameter(Mandatory = $true)]
    [string]$OutputDirectory,
    [string]$CycleConfig
)

$ErrorActionPreference = "Stop"
$roster = @(
    "monster_berserk",
    "monster_gladiator",
    "monster_gunner",
    "monster_infantry",
    "monster_soldier_light",
    "monster_soldier",
    "monster_soldier_ss",
    "monster_tank",
    "monster_tank_commander",
    "monster_medic",
    "monster_flipper",
    "monster_chick",
    "monster_parasite",
    "monster_flyer",
    "monster_brain",
    "monster_floater",
    "monster_hover",
    "monster_mutant",
    "monster_supertank",
    "monster_boss2",
    "monster_jorg",
    "monster_makron"
)

$source = [IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $InputMap))
$entityOffset = [BitConverter]::ToInt32($source, 8)
$entityLength = [BitConverter]::ToInt32($source, 12)
$entityText = [Text.Encoding]::ASCII.GetString(
    $source, $entityOffset, $entityLength
)
$blocks = [regex]::Matches($entityText, '(?s)\{.*?\}') |
    ForEach-Object { $_.Value }
$monsterBlocks = @($blocks | Where-Object {
    $_ -match '"classname"\s+"monster_[^"]+"'
})
if ($monsterBlocks.Count -eq 0) {
    throw "The source BSP has no monster entity to use as a placement template."
}
$template = $monsterBlocks[0]
$nonMonsters = @($blocks | Where-Object {
    $_ -notmatch '"classname"\s+"monster_[^"]+"'
})

New-Item -ItemType Directory -Force -Path $OutputDirectory | Out-Null
foreach ($classname in $roster) {
    $replacement = [regex]::Replace(
        $template,
        '"classname"\s+"monster_[^"]+"',
        '"classname" "' + $classname + '"',
        1
    )
    $newEntityText = (($nonMonsters + $replacement) -join "`r`n") + "`r`n`0"
    $entityBytes = [Text.Encoding]::ASCII.GetBytes($newEntityText)
    $newOffset = $source.Length
    $output = New-Object byte[] ($source.Length + $entityBytes.Length)
    [Array]::Copy($source, 0, $output, 0, $source.Length)
    [Array]::Copy($entityBytes, 0, $output, $newOffset, $entityBytes.Length)
    [Array]::Copy([BitConverter]::GetBytes($newOffset), 0, $output, 8, 4)
    [Array]::Copy([BitConverter]::GetBytes($entityBytes.Length), 0, $output, 12, 4)
    $shortName = $classname -replace '^monster_', ''
    $path = Join-Path $OutputDirectory ("roster_" + $shortName + ".bsp")
    [IO.File]::WriteAllBytes($path, $output)
}

if ($CycleConfig) {
    $commands = [Collections.Generic.List[string]]::new()
    $commands.Add("set purge_monster_debug 1")
    foreach ($classname in $roster) {
        $shortName = $classname -replace '^monster_', ''
        $commands.Add("gamemap roster-tests/roster_" + $shortName)
        1..20 | ForEach-Object { $commands.Add("wait") }
    }
    $commands.Add("quit")
    [IO.File]::WriteAllLines($CycleConfig, $commands)
}

Get-ChildItem -LiteralPath $OutputDirectory -Filter "roster_*.bsp" |
    Sort-Object Name |
    Select-Object Name, Length
