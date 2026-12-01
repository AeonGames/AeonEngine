[CmdletBinding(DefaultParameterSetName = 'Cleanup')]
param(
    [Parameter(Mandatory, ParameterSetName = 'Collect')][string]$VcpkgInstallLog,
    [Parameter(Mandatory, ParameterSetName = 'Cleanup')][string]$ActiveAbis,
    [Parameter(ParameterSetName = 'Cleanup')][switch]$Apply
)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false

if ($PSCmdlet.ParameterSetName -eq 'Collect') {
    $log = Get-Content -LiteralPath $VcpkgInstallLog -Raw
    $packageSpec = '(?<port>[a-z0-9-]+)(?:\[[^\r\n\]]+\])?:(?<triplet>[a-z0-9-]+)@\S+'
    $installs = [regex]::Matches($log, "(?m)^Installing (?<index>\d+)/(?<total>\d+) $packageSpec\.\.\.[ \t]*\r?$")
    $abiLines = [regex]::Matches($log, "(?m)^$packageSpec package ABI: (?<abi>[0-9a-f]{64})[ \t]*\r?$")
    if ($log -notmatch '(?m)^All requested installations completed successfully in:' -or
        $installs.Count -eq 0 -or $installs.Count -ne $abiLines.Count) {
        throw 'vcpkg did not report a complete successful installation with cache ABIs.'
    }

    $abis = @{}
    foreach ($line in $abiLines) {
        $name = '{0}_{1}' -f $line.Groups['port'].Value, $line.Groups['triplet'].Value
        $abis.Add($name, $line.Groups['abi'].Value)
    }
    $seen = [System.Collections.Generic.HashSet[string]]::new()
    for ($i = 0; $i -lt $installs.Count; $i++) {
        $fields = $installs[$i].Groups
        $name = '{0}_{1}' -f $fields['port'].Value, $fields['triplet'].Value
        if ([int]$fields['index'].Value -ne ($i + 1) -or [int]$fields['total'].Value -ne $installs.Count -or
            -not $abis.ContainsKey($name) -or -not $seen.Add($name)) {
            throw "vcpkg did not report a complete set of cache ABIs: unexpected install record for $name."
        }
    }
    $abis | ConvertTo-Json -Compress
    return
}

$active = ConvertFrom-Json -InputObject $ActiveAbis -AsHashtable
if ($active -isnot [System.Collections.IDictionary] -or $active.Count -eq 0) {
    throw 'The Windows build did not provide active cache ABIs.'
}
foreach ($key in $active.Keys) {
    if ($key -cnotmatch '^[a-z0-9-]+_[a-z0-9-]+$' -or
        $active[$key] -isnot [string] -or $active[$key] -cnotmatch '^[0-9a-f]{64}$') {
        throw 'The Windows build provided an invalid cache ABI.'
    }
}

function Invoke-PackageApi {
    $result = & gh api @args
    if ($LASTEXITCODE -ne 0) {
        throw "GitHub Packages request failed: gh api $($args -join ' ')"
    }
    $result
}

# Deliberate allowlist from the manual cleanup: shared AeonGUI families are
# excluded even when their GitHub Packages link points to AeonEngine.
$ports = @(
    'aeongui', 'dbus', 'double-conversion', 'liblzma', 'libogg', 'libpq',
    'libvorbis', 'lz4', 'md4c', 'openssl', 'portaudio', 'protobuf', 'qtbase',
    'qttools', 'sqlite3', 'utf8-range', 'zstd'
)
$feed = 'orgs/AeonGames/packages/nuget'
$cutoff = [DateTimeOffset]::UtcNow.AddDays(-90)
$candidates = @(
    foreach ($port in $ports) {
        $name = "${port}_x64-windows"
        $endpoint = "$feed/$name"
        $repository = Invoke-PackageApi "$endpoint" --jq '.repository.full_name'
        if ($repository -cne 'AeonGames/AeonEngine') {
            throw "Refusing to prune $name because it is not linked to AeonEngine."
        }
        $pages = Invoke-PackageApi --paginate --slurp "$endpoint/versions?state=active&per_page=100"
        $versions = @(
            foreach ($page in (ConvertFrom-Json -InputObject ($pages -join "`n") -NoEnumerate)) {
                $page
            }
        )
        $ordered = @($versions | Sort-Object -Property @{ Expression = { [DateTimeOffset]$_.created_at }; Descending = $true },
            @{ Expression = { [long]$_.id }; Descending = $true })
        foreach ($version in ($ordered | Select-Object -Skip 3)) {
            if ($version.name -cnotmatch '-vcpkg(?<abi>[0-9a-f]{64})$' -or $Matches.abi -ceq $active[$name]) {
                continue
            }
            if ([DateTimeOffset]$version.created_at -lt $cutoff -and [DateTimeOffset]$version.updated_at -lt $cutoff) {
                if ($version.id -notmatch '^[1-9][0-9]*$') {
                    throw "GitHub Packages returned an invalid version ID for $name."
                }
                [pscustomobject]@{ Package = $name; Version = $version; Endpoint = "$endpoint/versions/$($version.id)" }
            }
        }
    }
)

$batch = @($candidates | Sort-Object -Property @{ Expression = { [DateTimeOffset]$_.Version.created_at } }, Package |
    Select-Object -First 25)
$mode = if ($Apply) { 'Delete' } else { 'Dry run' }
$summary = "NuGet cache cleanup ($mode): $($candidates.Count) eligible before $($cutoff.ToString('yyyy-MM-dd')) UTC; $($batch.Count) in this batch (maximum 25)."
Write-Output $summary
if ($env:GITHUB_STEP_SUMMARY) {
    Add-Content -LiteralPath $env:GITHUB_STEP_SUMMARY -Value "### $summary`n"
}
foreach ($candidate in $batch) {
    if ($Apply) {
        Invoke-PackageApi --method DELETE $candidate.Endpoint
        $action = 'Deleted'
        Start-Sleep -Seconds 1
    } else {
        $action = 'Would delete'
    }
    $entry = "$action $($candidate.Package) $($candidate.Version.name) (ID $($candidate.Version.id))"
    Write-Output $entry
    if ($env:GITHUB_STEP_SUMMARY) {
        Add-Content -LiteralPath $env:GITHUB_STEP_SUMMARY -Value "- $entry"
    }
}
