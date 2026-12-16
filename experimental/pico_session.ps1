# Windows x64, experimental. Changes the driver list for one process tree only.
# No adddriver, removedriver, SteamVR binary patch or PICO installation write.
[CmdletBinding()]
param([ValidateSet('Check','Standalone','Games')][string]$Mode='Check')
$ErrorActionPreference='Stop'
$source='C:\Program Files\PICO Connect\openvr_driver'
$native=Join-Path $source 'bin\win64\driver_pico.dll'
$built=Join-Path $PSScriptRoot 'driver_pico.dll'
$registry=Join-Path $env:LOCALAPPDATA 'openvr\openvrpaths.vrpath'
$baseHash=(Get-FileHash -LiteralPath $registry).Hash
$paths=Get-Content -LiteralPath $registry -Raw -Encoding UTF8 | ConvertFrom-Json
$runtime=$paths.runtime[0]
$bin=Join-Path $runtime 'bin\win64'
$utility=Join-Path $bin 'vrpathreg.exe'
$startup=Join-Path $bin 'vrstartup.exe'
$compositor=Join-Path $bin 'dxgi.dll'
function Write-SessionRecord([string]$Message) {
    Write-Output ([DateTime]::UtcNow.ToString('yyyy-MM-ddTHH:mm:ss.fffZ')+' '+$Message)
}
function Get-SessionRunning {
    return [bool](Get-Process -Name vrserver,vrstartup,vrcompositor,vrmonitor,vrupscale,VRChat,StereoCheck -ErrorAction SilentlyContinue)
}
if (Get-SessionRunning) { throw 'Close SteamVR, VRUpscale, VRChat and StereoCheck before staging the session.' }
if ($env:VR_PATHREG_OVERRIDE -or $env:VRUPSCALE_PICO_SESSION) { throw 'A custom OpenVR session is already selected in this process.' }
if (!(Test-Path -LiteralPath $startup) -or !(Test-Path -LiteralPath $utility)) { throw 'SteamVR startup tools unavailable.' }
if ((Get-FileHash -LiteralPath $native).Hash -ne '00E96761F19D9F65974960307525703C28631FDF1C9A33C26CE720CEF8789C4A' -or
    (Get-AuthenticodeSignature -LiteralPath $native).Status -ne 'Valid') {
    throw 'Only the verified PICO Connect build 86341169 with direct mode 008 is supported.'
}
if ((Get-FileHash -LiteralPath $compositor).Hash -ne '8CF4FBF3E8AD8E1740EF353020B0B21995AACD29DA9AF83626303E2417346FAA') {
    throw 'Install the matching 0.7.5 compositor from Profiles before using this session.'
}
if (Test-Path -LiteralPath (Join-Path $env:LOCALAPPDATA 'VRUpscaleNext\resolution.pending')) {
    throw 'Restore pending SteamVR scale first.'
}
$hash=(Get-FileHash -LiteralPath $built).Hash
$root=Join-Path $PSScriptRoot 'local-only'
$session=Join-Path $root 'pico'
$destination=Join-Path $session 'bin\win64'
$tempRegistry=Join-Path $root 'openvrpaths.vrpath'
if ([IO.Path]::GetFullPath($tempRegistry) -eq [IO.Path]::GetFullPath($registry)) { throw 'Session location must be private.' }
foreach ($folder in @($root,$session,(Join-Path $session 'bin'),$destination)) {
    if (!(Test-Path -LiteralPath $folder)) { New-Item -ItemType Directory -Path $folder | Out-Null }
    if ((Get-Item -LiteralPath $folder).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Unexpected link in the session path.' }
}
$staged=Join-Path $destination 'driver_pico.dll'
$manifest=Join-Path $session 'driver.vrdrivermanifest'
foreach ($file in @($staged,$manifest,$tempRegistry)) {
    if ((Test-Path -LiteralPath $file) -and ((Get-Item -LiteralPath $file).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw 'Unexpected link in session files.'
    }
}
Copy-Item -LiteralPath $built -Destination $staged -Force
Copy-Item -LiteralPath (Join-Path $source 'driver.vrdrivermanifest') -Destination $manifest -Force
$description=Get-Content -LiteralPath $manifest -Raw -Encoding UTF8 | ConvertFrom-Json
if ($description.name -ne 'pico' -or $description.directory) { throw 'Unexpected PICO manifest.' }
$found=0
$paths.external_drivers=@(foreach ($registered in $paths.external_drivers) {
    if ([IO.Path]::GetFullPath($registered).TrimEnd('\') -eq $source) {
        ++$found
        $session
    } else { $registered }
})
if ($found -ne 1) { throw 'Expected one normal PICO Connect registration.' }
[IO.File]::WriteAllText($tempRegistry,($paths | ConvertTo-Json -Depth 16),[Text.UTF8Encoding]::new($false))
try {
    $env:VR_PATHREG_OVERRIDE=$tempRegistry
    $listing=(& $utility show | Out-String).Replace('/','\')
    if ($LASTEXITCODE -ne 0 -or !$listing.Contains($session) -or $listing.Contains($source)) {
        throw 'SteamVR ignored the private PICO path. Stopping before startup.'
    }
    Write-SessionRecord 'Valve verified the private PICO driver list.'
    if ($Mode -ne 'Check') {
        # Keep shader assets and controller resources private to this local test.
        $resources=Join-Path $source 'resources'
        $target=Join-Path $session 'resources'
        if (!(Test-Path -LiteralPath $target)) {
            if (Get-ChildItem -LiteralPath $resources -Recurse -Attributes ReparsePoint | Select-Object -First 1) {
                throw 'Unexpected resource link.'
            }
            Copy-Item -LiteralPath $resources -Destination $target -Recurse
        }
        if (((Get-Item -LiteralPath $target).Attributes -band [IO.FileAttributes]::ReparsePoint) -or
            (Get-ChildItem -LiteralPath $target -Recurse -File).Count -ne (Get-ChildItem -LiteralPath $resources -Recurse -File).Count) {
            throw 'The local PICO resources are incomplete.'
        }
        if ((Get-FileHash -LiteralPath $staged).Hash -ne $hash -or
            (Get-FileHash -LiteralPath $registry).Hash -ne $baseHash -or (Get-SessionRunning)) {
            throw 'Session changed while staging. Restart the check.'
        }
        $env:VRUPSCALE_PICO_SESSION=$Mode.ToLowerInvariant()
        Start-Process -FilePath $startup -WorkingDirectory $bin -WindowStyle Hidden
        Write-SessionRecord "Requested one $Mode SteamVR session. Start normally next time to return to PICO Connect."
    }
} finally {
    [Environment]::SetEnvironmentVariable('VR_PATHREG_OVERRIDE',$null,'Process')
    [Environment]::SetEnvironmentVariable('VRUPSCALE_PICO_SESSION',$null,'Process')
}
$normal=(& $utility show | Out-String).Replace('/','\')
if ($LASTEXITCODE -ne 0 -or !$normal.Contains($source) -or $normal.Contains($session) -or
    (Get-FileHash -LiteralPath $registry).Hash -ne $baseHash) {throw 'Original list changed. Check OpenVR paths.'}
Write-SessionRecord 'Original PICO path and OpenVR registry hash verified.'
