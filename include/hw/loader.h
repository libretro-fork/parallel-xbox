#ifndef LOADER_H
#define LOADER_H
#include "qemu/typedefs.h"
#include "exec/hwaddr.h"

/**
 * get_image_size: retrieve size of an image file
 * @filename: Path to the image file
 * @errp: pointer to a NULL-initialized error object
 *
 * Returns the size of the image file on success, -1 otherwise.
 * On error, errno is also set as appropriate.
 */
int64_t get_image_size(const char *filename, Error **errp);

/* Have @len bytes of @blob (copied) written to @addr at every reset;
 * @name stays the caller's */
void rom_add_blob_fixed(const char *name, const void *blob, size_t len,
                        hwaddr addr);

/* To be called once, with the machine complete */
void rom_register_reset(void);

#endif
