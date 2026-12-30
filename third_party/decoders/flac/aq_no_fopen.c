/* A fájl a miénk, nem a libFLAC csomagé (config.h): a könyvtár nem nyit fájlt, a hívója adja a bájtokat. */
#include <stdio.h>

FILE *aq_flac_no_fopen(const char *name, const char *mode);
FILE *aq_flac_no_fopen(const char *name, const char *mode)
{
    (void)name;
    (void)mode;
    return NULL;
}
