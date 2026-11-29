cmake_minimum_required(VERSION 3.22)
project(OeIosRpg LANGUAGES C CXX)

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "The native iOS RPG modules currently target Windows x64.")
endif()

include(FetchContent)
get_filename_component(OE_ROOT "../.." ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
set(OE_RPG_OUTPUT_ROOT "${OE_ROOT}/build" CACHE PATH "Output root for the game modules")
option(OE_RPG_SANITIZE "Instrument game modules with MSVC AddressSanitizer" OFF)
find_package(OpenGL REQUIRED)

FetchContent_Declare(d2_source GIT_REPOSITORY https://github.com/Erick194/DoomIIRPG-RE.git
    GIT_TAG ba6227d82c4f70ec46453c803ce2ded1b519b1fc SOURCE_SUBDIR oe_unused)
FetchContent_Declare(wolf_source GIT_REPOSITORY https://github.com/Erick194/WolfensteinRPG-RE.git
    GIT_TAG 444675dc55e24d031b152d6478adae8b47a3aac9 SOURCE_SUBDIR oe_unused)
FetchContent_Declare(openal_source GIT_REPOSITORY https://github.com/kcat/openal-soft.git
    GIT_TAG b621b5fce739525418f36e0474a46f9e1cab5e64)
set(LIBTYPE STATIC CACHE STRING "" FORCE)
set(ALSOFT_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ALSOFT_UTILS OFF CACHE BOOL "" FORCE)
set(ALSOFT_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(d2_source wolf_source openal_source)

function(oe_add_ios_rpg target game source)
    set(staged "${CMAKE_CURRENT_BINARY_DIR}/${game}-src")
    file(MAKE_DIRECTORY "${staged}")
    file(GLOB inputs CONFIGURE_DEPENDS "${source}/src/*.h" "${source}/src/*.cpp" "${source}/src/*.c")
    set(sources)
    foreach(input IN LISTS inputs)
        get_filename_component(name "${input}" NAME)
        if(name MATCHES "^(Main|SDLGL|ZipFile)\\.cpp$")
            continue()
        endif()
        file(READ "${input}" source_text)
        if(name STREQUAL "App.cpp")
            # The client owns error reporting and the applet lifetime.
            string(FIND "${source_text}" "SDL_SetWindowFullscreen(CAppContainer::getInstance()->sdlGL->window, 0);" first)
            string(FIND "${source_text}" "exit(0);" last)
            if(first LESS 0 OR last LESS first)
                message(FATAL_ERROR "Applet error handler changed in ${input}")
            endif()
            string(SUBSTRING "${source_text}" 0 "${first}" before)
            math(EXPR last "${last} + 8")
            string(SUBSTRING "${source_text}" "${last}" -1 after)
            set(source_text "${before}throw std::runtime_error(errMsg);${after}")
            if(game STREQUAL "d2rpg")
                string(REPLACE "inputStream->data + inputStream->cursor" "inputStream->getTop()"
                    source_text "${source_text}")
            endif()
        elseif(name STREQUAL "CombatEntity.cpp")
            string(FIND "${source_text}" "int CombatEntity::getStat(" first)
            string(FIND "${source_text}" "void CombatEntity::loadState(" last)
            if(first LESS 0 OR last LESS first)
                message(FATAL_ERROR "Combat stat methods changed in ${input}")
            endif()
            string(SUBSTRING "${source_text}" 0 "${first}" before)
            string(SUBSTRING "${source_text}" "${last}" -1 after)
            set(source_text "#include \"rpg_combat.h\"\n${before}${after}")
            if(game STREQUAL "d2rpg")
                string(REPLACE "std::min(((171 * dmgStrMin >> 8) + 1) / 2, ce2->getStat(Enums::STAT_ARMOR))"
                    "RpgCombat_ArmorLoss(dmgStrMin, ce2->getStat(Enums::STAT_ARMOR), 1)" source_text "${source_text}")
            else()
                string(REPLACE "std::min((87 * dmgStrMin) >> 8, ce2->getStat(Enums::STAT_ARMOR))"
                    "RpgCombat_ArmorLoss(dmgStrMin, ce2->getStat(Enums::STAT_ARMOR), 0)" source_text "${source_text}")
            endif()
            string(REPLACE "damage - (ce2->getStatPercent(Enums::STAT_DEFENSE) * damage >> 8)"
                "RpgCombat_Defend(damage, ce2->getStat(Enums::STAT_DEFENSE))" source_text "${source_text}")
            string(REGEX REPLACE "app->combat->crHitChance = \\(stat - stat2 << 8\\) / 100;[ \r\n]+app->combat->crHitChance -= 16 \\* n7;[ \r\n]+if \\(app->combat->crHitChance < 1\\) \\{[ \r\n]+app->combat->crHitChance = 1;[ \r\n]+\\}"
                "app->combat->crHitChance = RpgCombat_HitChance(stat, stat2, n7);" source_text "${source_text}")
            foreach(rule IN ITEMS ArmorLoss Defend HitChance)
                if(NOT source_text MATCHES "RpgCombat_${rule}\\(")
                    message(FATAL_ERROR "Combat formula ${rule} changed in ${input}")
                endif()
            endforeach()
        elseif(name STREQUAL "JavaStream.cpp")
            # Save directory is already created by the module. Never run a shell.
            string(FIND "${source_text}" "struct stat sb;" first)
            string(FIND "${source_text}" "system(command);" last)
            if(first LESS 0 OR last LESS first)
                message(FATAL_ERROR "Save directory setup changed in ${input}")
            endif()
            math(EXPR last "${last} + 16")
            string(SUBSTRING "${source_text}" 0 "${first}" before)
            string(SUBSTRING "${source_text}" "${last}" -1 after_system)
            string(REGEX REPLACE "^[ \r\n\t]*}" "" after "${after_system}")
            set(source_text "${before}${after}")
        elseif(name STREQUAL "JavaStream.h")
            string(REGEX REPLACE "static constexpr const char\\* dir = [^;]+;" "extern const char *dir;" source_text "${source_text}")
        elseif(name STREQUAL "Render.h")
            string(REPLACE "uint8_t* nodePolys;" "uint8_t* nodePolys;\n    int nodePolySize;"
                source_text "${source_text}")
        elseif(name STREQUAL "Canvas.cpp")
            set(source_text "extern \"C\" int OeRpgStepCostsTurn(void);\n${source_text}")
            string(REPLACE "this->uncoverAutomap();\n\t\tapp->game->advanceTurn();\n\t}\n\telse if (this->state == Canvas::ST_AUTOMAP)"
                "this->uncoverAutomap();\n\t\tif (OeRpgStepCostsTurn()) app->game->advanceTurn();\n\t}\n\telse if (this->state == Canvas::ST_AUTOMAP)"
                source_text "${source_text}")
        elseif(name STREQUAL "Render.cpp")
            set(source_text "#include \"tr_rpg_map_format.h\"\n#include \"TGLVert.h\"\nextern \"C\" int OeRpgWalkView(int *,int *,int *);\nextern \"C\" int OeRpgLookPitch(void);\nextern \"C\" void OeRpgCaptureBegin(int,int,int,int,int,int,int,int);\nextern \"C\" void OeRpgCaptureTexture(int,int,int,int,int,const unsigned char*,const unsigned short*,int);\nextern \"C\" void OeRpgCapturePolygon(int,const TGLVert*,int);\n${source_text}")
            string(REPLACE "void Render::render(int viewX, int viewY, int viewZ, int viewAngle, int viewPitch, int viewRoll, int viewFov) {"
                "void Render::render(int viewX, int viewY, int viewZ, int viewAngle, int viewPitch, int viewRoll, int viewFov) {\n    const bool walking = OeRpgWalkView(&viewX, &viewY, &viewAngle) != 0;\n    viewPitch = (viewPitch + OeRpgLookPitch()) & 1023;"
                source_text "${source_text}")
            string(REPLACE "if (!this->skipViewNudge) {" "if (!walking && !this->skipViewNudge) {" source_text "${source_text}")
            string(REPLACE "app->tinyGL->setView(this->viewX, this->viewY, this->viewZ, viewAngle, viewPitch, viewRoll, viewFov, viewAspect);"
                "app->tinyGL->setView(this->viewX, this->viewY, this->viewZ, viewAngle, viewPitch, viewRoll, viewFov, viewAspect);\n    OeRpgCaptureBegin(this->viewX, this->viewY, this->viewZ, viewAngle, app->tinyGL->viewportX, app->tinyGL->viewportY, app->tinyGL->viewportWidth, app->tinyGL->viewportHeight);"
                source_text "${source_text}")
            string(REPLACE "app->tinyGL->tMask = (app->tinyGL->tHeight - 1) * app->tinyGL->sWidth;"
                "app->tinyGL->tMask = (app->tinyGL->tHeight - 1) * app->tinyGL->sWidth;\n    if (app->tinyGL->mediaID >= 0) OeRpgCaptureTexture(app->tinyGL->mediaID + 1, app->tinyGL->sWidth, app->tinyGL->tHeight, app->tinyGL->textureBaseSize, app->tinyGL->paletteBaseSize, app->tinyGL->textureBase, app->tinyGL->paletteBase ? app->tinyGL->paletteBase[0] : nullptr, app->tinyGL->paletteTransparentMask);"
                source_text "${source_text}")
            string(REPLACE "void Render::RegisterMedia(int n) {"
                "void Render::RegisterMedia(int n) {\n    if (n < 0 || n + 1 >= MEDIA_MAX_MAPPINGS || mediaMappings[n] < 0 || mediaMappings[n + 1] > MEDIA_MAX_IMAGES) return;"
                source_text "${source_text}")
            string(REPLACE "void Render::draw2DSprite(int tileNum, int frame, int x, int y, int flags, int renderMode, int renderFlags, int scaleFactor) {"
                "void Render::draw2DSprite(int tileNum, int frame, int x, int y, int flags, int renderMode, int renderFlags, int scaleFactor) {\n    auto *viewport = CAppContainer::getInstance()->app->tinyGL;\n    if (viewport->viewportWidth <= 0 || viewport->viewportHeight <= 0) viewport->resetViewPort();\n    if (viewport->viewportWidth <= 0 || viewport->viewportHeight <= 0) return;"
                source_text "${source_text}")
            string(REPLACE "int viewAspect = (viewFov << 14)"
                "if (app->tinyGL->viewportWidth <= 0 || app->tinyGL->viewportHeight <= 0) app->tinyGL->resetViewPort();\n    if (app->tinyGL->viewportWidth <= 0 || app->tinyGL->viewportHeight <= 0) return;\n    if (viewFov <= 0) viewFov = 281;\n    int viewAspect = (viewFov << 14)"
                source_text "${source_text}")
            string(REPLACE "(polyFlags & Enums::POLY_FLAG_VERTS_MASK) + 2;"
                "RPG_MAP_POLY_VERTS(polyFlags);"
                source_text "${source_text}")
            string(REPLACE "this->nodePolys = new uint8_t[dataSizePolys];"
                "this->nodePolySize = dataSizePolys;\n    this->nodePolys = new uint8_t[dataSizePolys];"
                source_text "${source_text}")
            string(REPLACE "int meshCount = this->nodePolys[offset++];"
                "if (!this->nodePolys || offset >= this->nodePolySize) return;\n    int meshCount = this->nodePolys[offset++];"
                source_text "${source_text}")
            string(REPLACE "uint16_t uVar3 = this->nodePolys[offset + 4]"
                "if (this->nodePolySize - offset < 6 || std::memcmp(this->nodePolys + offset, \"mesh\", 4)) return;\n        uint16_t uVar3 = this->nodePolys[offset + 4]"
                source_text "${source_text}")
            string(REPLACE "int polyFlags = this->nodePolys[offset++];"
                "if (offset >= this->nodePolySize) return;\n            int polyFlags = this->nodePolys[offset++];"
                source_text "${source_text}")
            string(REPLACE "int numVerts = RPG_MAP_POLY_VERTS(polyFlags);"
                "int numVerts = RPG_MAP_POLY_VERTS(polyFlags);\n            if (this->nodePolySize - offset < 5 * numVerts) return;"
                source_text "${source_text}")
            string(FIND "${source_text}" "if (numVerts == 2) {" rect_begin)
            string(FIND "${source_text}" "app->tinyGL->drawModelVerts(app->tinyGL->mv, numVerts);" rect_end)
            if(rect_begin LESS 0 OR rect_end LESS rect_begin)
                message(FATAL_ERROR "BSP polygon renderer changed in ${input}")
            endif()
            string(SUBSTRING "${source_text}" 0 "${rect_begin}" before)
            string(SUBSTRING "${source_text}" "${rect_end}" -1 after)
            set(source_text "${before}if (numVerts == 2) {
                const int axis = RPG_MAP_POLY_AXIS(polyFlags);
                if (axis == 3) return;
                auto *v = app->tinyGL->mv;
                v[2] = v[1];
                v[3] = v[0];
                if (axis == 0) { v[1].x = v[0].x; v[3].x = v[2].x; }
                if (axis == 1) { v[1].y = v[0].y; v[3].y = v[2].y; }
                if (axis == 2) { v[1].z = v[0].z; v[3].z = v[2].z; }
                if (polyFlags & RPG_MAP_POLY_U_DELTA) { v[1].s = v[0].s; v[3].s = v[2].s; }
                else { v[1].t = v[0].t; v[3].t = v[2].t; }
                numVerts = 4;
            }
            ${after}")
            # Scripted surfaces can reference media omitted from the map's preload list.
            string(REPLACE "this->FinalizeMedia();"
                "for (int media = 0; media < MEDIA_MAX_IMAGES; ++media) {\n        if (!(mediaPalColors[media] & MEDIA_FLAG_REFERENCE)) mediaPalColors[media] |= MEDIA_PALETTE_REGISTERED;\n        if (!(mediaTexelSizes[media] & MEDIA_FLAG_REFERENCE)) mediaTexelSizes[media] |= MEDIA_TEXELS_REGISTERED;\n    }\n    this->FinalizeMedia();"
                source_text "${source_text}")
            string(REPLACE "new uint16_t[n4];" "new uint16_t[n4 < 256 ? 256 : n4]();" source_text "${source_text}")
            string(REPLACE "int n4 = this->mediaMappings[n] + n2;"
                "if (n < 0 || n >= MEDIA_MAX_MAPPINGS || !this->mediaMappings || this->mediaMappings[n] < 0) return;\n    int n4 = this->mediaMappings[n] + n2;\n    if (n4 < 0 || n4 >= MEDIA_MAX_IMAGES) return;\n    if (n != Enums::TILENUM_SKY_BOX) {\n        const unsigned pal = this->mediaPalColors[n4] & 0x3FFF;\n        const unsigned tex = this->mediaTexelSizes[n4] & 0x3FFF;\n        if (pal >= MEDIA_MAX_IMAGES || tex >= MEDIA_MAX_IMAGES || !this->mediaPalettes[pal][0] || !this->mediaTexels[tex]) {\n            app->tinyGL->span = nullptr;\n            return;\n        }\n    }"
                source_text "${source_text}")
        elseif(name STREQUAL "GLES.h")
            string(REPLACE "MAX_GLVERTS = 16" "MAX_GLVERTS = 32" source_text "${source_text}")
            string(REPLACE "quad_indexes[42]" "quad_indexes[(MAX_GLVERTS - 2) * 3]" source_text "${source_text}")
        elseif(name STREQUAL "GLES.cpp")
            string(REPLACE "i = 2; i < 16;" "i = 2; i < MAX_GLVERTS;" source_text "${source_text}")
            # The HUD also uses client arrays and leaves pointers to its stack vertices.
            string(REPLACE "glDrawElements(GL_TRIANGLES,"
                "glVertexPointer(4, GL_FLOAT, sizeof(Vertex), this->immediate);\n        glTexCoordPointer(2, GL_FLOAT, sizeof(Vertex), this->immediate[0].st);\n        glEnableClientState(GL_VERTEX_ARRAY);\n        glEnableClientState(GL_TEXTURE_COORD_ARRAY);\n        glDrawElements(GL_TRIANGLES,"
                source_text "${source_text}")
        elseif(name STREQUAL "TinyGL.cpp")
            set(source_text "#include \"TGLVert.h\"\nextern \"C\" void OeRpgCapturePolygon(int,const TGLVert*,int);\nextern \"C\" int OeRpgCaptureTinyGLActive(void);\n${source_text}")
            string(REPLACE "void TinyGL::drawModelVerts(TGLVert* array, int n) {\n\tApplet* app = CAppContainer::getInstance()->app;\n\n\tif ((app->render->renderMode & 0x1) == 0x0) {"
                "void TinyGL::drawModelVerts(TGLVert* array, int n) {\n\tApplet* app = CAppContainer::getInstance()->app;\n\tif ((app->render->renderMode & 0x1) == 0x0) return;\n\tOeRpgCapturePolygon(this->mediaID + 1, array, n);\n\tif (!OeRpgCaptureTinyGLActive()) return;\n\n\tif ((app->render->renderMode & 0x1) == 0x0) {"
                source_text "${source_text}")
            string(REPLACE "new uint16_t[256];" "new uint16_t[256]();" source_text "${source_text}")
            string(REPLACE "uint16_t* TinyGL::getFogPalette(int i) {"
                "uint16_t* TinyGL::getFogPalette(int i) {\n    if (!paletteBase || !paletteBase[0]) return scratchPalette;\n    if (fogRange <= 0 || (i >> 16) <= 0) return paletteBase[0];"
                source_text "${source_text}")
        elseif(name STREQUAL "Text.cpp")
            string(REPLACE "memcpy(this->chars" "memmove(this->chars" source_text "${source_text}")
        elseif(name STREQUAL "MenuSystem.cpp")
            set(source_text "#include <cstdlib>\n#include <cstdio>\nextern \"C\" {\n#include \"oe_vm.h\"\n}\n${source_text}")
            string(REPLACE "this->addItem(Localization::STRINGID(Strings::FILE_MENUSTRINGS, MenuStrings::INPUT_ITEM), MenuSystem::EMPTY_TEXT, Menus::ITEM_ALIGN_CENTER, Menus::ACTION_GOTO, Menus::MENU_MAIN_OPTIONS_INPUT, MenuSystem::EMPTY_TEXT);"
                "this->addItem(Localization::STRINGID(Strings::FILE_MENUSTRINGS, MenuStrings::INPUT_ITEM), MenuSystem::EMPTY_TEXT, Menus::ITEM_ALIGN_CENTER, Menus::ACTION_GOTO, Menus::MENU_MAIN_OPTIONS_INPUT, MenuSystem::EMPTY_TEXT);\n                char moveModeValue[16] = \"0\";\n                trap_Cvar_VariableStringBuffer(\"oe_moveMode\", moveModeValue, sizeof(moveModeValue));\n                const int moveMode = std::atoi(moveModeValue);\n                textbuff->setLength(0); textbuff->append(\"Movement Mode: \"); textbuff->append(moveMode == 1 ? \"Steps\" : moveMode == 2 ? \"Real time\" : \"Turns\"); app->localization->addTextArg(textbuff);\n                this->addItem(this->getLastArgString(), MenuSystem::EMPTY_TEXT, Menus::ITEM_ALIGN_CENTER, 49, 0, MenuSystem::EMPTY_TEXT);"
                source_text "${source_text}")
            string(REPLACE "this->addItem(Localization::STRINGID(Strings::FILE_MENUSTRINGS, MenuStrings::INPUT_ITEM), MenuSystem::EMPTY_TEXT, Menus::ITEM_ALIGN_CENTER, Menus::ACTION_GOTO, Menus::MENU_INGAME_OPTIONS_INPUT, MenuSystem::EMPTY_TEXT);"
                "this->addItem(Localization::STRINGID(Strings::FILE_MENUSTRINGS, MenuStrings::INPUT_ITEM), MenuSystem::EMPTY_TEXT, Menus::ITEM_ALIGN_CENTER, Menus::ACTION_GOTO, Menus::MENU_INGAME_OPTIONS_INPUT, MenuSystem::EMPTY_TEXT);\n                char moveModeValue[16] = \"0\";\n                trap_Cvar_VariableStringBuffer(\"oe_moveMode\", moveModeValue, sizeof(moveModeValue));\n                const int moveMode = std::atoi(moveModeValue);\n                textbuff->setLength(0); textbuff->append(\"Movement Mode: \"); textbuff->append(moveMode == 1 ? \"Steps\" : moveMode == 2 ? \"Real time\" : \"Turns\"); app->localization->addTextArg(textbuff);\n                this->addItem(this->getLastArgString(), MenuSystem::EMPTY_TEXT, 0, 49, 0, MenuSystem::EMPTY_TEXT);"
                source_text "${source_text}")
            string(REPLACE "this->items[this->numItems++].Set(Localization::STRINGID(Strings::FILE_MENUSTRINGS, MenuStrings::ARGUMENT4), MenuSystem::EMPTY_TEXT, Menus::ITEM_ALIGN_CENTER, Menus::ACTION_GOTO, Menus::MENU_MAIN_OPTIONS_INPUT, MenuSystem::EMPTY_TEXT);"
                "this->items[this->numItems++].Set(Localization::STRINGID(Strings::FILE_MENUSTRINGS, MenuStrings::ARGUMENT4), MenuSystem::EMPTY_TEXT, Menus::ITEM_ALIGN_CENTER, Menus::ACTION_GOTO, Menus::MENU_MAIN_OPTIONS_INPUT, MenuSystem::EMPTY_TEXT);\n                char moveModeValue[16] = \"0\";\n                trap_Cvar_VariableStringBuffer(\"oe_moveMode\", moveModeValue, sizeof(moveModeValue));\n                const int moveMode = std::atoi(moveModeValue);\n                textbuff->setLength(0); textbuff->append(\"Movement Mode: \"); textbuff->append(moveMode == 1 ? \"Steps\" : moveMode == 2 ? \"Real time\" : \"Turns\"); app->localization->addTextArg(textbuff);\n                this->items[this->numItems++].Set(this->getLastArgString(), MenuSystem::EMPTY_TEXT, Menus::ITEM_ALIGN_CENTER, 49, 0, MenuSystem::EMPTY_TEXT);"
                source_text "${source_text}")
            string(REPLACE "this->items[this->numItems++].Set(Localization::STRINGID(Strings::FILE_MENUSTRINGS, MenuStrings::ARGUMENT4), MenuSystem::EMPTY_TEXT, 0, Menus::ACTION_GOTO, Menus::MENU_INGAME_OPTIONS_INPUT, MenuSystem::EMPTY_TEXT);"
                "this->items[this->numItems++].Set(Localization::STRINGID(Strings::FILE_MENUSTRINGS, MenuStrings::ARGUMENT4), MenuSystem::EMPTY_TEXT, 0, Menus::ACTION_GOTO, Menus::MENU_INGAME_OPTIONS_INPUT, MenuSystem::EMPTY_TEXT);\n                char moveModeValue[16] = \"0\";\n                trap_Cvar_VariableStringBuffer(\"oe_moveMode\", moveModeValue, sizeof(moveModeValue));\n                const int moveMode = std::atoi(moveModeValue);\n                textbuff->setLength(0); textbuff->append(\"Movement Mode: \"); textbuff->append(moveMode == 1 ? \"Steps\" : moveMode == 2 ? \"Real time\" : \"Turns\"); app->localization->addTextArg(textbuff);\n                this->items[this->numItems++].Set(this->getLastArgString(), MenuSystem::EMPTY_TEXT, 0, 49, 0, MenuSystem::EMPTY_TEXT);"
                source_text "${source_text}")
            string(REPLACE "case 102: { // ACTION_GIVEALL"
                "case 49: {\n            char value[16] = \"0\";\n            trap_Cvar_VariableStringBuffer(\"oe_moveMode\", value, sizeof(value));\n            int mode = (std::atoi(value) + 1) % 3;\n            std::snprintf(value, sizeof(value), \"%d\", mode);\n            trap_Cvar_Set(\"oe_moveMode\", value);\n            this->setMenu(this->menu);\n            break;\n        }\n        case 102: { // ACTION_GIVEALL"
                source_text "${source_text}")
            string(REPLACE "case Menus::ACTION_GIVEALL: {"
                "case 49: {\n            char value[16] = \"0\";\n            trap_Cvar_VariableStringBuffer(\"oe_moveMode\", value, sizeof(value));\n            int mode = (std::atoi(value) + 1) % 3;\n            std::snprintf(value, sizeof(value), \"%d\", mode);\n            trap_Cvar_Set(\"oe_moveMode\", value);\n            this->setMenu(this->menu);\n            break;\n        }\n        case Menus::ACTION_GIVEALL: {"
                source_text "${source_text}")
        elseif(name STREQUAL "CAppContainer.cpp")
            set(source_text "extern \"C\" int trap_Milliseconds(void);\n${source_text}")
            string(REPLACE "return SDL_GetTicks();" "return static_cast<uint32_t>(trap_Milliseconds());"
                source_text "${source_text}")
        endif()
        if(name MATCHES "^(JavaStream\\.(h|cpp)|Game\\.cpp)$")
            set(source_text "#include \"rpg_save.h\"\n${source_text}")
            string(REPLACE "FILE*" "oeRpgFile_t*" source_text "${source_text}")
            foreach(pair IN ITEMS "fopen;Open" "fclose;Close" "fseek;Seek" "ftell;Tell"
                "fread;Read" "fwrite;Write" "ferror;Error" "remove;Remove")
                list(GET pair 0 stdio)
                list(GET pair 1 shim)
                string(REGEX REPLACE "(std::)?${stdio}\\(" "RpgSave_${shim}(" source_text "${source_text}")
            endforeach()
        endif()
        set(output "${staged}/${name}")
        file(CONFIGURE OUTPUT "${output}" CONTENT "${source_text}" @ONLY)
        if(name MATCHES "\\.(cpp|c)$")
            list(APPEND sources "${output}")
        endif()
    endforeach()

    set(hash_dir "${source}/third_party_libs/hash-library/hash-library")
    add_library(${target} SHARED
        ${sources} "${hash_dir}/md5.cpp" oe_iosrpg.cpp rpg_save.c rpg_combat_adapter.cpp rpg_combat.c
        "${OE_ROOT}/src/cgame_common/oe_syscalls.c")
    target_compile_features(${target} PRIVATE cxx_std_17)
    target_compile_options(${target} PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/MP>)
    target_link_options(${target} PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/MAP:${CMAKE_CURRENT_BINARY_DIR}/${target}.map>)
    if(OE_RPG_SANITIZE)
        target_compile_options(${target} PRIVATE /fsanitize=address /Zi)
        target_link_options(${target} PRIVATE /INCREMENTAL:NO /DEBUG)
        target_compile_definitions(${target} PRIVATE _DISABLE_VECTOR_ANNOTATION _DISABLE_STRING_ANNOTATION)
    endif()
    target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS SDL_MAIN_HANDLED
        NOMINMAX WIN32_LEAN_AND_MEAN OE_RPG_GAME_DIR="${game}")
    if(game STREQUAL "d2rpg")
        target_compile_definitions(${target} PRIVATE OE_RPG_DOOM2)
    endif()
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${staged}" "${hash_dir}"
        "${OE_ROOT}/libs/SDL2/include" "${OE_ROOT}/src/zlib"
        "${OE_ROOT}/src/cgame_common" "${OE_ROOT}/src/renderer")
    target_link_libraries(${target} PRIVATE OpenAL::OpenAL OpenGL::GL
        "${OE_ROOT}/libs/SDL2/lib/x64/SDL2.lib")
    set_target_properties(${target} PROPERTIES PREFIX "" OUTPUT_NAME "${target}x86_64"
        RUNTIME_OUTPUT_DIRECTORY "$<1:${OE_RPG_OUTPUT_ROOT}/${game}>")
endfunction()

oe_add_ios_rpg(d2game d2rpg "${d2_source_SOURCE_DIR}")
oe_add_ios_rpg(wolfgame wolf "${wolf_source_SOURCE_DIR}")
