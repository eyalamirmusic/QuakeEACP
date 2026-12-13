<#
.SYNOPSIS
  The Phase 1 regression gate: does the renderer still put out the same pixels?

.DESCRIPTION
    gate.ps1 record                                 record regression\demos\gate.dm_68 (once)
    gate.ps1 capture LABEL [--profile P] [--set CVAR VALUE]...
                                                    replay it with timedemo, hash every frame
    gate.ps1 compare A B [--perceptual]             diff two captures
    gate.ps1 menu LABEL [--exe EXE]                 capture the main menu and the console
                                                    (no demo; for --perceptual across backends)
    gate.ps1 scene LABEL --scene NAME [--assets DIR] [--exe EXE] [--set CVAR VALUE]...
                                                    run regression\scenes\NAME.cfg on a local
                                                    server and capture what it marks

  Profiles: default (renderergl2), showcase (gl2 with r_forceSun, SSAO,
  cubemaps, generated normal maps, parallax), vanilla (renderergl1).

  --exe picks the executable in the build directory: ioquake3.exe (default)
  or ioquake3-eacp.exe, which has renderergl2 linked in on eacp (cl_renderer
  means nothing to it).

  The menu capture is wall-clock: the frames are taken after fixed numbers of
  frames (wait), at about 60 fps on both (com_maxfps 60 for the GL exe, the
  display's refresh for eacp), so animated parts (the banner model, the
  cursor, the console's slide) differ a little between runs. A menu capture
  is two directories, LABEL\menu and LABEL\console; compare them pairwise
  with --perceptual (gate.ps1 compare A\menu B\menu --perceptual).

  Run it in an interactive desktop session (on the Windows box: over
  `ssh win-desktop`, never `ssh win`, whose session 0 has no desktop).

  Every engine run gets a fresh, throwaway fs_homepath under the captures
  root, holding only the QVMs from the build, the demo and an autoexec.cfg
  with the pinned state. Nothing is read from or written to your own Quake 3
  profile: a capture refuses to run if fs_homepath would resolve into
  %APPDATA%, Documents or %USERPROFILE%\AppData\Roaming\Quake3.

  Captures go to <captures>\<box>\<label>: hashes.txt (frame,xxh64 for every
  frame that drew the world), a PNG every 30th frame, the engine log and
  meta.txt. Hashes compare within one build, box and backend only; across
  backends use --perceptual.

  Environment overrides:
    QEACP_BUILD       build output dir   (default C:\Build\QuakeEACP\Release)
    QEACP_DEMO_DATA   demo data dir      (default C:\Data\q3demo, see fetch_demo_data.ps1)
    QEACP_CAPTURES    captures root      (default C:\Data\QuakeEACP-captures)
    GATE_TIMEOUT      seconds per engine run (default 300)
#>

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$RegressionDir = $PSScriptRoot
$Build = if ($env:QEACP_BUILD) { $env:QEACP_BUILD } else { 'C:\Build\QuakeEACP\Release' }
$DataDir = if ($env:QEACP_DEMO_DATA) { $env:QEACP_DEMO_DATA } else { 'C:\Data\q3demo' }
$CapRoot = if ($env:QEACP_CAPTURES) { $env:QEACP_CAPTURES } else { 'C:\Data\QuakeEACP-captures' }
$Timeout = if ($env:GATE_TIMEOUT) { [int]$env:GATE_TIMEOUT } else { 300 }
$Box = $env:COMPUTERNAME.ToLowerInvariant()

# ioquake3-eacp's game data setup (code/eacp/GameData.h) never asks here: the
# runs set com_basegame, which already turns it off, and this makes sure.
$env:QEACP_DATA_SETUP = '0'
$DemoFile = Join-Path $RegressionDir 'demos\gate.dm_68'
$Exe = Join-Path $Build 'ioquake3.exe'

# The state every capture runs with. Changing any of it changes every hash:
# recapture both sides of a comparison after editing this list.
$PinnedState = @(
	'set com_maxfps 0'
	'set r_swapInterval 0'
	'set r_mode -1'
	'set r_customwidth 640'
	'set r_customheight 480'
	'set r_fullscreen 0'
	'set r_noborder 0'
	'set s_initsound 0'
	'set r_drawSunRays 0'
	'set r_flares 0'
	'set in_mouse 0'
	'set net_enabled 0'		# playback needs no sockets
	'set con_notifytime 0'		# console notify lines time out on wall-clock time
	'set cg_lagometer 0'
	'set cg_drawFPS 0'
	'set r_gateCaptureEvery 30'
	'set timedemo 1'
	'set nextdemo quit'
)

$Profiles = @{
	'default'  = @('set cl_renderer opengl2')
	'showcase' = @('set cl_renderer opengl2', 'set r_forceSun 1', 'set r_ssao 1', 'set r_cubeMapping 1',
		'set r_genNormalMaps 1', 'set r_parallaxMapping 1')
	'vanilla'  = @('set cl_renderer opengl1')
}

function Show-Usage {
	Write-Host @'
usage:
  gate.ps1 record
  gate.ps1 capture LABEL [--profile default|showcase|vanilla] [--set CVAR VALUE]...
  gate.ps1 compare A B [--perceptual]
  gate.ps1 menu LABEL [--exe ioquake3.exe|ioquake3-eacp.exe]
  gate.ps1 scene LABEL --scene NAME [--assets DIR] [--exe EXE] [--set CVAR VALUE]...
'@
	exit 2
}

# --- safety -----------------------------------------------------------------

function Get-FullPath([string]$Path) {
	return [System.IO.Path]::GetFullPath($Path).TrimEnd('\') + '\'
}

function Assert-SafeHomePath([string]$HomePath) {
	$full = Get-FullPath $HomePath
	$forbidden = @(
		(Join-Path $env:USERPROFILE 'AppData\Roaming\Quake3'),
		(Join-Path $env:USERPROFILE 'AppData\Roaming'),
		(Join-Path $env:USERPROFILE 'Documents'),
		[Environment]::GetFolderPath('MyDocuments')
	)
	if ($env:APPDATA) { $forbidden += $env:APPDATA }
	foreach ($f in $forbidden) {
		if (-not $f) { continue }
		$ff = Get-FullPath $f
		if ($full.StartsWith($ff, [StringComparison]::OrdinalIgnoreCase)) {
			throw "refusing to run: fs_homepath $HomePath is inside $f (your real profile). Set QEACP_CAPTURES elsewhere."
		}
	}
}

# --- display ----------------------------------------------------------------

Add-Type -Namespace QEacpGate -Name Power -MemberDefinition @'
[System.Runtime.InteropServices.DllImport("kernel32.dll")]
public static extern uint SetThreadExecutionState(uint esFlags);
'@

function Set-KeepAwake([bool]$On) {
	# ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED, or just ES_CONTINUOUS to release
	$flags = if ($On) { [uint32]'0x80000003' } else { [uint32]'0x80000000' }
	[void][QEacpGate.Power]::SetThreadExecutionState($flags)
}

# --- engine -----------------------------------------------------------------

function New-GameHome([string]$Name) {
	$workRoot = Join-Path $CapRoot '_work'
	$h = Join-Path $workRoot ("{0}-{1}" -f $Name, [Guid]::NewGuid().ToString('N').Substring(0, 8))
	Assert-SafeHomePath $h
	New-Item -ItemType Directory -Force -Path (Join-Path $h 'demoq3\vm'), (Join-Path $h 'demoq3\demos') | Out-Null
	# the build's QVMs, not the 1.11 ones inside the demo pak (UI version 3, unusable)
	Copy-Item -Path (Join-Path $Build 'baseq3\vm\*.qvm') -Destination (Join-Path $h 'demoq3\vm')
	return $h
}

function Remove-GameHome([string]$HomePath) {
	$workRoot = Get-FullPath (Join-Path $CapRoot '_work')
	if ((Get-FullPath $HomePath).StartsWith($workRoot, [StringComparison]::OrdinalIgnoreCase) -and (Test-Path -LiteralPath $HomePath)) {
		Remove-Item -LiteralPath $HomePath -Recurse -Force
	}
}

function Invoke-Engine([string]$HomePath, [string[]]$Autoexec, [string]$Commands) {
	if (-not (Test-Path -LiteralPath $Exe)) { throw "no $Exe - set QEACP_BUILD to the build output directory" }
	if (-not (Test-Path -LiteralPath (Join-Path $DataDir 'demoq3\pak0.pk3'))) {
		throw "no demo data in $DataDir - run regression\fetch_demo_data.ps1 first"
	}
	# autoexec.cfg runs before the renderer starts, so r_mode and friends
	# apply to the first window; the command line only carries what the
	# filesystem needs before it can read a cfg (and fits ioq3's 1 KB limit)
	$Autoexec | Set-Content -LiteralPath (Join-Path $HomePath 'demoq3\autoexec.cfg') -Encoding ascii
	$argList = @(
		'+set', 'fs_basepath', $DataDir,
		'+set', 'fs_homepath', $HomePath,
		'+set', 'com_basegame', 'demoq3',
		'+set', 'fs_game', '""',
		'+set', 'fs_steampath', '""',
		'+set', 'fs_gogpath', '""',
		'+set', 'fs_microsoftstorepath', '""',
		'+set', 'com_hunkmegs', '256',
		'+set', 'logfile', '2',
		$Commands
	) | ForEach-Object { if ($_ -match ' ' -and $_ -notmatch '^\+') { '"' + $_ + '"' } else { $_ } }

	$sw = [Diagnostics.Stopwatch]::StartNew()
	$p = Start-Process -FilePath $Exe -WorkingDirectory $Build -ArgumentList ($argList -join ' ') -PassThru
	if (-not $p.WaitForExit($Timeout * 1000)) {
		Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
		$p.WaitForExit(10000) | Out-Null
		throw "engine timed out after ${Timeout}s and was killed (log: $(Join-Path $HomePath 'demoq3\qconsole.log'))"
	}
	$sw.Stop()
	return [pscustomobject]@{ ExitCode = $p.ExitCode; Seconds = $sw.Elapsed.TotalSeconds }
}

# --- subcommands ------------------------------------------------------------

function Invoke-Record {
	$h = New-GameHome 'record'
	try {
		Copy-Item -LiteralPath (Join-Path $RegressionDir 'record.cfg') -Destination (Join-Path $h 'demoq3')
		$autoexec = @('set cl_renderer opengl2', 'set r_mode -1', 'set r_customwidth 640', 'set r_customheight 480',
			'set r_fullscreen 0', 'set s_initsound 0', 'set in_mouse 0')
		Set-KeepAwake $true
		# protocol 68 (Q3 1.32 / ioq3 legacy) gives a .dm_68 rather than ioq3's .dm_71
		$r = Invoke-Engine $h $autoexec '+set com_protocol 68 +exec record.cfg'
		$rec = Get-ChildItem -LiteralPath (Join-Path $h 'demoq3\demos') -Filter 'gate.dm_*' | Select-Object -First 1
		if (-not $rec -or $rec.Length -eq 0) { throw "no demo was recorded, see $(Join-Path $h 'demoq3\qconsole.log')" }
		if ($rec.Name -ne 'gate.dm_68') { Write-Warning "recorded $($rec.Name), not gate.dm_68: the protocol differs from 68" }
		New-Item -ItemType Directory -Force -Path (Split-Path $DemoFile) | Out-Null
		Copy-Item -LiteralPath $rec.FullName -Destination (Join-Path (Split-Path $DemoFile) $rec.Name) -Force
		$logDir = Join-Path $CapRoot "$Box\_record"
		New-Item -ItemType Directory -Force -Path $logDir | Out-Null
		Copy-Item -LiteralPath (Join-Path $h 'demoq3\qconsole.log') -Destination (Join-Path $logDir 'record.log') -Force
		Write-Host ("recorded {0} ({1} bytes) in {2:N1}s; log in {3}" -f $rec.Name, $rec.Length, $r.Seconds, $logDir)
	} finally {
		Set-KeepAwake $false
		Remove-GameHome $h
	}
}

function Invoke-Capture([string]$Label, [string]$ProfileName, [string[]]$Sets) {
	if (-not $Profiles.ContainsKey($ProfileName)) { throw "unknown profile '$ProfileName' (default, showcase, vanilla)" }
	if (-not (Test-Path -LiteralPath $DemoFile)) { throw "no $DemoFile - run 'gate.ps1 record' first" }
	if ($Label -notmatch '^[A-Za-z0-9._-]+$') { throw "label '$Label' must be [A-Za-z0-9._-]" }

	$out = Join-Path $CapRoot "$Box\$Label"
	if (Test-Path -LiteralPath $out) { Remove-Item -LiteralPath $out -Recurse -Force }
	New-Item -ItemType Directory -Force -Path $out | Out-Null

	$h = New-GameHome "capture-$Label"
	try {
		Copy-Item -LiteralPath $DemoFile -Destination (Join-Path $h 'demoq3\demos\gate.dm_68')
		$autoexec = @($PinnedState) + $Profiles[$ProfileName] + $Sets + @("set r_gateCapture `"$($out.Replace('\', '/'))`"")
		Set-KeepAwake $true
		$r = Invoke-Engine $h $autoexec '+demo gate'
		$log = Join-Path $h 'demoq3\qconsole.log'
		if (Test-Path -LiteralPath $log) { Copy-Item -LiteralPath $log -Destination (Join-Path $out 'capture.log') }
		$hashes = Join-Path $out 'hashes.txt'
		if (-not (Test-Path -LiteralPath $hashes)) { throw "no hashes.txt was written, see $(Join-Path $out 'capture.log')" }
		$frames = @(Get-Content -LiteralPath $hashes).Count
		$timedemo = if (Test-Path -LiteralPath $log) { Select-String -LiteralPath $log -Pattern '^\d+ frames .* fps' | Select-Object -Last 1 | ForEach-Object { $_.Line } } else { '' }
		$renderer = if ($ProfileName -eq 'vanilla') { 'renderer_opengl1.dll' } else { 'renderer_opengl2.dll' }
		@(
			"label=$Label"
			"profile=$ProfileName"
			"box=$Box"
			"date=$((Get-Date).ToString('s'))"
			"exe=$Exe $((Get-Item $Exe).LastWriteTime.ToString('s'))"
			"renderer=$renderer sha256=$((Get-FileHash (Join-Path $Build $renderer)).Hash.ToLowerInvariant())"
			"demo_sha256=$((Get-FileHash $DemoFile).Hash.ToLowerInvariant())"
			"frames=$frames"
			"seconds=$([math]::Round($r.Seconds, 1))"
			"exit=$($r.ExitCode)"
			"timedemo=$timedemo"
			'autoexec:'
		) + ($autoexec | ForEach-Object { "  $_" }) | Set-Content -LiteralPath (Join-Path $out 'meta.txt') -Encoding ascii
		Write-Host ("captured {0} frames ({1}) in {2:N1}s -> {3}" -f $frames, $ProfileName, $r.Seconds, $out)
		if ($timedemo) { Write-Host "  timedemo: $timedemo" }
	} finally {
		Set-KeepAwake $false
		Remove-GameHome $h
	}
}

function Invoke-Menu([string]$Label, [string[]]$Sets) {
	if ($Label -notmatch '^[A-Za-z0-9._-]+$') { throw "label '$Label' must be [A-Za-z0-9._-]" }

	$out = Join-Path $CapRoot "$Box\$Label"
	if (Test-Path -LiteralPath $out) { Remove-Item -LiteralPath $out -Recurse -Force }
	New-Item -ItemType Directory -Force -Path $out | Out-Null

	# one capture per screen, each a directory of its own (a new r_gateCapture
	# directory restarts the frame count, so frame000000.png is the first
	# frame of that screen on both executables)
	$menuDir = Join-Path $out 'menu'
	$consoleDir = Join-Path $out 'console'
	New-Item -ItemType Directory -Force -Path $menuDir, $consoleDir | Out-Null

	$eacp = (Split-Path $Exe -Leaf) -like '*eacp*'
	$h = New-GameHome "menu-$Label"
	try {
		# a well-formed (unchecksummed) CD key, so q3_ui opens the main menu
		# rather than its CD key screen
		foreach ($game in 'baseq3', 'demoq3') {
			New-Item -ItemType Directory -Force -Path (Join-Path $h $game) | Out-Null
			Set-Content -LiteralPath (Join-Path $h "$game\q3key") -Value '2222222222222222' -NoNewline -Encoding ascii
		}

		# the main menu after 300 command-buffer frames, the console 120 after
		# it was opened (it has finished sliding by then); wait counts
		# Cbuf_Execute calls, several to a rendered frame, so each window is
		# 10 of them
		$autoexec = @(
			'set r_mode -1'
			'set r_customwidth 640'
			'set r_customheight 480'
			'set r_fullscreen 0'
			'set r_noborder 0'
			'set s_initsound 0'
			'set in_mouse 0'
			'set net_enabled 0'
			'set com_introplayed 1'
			'set cl_renderer opengl2'
			'set r_gateCaptureEvery 1'
			# gamma and overbright baked into the textures on both, so the
			# captured frame is what the window shows (eacp's hardware gamma
			# is applied after the capture, in the present)
			'set r_ignorehwgamma 1'
			"set com_maxfps $(if ($eacp) { 0 } else { 60 })"
			'set r_swapInterval 0'
		) + $Sets + @(
			'wait 300'
			"set r_gateCapture `"$($menuDir.Replace('\', '/'))`""
			'set r_gateCaptureAll 1'
			'wait 10'
			'set r_gateCaptureAll 0'
			'toggleconsole'
			'wait 120'
			"set r_gateCapture `"$($consoleDir.Replace('\', '/'))`""
			'set r_gateCaptureAll 1'
			'wait 10'
			'set r_gateCaptureAll 0'
			'set r_gateCapture ""'
			'wait 2'
			'quit'
		)
		Set-KeepAwake $true
		try {
			$r = Invoke-Engine $h $autoexec ''
		} finally {
			$log = Join-Path $h 'demoq3\qconsole.log'
			if (Test-Path -LiteralPath $log) { Copy-Item -LiteralPath $log -Destination (Join-Path $out 'capture.log') }
		}
		$frames = 0
		foreach ($d in $menuDir, $consoleDir) {
			$hashes = Join-Path $d 'hashes.txt'
			if (-not (Test-Path -LiteralPath $hashes)) { throw "no $hashes was written, see $(Join-Path $out 'capture.log')" }
			$frames += @(Get-Content -LiteralPath $hashes).Count
		}
		@(
			"label=$Label"
			'mode=menu'
			"box=$Box"
			"date=$((Get-Date).ToString('s'))"
			"exe=$Exe $((Get-Item $Exe).LastWriteTime.ToString('s')) sha256=$((Get-FileHash $Exe).Hash.ToLowerInvariant())"
			"frames=$frames"
			"seconds=$([math]::Round($r.Seconds, 1))"
			"exit=$($r.ExitCode)"
			'autoexec:'
		) + ($autoexec | ForEach-Object { "  $_" }) | Set-Content -LiteralPath (Join-Path $out 'meta.txt') -Encoding ascii
		Write-Host ("captured {0} menu/console frames with {1} in {2:N1}s -> {3}\menu, \console" -f $frames, (Split-Path $Exe -Leaf), $r.Seconds, $out)
	} finally {
		Set-KeepAwake $false
		Remove-GameHome $h
	}
}

# A targeted scene (5c): regression\scenes\NAME.cfg run on a local server
# (devmap, so setviewpos, testmodel and fixedtime work), its world frames
# captured where the cfg says. @CAPTURE@ in the cfg is the capture directory;
# --assets copies a directory's files into the game dir of the throwaway home
# (test models that are not ours to commit).
function Invoke-Scene([string]$Label, [string]$SceneName, [string]$AssetsDir, [string[]]$Sets) {
	if ($Label -notmatch '^[A-Za-z0-9._-]+$') { throw "label '$Label' must be [A-Za-z0-9._-]" }
	$sceneFile = Join-Path $RegressionDir "scenes\$SceneName.cfg"
	if (-not (Test-Path -LiteralPath $sceneFile)) { throw "no scene $sceneFile" }

	$out = Join-Path $CapRoot "$Box\$Label"
	if (Test-Path -LiteralPath $out) { Remove-Item -LiteralPath $out -Recurse -Force }
	New-Item -ItemType Directory -Force -Path $out | Out-Null

	$eacp = (Split-Path $Exe -Leaf) -like '*eacp*'
	$h = New-GameHome "scene-$Label"
	try {
		if ($AssetsDir) {
			if (-not (Test-Path -LiteralPath $AssetsDir)) { throw "no assets directory $AssetsDir" }
			Copy-Item -Path (Join-Path $AssetsDir '*') -Destination (Join-Path $h 'demoq3') -Recurse -Force
		}
		foreach ($game in 'baseq3', 'demoq3') {
			New-Item -ItemType Directory -Force -Path (Join-Path $h $game) | Out-Null
			Set-Content -LiteralPath (Join-Path $h "$game\q3key") -Value '2222222222222222' -NoNewline -Encoding ascii
		}
		$scene = Get-Content -LiteralPath $sceneFile | Where-Object { $_ -notmatch '^\s*//' -and $_.Trim() } |
			ForEach-Object { $_.Replace('@CAPTURE@', $out.Replace('\', '/')) }
		$autoexec = @(
			'set r_mode -1'
			'set r_customwidth 640'
			'set r_customheight 480'
			'set r_fullscreen 0'
			'set r_noborder 0'
			'set s_initsound 0'
			'set in_mouse 0'
			'set com_introplayed 1'
			'set cl_renderer opengl2'
			'set sv_pure 0'
			'set bot_enable 0'
			'set r_gateCaptureEvery 1'
			'set r_drawSunRays 0'
			'set r_flares 0'
			'set con_notifytime 0'
			'set cg_drawFPS 0'
			'set cg_lagometer 0'
			"set com_maxfps $(if ($eacp) { 0 } else { 60 })"
			'set r_swapInterval 0'
		) + $Sets
		# the scene runs once the engine is up (a map started from the
		# autoexec, mid-initialisation, does not start), as record.cfg does
		$scene | Set-Content -LiteralPath (Join-Path $h 'demoq3\scene.cfg') -Encoding ascii
		Set-KeepAwake $true
		try {
			$r = Invoke-Engine $h $autoexec '+exec scene.cfg'
		} finally {
			$log = Join-Path $h 'demoq3\qconsole.log'
			if (Test-Path -LiteralPath $log) { Copy-Item -LiteralPath $log -Destination (Join-Path $out 'capture.log') }
		}
		$hashes = Join-Path $out 'hashes.txt'
		if (-not (Test-Path -LiteralPath $hashes)) {
			throw "no hashes.txt was written (exit $($r.ExitCode)), see $(Join-Path $out 'capture.log')"
		}
		$frames = @(Get-Content -LiteralPath $hashes).Count
		@(
			"label=$Label"
			"mode=scene $SceneName"
			"box=$Box"
			"date=$((Get-Date).ToString('s'))"
			"exe=$Exe $((Get-Item $Exe).LastWriteTime.ToString('s')) sha256=$((Get-FileHash $Exe).Hash.ToLowerInvariant())"
			"assets=$AssetsDir"
			"frames=$frames"
			"seconds=$([math]::Round($r.Seconds, 1))"
			"exit=$($r.ExitCode)"
			'autoexec:'
		) + ($autoexec | ForEach-Object { "  $_" }) + @('scene:') + ($scene | ForEach-Object { "  $_" }) |
			Set-Content -LiteralPath (Join-Path $out 'meta.txt') -Encoding ascii
		Write-Host ("captured {0} frames of scene {1} with {2} in {3:N1}s -> {4}" -f $frames, $SceneName, (Split-Path $Exe -Leaf), $r.Seconds, $out)
	} finally {
		Set-KeepAwake $false
		Remove-GameHome $h
	}
}

function Resolve-Capture([string]$NameOrPath) {
	if (Test-Path -LiteralPath (Join-Path $NameOrPath 'hashes.txt')) { return (Resolve-Path $NameOrPath).Path }
	$d = Join-Path $CapRoot "$Box\$NameOrPath"
	if (Test-Path -LiteralPath (Join-Path $d 'hashes.txt')) { return $d }
	throw "no capture '$NameOrPath' (looked for $d\hashes.txt)"
}

function Read-Hashes([string]$Dir) {
	$map = New-Object 'System.Collections.Generic.SortedDictionary[int,string]'
	foreach ($line in Get-Content -LiteralPath (Join-Path $Dir 'hashes.txt')) {
		$parts = $line.Split(',')
		if ($parts.Count -eq 2) { $map[[int]$parts[0]] = $parts[1] }
	}
	return , $map
}

$PixelDiffSource = @'
public static class QEacpPixelDiff {
	// rows of packed 24bpp pixels; returns { max, mean, differing pixels }
	public static double[] Diff(byte[] a, byte[] b, int width, int height, int stride) {
		long sum = 0; int max = 0; long pixels = 0;
		for (int y = 0; y < height; y++) {
			int row = y * stride;
			for (int x = 0; x < width; x++) {
				int o = row + x * 3; bool differs = false;
				for (int c = 0; c < 3; c++) {
					int d = a[o + c] - b[o + c]; if (d < 0) d = -d;
					sum += d; if (d > max) max = d; if (d != 0) differs = true;
				}
				if (differs) pixels++;
			}
		}
		return new double[] { max, (double)sum / ((double)width * height * 3), pixels };
	}
}
'@

function Get-PngBytes([string]$Path) {
	$bmp = New-Object System.Drawing.Bitmap $Path
	try {
		$rect = New-Object System.Drawing.Rectangle 0, 0, $bmp.Width, $bmp.Height
		$data = $bmp.LockBits($rect, [System.Drawing.Imaging.ImageLockMode]::ReadOnly, [System.Drawing.Imaging.PixelFormat]::Format24bppRgb)
		try {
			$bytes = New-Object byte[] ($data.Stride * $bmp.Height)
			[System.Runtime.InteropServices.Marshal]::Copy($data.Scan0, $bytes, 0, $bytes.Length)
			return , @($bytes, $bmp.Width, $bmp.Height, $data.Stride)
		} finally { $bmp.UnlockBits($data) }
	} finally { $bmp.Dispose() }
}

function Invoke-Compare([string]$A, [string]$B, [bool]$Perceptual) {
	$da = Resolve-Capture $A
	$db = Resolve-Capture $B
	$ha = Read-Hashes $da
	$hb = Read-Hashes $db
	$common = @($ha.Keys | Where-Object { $hb.ContainsKey($_) })
	$moved = @($common | Where-Object { $ha[$_] -ne $hb[$_] })
	$same = $common.Count - $moved.Count
	$pct = if ($common.Count) { 100.0 * $same / $common.Count } else { 0 }

	Write-Host ("{0}: {1} frames, {2}: {3} frames" -f $A, $ha.Count, $B, $hb.Count)
	if ($ha.Count -ne $hb.Count) { Write-Host '  frame counts differ: the replay itself is not deterministic, or the demo changed' }
	Write-Host ("matching {0} / differing {1} of {2} common frames ({3:N2}% identical)" -f $same, $moved.Count, $common.Count, $pct)
	if ($moved.Count) {
		Write-Host ('  first differing frames: ' + (($moved | Select-Object -First 8) -join ', '))
	}

	if ($Perceptual) {
		Add-Type -AssemblyName System.Drawing
		if (-not ('QEacpPixelDiff' -as [type])) { Add-Type -TypeDefinition $PixelDiffSource }
		$rows = foreach ($png in Get-ChildItem -LiteralPath $da -Filter 'frame*.png' | Sort-Object Name) {
			$other = Join-Path $db $png.Name
			if (-not (Test-Path -LiteralPath $other)) { continue }
			$ia = Get-PngBytes $png.FullName
			$ib = Get-PngBytes $other
			if ($ia[1] -ne $ib[1] -or $ia[2] -ne $ib[2]) {
				[pscustomobject]@{ Frame = $png.BaseName; Max = 'size'; Mean = ''; DiffPixelsPct = '' }
				continue
			}
			$d = [QEacpPixelDiff]::Diff($ia[0], $ib[0], $ia[1], $ia[2], $ia[3])
			[pscustomobject]@{
				Frame         = $png.BaseName
				Max           = [int]$d[0]
				Mean          = [math]::Round($d[1], 3)
				DiffPixelsPct = [math]::Round(100.0 * $d[2] / ($ia[1] * $ia[2]), 2)
			}
		}
		$rows | Format-Table -AutoSize | Out-String -Width 200 | Write-Host
		$numeric = @($rows | Where-Object { $_.Max -is [int] })
		if ($numeric.Count) {
			$worstMax = ($numeric | Measure-Object -Property Max -Maximum).Maximum
			$avgMean = ($numeric | Measure-Object -Property Mean -Average).Average
			Write-Host ("perceptual: {0} PNG pairs, worst max diff {1}, average mean diff {2:N3}" -f $numeric.Count, $worstMax, $avgMean)
		}
	}

	if ($moved.Count -or $ha.Count -ne $hb.Count) { exit 1 }
}

# --- arguments --------------------------------------------------------------

if ($args.Count -lt 1) { Show-Usage }
$command = $args[0]
$positional = @()
$profileName = 'default'
$perceptual = $false
$sets = @()
$sceneName = ''
$assetsDir = ''
for ($i = 1; $i -lt $args.Count; $i++) {
	switch -Regex ($args[$i]) {
		'^--?profile$' { $i++; $profileName = $args[$i]; break }
		'^--?scene$' { $i++; $sceneName = $args[$i]; break }
		'^--?assets$' { $i++; $assetsDir = $args[$i]; break }
		'^--?perceptual$' { $perceptual = $true; break }
		'^--?exe$' { $i++; $Exe = Join-Path $Build $args[$i]; break }
		'^--?set$' { $sets += "set $($args[$i + 1]) `"$($args[$i + 2])`""; $i += 2; break }
		'^-' { Write-Host "unknown option $($args[$i])"; Show-Usage }
		default { $positional += $args[$i] }
	}
}

switch ($command) {
	'record' { Invoke-Record }
	'capture' {
		if ($positional.Count -ne 1) { Show-Usage }
		Invoke-Capture $positional[0] $profileName $sets
	}
	'menu' {
		if ($positional.Count -ne 1) { Show-Usage }
		Invoke-Menu $positional[0] $sets
	}
	'scene' {
		if ($positional.Count -ne 1 -or -not $sceneName) { Show-Usage }
		Invoke-Scene $positional[0] $sceneName $assetsDir $sets
	}
	'compare' {
		if ($positional.Count -ne 2) { Show-Usage }
		Invoke-Compare $positional[0] $positional[1] $perceptual
	}
	default { Show-Usage }
}
