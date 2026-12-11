#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "vfs_ops.h"

static bool posicionar_bloque(FILE *fp, uint32_t num_bloque) {
    long offset;

    if (!fp) {
        return false;
    }
    offset = (long)num_bloque * (long)VFS_BLOCK_SIZE;
    return fseek(fp, offset, SEEK_SET) == 0;
}

int vfs_leer_bloque(FILE *fp, uint32_t num_bloque, void *buffer) {
    if (!fp || !buffer) {
        return -1;
    }
    if (!posicionar_bloque(fp, num_bloque)) {
        return -1;
    }
    if (fread(buffer, 1, VFS_BLOCK_SIZE, fp) != VFS_BLOCK_SIZE) {
        return -1;
    }
    return 0;
}

int vfs_escribir_bloque(FILE *fp, uint32_t num_bloque, const void *buffer) {
    if (!fp || !buffer) {
        return -1;
    }
    if (!posicionar_bloque(fp, num_bloque)) {
        return -1;
    }
    if (fwrite(buffer, 1, VFS_BLOCK_SIZE, fp) != VFS_BLOCK_SIZE) {
        return -1;
    }
    return 0;
}

int vfs_cargar_superbloque(FILE *fp, Superbloque *sb) {
    uint8_t bloque[VFS_BLOCK_SIZE];

    if (!fp || !sb) {
        return -1;
    }
    if (vfs_leer_bloque(fp, 0, bloque) != 0) {
        return -1;
    }
    memcpy(sb, bloque, sizeof(*sb));
    if (strncmp(sb->magic, VFS_MAGIC, VFS_MAGIC_LEN) != 0 ||
        sb->block_size != VFS_BLOCK_SIZE) {
        return -1;
    }
    return 0;
}

int vfs_guardar_superbloque(FILE *fp, const Superbloque *sb) {
    uint8_t bloque[VFS_BLOCK_SIZE];

    if (!fp || !sb) {
        return -1;
    }
    memset(bloque, 0, sizeof(bloque));
    memcpy(bloque, sb, sizeof(*sb));
    return vfs_escribir_bloque(fp, 0, bloque);
}

int vfs_bitmap_obtener(FILE *fp, uint32_t bm_inicio, uint32_t indice, bool *ocupado) {
    uint32_t bloque_rel = indice / (VFS_BLOCK_SIZE * 8U);
    uint32_t bit_en_bloque = indice % (VFS_BLOCK_SIZE * 8U);
    uint32_t byte_idx = bit_en_bloque / 8U;
    uint32_t bit_mask = 1U << (bit_en_bloque % 8U);
    uint8_t bloque[VFS_BLOCK_SIZE];

    if (!fp || !ocupado) {
        return -1;
    }
    if (vfs_leer_bloque(fp, bm_inicio + bloque_rel, bloque) != 0) {
        return -1;
    }
    *ocupado = (bloque[byte_idx] & bit_mask) != 0U;
    return 0;
}

int vfs_bitmap_establecer(FILE *fp, uint32_t bm_inicio, uint32_t indice, bool ocupado) {
    uint32_t bloque_rel = indice / (VFS_BLOCK_SIZE * 8U);
    uint32_t bit_en_bloque = indice % (VFS_BLOCK_SIZE * 8U);
    uint32_t byte_idx = bit_en_bloque / 8U;
    uint32_t bit_mask = 1U << (bit_en_bloque % 8U);
    uint8_t bloque[VFS_BLOCK_SIZE];

    if (!fp) {
        return -1;
    }
    if (vfs_leer_bloque(fp, bm_inicio + bloque_rel, bloque) != 0) {
        return -1;
    }
    if (ocupado) {
        bloque[byte_idx] = (uint8_t)(bloque[byte_idx] | bit_mask);
    } else {
        bloque[byte_idx] = (uint8_t)(bloque[byte_idx] & ~bit_mask);
    }
    return vfs_escribir_bloque(fp, bm_inicio + bloque_rel, bloque);
}

int vfs_bitmap_buscar_libre(FILE *fp, uint32_t bm_inicio, uint32_t max_bits,
                            uint32_t inicio_busqueda, uint32_t *indice_libre) {
    uint32_t i;
    bool ocupado = false;

    if (!fp || !indice_libre || max_bits == 0) {
        return -1;
    }
    if (inicio_busqueda >= max_bits) {
        inicio_busqueda = 0;
    }

    for (i = inicio_busqueda; i < max_bits; i++) {
        if (vfs_bitmap_obtener(fp, bm_inicio, i, &ocupado) != 0) {
            return -1;
        }
        if (!ocupado) {
            *indice_libre = i;
            return 0;
        }
    }

    for (i = 0; i < inicio_busqueda; i++) {
        if (vfs_bitmap_obtener(fp, bm_inicio, i, &ocupado) != 0) {
            return -1;
        }
        if (!ocupado) {
            *indice_libre = i;
            return 0;
        }
    }

    return 1; /* No hay bits libres */
}
