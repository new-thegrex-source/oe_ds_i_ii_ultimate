/* DLC.info lives in the root of DLC<number>_pak0.pk3.
 * Directives: title "Example", mode standalone|integrated, pak more.pk3,
 * modules 0|1, module <stem>, and (integrated OE2 only) map <15..32> <stem>,
 * replace <1..14> <stem>, or brewmap <id> <stem> for an alternate native map.
 * A manifest without mode keeps the original selectable DLC behavior.
 * The manifest pack has priority over its dependencies and the original game.
 */
#define FS_MAX_DLC 64
#define FS_MAX_DLC_PAKS 16

enum { DLC_FIRST_MAP = OE2_DLC_FIRST_MAP, DLC_LAST_MAP = OE2_DLC_LAST_MAP };

typedef struct {
	char name[MAX_QPATH], title[128], path[MAX_OSPATH];
	char paks[FS_MAX_DLC_PAKS][MAX_QPATH];
	char maps[DLC_LAST_MAP][MAX_QPATH];
	char brewMaps[DLC_LAST_MAP][MAX_QPATH], module[MAX_QPATH];
	int numPaks;
	qboolean modules, integrated;
} fsDlc_t;

static fsDlc_t fs_dlcs[FS_MAX_DLC];
static int fs_numDlc;
static char fs_dlcRequested[MAX_QPATH], fs_dlcGame[MAX_QPATH];
static const char *fs_dlcMaps[DLC_LAST_MAP];
static const char *fs_dlcBrewMaps[DLC_LAST_MAP];

static qboolean FS_DlcPackName(const char *name) {
	const char *p = name;
	if (Q_stricmpn(p, "dlc", 3)) return qfalse;
	p += 3;
	if (*p < '0' || *p > '9') return qfalse;
	while (*p >= '0' && *p <= '9') ++p;
	return !Q_stricmp(p, "_pak0.pk3");
}

static int FS_DlcEntry(unzFile zip, const char *name, void *buffer, int capacity) {
	unz_file_info info;
	int length, closed;
	if (unzLocateFile(zip, name, 2) != UNZ_OK ||
	    unzGetCurrentFileInfo(zip, &info, NULL, 0, NULL, 0, NULL, 0) != UNZ_OK ||
	    !info.uncompressed_size || info.uncompressed_size > (unsigned)capacity ||
	    unzOpenCurrentFile(zip) != UNZ_OK) return -1;
	length = unzReadCurrentFile(zip, buffer, info.uncompressed_size);
	closed = unzCloseCurrentFile(zip);
	return closed == UNZ_OK && length == (int)info.uncompressed_size ? length : -1;
}

static qboolean FS_ParseDlc(fsDlc_t *dlc, char *body) {
	qboolean modeSeen = qfalse, modulesSeen = qfalse, mapsSeen = qfalse;
	int i;
	while (body) {
		char key[16];
		const char *token = COM_ParseExt(&body, qtrue);
		if (!*token) break;
		Q_strncpyz(key, token, sizeof(key));
		token = COM_ParseExt(&body, qfalse);
		if (!*token) return qfalse;
		if (!Q_stricmp(key, "title") || !Q_stricmp(key, "name")) {
			if (dlc->title[0] || strlen(token) >= sizeof(dlc->title)) return qfalse;
			Q_strncpyz(dlc->title, token, sizeof(dlc->title));
		} else if (!Q_stricmp(key, "pak")) {
			size_t len = strlen(token);
			if (len <= 4 || len >= MAX_QPATH || Q_stricmp(token + len - 4, ".pk3") ||
			    strspn(token, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") != len ||
			    strstr(token, "..") || FS_DlcPackName(token) ||
			    dlc->numPaks == FS_MAX_DLC_PAKS) return qfalse;
			Q_strncpyz(dlc->paks[dlc->numPaks++], token, MAX_QPATH);
		} else if (!Q_stricmp(key, "modules")) {
			if (modulesSeen || (strcmp(token, "0") && strcmp(token, "1"))) return qfalse;
			modulesSeen = qtrue;
			dlc->modules = token[0] == '1';
		} else if (!Q_stricmp(key, "module")) {
			if (dlc->module[0] || strlen(token) >= MAX_QPATH - 16 ||
			    strspn(token, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != strlen(token))
				return qfalse;
			Q_strncpyz(dlc->module, token, sizeof(dlc->module));
		} else if (!Q_stricmp(key, "mode")) {
			if (modeSeen || (Q_stricmp(token, "standalone") && Q_stricmp(token, "integrated")))
				return qfalse;
			modeSeen = qtrue;
			dlc->integrated = !Q_stricmp(token, "integrated");
		} else if (!Q_stricmp(key, "map") || !Q_stricmp(key, "replace") || !Q_stricmp(key, "brewmap")) {
			const qboolean replace = !Q_stricmp(key, "replace");
			const qboolean brew = !Q_stricmp(key, "brewmap");
			char *stem;
			int id;
			if (strlen(token) > 2 || strspn(token, "0123456789") != strlen(token)) return qfalse;
			id = atoi(token);
			if (id < 1 || id > DLC_LAST_MAP || (!brew && (id < DLC_FIRST_MAP) != replace))
				return qfalse;
			stem = brew ? dlc->brewMaps[id - 1] : dlc->maps[id - 1];
			if (*stem) return qfalse;
			token = COM_ParseExt(&body, qfalse);
			if (!token[0] || strlen(token) >= MAX_QPATH - 16 ||
			    strspn(token, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != strlen(token))
				return qfalse;
			Q_strncpyz(stem, token, MAX_QPATH);
			mapsSeen = qtrue;
		} else return qfalse;
	}
	if (dlc->module[0]) {
		if (modulesSeen && !dlc->modules) return qfalse;
		dlc->modules = qtrue;
	}
	for (i = 0; i < DLC_LAST_MAP; ++i)
		if (dlc->brewMaps[i][0] && !dlc->maps[i][0]) return qfalse;
	return dlc->title[0] &&
		(!mapsSeen || (dlc->integrated && !Q_stricmp(fs_gamedirvar->string, "oe2")));
}

static void FS_DiscoverDlc(const char *root, const char *game) {
	char folder[MAX_OSPATH];
	char **files;
	int count = 0, i, slot;
	if (!root[0]) return;
	Q_strncpyz(folder, FS_BuildOSPath(root, game, ""), sizeof(folder));
	folder[strlen(folder) - 1] = '\0';
	files = Sys_ListFiles(folder, ".pk3", NULL, &count, qfalse);
	if (!files) return;
	qsort(files, count, sizeof(char *), paksort);
	for (i = 0; i < count; ++i) {
		fsDlc_t dlc = {0};
		char body[8192];
		unzFile zip;
		int length;
		if (!FS_DlcPackName(files[i]) || strlen(files[i]) >= MAX_QPATH) continue;
		Q_strncpyz(dlc.name, files[i], sizeof(dlc.name));
		Q_strncpyz(dlc.path, FS_BuildOSPath(root, game, files[i]), sizeof(dlc.path));
		zip = unzOpen(dlc.path);
		if (!zip) continue;
		length = FS_DlcEntry(zip, "DLC.info", body, sizeof(body)-1);
		unzClose(zip);
		if (length < 0 || memchr(body, 0, length)) continue;
		body[length] = '\0';
		if (!FS_ParseDlc(&dlc, body)) {
			Com_Printf("Invalid DLC.info in %s\n", dlc.path);
			continue;
		}
		for (slot = 0; slot < fs_numDlc; ++slot)
			if (!Q_stricmp(dlc.name, fs_dlcs[slot].name)) break;
		if (slot == FS_MAX_DLC) continue;
		fs_dlcs[slot] = dlc;
		if (slot == fs_numDlc) ++fs_numDlc;
	}
	Sys_FreeFileList(files);
}

static qboolean FS_DlcCompanion(const char *name) {
	int i, j;
	if (FS_DlcPackName(name)) return qtrue;
	for (i = 0; i < fs_numDlc; ++i)
		for (j = 0; j < fs_dlcs[i].numPaks; ++j)
			if (!Q_stricmp(name, fs_dlcs[i].paks[j])) return qtrue;
	return qfalse;
}

static void FS_DlcPublish(void) {
	int i, pass, choices = 0;
	Cvar_Get("oe_dlcCount", "0", CVAR_ROM);
	Cvar_Get("oe_dlcActive", "", CVAR_ROM);
	Cvar_Set("oe_dlcActive", FS_DlcId());
	/* Keep selectable campaign indices stable when integrated add-ons are present. */
	for (pass = 0; pass < 2; ++pass)
		for (i = 0; i < fs_numDlc; ++i) {
			const char *key;
			if (fs_dlcs[i].integrated != pass) continue;
			key = va("oe_dlcTitle%d", choices);
			Cvar_Get(key, "", CVAR_ROM);
			Cvar_Set(key, fs_dlcs[i].title);
			key = va("oe_dlcIntegrated%d", choices++);
			Cvar_Get(key, "0", CVAR_ROM);
			Cvar_Set(key, pass ? "1" : "0");
		}
	Cvar_Set("oe_dlcCount", va("%d", choices));
}

static qboolean FS_MountDlcPack(const fsDlc_t *dlc) {
	pack_t *packs[FS_MAX_DLC_PAKS+1];
	const char *game = fs_gamedirvar->string;
	int i, count = 0;
	if (dlc->modules && fs_dlcOwnModules) {
		Com_Printf("DLC %s: another mounted expansion already supplies the game module\n", dlc->title);
		return qfalse;
	}
	for (i = 0; i < ARRAY_LEN(dlc->maps); ++i) {
		if (dlc->maps[i][0] && fs_dlcMaps[i]) {
			Com_Printf("DLC %s: map slot %d already in use\n", dlc->title, i + 1);
			return qfalse;
		}
	}
	for (i = 0; i < dlc->numPaks; ++i) {
		const char *name = dlc->paks[i];
		pack_t *pack = FS_LoadZipFile(FS_BuildOSPath(fs_homepath->string, game, name), name);
		if (!pack && Q_stricmp(fs_homepath->string, fs_basepath->string))
			pack = FS_LoadZipFile(FS_BuildOSPath(fs_basepath->string, game, name), name);
		if (!pack) {
			Com_Printf("DLC %s needs %s\n", dlc->title, name);
			goto failed;
		}
		packs[count++] = pack;
	}
	packs[count] = FS_LoadZipFile(dlc->path, dlc->name);
	if (!packs[count]) goto failed;
	++count;
	for (i = 0; i < count; ++i) {
		searchpath_t *search = Z_Malloc(sizeof(*search));
		pack_t *pack = packs[i];
		Q_strncpyz(pack->pakGamename, game, sizeof(pack->pakGamename));
		pack->dlc = qtrue;
		pack->dlcModules = dlc->modules;
		search->pack = pack;
		search->next = fs_searchpaths;
		fs_searchpaths = search;
		fs_packFiles += pack->numfiles;
	}
	if (dlc->modules) {
		fs_dlcOwnModules = qtrue;
		COM_StripExtension(dlc->name, fs_dlcModuleId, sizeof(fs_dlcModuleId));
		Q_strncpyz(fs_dlcModuleName, dlc->module, sizeof(fs_dlcModuleName));
	}
	if (dlc->integrated) {
		for (i = 0; i < ARRAY_LEN(dlc->maps); ++i) {
			if (dlc->maps[i][0]) fs_dlcMaps[i] = dlc->maps[i];
			if (dlc->brewMaps[i][0]) fs_dlcBrewMaps[i] = dlc->brewMaps[i];
		}
		Com_Printf("Integrated DLC: %s (%d packs)\n", dlc->title, count);
	} else {
		COM_StripExtension(dlc->name, fs_dlcId, sizeof(fs_dlcId));
		Com_Printf("DLC active: %s (%d packs, own modules: %d)\n", dlc->title, count, dlc->modules);
	}
	return qtrue;

failed:
	for (i = 0; i < count; ++i) FS_FreePak(packs[i]);
	return qfalse;
}

static void FS_MountDlc(void) {
	int i;
	Com_Memset(fs_dlcMaps, 0, sizeof(fs_dlcMaps));
	Com_Memset(fs_dlcBrewMaps, 0, sizeof(fs_dlcBrewMaps));
	for (i = 0; i < fs_numDlc; ++i)
		if (!fs_dlcs[i].integrated && !Q_stricmp(fs_dlcRequested, fs_dlcs[i].name) &&
		    FS_MountDlcPack(&fs_dlcs[i])) return;
	for (i = 0; i < fs_numDlc; ++i)
		if (fs_dlcs[i].integrated) FS_MountDlcPack(&fs_dlcs[i]);
}

const char *FS_DlcMapStem(int mapId) {
	return mapId >= 1 && mapId <= DLC_LAST_MAP ? fs_dlcMaps[mapId - 1] : NULL;
}
const char *FS_DlcBrewMapStem(int mapId) {
	return mapId >= 1 && mapId <= DLC_LAST_MAP ? fs_dlcBrewMaps[mapId - 1] : NULL;
}
const char *FS_DlcId(void) { return fs_dlcId; }
const char *FS_DlcModuleId(void) { return fs_dlcModuleId; }
const char *FS_DlcModuleName(void) { return fs_dlcModuleName; }
qboolean FS_DlcOwnModules(void) { return fs_dlcOwnModules; }

static qboolean FS_DlcCachedBytesMatch(const char *path, const byte *bytes, int length) {
	byte chunk[8192];
	FILE *file = fopen(path, "rb");
	int offset = 0;
	qboolean same = qfalse;
	if (!file) return qfalse;
	while (offset < length) {
		int count = length - offset;
		if (count > (int)sizeof(chunk)) count = sizeof(chunk);
		if (fread(chunk, 1, count, file) != (size_t)count || memcmp(chunk, bytes + offset, count)) break;
		offset += count;
	}
	if (offset == length && fgetc(file) == EOF && !ferror(file)) same = qtrue;
	fclose(file);
	return same;
}

/* Called by the native VM loader only after a local DLC is selected. */
qboolean FS_DlcCacheModule(const char *filename, char *relative, size_t size) {
	const int limit = 64 * 1024 * 1024;
	searchpath_t *search;
	if (!fs_dlcOwnModules || !filename[0] ||
	    strspn(filename, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") != strlen(filename))
		return qfalse;
	for (search = fs_searchpaths; search && search->pack && search->pack->dlc; search = search->next) {
		unzFile zip = unzOpen(search->pack->pakFilename);
		unz_file_info info;
		char entry[MAX_QPATH];
		char output[MAX_OSPATH], temporary[MAX_OSPATH];
		unsigned int suffix;
		void *buffer;
		FILE *file;
		int length;
		qboolean ok;
		if (!search->pack->dlcModules) { if (zip) unzClose(zip); continue; }
		if (!zip) continue;
		Com_sprintf(entry, sizeof(entry), "vm/%s", filename);
		if (unzLocateFile(zip, entry, 2) != UNZ_OK)
			Q_strncpyz(entry, filename, sizeof(entry));
		if (unzLocateFile(zip, entry, 2) != UNZ_OK ||
		    unzGetCurrentFileInfo(zip, &info, NULL, 0, NULL, 0, NULL, 0) != UNZ_OK ||
		    !info.uncompressed_size || info.uncompressed_size > (unsigned)limit) {
			unzClose(zip);
			continue;
		}
		buffer = malloc(info.uncompressed_size);
		length = buffer ? FS_DlcEntry(zip, entry, buffer, info.uncompressed_size) : -1;
		unzClose(zip);
		if (length <= 0) {
			free(buffer);
			return qfalse;
		}
		Com_sprintf(relative, size, "dlc/%s/modules/%08x/%s", fs_dlcModuleId, search->pack->checksum, filename);
		Q_strncpyz(output, FS_BuildOSPath(fs_homepath->string, fs_gamedirvar->string, relative), sizeof(output));
		if (FS_DlcCachedBytesMatch(output, buffer, length)) {
			free(buffer);
			return qtrue;
		}
		if (!Sys_RandomBytes((byte *)&suffix, sizeof(suffix)) ||
		    Q_snprintf(temporary, sizeof(temporary), "%s.%08x.tmp", output, suffix) >= (int)sizeof(temporary)) {
			free(buffer);
			return qfalse;
		}
		file = FS_CreatePath(output) ? NULL : fopen(temporary, "wb");
		ok = file && fwrite(buffer, 1, length, file) == (size_t)length;
		if (file && fclose(file)) ok = qfalse;
		if (ok && rename(temporary, output) != 0) {
			/* Another client may have extracted the same DLL in the meantime. */
			ok = FS_DlcCachedBytesMatch(output, buffer, length);
			if (!ok && remove(output) == 0)
				ok = rename(temporary, output) == 0 || FS_DlcCachedBytesMatch(output, buffer, length);
		}
		if (file) remove(temporary);
		free(buffer);
		return ok;
	}
	return qfalse;
}

qboolean FS_ChooseDlc(int index) {
	int i;
	const char *name = "";
	if (index < -1) return qfalse;
	if (index >= 0) {
		for (i = 0; i < fs_numDlc; ++i)
			if (!fs_dlcs[i].integrated && index-- == 0) {
				name = fs_dlcs[i].name;
				break;
			}
		if (!name[0]) return qfalse;
	}
	Q_strncpyz(fs_dlcGame, fs_gamedirvar->string, sizeof(fs_dlcGame));
	Q_strncpyz(fs_dlcRequested, name, sizeof(fs_dlcRequested));
	return qtrue;
}
