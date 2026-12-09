#include "oe_scriptspan.inc"

static qboolean ScriptMapSpan(const byte *data, size_t size, int profile, size_t *begin, size_t *end) {
	size_t pos = profile == 1 ? 39 : 25;
	unsigned count, placed;
	if (size <= pos || data[0] != (profile == 2 ? 10 : 7))
		return qfalse;
	if (!ScriptTake(&pos, 2, size))
		return qfalse;
	count = ScriptLE(data + pos - 2, 2);
	if (!ScriptTake(&pos, count * 10u, size) || !ScriptTake(&pos, 2, size))
		return qfalse;
	count = ScriptLE(data + pos - 2, 2);
	if (!ScriptTake(&pos, count * (profile == 1 ? 9u : 10u), size) || !ScriptTake(&pos, 4, size))
		return qfalse;
	count = ScriptLE(data + pos - 4, 2);
	placed = ScriptLE(data + pos - 2, 2);
	if (!ScriptTake(&pos, count * (profile == 3 ? 6u : 5u) + placed * 7u, size))
		return qfalse;
	if (profile == 3) {
		if (!ScriptTake(&pos, 4, size))
			return qfalse;
		count = ScriptLE(data + pos - 4, 4);
		if (count > (size - pos) / 8 || !ScriptTake(&pos, count * 8u, size))
			return qfalse;
	}
	*begin = pos;
	if (!ScriptSpan(data, size, profile, &pos))
		return qfalse;
	*end = pos;
	return qtrue;
}

void OE_ReplaceDialogueEvents(const char *map, int profile, byte **bytes, int *length) {
	void *file = NULL;
	byte *merged;
	int scriptSize;
	size_t begin, end, parsed = 0, total;
	if (!*bytes || *length <= 0)
		return;
	scriptSize = FS_ReadFile(va("dialogs/%s.events", map), &file);
	if (scriptSize <= 0 || !file || scriptSize > 1024 * 1024 ||
	    !ScriptMapSpan(*bytes, *length, profile, &begin, &end) ||
	    !ScriptSpan(file, scriptSize, profile, &parsed) || parsed != (size_t)scriptSize) {
		if (file) FS_FreeFile(file);
		return;
	}
	total = (size_t)*length - (end - begin) + scriptSize;
	merged = malloc(total);
	if (merged) {
		memcpy(merged, *bytes, begin);
		memcpy(merged + begin, file, scriptSize);
		memcpy(merged + begin + scriptSize, *bytes + end, (size_t)*length - end);
		free(*bytes);
		*bytes = merged;
		*length = (int)total;
		Com_DPrintf("Loaded dialogs/%s.events (%d bytes)\n", map, scriptSize);
	}
	FS_FreeFile(file);
}

static void ScriptWrite32(byte *out, unsigned word) {
	unsigned i;
	for (i = 0; i < 4; ++i) out[i] = (byte)(word >> (8 * i));
}

static int OE2_ReadMapStrings(const char *stem, void **overlay) {
	int size = -1;
	if (Cvar_VariableIntegerValue("fs_externalLocalization") &&
	    !Q_stricmp(Cvar_VariableString("cl_language"), "ru-RU"))
		size = FS_ReadFile(va("dialogs/%s.ru-RU.strings", stem), overlay);
	if (size < 0)
		size = FS_ReadFile(va("dialogs/%s.strings", stem), overlay);
	return size;
}

static void OE2_ReplaceDialogueStrings(byte **bytes, int *length) {
	byte *source = *bytes;
	byte *merged = NULL;
	unsigned total, count, newCount, g;
	int mapId;
	size_t cursor, capacity;
	if (*length < 8) return;
	count = ScriptLE(source, 4);
	if (count < 2 || count > ((unsigned)*length - 4) / 4) return;
	newCount = count;
	for (mapId = OE2_DLC_FIRST_MAP; mapId <= OE2_DLC_LAST_MAP; ++mapId)
		if (FS_DlcMapStem(mapId))
			newCount = MAX(newCount, (unsigned)(mapId + OE2_DLC_STRING_OFFSET + 2));
	/* Keep the original groups and append any integrated DLC groups after them. */
	capacity = (size_t)*length + (14 + newCount - count) * 32767 + (newCount - count) * 4;
	merged = malloc(capacity);
	if (!merged) return;
	cursor = 4 + newCount * 4;
	ScriptWrite32(merged, newCount);
	for (g = 0; g + 1 < newCount; ++g) {
		const void *part = "";
		void *overlay = NULL;
		size_t len = 1;
		int size = -1;
		if (g + 1 < count) {
			const size_t start = 4ull + ScriptLE(source + 4 + g * 4, 4);
			const size_t end = 4ull + ScriptLE(source + 8 + g * 4, 4);
			if (start > end || end > (size_t)*length || start < 4 + count * 4) {
				free(merged);
				return;
			}
			part = source + start;
			len = end - start;
		}
		if (g >= 4 && g <= 17) {
			const char *stem = FS_DlcMapStem((int)g - 3);
			size = OE2_ReadMapStrings(stem ? stem : va("oe2_%u", 1996 + g), &overlay);
		}
		else if (g >= OE2_DLC_FIRST_MAP + OE2_DLC_STRING_OFFSET) {
			const char *stem = FS_DlcMapStem((int)g - OE2_DLC_STRING_OFFSET);
			if (stem) size = OE2_ReadMapStrings(stem, &overlay);
		}
		if (overlay && size > 0 && size <= 32767 && ((byte*)overlay)[size - 1] == 0) {
			part = overlay;
			len = size;
		}
		if (len > capacity - cursor) {
			if (overlay) FS_FreeFile(overlay);
			free(merged);
			return;
		}
		ScriptWrite32(merged + 4 + g * 4, (unsigned)cursor - 4);
		memcpy(merged + cursor, part, len);
		cursor += len;
		if (overlay) FS_FreeFile(overlay);
	}
	total = (unsigned)cursor;
	ScriptWrite32(merged + 4 + (newCount - 1) * 4, total - 4);
	free(*bytes);
	*bytes = merged;
	*length = (int)total;
}
