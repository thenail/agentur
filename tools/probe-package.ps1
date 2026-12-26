# Where files go that an agent's programs write under %LOCALAPPDATA% when
# Agentur runs from its Store package (DESIGN.md section 16, risk 3).
#
# Registers a throwaway package, "Agentur.Probe", over a copy of the Debug
# build, runs --probe-appdata in it, looks, and removes the package and the
# files again. Needs Windows' developer mode. Does not touch an installed
# Agentur. Run .\build.ps1 first.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$app = Join-Path $root 'build\x64\Debug\Agentur'
$layout = Join-Path $root 'build\probe-package'
$name = 'Agentur.Probe'

New-Item -ItemType Directory -Force "$layout\Images" | Out-Null
Copy-Item "$app\*" $layout -Recurse -Force -Exclude '*.pdb', '*.ilk', '*.lib', '*.exp', 'trace*.txt', 'probe.txt'
Add-Type -AssemblyName System.Drawing
foreach ($logo in @{ StoreLogo = 50; Square150x150Logo = 150; Square44x44Logo = 44 }.GetEnumerator()) {
    $bitmap = [System.Drawing.Bitmap]::new($logo.Value, $logo.Value)
    $bitmap.Save("$layout\Images\$($logo.Key).png"); $bitmap.Dispose()
}
Set-Content "$layout\AppxManifest.xml" -Encoding utf8 @"
<?xml version="1.0" encoding="utf-8"?>
<Package xmlns="http://schemas.microsoft.com/appx/manifest/foundation/windows10"
  xmlns:uap="http://schemas.microsoft.com/appx/manifest/uap/windows10"
  xmlns:rescap="http://schemas.microsoft.com/appx/manifest/foundation/windows10/restrictedcapabilities"
  IgnorableNamespaces="uap rescap">
  <Identity Name="$name" Publisher="CN=Agentur Probe" Version="0.0.1.0" ProcessorArchitecture="x64" />
  <Properties><DisplayName>Agentur probe</DisplayName><PublisherDisplayName>Agentur probe</PublisherDisplayName><Logo>Images\StoreLogo.png</Logo></Properties>
  <Dependencies><TargetDeviceFamily Name="Windows.Desktop" MinVersion="10.0.17763.0" MaxVersionTested="10.0.26100.0" /></Dependencies>
  <Resources><Resource Language="en-US" /></Resources>
  <Applications><Application Id="App" Executable="Agentur.exe" EntryPoint="Windows.FullTrustApplication">
    <uap:VisualElements DisplayName="Agentur probe" Description="Agentur probe" BackgroundColor="transparent" AppListEntry="none"
      Square150x150Logo="Images\Square150x150Logo.png" Square44x44Logo="Images\Square44x44Logo.png" />
  </Application></Applications>
  <Capabilities><rescap:Capability Name="runFullTrust" /></Capabilities>
</Package>
"@

$files = 'inside-child', 'inside-grandchild', 'outside-child', 'outside-grandchild'
Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices;
[ComImport, Guid("2e941141-7f97-4756-ba1d-9decde894a3d"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface IApplicationActivationManager { int ActivateApplication([MarshalAs(UnmanagedType.LPWStr)] string id, [MarshalAs(UnmanagedType.LPWStr)] string args, int options, out uint pid); }
[ComImport, Guid("45BA127D-10A8-46EA-8AB7-56EA9078943C")] class Manager { }
public static class Activate { public static uint App(string id, string args) { uint pid; ((IApplicationActivationManager)new Manager()).ActivateApplication(id, args, 0, out pid); return pid; } }
'@
Import-Module Appx -UseWindowsPowerShell -WarningAction SilentlyContinue
Add-AppxPackage -Register "$layout\AppxManifest.xml"
try {
    $family = (Get-AppxPackage $name).PackageFamilyName
    $data = "$env:LOCALAPPDATA\Packages\$family"
    # Started as Start and the Store start it; and with everything it starts
    # held in the package, the worst case.
    $ways = [ordered]@{
        'as Start does' = { [void][Activate]::App("$family!App", '--probe-appdata') }
        'held inside' = { Invoke-CommandInDesktopPackage -PackageFamilyName $family -AppId App -Command "$layout\Agentur.exe" -Args '--probe-appdata' -PreventBreakaway }
    }
    $report = "$data\LocalState\probe.txt"
    foreach ($way in $ways.GetEnumerator()) {
        Remove-Item $report -ErrorAction SilentlyContinue
        foreach ($file in $files) { Remove-Item "$env:LOCALAPPDATA\agentur-probe-$file.txt", "$data\LocalCache\Local\agentur-probe-$file.txt" -ErrorAction SilentlyContinue }
        "== $($way.Key)"
        & $way.Value
        for ($i = 0; $i -lt 100 -and -not (Test-Path $report); $i++) { Start-Sleep -Milliseconds 200 }
        Start-Sleep -Milliseconds 300
        if (Test-Path $report) { Get-Content $report } else { 'no report' }
        foreach ($file in $files) {
            $real = Test-Path "$env:LOCALAPPDATA\agentur-probe-$file.txt"
            $private = Test-Path "$data\LocalCache\Local\agentur-probe-$file.txt"
            "${file}: real AppData $real, the package's own $private"
        }
    }
}
finally {
    Get-AppxPackage $name | Remove-AppxPackage
    foreach ($file in $files) { Remove-Item "$env:LOCALAPPDATA\agentur-probe-$file.txt" -ErrorAction SilentlyContinue }
}
"package left: $([bool](Get-AppxPackage $name))"
