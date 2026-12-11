/* main.c : lee argc/argv y llama al comando correspondiente */
#include <stdlib.h>
#include <string.h>
#include "vfs.h"

static void uso(const char *p) {
    fprintf(stderr,
        "Uso:\n"
        "  %s formatear <archivo_disco> <tamano_MB> [-f]\n"
        "  %s copiar rv <archivo_disco> <origen_real> <destino_virtual>\n"
        "  %s copiar vr <archivo_disco> <origen_virtual> <destino_real>\n"
        "  %s borrar <archivo_disco> <nombre_virtual>\n"
        "  %s listar <archivo_disco>\n", p, p, p, p, p);
}

int main(int argc, char *argv[]) {
    if (argc >= 4 && strcmp(argv[1], "formatear") == 0) {
        int forzar = (argc >= 5 && strcmp(argv[4], "-f") == 0);
        char *fin;
        long mb = strtol(argv[3], &fin, 10);
        if (*fin != '\0') { fprintf(stderr, "Error: tamano invalido '%s'.\n", argv[3]); return 1; }
        return cmd_formatear(argv[2], (int)mb, forzar);
    }
    if (argc == 6 && strcmp(argv[1], "copiar") == 0) {
        if (strcmp(argv[2], "rv") == 0) return cmd_copiar_rv(argv[3], argv[4], argv[5]);
        if (strcmp(argv[2], "vr") == 0) return cmd_copiar_vr(argv[3], argv[4], argv[5]);
    }
    if (argc == 4 && strcmp(argv[1], "borrar") == 0) return cmd_borrar(argv[2], argv[3]);
    if (argc == 3 && strcmp(argv[1], "listar") == 0) return cmd_listar(argv[2]);
    uso(argv[0]);
    return 1;
}
