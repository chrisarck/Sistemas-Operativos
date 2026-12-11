#ifndef VFS_TYPES_H
#define VFS_TYPES_H

#include <stdint.h>

#define VFS_MAGIC           "VFS_INODE_ESCOM"
#define VFS_MAGIC_LEN       16
#define VFS_BLOCK_SIZE      1024U
#define VFS_PTR_SIZE        4U
#define VFS_PTRS_PER_BLOCK  (VFS_BLOCK_SIZE / VFS_PTR_SIZE)

#define VFS_DIRECT_PTRS     10U
#define VFS_DEFAULT_INODES  128U
#define VFS_NAME_MAX_LEN    27U
#define VFS_NAME_BUF_LEN    28U
#define VFS_NO_BLOCK        0U
#define VFS_NO_INODE        UINT32_MAX

typedef struct {
    char     magic[VFS_MAGIC_LEN];
    uint32_t block_size;
    uint32_t total_blocks;
    uint32_t total_inodes;
    uint32_t free_blocks;
    uint32_t free_inodes;

    uint32_t bm_inode_start;
    uint32_t bm_inode_blocks;
    uint32_t bm_data_start;
    uint32_t bm_data_blocks;
    uint32_t inode_table_start;
    uint32_t inode_table_blocks;
    uint32_t root_dir_start;
    uint32_t root_dir_blocks;
    uint32_t data_area_start;
} Superbloque;

typedef struct {
    uint8_t  ocupado;
    uint8_t  reservado[3];
    uint32_t tam_bytes;
    uint32_t bloques_asignados;
    int64_t  fecha_creacion;
    uint32_t directos[VFS_DIRECT_PTRS];
    uint32_t indirecto_simple;
    uint32_t indirecto_doble;
} Inodo;

typedef struct {
    uint8_t  ocupado;
    uint8_t  reservado[3];
    char     nombre[VFS_NAME_BUF_LEN];
    uint32_t numero_inodo;
} EntradaDir;

#endif /* VFS_TYPES_H */
