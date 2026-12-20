param(
    [string]$Out = "$PWD/dist-notifications",
    [ValidatePattern('^[0-9A-Fa-f]{40}$')][string]$CertificateThumbprint,
    [string]$TimestampUri
)
$ErrorActionPreference = 'Stop'
$project = Join-Path $PSScriptRoot 'LiteDock.NoticeCompanion.csproj'
$Out = [System.IO.Path]::GetFullPath($Out)
New-Item -ItemType Directory -Force $Out | Out-Null
$stage = Join-Path $env:TEMP ("litedock-notifications-" + [guid]::NewGuid())
New-Item -ItemType Directory $stage | Out-Null
try {
    dotnet publish $project -c Release -r win-x64 --self-contained false -o $stage
    if ($LASTEXITCODE -ne 0) { throw 'Companion build failed' }
    [xml]$manifest = Get-Content (Join-Path $PSScriptRoot 'AppxManifest.xml') -Raw
    if ($CertificateThumbprint) {
        $cert = Get-Item "Cert:\CurrentUser\My\$CertificateThumbprint"
        $manifest.Package.Identity.SetAttribute('Publisher', $cert.Subject)
    }
    $manifest.Save((Join-Path $stage 'AppxManifest.xml'))
    $assets = Join-Path $stage 'Assets'
    New-Item -ItemType Directory $assets | Out-Null
    Add-Type -AssemblyName System.Drawing
    foreach ($pair in @(@('Store.png',50),@('Small.png',44),@('Large.png',150))) {
        $n = [int]$pair[1]
        $bitmap = [System.Drawing.Bitmap]::new($n,$n)
        $g = [System.Drawing.Graphics]::FromImage($bitmap)
        $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
        $g.Clear([System.Drawing.Color]::Transparent)
        $blue = [System.Drawing.SolidBrush]::new([System.Drawing.Color]::FromArgb(59,99,218))
        $g.FillEllipse($blue,[single]($n*.08),[single]($n*.08),[single]($n*.84),[single]($n*.84))
        for ($i=0; $i -lt 3; $i++) {
            $g.FillRectangle([System.Drawing.Brushes]::White,[single]($n*.28),[single]($n*(.34 + $i*.125)),[single]($n*.44),[single]($n*.045))
        }
        $bitmap.Save((Join-Path $assets $pair[0]),[System.Drawing.Imaging.ImageFormat]::Png)
        $blue.Dispose(); $g.Dispose(); $bitmap.Dispose()
    }
    $sdk = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin'
    $tools = Get-ChildItem $sdk -Directory | Sort-Object Name -Descending |
        ForEach-Object { Join-Path $_.FullName 'x64' } |
        Where-Object { Test-Path (Join-Path $_ 'MakeAppx.exe') } | Select-Object -First 1
    if (-not $tools) { throw 'Windows SDK packaging tools are required.' }
    $name = if ($CertificateThumbprint) { 'LiteDock.Notifications.msix' } else { 'LiteDock.Notifications.unsigned.msix' }
    $file = Join-Path $Out $name
    & (Join-Path $tools 'MakeAppx.exe') pack /o /d $stage /p $file
    if ($LASTEXITCODE -ne 0) { throw 'MSIX packaging failed' }
    if ($CertificateThumbprint) {
        $signTool = Join-Path $tools 'SignTool.exe'
        $parameters = @('sign', '/sha1', $CertificateThumbprint, '/fd', 'SHA256')
        if ($TimestampUri) {
            $timestamp = [Uri]$TimestampUri
            if (-not $timestamp.IsAbsoluteUri -or $timestamp.Scheme -ne 'https') { throw 'Use an HTTPS timestamp service.' }
            $parameters += @('/tr', $TimestampUri, '/td', 'SHA256')
        }
        & $signTool @parameters $file
        if ($LASTEXITCODE -ne 0) { Remove-Item -LiteralPath $file; throw 'Signing failed' }
        & $signTool verify /pa /v $file
        if ($LASTEXITCODE -ne 0) { Remove-Item -LiteralPath $file; throw 'Package signature verification failed' }
    }
    Write-Output $file
} finally {
    Remove-Item -Recurse -Force $stage -ErrorAction SilentlyContinue
}
