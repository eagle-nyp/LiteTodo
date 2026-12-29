param([string]$Zig='zig',[switch]$Test,[switch]$Probe)
$ErrorActionPreference='Stop'
$dir=$PSScriptRoot
$out=Join-Path $dir 'bin'
if(!(Test-Path -LiteralPath $out)){New-Item -ItemType Directory -Path $out | Out-Null}
$opts=@('cc','-target','x86_64-windows-gnu','-std=c++17','-fno-exceptions','-fno-rtti','-Os','-s','-Wall','-Wextra')
if($Test){
    & $Zig @opts "$dir\tests.cpp" -o "$out\store-test.exe"
    if($LASTEXITCODE){throw 'Test build failed'}
    & "$out\store-test.exe"
    if($LASTEXITCODE){throw 'Storage test failed'}
    return
}
$resource="$dir\app.rc"
$opts+=@('-ld3d11','-ldcomp','-ldxgi')
if($Probe){$opts+=@('-DPROBE','-ldwmapi');$name='probe'}else{
    $opts+='-Wl,--subsystem,windows';$name='LiteTodo-1.1.0'
}
& $Zig @opts "-I$dir" "$dir\main.cpp" $resource -luser32 -lgdi32 -lshell32 -ladvapi32 -lpsapi -lole32 -luuid -o "$out\$name.exe"
if($LASTEXITCODE){throw 'App build failed'}
if($Probe){
    $oldTmp=$env:TMP; $oldTemp=$env:TEMP
    try {
        $run=Join-Path $out ('probe-'+[guid]::NewGuid().ToString('N'))
        $env:TMP=$env:TEMP=(New-Item -ItemType Directory -Path $run).FullName
        & "$out\probe.exe" launch
        if($LASTEXITCODE){throw 'Launcher test failed'}
        & "$out\probe.exe" migration
        if($LASTEXITCODE){throw 'Order migration test failed'}
        & "$out\probe.exe" 96 layer
        if($LASTEXITCODE){throw 'Desktop layer test failed'}
        & "$out\probe.exe" host
        if($LASTEXITCODE){throw 'Cross-process desktop host test failed'}
        & "$out\probe.exe" opacity
        if($LASTEXITCODE){throw 'Desktop opacity test failed'}
        foreach($scale in 96,120,144,168,192,216,240,288){
            $env:TMP=$env:TEMP=(New-Item -ItemType Directory -Path "$run\$scale" -Force).FullName
            & "$out\probe.exe" $scale interactions
            if($LASTEXITCODE){throw "Interaction test failed at $scale DPI"}
            & "$out\probe.exe" $scale
            if($LASTEXITCODE){throw "UI test failed at $scale DPI"}
        }
    } finally { $env:TMP=$oldTmp; $env:TEMP=$oldTemp }
}
