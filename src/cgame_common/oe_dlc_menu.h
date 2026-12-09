#pragma once

#define OE_MENU_DLC 184
#define OE_MENU_DLC_INFO 185
#define OE_DLC_MENU_LIMIT 64

#define OE_DLC_IS_INTEGRATED(item, result) \
	do { \
		char key[32], mode[8]; \
		App_snprintf(key, sizeof(key), "oe_dlcIntegrated%d", (item) - 2); \
		trap_Cvar_VariableStringBuffer(key, mode, sizeof(mode)); \
		(result) = (item) >= 2 && atoi(mode) != 0; \
	} while (0)

#define OE_DLC_INFO_ITEMS(addRow) \
	do { \
		addRow(Loc_Russian() ? "\243\264o \251o\263o\260\262e\262\255e \247c\264poe\262o" : \
			"This expansion is integrated", 0); \
		addRow(Loc_Russian() ? "\247 oc\262o\247\262y\276 \255\250py." : "into the main game.", 0); \
		addRow(Loc_Russian() ? "O\264\251e\260\274\262o \254a\263yc\257a\276\264c\277 \264o\260\274\257o" : \
			"Only Total Conversion expansions", 0); \
		addRow(Loc_Russian() ? "\251o\263o\260\262e\262\255\277 Total Conversion." : "can be launched separately.", 0); \
		addRow(Loc_Label("ui.back", "Back"), 0); \
	} while (0)

#define OE_DLC_ADD_ITEMS(addRow) \
	do { \
		char count[8], key[32], title[128]; \
		int i, total; \
		trap_Cvar_VariableStringBuffer("oe_dlcCount", count, sizeof(count)); \
		total = atoi(count); \
		addRow((char *)Loc_Label("ui.back", "Back"), 0); \
		addRow((char *)Loc_Label("ui.dlc_original", "Original game"), 0); \
		for (i = 0; i < total && i < OE_DLC_MENU_LIMIT; ++i) { \
			App_snprintf(key, sizeof(key), "oe_dlcTitle%d", i); \
			trap_Cvar_VariableStringBuffer(key, title, sizeof(title)); \
			addRow(title, 0); \
		} \
	} while (0)
