# Builds Lost Planet 3 VR: the 64-bit OpenXR host, the 32-bit game layer (d3d9.dll) and the installer.
# Needs llvm-mingw, the OpenXR SDK (loader) and MinHook in one tools folder:
#   <Tools>\llvm-mingw\<release folder>      https://github.com/mstorsjo/llvm-mingw
#   <Tools>\openxr-loader                    OpenXR loader NuGet package (include\, native\x64\release\)
#   <Tools>\minhook\<source folder>          https://github.com/TsudaKageyu/minhook
# Output goes to .\build
param([Parameter(Mandatory = $true)][string]$Tools)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot; $src = Join-Path $root 'src\mod'; $out = Join-Path $root 'build'
New-Item -ItemType Directory -Force $out | Out-Null
$llvm = (Get-ChildItem -LiteralPath "$Tools\llvm-mingw" -Directory | Select-Object -First 1).FullName
$xr = "$Tools\openxr-loader"
$mh = (Get-ChildItem -LiteralPath "$Tools\minhook" -Directory | Select-Object -First 1).FullName
$obj = Join-Path $env:TEMP 'lp3vr-obj'; New-Item -ItemType Directory -Force $obj | Out-Null

# 64-bit host
& "$llvm\bin\x86_64-w64-mingw32-clang++.exe" -std=c++17 -O2 -mwindows -static -I "$xr\include" "$src\host.cpp" `
  "$xr\native\x64\release\lib\openxr_loader.lib" -ld3d11 -ldxgi -luuid -o "$out\lp3vr-host.exe"
if ($LASTEXITCODE -ne 0) { throw 'host build failed' }
Copy-Item -LiteralPath "$xr\native\x64\release\bin\openxr_loader.dll" -Destination "$out\openxr_loader.dll" -Force

# 32-bit game layer
$objs = @()
foreach ($c in "$mh\src\buffer.c", "$mh\src\hook.c", "$mh\src\trampoline.c", "$mh\src\hde\hde32.c") {
  $o = Join-Path $obj ((Split-Path $c -Leaf) + '.o')
  & "$llvm\bin\i686-w64-mingw32-clang.exe" -O2 -c -I "$mh\include" -I "$mh\src" $c -o $o
  if ($LASTEXITCODE -ne 0) { throw "minhook $c" }; $objs += $o }
& "$llvm\bin\i686-w64-mingw32-clang++.exe" -std=c++17 -O2 -shared -static -I "$mh\include" "$src\layer.cpp" @objs "$src\d3d9.def" `
  -luser32 -lgdi32 -lshell32 -lkernel32 -o "$out\d3d9.dll"
if ($LASTEXITCODE -ne 0) { throw 'layer build failed' }

# installer (embeds the three files above)
Push-Location (Join-Path $root 'src\installer')
try {
  & "$llvm\bin\x86_64-w64-mingw32-windres.exe" installer.rc -O coff -o "$obj\installer.res.o"
  if ($LASTEXITCODE -ne 0) { throw 'installer resources failed' }
  & "$llvm\bin\x86_64-w64-mingw32-clang++.exe" -std=c++17 -O2 -mwindows -municode -static -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -DNTDDI_VERSION=0x0A000006 `
    installer.cpp "$obj\installer.res.o" -lbcrypt -lcomctl32 -lshell32 -lole32 -ladvapi32 -luser32 -lgdi32 -lgdiplus -o "$out\LP3VR-Installer.exe"
  if ($LASTEXITCODE -ne 0) { throw 'installer build failed' }
} finally { Pop-Location }
"built: $out"
