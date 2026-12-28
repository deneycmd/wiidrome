#ifndef COVER_H
#define COVER_H
#include <gctypes.h>

#define COVER 144               /* pixels wide and high */

/* jpg or png of any size to a wii texture, 1 = worked */
int cover_decode(const u8 *data, int len, u16 *out);

#endif
