# Renderer backends

The built-in src/renderer remains the OpenGL/idTech3 renderer and is the
default. The optional Windows DX12 RTX renderer is a separate module in
src/renderer_dx12_rtx; its project is vs2022/renderer_dx12_rtx.vcxproj.
The solution builds build/renderer_dx12_RTXx86_64.dll, copies its HLSL
shaders under build/base/shaders, and stages DXC runtime libraries.

Select it with r_renderer renderer_dx12_RTX and restart video. Use
r_renderer opengl to return to the built-in backend. If loading the optional
DLL fails, the client keeps running with OpenGL.

The current NeoRend port ray traces standard idTech3 BSP geometry. DS map
geometry still enters through the OEDS scene-poly path and is drawn as screen
geometry; this integration does not yet provide ray-traced DS-world lighting.
