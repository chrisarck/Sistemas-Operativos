#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "vfs_ops.h"

/* Capacidad máxima de bloques de datos direccionables por un Inodo:
 * 10 directos + 256 indirecto simple + (256 * 256) indirecto doble = 65802 bloques
 */
#define MAX_DATA_BLOCKS_PER_INODE \
    (VFS_DIRECT_PTRS + VFS_PTRS_PER_BLOCK + (VFS_PTRS_PER_BLOCK * VFS_PTRS_PER_BLOCK))

static int leer_inodo(FILE *fp, const Superbloque *sb, uint32_t idx_inodo, Inodo *inodo) {
    uint32_t por_bloque = VFS_BLOCK_SIZE / (uint32_t)sizeof(Inodo);
    uint32_t bloque = sb->inode_table_start + (idx_inodo / por_bloque);
    uint32_t offset_en_bloque = (idx_inodo % por_bloque) * (uint32_t)sizeof(Inodo);
    uint8_t buf[VFS_BLOCK_SIZE];

    if (idx_inodo >= sb->total_inodes || vfs_leer_bloque(fp, bloque, buf) != 0) {
        return -1;
    }
    memcpy(inodo, buf + offset_en_bloque, sizeof(*inodo));
    return 0;
}

static int escribir_inodo(FILE *fp, const Superbloque *sb, uint32_t idx_inodo, const Inodo *inodo) {
    uint32_t por_bloque = VFS_BLOCK_SIZE / (uint32_t)sizeof(Inodo);
    uint32_t bloque = sb->inode_table_start + (idx_inodo / por_bloque);
    uint32_t offset_en_bloque = (idx_inodo % por_bloque) * (uint32_t)sizeof(Inodo);
    uint8_t buf[VFS_BLOCK_SIZE];

    if (idx_inodo >= sb->total_inodes || vfs_leer_bloque(fp, bloque, buf) != 0) {
        return -1;
    }
    memcpy(buf + offset_en_bloque, inodo, sizeof(*inodo));
    return vfs_escribir_bloque(fp, bloque, buf);
}

static uint32_t total_entradas_dir(const Superbloque *sb) {
    uint32_t por_bloque = VFS_BLOCK_SIZE / (uint32_t)sizeof(EntradaDir);
    return sb->root_dir_blocks * por_bloque;
}

static int leer_entrada_dir(FILE *fp, const Superbloque *sb, uint32_t idx_entrada, EntradaDir *ent) {
    uint32_t por_bloque = VFS_BLOCK_SIZE / (uint32_t)sizeof(EntradaDir);
    uint32_t bloque = sb->root_dir_start + (idx_entrada / por_bloque);
    uint32_t offset_en_bloque = (idx_entrada % por_bloque) * (uint32_t)sizeof(EntradaDir);
    uint8_t buf[VFS_BLOCK_SIZE];

    if (idx_entrada >= total_entradas_dir(sb) || vfs_leer_bloque(fp, bloque, buf) != 0) {
        return -1;
    }
    memcpy(ent, buf + offset_en_bloque, sizeof(*ent));
    return 0;
}

static int escribir_entrada_dir(FILE *fp, const Superbloque *sb, uint32_t idx_entrada, const EntradaDir *ent) {
    uint32_t por_bloque = VFS_BLOCK_SIZE / (uint32_t)sizeof(EntradaDir);
    uint32_t bloque = sb->root_dir_start + (idx_entrada / por_bloque);
    uint32_t offset_en_bloque = (idx_entrada % por_bloque) * (uint32_t)sizeof(EntradaDir);
    uint8_t buf[VFS_BLOCK_SIZE];

    if (idx_entrada >= total_entradas_dir(sb) || vfs_leer_bloque(fp, bloque, buf) != 0) {
        return -1;
    }
    memcpy(buf + offset_en_bloque, ent, sizeof(*ent));
    return vfs_escribir_bloque(fp, bloque, buf);
}

static int buscar_archivo_dir(FILE *fp, const Superbloque *sb, const char *nombre,
                              uint32_t *idx_entrada_out, uint32_t *idx_inodo_out) {
    uint32_t total = total_entradas_dir(sb);
    uint32_t i;
    EntradaDir ent;

    for (i = 0; i < total; i++) {
        if (leer_entrada_dir(fp, sb, i, &ent) != 0) {
            return -1;
        }
        if (ent.ocupado && strncmp(ent.nombre, nombre, VFS_NAME_BUF_LEN) == 0) {
            if (idx_entrada_out) {
                *idx_entrada_out = i;
            }
            if (idx_inodo_out) {
                *idx_inodo_out = ent.numero_inodo;
            }
            return 0;
        }
    }
    return 1; /* No encontrado */
}

static int buscar_entrada_dir_libre(FILE *fp, const Superbloque *sb, uint32_t *idx_libre_out) {
    uint32_t total = total_entradas_dir(sb);
    uint32_t i;
    EntradaDir ent;

    for (i = 0; i < total; i++) {
        if (leer_entrada_dir(fp, sb, i, &ent) != 0) {
            return -1;
        }
        if (!ent.ocupado) {
            *idx_libre_out = i;
            return 0;
        }
    }
    return 1;
}

/* Estima bloques totales necesarios (datos + indirecto simple + indirecto doble) para 'data_blocks' */
static uint32_t calcular_bloques_totales_necesarios(uint32_t data_blocks) {
    uint32_t total = data_blocks;
    uint32_t rem_after_direct;
    uint32_t rem_after_simple;
    uint32_t l2_tables;

    if (data_blocks <= VFS_DIRECT_PTRS) {
        return total;
    }
    rem_after_direct = data_blocks - VFS_DIRECT_PTRS;

    /* Indirecto simple: hasta 256 bloques, requiere 1 bloque de índices */
    total += 1U;
    if (rem_after_direct <= VFS_PTRS_PER_BLOCK) {
        return total;
    }
    rem_after_simple = rem_after_direct - VFS_PTRS_PER_BLOCK;

    /* Indirecto doble: 1 bloque L1 + ceil(rem_after_simple / 256) bloques L2 */
    l2_tables = (rem_after_simple + VFS_PTRS_PER_BLOCK - 1U) / VFS_PTRS_PER_BLOCK;
    total += 1U + l2_tables;
    return total;
}

static int reservar_bloque_datos(FILE *fp, Superbloque *sb, uint32_t *bloque_out) {
    uint32_t idx_bloque = 0;
    uint8_t cero[VFS_BLOCK_SIZE];

    if (vfs_bitmap_buscar_libre(fp, sb->bm_data_start, sb->total_blocks,
                                sb->data_area_start, &idx_bloque) != 0) {
        return -1;
    }
    if (vfs_bitmap_establecer(fp, sb->bm_data_start, idx_bloque, true) != 0) {
        return -1;
    }
    memset(cero, 0, sizeof(cero));
    if (vfs_escribir_bloque(fp, idx_bloque, cero) != 0) {
        return -1;
    }
    if (sb->free_blocks > 0) {
        sb->free_blocks--;
    }
    *bloque_out = idx_bloque;
    return 0;
}

static int liberar_bloque_datos(FILE *fp, Superbloque *sb, uint32_t num_bloque) {
    if (num_bloque == VFS_NO_BLOCK || num_bloque >= sb->total_blocks) {
        return 0;
    }
    if (vfs_bitmap_establecer(fp, sb->bm_data_start, num_bloque, false) != 0) {
        return -1;
    }
    sb->free_blocks++;
    return 0;
}

static int leer_ptrs_bloque(FILE *fp, uint32_t bloque_idx, uint32_t ptrs[VFS_PTRS_PER_BLOCK]) {
    uint8_t buf[VFS_BLOCK_SIZE];
    if (vfs_leer_bloque(fp, bloque_idx, buf) != 0) {
        return -1;
    }
    memcpy(ptrs, buf, VFS_BLOCK_SIZE);
    return 0;
}

static int escribir_ptrs_bloque(FILE *fp, uint32_t bloque_idx, const uint32_t ptrs[VFS_PTRS_PER_BLOCK]) {
    uint8_t buf[VFS_BLOCK_SIZE];
    memset(buf, 0, sizeof(buf));
    memcpy(buf, ptrs, VFS_PTRS_PER_BLOCK * sizeof(uint32_t));
    return vfs_escribir_bloque(fp, bloque_idx, buf);
}

/* Obtiene el bloque físico para el bloque lógico 'l_idx' (0-based).
 * Si 'crear' es verdadero, asigna bloques de datos y de índices según haga falta.
 */
static int obtener_bloque_logico(FILE *fp, Superbloque *sb, Inodo *inodo,
                                 uint32_t l_idx, bool crear, uint32_t *fisico_out,
                                 uint32_t *index_blocks_creados) {
    uint32_t ptrs_l1[VFS_PTRS_PER_BLOCK];
    uint32_t ptrs_l2[VFS_PTRS_PER_BLOCK];

    /* 1. Apuntadores directos: 0 .. 9 */
    if (l_idx < VFS_DIRECT_PTRS) {
        if (inodo->directos[l_idx] == VFS_NO_BLOCK) {
            if (!crear) {
                *fisico_out = VFS_NO_BLOCK;
                return 0;
            }
            if (reservar_bloque_datos(fp, sb, &inodo->directos[l_idx]) != 0) {
                return -1;
            }
        }
        *fisico_out = inodo->directos[l_idx];
        return 0;
    }

    /* 2. Indirecto simple: 10 .. 265 */
    l_idx -= VFS_DIRECT_PTRS;
    if (l_idx < VFS_PTRS_PER_BLOCK) {
        if (inodo->indirecto_simple == VFS_NO_BLOCK) {
            if (!crear) {
                *fisico_out = VFS_NO_BLOCK;
                return 0;
            }
            if (reservar_bloque_datos(fp, sb, &inodo->indirecto_simple) != 0) {
                return -1;
            }
            if (index_blocks_creados) {
                (*index_blocks_creados)++;
            }
        }
        if (leer_ptrs_bloque(fp, inodo->indirecto_simple, ptrs_l1) != 0) {
            return -1;
        }
        if (ptrs_l1[l_idx] == VFS_NO_BLOCK) {
            if (!crear) {
                *fisico_out = VFS_NO_BLOCK;
                return 0;
            }
            if (reservar_bloque_datos(fp, sb, &ptrs_l1[l_idx]) != 0) {
                return -1;
            }
            if (escribir_ptrs_bloque(fp, inodo->indirecto_simple, ptrs_l1) != 0) {
                return -1;
            }
        }
        *fisico_out = ptrs_l1[l_idx];
        return 0;
    }

    /* 3. Indirecto doble: 266 .. 65801 */
    l_idx -= VFS_PTRS_PER_BLOCK;
    {
        uint32_t idx_l1 = l_idx / VFS_PTRS_PER_BLOCK;
        uint32_t idx_l2 = l_idx % VFS_PTRS_PER_BLOCK;

        if (idx_l1 >= VFS_PTRS_PER_BLOCK) {
            return -1;
        }
        if (inodo->indirecto_doble == VFS_NO_BLOCK) {
            if (!crear) {
                *fisico_out = VFS_NO_BLOCK;
                return 0;
            }
            if (reservar_bloque_datos(fp, sb, &inodo->indirecto_doble) != 0) {
                return -1;
            }
            if (index_blocks_creados) {
                (*index_blocks_creados)++;
            }
        }
        if (leer_ptrs_bloque(fp, inodo->indirecto_doble, ptrs_l1) != 0) {
            return -1;
        }
        if (ptrs_l1[idx_l1] == VFS_NO_BLOCK) {
            if (!crear) {
                *fisico_out = VFS_NO_BLOCK;
                return 0;
            }
            if (reservar_bloque_datos(fp, sb, &ptrs_l1[idx_l1]) != 0) {
                return -1;
            }
            if (index_blocks_creados) {
                (*index_blocks_creados)++;
            }
            if (escribir_ptrs_bloque(fp, inodo->indirecto_doble, ptrs_l1) != 0) {
                return -1;
            }
        }
        if (leer_ptrs_bloque(fp, ptrs_l1[idx_l1], ptrs_l2) != 0) {
            return -1;
        }
        if (ptrs_l2[idx_l2] == VFS_NO_BLOCK) {
            if (!crear) {
                *fisico_out = VFS_NO_BLOCK;
                return 0;
            }
            if (reservar_bloque_datos(fp, sb, &ptrs_l2[idx_l2]) != 0) {
                return -1;
            }
            if (escribir_ptrs_bloque(fp, ptrs_l1[idx_l1], ptrs_l2) != 0) {
                return -1;
            }
        }
        *fisico_out = ptrs_l2[idx_l2];
        return 0;
    }
}

static int liberar_todos_bloques_inodo(FILE *fp, Superbloque *sb, Inodo *inodo) {
    uint32_t i, j;
    uint32_t ptrs_l1[VFS_PTRS_PER_BLOCK];
    uint32_t ptrs_l2[VFS_PTRS_PER_BLOCK];

    for (i = 0; i < VFS_DIRECT_PTRS; i++) {
        if (inodo->directos[i] != VFS_NO_BLOCK) {
            if (liberar_bloque_datos(fp, sb, inodo->directos[i]) != 0) {
                return -1;
            }
            inodo->directos[i] = VFS_NO_BLOCK;
        }
    }

    if (inodo->indirecto_simple != VFS_NO_BLOCK) {
        if (leer_ptrs_bloque(fp, inodo->indirecto_simple, ptrs_l1) != 0) {
            return -1;
        }
        for (i = 0; i < VFS_PTRS_PER_BLOCK; i++) {
            if (ptrs_l1[i] != VFS_NO_BLOCK) {
                if (liberar_bloque_datos(fp, sb, ptrs_l1[i]) != 0) {
                    return -1;
                }
            }
        }
        if (liberar_bloque_datos(fp, sb, inodo->indirecto_simple) != 0) {
            return -1;
        }
        inodo->indirecto_simple = VFS_NO_BLOCK;
    }

    if (inodo->indirecto_doble != VFS_NO_BLOCK) {
        if (leer_ptrs_bloque(fp, inodo->indirecto_doble, ptrs_l1) != 0) {
            return -1;
        }
        for (i = 0; i < VFS_PTRS_PER_BLOCK; i++) {
            if (ptrs_l1[i] != VFS_NO_BLOCK) {
                if (leer_ptrs_bloque(fp, ptrs_l1[i], ptrs_l2) != 0) {
                    return -1;
                }
                for (j = 0; j < VFS_PTRS_PER_BLOCK; j++) {
                    if (ptrs_l2[j] != VFS_NO_BLOCK) {
                        if (liberar_bloque_datos(fp, sb, ptrs_l2[j]) != 0) {
                            return -1;
                        }
                    }
                }
                if (liberar_bloque_datos(fp, sb, ptrs_l1[i]) != 0) {
                    return -1;
                }
            }
        }
        if (liberar_bloque_datos(fp, sb, inodo->indirecto_doble) != 0) {
            return -1;
        }
        inodo->indirecto_doble = VFS_NO_BLOCK;
    }

    inodo->bloques_asignados = 0;
    inodo->tam_bytes = 0;
    return 0;
}

static uint32_t contar_bloques_indices_inodo(FILE *fp, const Inodo *inodo) {
    uint32_t count = 0;
    uint32_t i;
    uint32_t ptrs_l1[VFS_PTRS_PER_BLOCK];

    if (inodo->indirecto_simple != VFS_NO_BLOCK) {
        count += 1U;
    }
    if (inodo->indirecto_doble != VFS_NO_BLOCK) {
        count += 1U;
        if (leer_ptrs_bloque(fp, inodo->indirecto_doble, ptrs_l1) == 0) {
            for (i = 0; i < VFS_PTRS_PER_BLOCK; i++) {
                if (ptrs_l1[i] != VFS_NO_BLOCK) {
                    count += 1U;
                }
            }
        }
    }
    return count;
}

int cmd_copiar_rv(const char *archivo_disco, const char *origen_real, const char *destino_vfs) {
    FILE *fp_vfs = NULL;
    FILE *fp_src = NULL;
    Superbloque sb;
    long tam_src_long;
    uint64_t tam_src;
    uint32_t data_blocks;
    uint32_t total_needed;
    uint32_t idx_inodo = 0;
    uint32_t idx_dir = 0;
    Inodo inodo;
    EntradaDir ent;
    uint8_t buf[VFS_BLOCK_SIZE];
    uint32_t l_idx;
    uint32_t index_blocks_creados = 0;

    if (strlen(destino_vfs) > VFS_NAME_MAX_LEN) {
        fprintf(stderr, "Error: el nombre en el VFS excede los %u caracteres permitidos.\n",
                VFS_NAME_MAX_LEN);
        return -1;
    }

    fp_src = fopen(origen_real, "rb");
    if (!fp_src) {
        perror("Error al abrir archivo origen del sistema anfitrión");
        return -1;
    }

    if (fseek(fp_src, 0, SEEK_END) != 0) {
        perror("Error al calcular tamaño del archivo origen");
        fclose(fp_src);
        return -1;
    }
    tam_src_long = ftell(fp_src);
    if (tam_src_long < 0 || (uint64_t)tam_src_long > UINT32_MAX) {
        fprintf(stderr, "Error: tamaño de archivo origen inválido o demasiado grande.\n");
        fclose(fp_src);
        return -1;
    }
    tam_src = (uint64_t)tam_src_long;
    rewind(fp_src);

    data_blocks = (tam_src == 0) ? 0U : (uint32_t)((tam_src + VFS_BLOCK_SIZE - 1ULL) / VFS_BLOCK_SIZE);
    if (data_blocks > MAX_DATA_BLOCKS_PER_INODE) {
        fprintf(stderr, "Error: el archivo excede la capacidad máxima direccionable por un nodo-i (%u bloques).\n",
                MAX_DATA_BLOCKS_PER_INODE);
        fclose(fp_src);
        return -1;
    }

    fp_vfs = fopen(archivo_disco, "rb+");
    if (!fp_vfs) {
        perror("Error al abrir el disco virtual");
        fclose(fp_src);
        return -1;
    }

    if (vfs_cargar_superbloque(fp_vfs, &sb) != 0) {
        fprintf(stderr, "Error: disco virtual inválido o corrupto.\n");
        fclose(fp_src);
        fclose(fp_vfs);
        return -1;
    }

    if (buscar_archivo_dir(fp_vfs, &sb, destino_vfs, NULL, NULL) == 0) {
        fprintf(stderr, "Error: ya existe un archivo llamado '%s' en el directorio raíz.\n", destino_vfs);
        fclose(fp_src);
        fclose(fp_vfs);
        return -1;
    }

    if (sb.free_inodes == 0 || buscar_entrada_dir_libre(fp_vfs, &sb, &idx_dir) != 0) {
        fprintf(stderr, "Error: no hay nodos-i o entradas disponibles en el directorio raíz.\n");
        fclose(fp_src);
        fclose(fp_vfs);
        return -1;
    }

    total_needed = calcular_bloques_totales_necesarios(data_blocks);
    if (sb.free_blocks < total_needed) {
        fprintf(stderr, "Error: espacio insuficiente en el disco virtual (requiere %u bloques incluyendo índices, libres %u).\n",
                total_needed, sb.free_blocks);
        fclose(fp_src);
        fclose(fp_vfs);
        return -1;
    }

    if (vfs_bitmap_buscar_libre(fp_vfs, sb.bm_inode_start, sb.total_inodes, 0, &idx_inodo) != 0) {
        fprintf(stderr, "Error: no se encontró un nodo-i libre en el bitmap.\n");
        fclose(fp_src);
        fclose(fp_vfs);
        return -1;
    }

    memset(&inodo, 0, sizeof(inodo));
    inodo.ocupado = 1;
    inodo.tam_bytes = (uint32_t)tam_src;
    inodo.bloques_asignados = data_blocks;
    inodo.fecha_creacion = (int64_t)time(NULL);
    inodo.indirecto_simple = VFS_NO_BLOCK;
    inodo.indirecto_doble = VFS_NO_BLOCK;

    for (l_idx = 0; l_idx < data_blocks; l_idx++) {
        size_t leidos;
        uint32_t bloque_fisico = VFS_NO_BLOCK;

        memset(buf, 0, sizeof(buf));
        leidos = fread(buf, 1, VFS_BLOCK_SIZE, fp_src);
        if (leidos == 0 && ferror(fp_src)) {
            fprintf(stderr, "Error al leer el archivo origen.\n");
            liberar_todos_bloques_inodo(fp_vfs, &sb, &inodo);
            fclose(fp_src);
            fclose(fp_vfs);
            return -1;
        }

        if (obtener_bloque_logico(fp_vfs, &sb, &inodo, l_idx, true,
                                  &bloque_fisico, &index_blocks_creados) != 0) {
            fprintf(stderr, "Error al asignar bloque lógico %u.\n", l_idx);
            liberar_todos_bloques_inodo(fp_vfs, &sb, &inodo);
            fclose(fp_src);
            fclose(fp_vfs);
            return -1;
        }

        if (vfs_escribir_bloque(fp_vfs, bloque_fisico, buf) != 0) {
            fprintf(stderr, "Error al escribir bloque de datos %u.\n", bloque_fisico);
            liberar_todos_bloques_inodo(fp_vfs, &sb, &inodo);
            fclose(fp_src);
            fclose(fp_vfs);
            return -1;
        }
    }

    if (vfs_bitmap_establecer(fp_vfs, sb.bm_inode_start, idx_inodo, true) != 0) {
        fprintf(stderr, "Error al marcar nodo-i %u como ocupado.\n", idx_inodo);
        liberar_todos_bloques_inodo(fp_vfs, &sb, &inodo);
        fclose(fp_src);
        fclose(fp_vfs);
        return -1;
    }

    if (escribir_inodo(fp_vfs, &sb, idx_inodo, &inodo) != 0) {
        fprintf(stderr, "Error al guardar nodo-i %u.\n", idx_inodo);
        fclose(fp_src);
        fclose(fp_vfs);
        return -1;
    }

    memset(&ent, 0, sizeof(ent));
    ent.ocupado = 1;
    snprintf(ent.nombre, sizeof(ent.nombre), "%s", destino_vfs);
    ent.numero_inodo = idx_inodo;
    if (escribir_entrada_dir(fp_vfs, &sb, idx_dir, &ent) != 0) {
        fprintf(stderr, "Error al registrar entrada en directorio raíz.\n");
        fclose(fp_src);
        fclose(fp_vfs);
        return -1;
    }

    if (sb.free_inodes > 0) {
        sb.free_inodes--;
    }
    if (vfs_guardar_superbloque(fp_vfs, &sb) != 0) {
        fprintf(stderr, "Error al actualizar superbloque.\n");
        fclose(fp_src);
        fclose(fp_vfs);
        return -1;
    }

    fflush(fp_vfs);
    fclose(fp_src);
    fclose(fp_vfs);

    printf("Copiado '%s' -> '%s' (nodo-i %u, %u bytes, %u bloques datos, %u bloques índices).\n",
           origen_real, destino_vfs, idx_inodo, inodo.tam_bytes,
           inodo.bloques_asignados, index_blocks_creados);
    return 0;
}

int cmd_copiar_vr(const char *archivo_disco, const char *origen_vfs, const char *destino_real) {
    FILE *fp_vfs = NULL;
    FILE *fp_dst = NULL;
    Superbloque sb;
    uint32_t idx_inodo = 0;
    Inodo inodo;
    uint32_t restantes;
    uint32_t l_idx = 0;
    uint8_t buf[VFS_BLOCK_SIZE];

    fp_vfs = fopen(archivo_disco, "rb");
    if (!fp_vfs) {
        perror("Error al abrir el disco virtual");
        return -1;
    }

    if (vfs_cargar_superbloque(fp_vfs, &sb) != 0) {
        fprintf(stderr, "Error: disco virtual inválido o corrupto.\n");
        fclose(fp_vfs);
        return -1;
    }

    if (buscar_archivo_dir(fp_vfs, &sb, origen_vfs, NULL, &idx_inodo) != 0) {
        fprintf(stderr, "Error: el archivo '%s' no existe en el sistema virtual.\n", origen_vfs);
        fclose(fp_vfs);
        return -1;
    }

    if (leer_inodo(fp_vfs, &sb, idx_inodo, &inodo) != 0 || !inodo.ocupado) {
        fprintf(stderr, "Error: nodo-i %u inválido.\n", idx_inodo);
        fclose(fp_vfs);
        return -1;
    }

    fp_dst = fopen(destino_real, "wb");
    if (!fp_dst) {
        perror("Error al crear archivo destino en el sistema anfitrión");
        fclose(fp_vfs);
        return -1;
    }

    restantes = inodo.tam_bytes;
    while (restantes > 0) {
        uint32_t bloque_fisico = VFS_NO_BLOCK;
        uint32_t a_escribir = (restantes < VFS_BLOCK_SIZE) ? restantes : VFS_BLOCK_SIZE;

        if (obtener_bloque_logico(fp_vfs, &sb, &inodo, l_idx, false, &bloque_fisico, NULL) != 0 ||
            bloque_fisico == VFS_NO_BLOCK) {
            fprintf(stderr, "Error: no se pudo resolver el bloque lógico %u.\n", l_idx);
            fclose(fp_dst);
            fclose(fp_vfs);
            return -1;
        }

        if (vfs_leer_bloque(fp_vfs, bloque_fisico, buf) != 0) {
            fprintf(stderr, "Error al leer bloque %u del disco virtual.\n", bloque_fisico);
            fclose(fp_dst);
            fclose(fp_vfs);
            return -1;
        }

        if (fwrite(buf, 1, a_escribir, fp_dst) != a_escribir) {
            fprintf(stderr, "Error al escribir archivo destino.\n");
            fclose(fp_dst);
            fclose(fp_vfs);
            return -1;
        }

        restantes -= a_escribir;
        l_idx++;
    }

    fflush(fp_dst);
    fclose(fp_dst);
    fclose(fp_vfs);

    printf("Extraído '%s' -> '%s' (%u bytes).\n", origen_vfs, destino_real, inodo.tam_bytes);
    return 0;
}

int cmd_borrar(const char *archivo_disco, const char *nombre_archivo) {
    FILE *fp_vfs = NULL;
    Superbloque sb;
    uint32_t idx_dir = 0;
    uint32_t idx_inodo = 0;
    Inodo inodo;
    EntradaDir ent;

    fp_vfs = fopen(archivo_disco, "rb+");
    if (!fp_vfs) {
        perror("Error al abrir el disco virtual");
        return -1;
    }

    if (vfs_cargar_superbloque(fp_vfs, &sb) != 0) {
        fprintf(stderr, "Error: disco virtual inválido o corrupto.\n");
        fclose(fp_vfs);
        return -1;
    }

    if (buscar_archivo_dir(fp_vfs, &sb, nombre_archivo, &idx_dir, &idx_inodo) != 0) {
        fprintf(stderr, "Error: el archivo '%s' no existe en el sistema virtual.\n", nombre_archivo);
        fclose(fp_vfs);
        return -1;
    }

    if (leer_inodo(fp_vfs, &sb, idx_inodo, &inodo) != 0 || !inodo.ocupado) {
        fprintf(stderr, "Error: nodo-i %u inválido.\n", idx_inodo);
        fclose(fp_vfs);
        return -1;
    }

    if (liberar_todos_bloques_inodo(fp_vfs, &sb, &inodo) != 0) {
        fprintf(stderr, "Error al liberar bloques del archivo '%s'.\n", nombre_archivo);
        fclose(fp_vfs);
        return -1;
    }

    inodo.ocupado = 0;
    if (escribir_inodo(fp_vfs, &sb, idx_inodo, &inodo) != 0) {
        fprintf(stderr, "Error al limpiar nodo-i %u.\n", idx_inodo);
        fclose(fp_vfs);
        return -1;
    }

    if (vfs_bitmap_establecer(fp_vfs, sb.bm_inode_start, idx_inodo, false) != 0) {
        fprintf(stderr, "Error al marcar nodo-i %u como libre.\n", idx_inodo);
        fclose(fp_vfs);
        return -1;
    }

    memset(&ent, 0, sizeof(ent));
    if (escribir_entrada_dir(fp_vfs, &sb, idx_dir, &ent) != 0) {
        fprintf(stderr, "Error al limpiar entrada de directorio.\n");
        fclose(fp_vfs);
        return -1;
    }

    sb.free_inodes++;
    if (vfs_guardar_superbloque(fp_vfs, &sb) != 0) {
        fprintf(stderr, "Error al actualizar superbloque.\n");
        fclose(fp_vfs);
        return -1;
    }

    fflush(fp_vfs);
    fclose(fp_vfs);

    printf("Archivo '%s' eliminado y recursos liberados (nodo-i %u).\n", nombre_archivo, idx_inodo);
    return 0;
}

int cmd_listar(const char *archivo_disco) {
    FILE *fp_vfs = NULL;
    Superbloque sb;
    uint32_t total_ents;
    uint32_t i;

    fp_vfs = fopen(archivo_disco, "rb");
    if (!fp_vfs) {
        perror("Error al abrir el disco virtual");
        return -1;
    }

    if (vfs_cargar_superbloque(fp_vfs, &sb) != 0) {
        fprintf(stderr, "Error: disco virtual inválido o corrupto.\n");
        fclose(fp_vfs);
        return -1;
    }

    printf("%-28s %-8s %-14s %-15s %-16s %-20s\n",
           "Nombre", "Nodo-i", "Tamano (bytes)", "Bloques datos", "Bloques indices", "Fecha de creacion");
    printf("--------------------------------------------------------------------------------------------------------\n");

    total_ents = total_entradas_dir(&sb);
    for (i = 0; i < total_ents; i++) {
        EntradaDir ent;
        Inodo inodo;
        time_t t;
        struct tm *tm_info;
        char fecha_buf[32];
        uint32_t idx_blocks;

        if (leer_entrada_dir(fp_vfs, &sb, i, &ent) != 0 || !ent.ocupado) {
            continue;
        }
        if (leer_inodo(fp_vfs, &sb, ent.numero_inodo, &inodo) != 0 || !inodo.ocupado) {
            continue;
        }

        idx_blocks = contar_bloques_indices_inodo(fp_vfs, &inodo);
        t = (time_t)inodo.fecha_creacion;
        tm_info = localtime(&t);
        if (tm_info && strftime(fecha_buf, sizeof(fecha_buf), "%Y-%m-%d %H:%M:%S", tm_info) == 0) {
            snprintf(fecha_buf, sizeof(fecha_buf), "N/A");
        } else if (!tm_info) {
            snprintf(fecha_buf, sizeof(fecha_buf), "N/A");
        }

        printf("%-28s %-8u %-14u %-15u %-16u %-20s\n",
               ent.nombre, ent.numero_inodo, inodo.tam_bytes,
               inodo.bloques_asignados, idx_blocks, fecha_buf);
    }

    printf("--------------------------------------------------------------------------------------------------------\n");
    printf("Nodos-i libres/totales: %u / %u\n", sb.free_inodes, sb.total_inodes);
    printf("Bloques libres/totales: %u / %u\n", sb.free_blocks, sb.total_blocks);
    printf("Espacio disponible: %llu bytes (%llu KB)\n",
           (unsigned long long)sb.free_blocks * VFS_BLOCK_SIZE,
           (unsigned long long)sb.free_blocks);

    fclose(fp_vfs);
    return 0;
}
