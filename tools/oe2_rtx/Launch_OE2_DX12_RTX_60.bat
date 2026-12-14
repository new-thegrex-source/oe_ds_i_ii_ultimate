@echo off
setlocal
pushd "%~dp0" || exit /b 1
"%~dp0oex86_64.exe" +set fs_game oe2 +set r_rendererDefault renderer_dx12_RTX +set r_id4RayLighting 1 +set r_mode -1 +set r_width 1920 +set r_height 1080 +set r_useDLSSFrameGen 0 +set r_useDLSS 0 +set r_useTAA 0 +set r_useFXAA 0 +set r_useHBAOplus 0 +set r_oeDarkMode 1 +set r_oeRTXLightingQuality 2 +set r_oeGrassDensity 3 +set oe_rtxSyncGame 1 +set com_maxfps 120 +set r_fullscreen 0 +set r_swapInterval 0
set "oeExitCode=%errorlevel%"
popd
exit /b %oeExitCode%
