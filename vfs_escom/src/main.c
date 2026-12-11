#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vfs_ops.h"

static void imprimir_uso(void) {
    fprintf(stderr,
        "Uso:\n"
        "  vfs formatear <archivo_disco> <tamano_MB> [-f]\n"
        "  vfs copiar [rv|vr] <archivo_disco> <archivo_origen> <archivo_destino>\n"
        "  vfs borrar <archivo_disco> <nombre_archivo_virtual>\n"
        "  vfs listar <archivo_disco>\n");
}

static bool parsear_uint32(const char *texto, uint32_t *salida) {
    char *fin = NULL;
    unsigned long val;

    if (!texto || *texto == '\0') {
        return false;
    }
    errno = 0;
    val = strtoul(texto, &fin, 10);
    if (errno != 0 || fin == texto || *fin != '\0' || val > UINT32_MAX) {
        return false;
    }
    *salida = (uint32_t)val;
    return true;
}

int main(int argc, char *argv[]) {
    if (argc < 2) {
        imprimir_uso();
        return EXIT_FAILURE;
    }

    if (strcmp(argv[1], "formatear") == 0) {
        uint32_t tam_mb = 0;
        bool forzar = false;

        if (argc != 4 && argc != 5) {
            imprimir_uso();
            return EXIT_FAILURE;
        }
        if (!parsear_uint32(argv[3], &tam_mb) || tam_mb == 0) {
            fprintf(stderr, "Error: <tamano_MB> debe ser un entero positivo.\n");
            return EXIT_FAILURE;
        }
        if (argc == 5) {
            if (strcmp(argv[4], "-f") == 0) {
                forzar = true;
            } else {
                imprimir_uso();
                return EXIT_FAILURE;
            }
        }
        return cmd_formatear(argv[2], tam_mb, forzar) == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    if (strcmp(argv[1], "copiar") == 0) {
        if (argc != 6) {
            imprimir_uso();
            return EXIT_FAILURE;
        }
        if (strcmp(argv[2], "rv") == 0) {
            return cmd_copiar_rv(argv[3], argv[4], argv[5]) == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
        }
        if (strcmp(argv[2], "vr") == 0) {
            return cmd_copiar_vr(argv[3], argv[4], argv[5]) == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
        }
        fprintf(stderr, "Error: modo de copia invalido ('rv' o 'vr').\n");
        return EXIT_FAILURE;
    }

    if (strcmp(argv[1], "borrar") == 0) {
        if (argc != 4) {
            imprimir_uso();
            return EXIT_FAILURE;
        }
        return cmd_borrar(argv[2], argv[3]) == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    if (strcmp(argv[1], "listar") == 0) {
        if (argc != 3) {
            imprimir_uso();
            return EXIT_FAILURE;
        }
        return cmd_listar(argv[2]) == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    imprimir_uso();
    return EXIT_FAILURE;
}
