$ErrorActionPreference = "Stop"

Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

$Root       = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoRoot   = Split-Path -Parent $Root
$BuildDir   = Join-Path $Root "build"
$DistDir    = Join-Path $Root "dist\twitch-redeem-fx\bin\64bit"
$TestObjDir = Join-Path $BuildDir "test_obj"
New-Item -ItemType Directory -Force -Path $BuildDir, $DistDir, $TestObjDir | Out-Null

# Repack Shadertastic .filter.shadertastic bundles directly from filters/*/ sources
$ShaderPacks = @(
    @{ Src = Join-Path $RepoRoot "filters\w_speed_slowmo";                      Dst = Join-Path $RepoRoot "w_speed_slowmo.filter.shadertastic" },
    @{ Src = Join-Path $RepoRoot "filters\face_detection_overdrive_laser_eyes"; Dst = Join-Path $RepoRoot "face_detection_overdrive_laser_eyes.filter.shadertastic" },
    @{ Src = Join-Path $RepoRoot "filters\phonk_edit";                          Dst = Join-Path $RepoRoot "phonk_edit.filter.shadertastic" },
    @{ Src = Join-Path $RepoRoot "filters\face_detection_thunder_aura";         Dst = Join-Path $RepoRoot "face_detection_thunder_aura.filter.shadertastic" },
    @{ Src = Join-Path $RepoRoot "filters\boss_tiktok_edit";                    Dst = Join-Path $RepoRoot "boss_tiktok_edit.filter.shadertastic" },
    @{ Src = Join-Path $RepoRoot "filters\face_detection_face_punch_v3";        Dst = Join-Path $RepoRoot "face_detection_face_punch_v3.filter.shadertastic" }
)
foreach ($sp in $ShaderPacks) {
    if (Test-Path $sp.Src) {
        if (Test-Path $sp.Dst) { Remove-Item -Force $sp.Dst }
        [System.IO.Compression.ZipFile]::CreateFromDirectory($sp.Src, $sp.Dst, [System.IO.Compression.CompressionLevel]::Optimal, $false)
    }
}

$VsWhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$VsPath = & $VsWhere -latest -property installationPath
if (-not $VsPath) { throw "Visual Studio not found." }
$VcVars = Join-Path $VsPath "VC\Auxiliary\Build\vcvars64.bat"

$ObsDef = @"
LIBRARY obs.dll
EXPORTS
    blog
    bfree
    obs_module_get_config_path
    obs_register_source_s
    obs_get_audio
    audio_output_get_sample_rate
    audio_output_get_channels
    obs_queue_task
    obs_enum_sources
    obs_enum_scenes
    obs_get_source_by_name
    obs_source_create
    obs_source_release
    obs_source_get_name
    obs_source_get_unversioned_id
    obs_source_get_output_flags
    obs_source_is_group
    obs_source_active
    obs_source_showing
    obs_source_get_width
    obs_source_get_height
    obs_source_get_filter_by_name
    obs_source_filter_add
    obs_source_filter_remove
    obs_source_enum_filters
    obs_source_set_enabled
    obs_source_enabled
    obs_scene_from_source
    obs_scene_add
    obs_scene_find_source
    obs_scene_find_source_recursive
    obs_sceneitem_set_visible
    obs_sceneitem_get_source
    obs_sceneitem_get_pos
    obs_sceneitem_set_pos
    obs_sceneitem_get_scale
    obs_sceneitem_get_bounds
    obs_sceneitem_set_bounds
    obs_sceneitem_get_bounds_type
    obs_sceneitem_set_bounds_type
    obs_sceneitem_set_bounds_alignment
    obs_sceneitem_get_alignment
    obs_sceneitem_get_crop
    obs_sceneitem_get_box_transform
    obs_sceneitem_get_rot
    obs_source_media_restart
    obs_source_media_stop
    obs_source_get_volume
    obs_source_set_volume
    obs_data_create
    obs_source_get_settings
    obs_source_update
    obs_data_set_string
    obs_data_get_string
    obs_data_set_int
    obs_data_set_double
    obs_data_get_double
    obs_data_set_default_double
    obs_data_set_bool
    obs_data_get_bool
    obs_data_set_default_bool
    obs_data_set_obj
    obs_data_release
    obs_properties_create
    obs_source_properties
    obs_properties_get
    obs_properties_destroy
    obs_property_button_clicked
    obs_properties_add_float_slider
    obs_properties_add_bool
"@

$FrontendDef = @"
LIBRARY obs-frontend-api.dll
EXPORTS
    obs_frontend_get_main_window_handle
    obs_frontend_get_current_scene
    obs_frontend_add_tools_menu_item
    obs_frontend_add_event_callback
    obs_frontend_remove_event_callback
"@

Set-Content -Path (Join-Path $BuildDir "obs.def") -Value $ObsDef -Encoding ASCII
Set-Content -Path (Join-Path $BuildDir "obs-frontend-api.def") -Value $FrontendDef -Encoding ASCII

$FinalSetup = Join-Path $RepoRoot "RedeemFX-Setup.exe"

$CmdScript = @"
@echo off
call "$VcVars" >nul
if errorlevel 1 exit /b 1

lib /nologo /def:"$BuildDir\obs.def" /out:"$BuildDir\obs.lib" /machine:x64
if errorlevel 1 exit /b 1

lib /nologo /def:"$BuildDir\obs-frontend-api.def" /out:"$BuildDir\obs-frontend-api.lib" /machine:x64
if errorlevel 1 exit /b 1

echo Compiling twitch-redeem-fx.dll (hot-reload proxy + audio pitch DSP)...
cl /nologo /std:c++20 /O2 /W4 /WX /EHsc /MD /utf-8 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX /LD ^
    "$Root\src\plugin_loader.cpp" ^
    /Fo"$BuildDir\plugin_loader.obj" ^
    /Fe"$DistDir\twitch-redeem-fx.dll" ^
    /link "$BuildDir\obs.lib" "$BuildDir\obs-frontend-api.lib" /IMPLIB:"$BuildDir\twitch-redeem-fx.lib"
if errorlevel 1 exit /b 1

echo Compiling redeemfx-core.dll (hot-reloadable core)...
cl /nologo /std:c++20 /O2 /W4 /WX /EHsc /MD /utf-8 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX /LD ^
    "$Root\src\config.cpp" ^
    "$Root\src\twitch_http.cpp" ^
    "$Root\src\twitch_eventsub.cpp" ^
    "$Root\src\emote_rain.cpp" ^
    "$Root\src\live_captions.cpp" ^
    "$Root\src\obs_executor.cpp" ^
    "$Root\src\plugin_ui.cpp" ^
    "$Root\src\plugin_main.cpp" ^
    /Fo"$BuildDir\\" ^
    /Fe"$DistDir\redeemfx-core.dll" ^
    /link "$BuildDir\obs.lib" "$BuildDir\obs-frontend-api.lib" winhttp.lib ws2_32.lib winmm.lib ole32.lib user32.lib gdi32.lib gdiplus.lib comctl32.lib shell32.lib advapi32.lib dwmapi.lib uxtheme.lib /IMPLIB:"$BuildDir\redeemfx-core.lib"
if errorlevel 1 exit /b 1

echo Compiling test_twitch_redeem_fx.exe...
cl /nologo /std:c++20 /O2 /W4 /WX /EHsc /MD /utf-8 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
    "$Root\tests\test_main.cpp" ^
    "$Root\src\config.cpp" ^
    "$Root\src\twitch_http.cpp" ^
    "$Root\src\twitch_eventsub.cpp" ^
    "$Root\src\emote_rain.cpp" ^
    /Fo"$TestObjDir\\" ^
    /Fe"$BuildDir\test_twitch_redeem_fx.exe" ^
    /link winhttp.lib ws2_32.lib
if errorlevel 1 exit /b 1

echo.
echo === Loader DLL Exports ===
dumpbin /nologo /exports "$DistDir\twitch-redeem-fx.dll" | findstr /C:"obs_module_"
echo === Core DLL Exports ===
dumpbin /nologo /exports "$DistDir\redeemfx-core.dll" | findstr /C:"redeemfx_core_"
echo.
echo === Running Automated Tests ===
"$BuildDir\test_twitch_redeem_fx.exe"
if errorlevel 1 exit /b 1

echo.
echo Compiling RedeemFX-Setup.exe...
rc /nologo /fo"$BuildDir\installer.res" "$Root\installer\installer.rc"
if errorlevel 1 exit /b 1

cl /nologo /std:c++20 /O2 /W4 /WX /EHsc /MT /utf-8 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
    "$Root\installer\installer.cpp" ^
    "$BuildDir\installer.res" ^
    /Fo"$BuildDir\installer.obj" ^
    /Fe"$Root\dist\RedeemFX-Setup.exe" ^
    /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /MANIFESTUAC:NO /MANIFESTINPUT:"$Root\installer\installer.manifest" user32.lib gdi32.lib gdiplus.lib comctl32.lib shell32.lib ole32.lib advapi32.lib dwmapi.lib uxtheme.lib
if errorlevel 1 exit /b 1

copy /Y "$Root\dist\RedeemFX-Setup.exe" "$FinalSetup" >nul
if errorlevel 1 exit /b 1
"@

$BatPath = Join-Path $BuildDir "run_build.bat"
Set-Content -Path $BatPath -Value $CmdScript -Encoding ASCII

& cmd.exe /c "`"$BatPath`""
if ($LASTEXITCODE -ne 0) {
    throw "Build failed with exit code $LASTEXITCODE"
}

Write-Host "`nBuild Succeeded!" -ForegroundColor Green
Write-Host "  Loader DLL : $DistDir\twitch-redeem-fx.dll"
Write-Host "  Core DLL   : $DistDir\redeemfx-core.dll"
Write-Host "  Setup EXE  : $FinalSetup"
