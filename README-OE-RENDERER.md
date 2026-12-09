# Граница отрисовки Орков

`src/renderer/tr_oe_raster.c` выполняет программную RGB565-растеризацию:
заливку и копирование bitmap, вертикальные текстурные полосы стен и спрайтов,
их смешивание, перспективную выборку текстур пола и потолка, 2D-смешивание
обеих игр, fade/tint, линии/окружности/прямоугольники, подготовку палитр,
перевод BMP и индексированных flat-текстур в RGB565 и grayscale.

Игровые модули OE1/OE2 отправляют синхронные операции через OE_TRAP_RASTER,
OE_TRAP_SPAN OE_TRAP_FLAT, OE_TRAP_PALETTE и OE_TRAP_CONVERT. Описание операции не содержит нативных указателей.
Буферы передаются отдельными аргументами; host проверяет размеры и границы
VM, а таблица текстур пола преобразуется с учётом размера указателя DLL/QVM.
Движок не сохраняет указатели в память модуля после возврата из syscall.

В cgame остаются проекция стен/спрайтов в набор полос, обход BSP Орков,
видимость, глубина/окклюзия, отметки автомапы и другие игровые последствия
обхода сцены. UI и HUD также остаются в cgame как код формирования команд: он выбирает
изображения/глифы и их координаты, но пиксели рисует renderer. Декодирование
цветных пикселей BMP/flat и циклы по экранному framebuffer перенесены.

Путь Quake 3/RTCW IBSP и OpenGL-рендерер мира не используют эти операции.
Файлы tr_bsp/tr_world/tr_surface и refexport для этого переноса не менялись.
Оригинальные формулы RGB565 и целочисленной перспективы сохранены.

Проверки: tests/oe_3d_test.vcxproj и tests/oe2_3d_test.vcxproj сравнивают
результаты с сохранёнными исходными функциями для всех режимов полос,
пола/потолка, однородных и поклеточных текстур. tests/raster_test.vcxproj
проверяет 32000 сочетаний обрезки bitmap, прозрачности и масштаба.

Сборка: vs2022/oe.sln, Release|x64. Новые EXE и игровые модули должны
распространяться вместе: старый движок не реализует новые syscall.

На картах id Tech 4 в DX12 RTX доступны TAAU и NVIDIA DLSS. TAAU
(`r_useTAA 1`) трассирует сцену в 2/3 разрешения по каждой оси и
восстанавливает её с учётом предыдущего кадра. DLSS (`r_useDLSS 1`)
использует `r_dlssQuality` со значениями 0 (Quality), 1 (Balanced), 2 (Performance).
Генерация кадров (`r_useDLSSFrameGen 1`) работает вместе с DLSS на
поддерживаемом адаптере. Счётчик FPS отдельно выводит частоту показа,
рендера и обновления игры.

Для генерации кадров при сборке нужен архив Streamline SDK 2.14.16
из [релизов NVIDIA](https://github.com/NVIDIA-RTX/Streamline/releases/tag/v2.14.16).
Распакуйте его в `$(NvidiaSdkRoot)\StreamlineSDK` или укажите
`/p:StreamlineSdkRoot=...`. MSBuild копирует нужные DLL рядом с exe.

Дополнительные проверки переноса: tests/oe_image_test.vcxproj,
tests/oe2_image_test.vcxproj (4352 сочетания смешивания/масштабирования/обрезки
на игру), tests/remaining_raster_test.vcxproj (16000 примитивов, 256 fade,
индексированные преобразования), tests/oe1_palette_test.vcxproj и
tests/oe2_palette_test.vcxproj (512 комбинаций палитры/эффектов на игру).
Контрольные кадры до/после для OE1/OE2 через DLL/QVM совпали побайтно.
tests/generate_renderer_bsp.py генерирует самостоятельные тестовые IBSP46/47;
оба открыты движком через map. Это не проверка всех материалов реальной RTCW.


GPU HD weapons (oe/oe2, native module): `oe_gpuWeapons 1` uploads each
normal weapon frame once and draws a filtered GPU quad between the 3D scene
and the CPU HUD overlay. `oe_gpuWeapons 0` selects the RGB565 compatibility
path for comparisons. There is no change to game visibility, automap, BSP
traversal, or Quake 3 BSP rendering.

Pending GPU sprites are replayed into the legacy surface before a blend,
tint, fade, indexed span, or copy from that surface needs their pixels.
Incompatible view sizes and cache eviction also fall back to the same
legacy operation. Special weapon effects therefore retain their original
RGB565 formulas. This change does not remove the remaining CPU HUD backend.
GPU filtering uses the original HD image with edge colour bleed to protect
transparent outlines; interpolation may differ slightly from RGB565 output.

The transparent HUD conversion uses a colour lookup table and a constant
key-colour row path. `tests/overlay_test.vcxproj` compares every output byte
against the previous conversion, including transparency and row padding.

`oe_renderStats reset`, followed later by `oe_renderStats`, reports game
update frequency and average CPU time for game ticks, overlay preparation
and HD weapon rasterization. `oe_gpuWeaponStats` reports queued, presented
and CPU fallback sprites (append `reset` to reset counters).
`tests/gpu_weapons_integration.py --width 2560 --height 1440 --real-time`
compares both weapon paths using the normal game timer and isolated config.
Use `--maps 1` to exercise converted DS geometry. Benchmark windows are
hidden to keep physical mouse/controller input out of the measurements.


Control run on this PC at 2560x1440, normal game clock, oe_moveMode 0:
CPU HD weapons before the final HUD optimization: OE1 18.29 game updates/s,
OE2 12.18. GPU HD weapons plus the optimized HUD sampler: OE1 35.34,
OE2 19.69. These are measured new game frames, not window redraws.
CPU game-tick time fell from 37.4/39.0 ms to 8.4/8.7 ms respectively.
The original 15 ms / 40 ms game timer and simulation timing are retained;
these results do not imply a 60 Hz OE2 simulation.

OE_VCLOCK is enabled by presence, including the string "0". The real-time
benchmark removes this environment variable entirely. Runs with virtual
clock may deliberately play in slow motion when rendering cannot keep up;
they are used for deterministic image comparisons, not real-time FPS claims.


## Optional DX12 RTX backend

The Windows solution includes renderer_dx12_rtx, sourced from the NeoRend
port in C:\OERE2. It builds to build/renderer_dx12_RTXx86_64.dll and
stages dxcompiler.dll, dxil.dll, and the HLSL shaders alongside the
executable. The renderer is opt-in: set r_renderer renderer_dx12_RTX and
run vid_restart; r_renderer opengl restores the built-in OpenGL renderer.

OEDS Options has an RTX lighting toggle. On enables the DX12 RTX backend
and sets r_oeRTXrenderer 1; Off returns to OpenGL and sets it to 0. DX12
requires a supported DirectX 12 ray-tracing GPU and drivers.

OE2 BREW also has `r_oe_remasteredlighting` (Options menu: Remastered
lighting). It adds colored dynamic lights at the sprite emitters identified
by the Orcs & Elves II Remastered source table; Off (`0`) leaves the original
lighting path unchanged. This requires the hardware scene renderer
(`oe_renderer 1`). OE1 BREW is not enabled yet: its sprite IDs and emitters
need to be matched against that game's assets before reusing the OE2 table.
Lighting is evaluated per vertex on the native scene polygons and smoothly
interpolated across them. The upstream port also computes per-pixel occlusion
and contact shading; those shadow and ambient-occlusion effects are not in
this first integration, so it will look different from the web port.

Current limitation: the copied NeoRend backend ray traces idTech3 BSP worlds,
but native DS maps still use the existing scene-poly screen path. Thus the
toggle selects the RTX renderer, but realistic ray-traced lighting for DS
maps still needs a separate geometry/light integration pass.
