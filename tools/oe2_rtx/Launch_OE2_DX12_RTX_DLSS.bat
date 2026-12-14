@echo off
setlocal
pushd "%~dp0" || exit /b 1
"%~dp0oex86_64.exe" +set fs_game oe2 +set r_rendererDefault renderer_dx12_RTX +set r_id4RayLighting 1 +set r_useDLSS 1 +set r_dlssQuality 1 +set r_useDLSSFrameGen 0 +set oe_rtxSyncGame 1
set "oeExitCode=%errorlevel%"
popd
exit /b %oeExitCode%
