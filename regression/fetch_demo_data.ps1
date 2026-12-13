<#
.SYNOPSIS
  Fetch the Quake III Arena demo data (demoq3/pak0.pk3) for the regression gate.

.DESCRIPTION
  Leaves <DataDir>\demoq3\pak0.pk3 (and, when it came from id's installer,
  <DataDir>\demoq3\Q3A_EULA.txt). The data is id Software's, under the Q3A
  demo EULA: personal, non-commercial use only. It is never committed and
  never redistributed. Keep DataDir outside the repository.

  1. The pak alone, from the archive.org copy of the Windows demo.
  2. Fallback: id's Linux demo installer (a makeself script) from the
     archive.org mirror of ftp.idsoftware.com, then the Wayback Machine. The
     installer is checked, its first 5468 bytes (the shell header) skipped,
     and the pak and the EULA are pulled out of the gzip tarball behind it.

  The pak is always checked against its size and SHA-256 and refused on a
  mismatch.

.PARAMETER DataDir
  Where to put the data. Default: $env:QEACP_DEMO_DATA, else C:\Data\q3demo.

.PARAMETER ForceFallback
  Skip the direct pak download (to test the installer path).

.PARAMETER Force
  Download again even if a verified pak is already there.
#>
[CmdletBinding()]
param(
	[string]$DataDir = $(if ($env:QEACP_DEMO_DATA) { $env:QEACP_DEMO_DATA } else { 'C:\Data\q3demo' }),
	[switch]$ForceFallback,
	[switch]$Force
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$PakSize = 46853694
$PakSha256 = 'e77abad2466f45a0a7ea018445528f9b95a0fe7789fa1abc1a7718bbf0754b08'
$PakUrl = 'https://archive.org/download/Q3A-Demo/Quake%203%20Arena%20Demo.zip/Quake%203%20Arena%20Demo%2Fdemoq3%2Fpak0.pk3'

$InstallerSize = 49289300
$InstallerSha256 = '64dee3f69b6e792d1da4fe0ac98fedc7eb1e37ea1027fb609a9fadd06150a4ec'
$InstallerHeader = 5468
$InstallerUrls = @(
	'https://archive.org/download/ftp.idsoftware.com/ftp.idsoftware.com.tar/ftp.idsoftware.com%2Fidstuff%2Fquake3%2Flinux%2Flinuxq3ademo-1.11-6.x86.gz.sh',
	'https://web.archive.org/web/20151206215210id_/ftp://ftp.idsoftware.com/idstuff/quake3/linux/linuxq3ademo-1.11-6.x86.gz.sh'
)

function Test-File([string]$Path, [long]$Size, [string]$Sha256) {
	if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return $false }
	$len = (Get-Item -LiteralPath $Path).Length
	if ($len -ne $Size) {
		Write-Warning "$Path is $len bytes, expected $Size"
		return $false
	}
	$hash = (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()
	if ($hash -ne $Sha256) {
		Write-Warning "$Path has SHA-256 $hash, expected $Sha256"
		return $false
	}
	return $true
}

function Get-Url([string]$Url, [string]$OutFile) {
	Write-Host "  downloading $Url"
	if (Test-Path -LiteralPath $OutFile) { Remove-Item -LiteralPath $OutFile -Force }
	& curl.exe --fail --location --silent --show-error --retry 2 --connect-timeout 30 --output $OutFile $Url
	if ($LASTEXITCODE -ne 0) {
		Write-Warning "download failed (curl exit $LASTEXITCODE)"
		return $false
	}
	return $true
}

$demoDir = Join-Path $DataDir 'demoq3'
$pak = Join-Path $demoDir 'pak0.pk3'
$work = Join-Path $DataDir '.fetch'

if (-not $Force -and (Test-File $pak $PakSize $PakSha256)) {
	Write-Host "verified $pak is already there"
	exit 0
}

New-Item -ItemType Directory -Force -Path $demoDir, $work | Out-Null

try {
	$got = $false

	if (-not $ForceFallback) {
		Write-Host 'trying the direct pak download'
		$tmp = Join-Path $work 'pak0.pk3'
		if ((Get-Url $PakUrl $tmp) -and (Test-File $tmp $PakSize $PakSha256)) {
			Move-Item -LiteralPath $tmp -Destination $pak -Force
			$got = $true
			Write-Host "  ok (no EULA file comes with this copy; the installer path keeps one)"
		}
	}

	if (-not $got) {
		Write-Host "falling back to id's Linux demo installer"
		$installer = Join-Path $work 'linuxq3ademo-1.11-6.x86.gz.sh'
		$ok = $false
		foreach ($url in $InstallerUrls) {
			if ((Get-Url $url $installer) -and (Test-File $installer $InstallerSize $InstallerSha256)) {
				$ok = $true
				break
			}
		}
		if (-not $ok) { throw 'could not download a verified demo installer from any mirror' }

		# skip the makeself shell header; what follows is a gzip tarball
		$payload = Join-Path $work 'payload.tar.gz'
		$in = [System.IO.File]::OpenRead($installer)
		try {
			[void]$in.Seek($InstallerHeader, [System.IO.SeekOrigin]::Begin)
			$magic = New-Object byte[] 2
			[void]$in.Read($magic, 0, 2)
			if ($magic[0] -ne 0x1f -or $magic[1] -ne 0x8b) { throw "no gzip header at offset $InstallerHeader" }
			[void]$in.Seek($InstallerHeader, [System.IO.SeekOrigin]::Begin)
			$out = [System.IO.File]::Create($payload)
			try { $in.CopyTo($out) } finally { $out.Dispose() }
		} finally { $in.Dispose() }

		$extract = Join-Path $work 'extract'
		if (Test-Path -LiteralPath $extract) { Remove-Item -LiteralPath $extract -Recurse -Force }
		New-Item -ItemType Directory -Path $extract | Out-Null
		Push-Location $extract
		try {
			if (Get-Command cmake -ErrorAction SilentlyContinue) {
				& cmake -E tar xf $payload demoq3/pak0.pk3 Help/Q3A_EULA.txt
			} else {
				& tar.exe -xzf $payload demoq3/pak0.pk3 Help/Q3A_EULA.txt
			}
			if ($LASTEXITCODE -ne 0) { throw "extracting $payload failed" }
		} finally { Pop-Location }

		$tmp = Join-Path $extract 'demoq3\pak0.pk3'
		if (-not (Test-File $tmp $PakSize $PakSha256)) { throw 'the pak inside the installer does not verify, refusing it' }
		Move-Item -LiteralPath $tmp -Destination $pak -Force
		Copy-Item -LiteralPath (Join-Path $extract 'Help\Q3A_EULA.txt') -Destination (Join-Path $demoDir 'Q3A_EULA.txt') -Force
		Write-Host '  ok'
	}
} finally {
	if (Test-Path -LiteralPath $work) { Remove-Item -LiteralPath $work -Recurse -Force }
}

if (-not (Test-File $pak $PakSize $PakSha256)) { throw "$pak does not verify" }
Write-Host "demo data ready: $pak"
Write-Host 'Licence: id Software Q3A demo EULA - personal, non-commercial use; never redistribute.'
