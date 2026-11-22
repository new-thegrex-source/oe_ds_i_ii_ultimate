#ifndef OE_RPG_SAVE_H
#define OE_RPG_SAVE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct oeRpgFile_s oeRpgFile_t;

oeRpgFile_t *RpgSave_Open(const char *path, const char *mode);
int RpgSave_Close(oeRpgFile_t *file);
int RpgSave_Seek(oeRpgFile_t *file, long offset, int whence);
long RpgSave_Tell(oeRpgFile_t *file);
size_t RpgSave_Read(void *buffer, size_t size, size_t count, oeRpgFile_t *file);
size_t RpgSave_Write(const void *buffer, size_t size, size_t count, oeRpgFile_t *file);
int RpgSave_Error(const oeRpgFile_t *file);
int RpgSave_Remove(const char *path);

#ifdef __cplusplus
}
#endif
#endif
