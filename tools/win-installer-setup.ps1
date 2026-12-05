#!/usr/bin/env powershell

param (
  [Parameter(Position = 0)]
  [string]$BuildRoot,
  [Parameter(Position = 1)]
  [string]$SourceRoot
)

$InstallerDir = Join-Path $SourceRoot "packages\win_installer" | Resolve-Path
$DepsDir = Join-Path $BuildRoot "installer-deps"
if (!(Test-Path $DepsDir)) {
	New-Item -ItemType Directory -Path $DepsDir
}

$Env:BUILD_ROOT = $BuildRoot
$Env:SOURCE_ROOT = $SourceRoot

Set-Location $DepsDir

$GitHeaders = @{}
if (Test-Path 'Env:GITHUB_TOKEN') {
	$GitHeaders = @{ 'Authorization' = 'Bearer ' + $Env:GITHUB_TOKEN }
}

# DepCtrl (release package, laid out like the user automation folder)
$DepCtrlVersion = "0.9.1"
$depCtrlMarker = "DependencyControl\version.txt"
if (!(Test-Path $depCtrlMarker) -or (Get-Content $depCtrlMarker) -ne $DepCtrlVersion) {
	if (Test-Path DependencyControl) { Remove-Item -Recurse -Force DependencyControl }
	Invoke-WebRequest "https://github.com/TypesettingTools/DependencyControl/releases/download/v$DepCtrlVersion/DependencyControl-v$DepCtrlVersion.zip" -OutFile DependencyControl.zip -UseBasicParsing
	7z x DependencyControl.zip -oDependencyControl -y
	Remove-Item DependencyControl.zip
	Set-Content -Path $depCtrlMarker -Value $DepCtrlVersion
}

# YUtils
if (!(Test-Path YUtils)) {
	git clone https://github.com/TypesettingTools/YUtils.git
}

# luajson
if (!(Test-Path luajson)) {
	git clone https://github.com/harningt/luajson.git
}

# Python (standalone build, base interpreter of the AI tools' environment)
if (!(Test-Path python\python.exe)) {
	$pythonUrl = "https://github.com/astral-sh/python-build-standalone/releases/download/20261201/cpython-3.12.16%2B20261201-x86_64-pc-windows-msvc-install_only.tar.gz"
	Invoke-WebRequest $pythonUrl -OutFile python.tar.gz -UseBasicParsing
	tar -xzf python.tar.gz
	Remove-Item python.tar.gz
}

# Avisynth
if (!(Test-Path AviSynthPlus64)) {
	# Pinned: newer releases no longer ship the x64\Output layout expected by fragment_codecs.iss
	$avsUrl = "https://github.com/AviSynth/AviSynthPlus/releases/download/v3.7.3/AviSynthPlus_3.7.3_20230715-filesonly.7z"
	Invoke-WebRequest $avsUrl -OutFile AviSynthPlus.7z -UseBasicParsing
	7z x AviSynthPlus.7z
	Rename-Item (Get-ChildItem -Filter "AviSynthPlus_*" -Directory) AviSynthPlus64
	Remove-Item AviSynthPlus.7z
}

# VSFilter
if (!(Test-Path VSFilter)) {
	$vsFilterDir = New-Item -ItemType Directory VSFilter
	Set-Location $vsFilterDir
	$vsFilterReleases = Invoke-WebRequest "https://api.github.com/repos/pinterf/xy-VSFilter/releases/latest" -Headers $GitHeaders -UseBasicParsing | ConvertFrom-Json
	$vsFilterUrl = $vsFilterReleases.assets[0].browser_download_url
	Invoke-WebRequest $vsFilterUrl -OutFile VSFilter.7z -UseBasicParsing
	7z x VSFilter.7z
	Remove-Item VSFilter.7z
	Set-Location $DepsDir
}

### VapourSynth plugins

# L-SMASH-Works
if (!(Test-Path L-SMASH-Works)) {
	New-Item -ItemType Directory L-SMASH-Works
	$lsmasReleases = Invoke-WebRequest "https://api.github.com/repos/AkarinVS/L-SMASH-Works/releases/latest" -Headers $GitHeaders -UseBasicParsing | ConvertFrom-Json
	$lsmasUrl = "https://github.com/AkarinVS/L-SMASH-Works/releases/download/" + $lsmasReleases.tag_name + "/release-x86_64-cachedir-cwd.zip"
	Invoke-WebRequest $lsmasUrl -OutFile release-x86_64-cachedir-cwd.zip -UseBasicParsing
	7z x release-x86_64-cachedir-cwd.zip -oL-SMASH-Works -y
	Remove-Item release-x86_64-cachedir-cwd.zip
}

# BestSource
if (!(Test-Path BestSource)) {
	$bsDir = New-Item -ItemType Directory BestSource
	Set-Location $bsDir
	$basReleases = Invoke-WebRequest "https://api.github.com/repos/vapoursynth/bestsource/releases/latest" -Headers $GitHeaders -UseBasicParsing | ConvertFrom-Json
	$bsUrl = $basReleases.assets[0].browser_download_url
	Invoke-WebRequest $bsUrl -OutFile bestsource.7z -UseBasicParsing
	7z x bestsource.7z
	Remove-Item bestsource.7z
	# Newer releases ship a versioned DLL name (e.g. BestSource-R23-win64-clang-vs-only.dll)
	if (!(Test-Path BestSource.dll)) {
		Get-ChildItem -Filter "*.dll" | Select-Object -First 1 | Rename-Item -NewName BestSource.dll
	}
	Set-Location $DepsDir
}

# SCXVid
if (!(Test-Path SCXVid)) {
	$scxDir = New-Item -ItemType Directory SCXVid
	Set-Location $scxDir
	# Pinned: repository was moved and the releases API now answers with a redirect; v1 is the only release
	$scxUrl = "https://github.com/dubhater/vapoursynth-scxvid/releases/download/v1/vapoursynth-scxvid-v1-win64.7z"
	Invoke-WebRequest $scxUrl -OutFile vapoursynth-scxvid-v1-win64.7z -UseBasicParsing
	7z x vapoursynth-scxvid-v1-win64.7z
	Remove-Item vapoursynth-scxvid-v1-win64.7z
	Set-Location $DepsDir
}

# WWXD
if (!(Test-Path WWXD)) {
	New-Item -ItemType Directory WWXD
	$wwxdReleases = Invoke-WebRequest "https://api.github.com/repos/dubhater/vapoursynth-wwxd/releases/latest" -Headers $GitHeaders -UseBasicParsing | ConvertFrom-Json
	$wwxdUrl = "https://github.com/dubhater/vapoursynth-wwxd/releases/download/" + $wwxdReleases.tag_name + "/libwwxd64.dll"
	Invoke-WebRequest $wwxdUrl -OutFile WWXD/libwwxd64.dll -UseBasicParsing
}


# VC++ redistributable
if (!(Test-Path VC_redist)) {
	$redistDir = New-Item -ItemType Directory VC_redist
	Invoke-WebRequest https://aka.ms/vs/17/release/VC_redist.x64.exe -OutFile "$redistDir\VC_redist.x64.exe" -UseBasicParsing
}

# XAudio2 redistributable
if (!(Test-Path XAudio2_redist)) {
	New-Item -ItemType Directory XAudio2_redist
	Invoke-WebRequest https://www.nuget.org/api/v2/package/Microsoft.XAudio2.Redist/1.2.11 -OutFile XAudio2Redist.zip
	7z x XAudio2Redist.zip -oXAudio2_redist -y
	Remove-Item XAudio2Redist.zip
}

# dictionaries (the same as tools/download-dictionaries.sh)
$dictionariesCommit = "79195b017e6d70151337856c59e7d13d311d6630"
$dictionaryFiles = [ordered]@{
	"en/en_US.aff" = "en_US.aff"; "en/en_US.dic" = "en_US.dic"; "en/README_en_US.txt" = "README_en_US.txt"
	"pt_BR/pt_BR.aff" = "pt_BR.aff"; "pt_BR/pt_BR.dic" = "pt_BR.dic"; "pt_BR/README_pt_BR.txt" = "README_pt_BR.txt"
	"pt_PT/pt_PT.aff" = "pt_PT.aff"; "pt_PT/pt_PT.dic" = "pt_PT.dic"; "pt_PT/LICENSES.txt" = "LICENSES_pt_PT.txt"
	"es/es_ES.aff" = "es_ES.aff"; "es/es_ES.dic" = "es_ES.dic"; "es/LICENSE.md" = "LICENSE_es_ES.md"
}
New-Item -ItemType Directory dictionaries -Force | Out-Null
foreach ($file in $dictionaryFiles.GetEnumerator()) {
	$out = "dictionaries/" + $file.Value
	if (!(Test-Path $out)) {
		Invoke-WebRequest "https://raw.githubusercontent.com/LibreOffice/dictionaries/$dictionariesCommit/$($file.Key)" -OutFile $out -UseBasicParsing
	}
}

# localization
Set-Location $BuildRoot
meson compile aegisub-gmo
if(!$?) { Exit $LASTEXITCODE }

# Invoke InnoSetup
$IssUrl = Join-Path $InstallerDir "aegisub_depctrl.iss"
iscc $IssUrl
if(!$?) { Exit $LASTEXITCODE }