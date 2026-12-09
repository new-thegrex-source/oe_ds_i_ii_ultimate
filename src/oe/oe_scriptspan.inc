/* Native event streams distributed in dialogs/ use the original map bytecode. */
static unsigned ScriptLE(const byte *data, unsigned count) {
	unsigned value = 0, i;
	for (i = 0; i < count; ++i)
		value |= (unsigned)data[i] << (8 * i);
	return value;
}

static qboolean ScriptTake(size_t *pos, size_t bytes, size_t size) {
	if (*pos > size || bytes > size - *pos)
		return qfalse;
	*pos += bytes;
	return qtrue;
}

static qboolean ScriptSpan(const byte *data, size_t size, int profile, size_t *pos) {
	const unsigned commandLimit = profile == 1 ? 1000 : profile == 2 ? 1200 : 2048;
	unsigned events, count, i;
	size_t descriptors;
	if (!ScriptTake(pos, 2, size))
		return qfalse;
	events = ScriptLE(data + *pos - 2, 2);
	if (events > (profile == 2 ? 400u : 250u) ||
	    (profile != 1 && !ScriptTake(pos, events * 2u, size)))
		return qfalse;
	descriptors = *pos;
	if (!ScriptTake(pos, events * 4u, size) || !ScriptTake(pos, 2, size))
		return qfalse;
	if (profile == 2)
		for (i = 0; i < events; ++i)
			if (ScriptLE(data + descriptors - events * 2u + i * 2u, 2) >= 1024)
				return qfalse;
	count = ScriptLE(data + *pos - 2, 2);
	if (count > commandLimit || !ScriptTake(pos, count * 9u, size))
		return qfalse;
	for (i = 0; i < events; ++i) {
		const unsigned event = ScriptLE(data + descriptors + i * 4u, 4);
		const unsigned first = (event & 0xfffffu) >> (profile == 1 ? 10 : 9);
		const unsigned commands = (event >> 20) & 127;
		if ((profile != 1 && (event & 511) >= events) || (commands && first + commands > count))
			return qfalse;
	}
	if (profile != 1)
		return qtrue;
	if (!ScriptTake(pos, 2, size))
		return qfalse;
	count = ScriptLE(data + *pos - 2, 2);
	for (i = 0; i < count; ++i) {
		if (!ScriptTake(pos, 2, size) || !ScriptTake(pos, ScriptLE(data + *pos - 2, 2), size))
			return qfalse;
	}
	return qtrue;
}

