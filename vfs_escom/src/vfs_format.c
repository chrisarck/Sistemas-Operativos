#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "vfs_ops.h"

static bool existe_archivo(const char *ruta) {
    struct stat st;
    return stat(ruta, &st) == 0;
}

static bool confirmar_sobrescritura(const char *ruta) {
    char respuesta[16];

    printf("El archivo '%s' ya existe. Deseas sobrescribirlo? [s/N]: ", ruta);
    fflush(stdout);
    if (!fgets(respuesta, sizeof(respuesta), stdin)) {
        return false;
    }
    return respuesta[0] == 's' || respuesta[0] == 'S';
}

static bool calcular_layout(uint32_t total_blocks, uint32_t total_inodes, Superbloque *sb) {
    uint32_t bits_por_bloque = VFS_BLOCK_SIZE * 8U; /* 8192 bits */
    uint32_t inodos_por_bloque = VFS_BLOCK_SIZE / (uint32_t)sizeof(Inodo);
    uint32_t entradas_por_bloque = VFS_BLOCK_SIZE / (uint32_t)sizeof(EntradaDir);
    uint32_t root_entries = total_inodes; /* 1 entrada máxima por inodo posible */

    if (inodos_por_bloque == 0 || entradas_por_bloque == 0) {
        return false;
    }

    memset(sb, 0, sizeof(*sb));
    snprintf(sb->magic, sizeof(sb->magic), "%s", VFS_MAGIC);
    sb->block_size = VFS_BLOCK_SIZE;
    sb->total_blocks = total_blocks;
    sb->total_inodes = total_inodes;

    /* 1. Superbloque en bloque 0 */
    /* 2. Bitmap de nodos-i empieza en bloque 1 */
    sb->bm_inode_start = 1U;
    sb->bm_inode_blocks = (total_inodes + bits_por_bloque - 1U) / bits_por_bloque;

    /* 3. Bitmap de datos inicia justo después del bitmap de nodos-i */
    sb->bm_data_start = sb->bm_inode_start + sb->bm_inode_blocks;
    sb->bm_data_blocks = (total_blocks + bits_por_bloque - 1U) / bits_por_bloque;

    /* 4. Tabla de nodos-i */
    sb->inode_table_start = sb->bm_data_start + sb->bm_data_blocks;
    sb->inode_table_blocks = (total_inodes + inodos_por_bloque - 1U) / inodos_por_bloque;

    /* 5. Directorio raíz plano */
    sb->root_dir_start = sb->inode_table_start + sb->inode_table_blocks;
    sb->root_dir_blocks = (root_entries + entradas_por_bloque - 1U) / entradas_por_bloque;

    /* 6. Área de datos */
    sb->data_area_start = sb->root_dir_start + sb->root_dir_blocks;

    /* Debe haber al menos un área mínima de datos útil */
    if (sb->data_area_start + 4U >= total_blocks) {
        return false;
    }

    sb->free_inodes = total_inodes;
    sb->free_blocks = total_blocks - sb->data_area_start;
    return true;
}

int cmd_formatear(const char *archivo_disco, uint32_t tamano_mb, bool forzar) {
    uint64_t total_bytes;
    uint64_t total_blocks_64;
    Superbloque sb;
    FILE *fp = NULL;
    uint8_t cero[VFS_BLOCK_SIZE];
    uint32_t i;

    if (!archivo_disco || *archivo_disco == '\0') {
        fprintf(stderr, "Error: nombre de archivo de disco inválido.\n");
        return -1;
    }

    if (existe_archivo(archivo_disco) && !forzar) {
        if (!confirmar_sobrescritura(archivo_disco)) {
            printf("Operación cancelada.\n");
            return 0;
        }
    }

    total_bytes = (uint64_t)tamano_mb * 1024ULL * 1024ULL;
    total_blocks_64 = total_bytes / VFS_BLOCK_SIZE;
    if (total_blocks_64 > UINT32_MAX) {
        fprintf(stderr, "Error: tamaño de disco demasiado grande.\n");
        return -1;
    }

    if (!calcular_layout((uint32_t)total_blocks_64, VFS_DEFAULT_INODES, &sb)) {
        fprintf(stderr, "Error: el tamaño solicitado (%u MB) es insuficiente para las regiones del VFS y un área mínima de datos.\n",
                tamano_mb);
        return -1;
    }

    fp = fopen(archivo_disco, "wb+");
    if (!fp) {
        perror("Error al crear el archivo de disco");
        return -1;
    }

    memset(cero, 0, sizeof(cero));
    for (i = 0; i < sb.total_blocks; i++) {
        if (vfs_escribir_bloque(fp, i, cero) != 0) {
            fprintf(stderr, "Error al inicializar bloque %u.\n", i);
            fclose(fp);
            return -1;
        }
    }

    /* Marcar bloques de metadatos y control (0 .. data_area_start - 1) como ocupados en el bitmap de datos */
    for (i = 0; i < sb.data_area_start; i++) {
        if (vfs_bitmap_establecer(fp, sb.bm_data_start, i, true) != 0) {
            fprintf(stderr, "Error al marcar bloque reservado %u en bitmap de datos.\n", i);
            fclose(fp);
            return -1;
        }
    }

    if (vfs_guardar_superbloque(fp, &sb) != 0) {
        fprintf(stderr, "Error al escribir el superbloque.\n");
        fclose(fp);
        return -1;
    }

    fflush(fp);
    fclose(fp);

    printf("Disco '%s' formateado correctamente (%u MB, %u bloques de %u bytes).\n",
           archivo_disco, tamano_mb, sb.total_blocks, sb.block_size);
    printf("Regiones -> SB: 0 | BM Inodos: %u | BM Datos: %u..%u | Inodos: %u..%u | Dir: %u..%u | Datos: %u..%u\n",
           sb.bm_inode_start,
           sb.bm_data_start, sb.bm_data_start + sb.bm_data_blocks - 1U,
           sb.inode_table_start, sb.inode_table_start + sb.inode_table_blocks - 1U,
           sb.root_dir_start, sb.root_dir_start + sb.root_dir_blocks - 1U,
           sb.data_area_start, sb.total_blocks - 1U);
    return 0;
}
