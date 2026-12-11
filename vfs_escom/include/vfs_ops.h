#ifndef VFS_OPS_H
#define VFS_OPS_H

#include <stdbool.h>
#include <stdio.h>
#include "vfs_types.h"

/* vfs_format.c */
int cmd_formatear(const char *archivo_disco, uint32_t tamano_mb, bool forzar);

/* vfs_io.c */
int vfs_leer_bloque(FILE *fp, uint32_t num_bloque, void *buffer);
int vfs_escribir_bloque(FILE *fp, uint32_t num_bloque, const void *buffer);
int vfs_cargar_superbloque(FILE *fp, Superbloque *sb);
int vfs_guardar_superbloque(FILE *fp, const Superbloque *sb);

int vfs_bitmap_obtener(FILE *fp, uint32_t bm_inicio, uint32_t indice, bool *ocupado);
int vfs_bitmap_establecer(FILE *fp, uint32_t bm_inicio, uint32_t indice, bool ocupado);
int vfs_bitmap_buscar_libre(FILE *fp, uint32_t bm_inicio, uint32_t max_bits,
                            uint32_t inicio_busqueda, uint32_t *indice_libre);

/* vfs_ops.c */
int cmd_copiar_rv(const char *archivo_disco, const char *origen_real, const char *destino_vfs);
int cmd_copiar_vr(const char *archivo_disco, const char *origen_vfs, const char *destino_real);
int cmd_borrar(const char *archivo_disco, const char *nombre_archivo);
int cmd_listar(const char *archivo_disco);

#endif /* VFS_OPS_H */
