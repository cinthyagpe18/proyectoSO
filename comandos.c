/* comandos.c : formatear, copiar (rv / vr), borrar, listar */
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "vfs.h"

static uint32_t techo_div(uint32_t a, uint32_t b) { return (a + b - 1) / b; }

/* Abre un disco existente y valida que sea un VFS */
static int abrir_disco(const char *ruta, FILE **f, Superbloque *sb) {
    *f = fopen(ruta, "r+b");
    if (!*f) { fprintf(stderr, "Error: no se pudo abrir '%s': ", ruta); perror(""); return -1; }
    if (sb_leer(*f, sb) != 0 || strncmp(sb->firma, FIRMA, 16) != 0 || sb->tam_bloque != B) {
        fprintf(stderr, "Error: '%s' no es un disco VFS valido (firma incorrecta).\n", ruta);
        fclose(*f);
        return -1;
    }
    return 0;
}

/* ================= FORMATEAR ================= */
int cmd_formatear(const char *ruta, int tam_mb, int forzar) {
    if (tam_mb <= 0 || tam_mb > 1024) {
        fprintf(stderr, "Error: el tamano debe estar entre 1 y 1024 MB.\n");
        return 1;
    }
    uint32_t N = (uint32_t)tam_mb * 1024 * 1024 / B;

    Superbloque sb;
    memset(&sb, 0, sizeof(sb));
    uint32_t bloques_bm_datos = techo_div(techo_div(N, 8), B);
    uint32_t bloques_tabla    = techo_div(NUM_INODOS * sizeof(Inodo), B);
    uint32_t bloques_dir      = techo_div(NUM_INODOS * sizeof(EntradaDir), B);

    sb.inicio_bitmap_inodos = 1;
    sb.inicio_bitmap_datos  = 2;
    sb.inicio_tabla_inodos  = sb.inicio_bitmap_datos + bloques_bm_datos;
    sb.inicio_directorio    = sb.inicio_tabla_inodos + bloques_tabla;
    sb.inicio_datos         = sb.inicio_directorio   + bloques_dir;

    if (sb.inicio_datos + MIN_BLOQUES_DATOS > N) {
        fprintf(stderr, "Error: %d MB es insuficiente: las regiones de control ocupan %u bloques "
                "y se necesitan al menos %d bloques de datos.\n", tam_mb, sb.inicio_datos, MIN_BLOQUES_DATOS);
        return 1;
    }

    FILE *existe = fopen(ruta, "rb");
    if (existe) {
        fclose(existe);
        if (!forzar) {
            printf("'%s' ya existe. Sobrescribir? (s/n): ", ruta);
            fflush(stdout);
            int c = getchar();
            if (c != 's' && c != 'S') { printf("Cancelado.\n"); return 1; }
        }
    }

    FILE *f = fopen(ruta, "w+b");
    if (!f) { perror("No se pudo crear el archivo"); return 1; }

    /* Todo en ceros: cero = libre / vacio, asi que bitmaps, tabla y directorio quedan listos */
    uint8_t ceros[B];
    memset(ceros, 0, B);
    for (uint32_t i = 0; i < N; i++)
        if (fwrite(ceros, B, 1, f) != 1) { perror("Error escribiendo"); fclose(f); return 1; }

    memcpy(sb.firma, FIRMA, 16);
    sb.tam_bloque     = B;
    sb.total_bloques  = N;
    sb.total_inodos   = NUM_INODOS;
    sb.inodos_libres  = NUM_INODOS;
    sb.bloques_datos  = N - sb.inicio_datos;
    sb.bloques_libres = sb.bloques_datos;
    if (sb_escribir(f, &sb) != 0) { perror("Error escribiendo superbloque"); fclose(f); return 1; }
    fclose(f);

    printf("Disco '%s' formateado: %d MB, %u bloques de %d bytes.\n", ruta, tam_mb, N, B);
    printf("  Superbloque        : bloque 0\n");
    printf("  Bitmap de nodos-i  : bloque %u\n", sb.inicio_bitmap_inodos);
    printf("  Bitmap de datos    : bloques %u..%u\n", sb.inicio_bitmap_datos, sb.inicio_tabla_inodos - 1);
    printf("  Tabla de nodos-i   : bloques %u..%u (sizeof(Inodo)=%zu bytes)\n", sb.inicio_tabla_inodos, sb.inicio_directorio - 1, sizeof(Inodo));
    printf("  Directorio raiz    : bloques %u..%u\n", sb.inicio_directorio, sb.inicio_datos - 1);
    printf("  Area de datos      : bloques %u..%u (%u bloques)\n", sb.inicio_datos, N - 1, sb.bloques_datos);
    return 0;
}

/* ================= COPIAR  real -> virtual ================= */
int cmd_copiar_rv(const char *disco, const char *origen, const char *nombre) {
    if (strlen(nombre) == 0 || strlen(nombre) >= MAX_NOMBRE) {
        fprintf(stderr, "Error: el nombre virtual debe tener entre 1 y %d caracteres.\n", MAX_NOMBRE - 1);
        return 1;
    }
    FILE *f; Superbloque sb;
    if (abrir_disco(disco, &f, &sb) != 0) return 1;

    FILE *src = fopen(origen, "rb");
    if (!src) { fprintf(stderr, "Error: no se pudo abrir '%s': ", origen); perror(""); fclose(f); return 1; }
    fseek(src, 0, SEEK_END);
    long tam = ftell(src);
    fseek(src, 0, SEEK_SET);
    if (tam < 0) { fprintf(stderr, "Error: no se pudo obtener el tamano de '%s'.\n", origen); fclose(src); fclose(f); return 1; }

    uint32_t d = (uint32_t)((tam + B - 1) / B);        /* bloques de datos necesarios */
    int rc = 1;

    if ((uint64_t)tam > (uint64_t)MAX_BLOQUES_ARCHIVO * B) {
        fprintf(stderr, "Error: el archivo (%ld bytes) excede la capacidad maxima de un nodo-i (%u bytes).\n",
                tam, (uint32_t)MAX_BLOQUES_ARCHIVO * B);
        goto fin;
    }
    if (dir_buscar(f, &sb, nombre) >= 0) { fprintf(stderr, "Error: ya existe un archivo llamado '%s'.\n", nombre); goto fin; }

    int inum = inodo_libre(f, &sb);
    int didx = dir_libre(f, &sb);
    if (inum < 0 || didx < 0) { fprintf(stderr, "Error: no hay nodos-i ni entradas de directorio libres.\n"); goto fin; }

    uint32_t necesarios = d + num_bloques_indices(d);   /* datos + indices */
    if (necesarios > sb.bloques_libres) {
        fprintf(stderr, "Error: espacio insuficiente. Se necesitan %u bloques (%u de datos + %u de indices) y hay %u libres.\n",
                necesarios, d, num_bloques_indices(d), sb.bloques_libres);
        goto fin;
    }

    /* Reservar el nodo-i */
    Inodo ino;
    memset(&ino, 0, sizeof(ino));
    ino.estado = 1;
    ino.tam_bytes = (uint32_t)tam;
    ino.fecha_creacion = (int64_t)time(NULL);
    bitmap_set(f, sb.inicio_bitmap_inodos, (uint32_t)inum, 1);
    sb.inodos_libres--;

    /* Copiar bloque por bloque */
    uint8_t buf[B];
    int ok = 1;
    for (uint32_t k = 0; k < d && ok; k++) {
        memset(buf, 0, B);
        size_t leidos = fread(buf, 1, B, src);
        if (leidos == 0) { ok = 0; break; }
        uint32_t blk = bloque_alloc(f, &sb);
        if (!blk) { ok = 0; break; }
        if (escribir_bloque(f, blk, buf) != 0) { bloque_liberar(f, &sb, blk); ok = 0; break; }
        if (bloque_asignar(f, &sb, &ino, k, blk) != 0) { bloque_liberar(f, &sb, blk); ok = 0; break; }
        ino.num_bloques++;
    }
    if (!ok) {
        fprintf(stderr, "Error durante la copia; se deshacen los cambios.\n");
        liberar_archivo(f, &sb, &ino, (uint32_t)inum);
        sb_escribir(f, &sb);
        goto fin;
    }

    inodo_escribir(f, &sb, (uint32_t)inum, &ino);
    EntradaDir e;
    memset(&e, 0, sizeof(e));
    strncpy(e.nombre, nombre, MAX_NOMBRE - 1);
    e.num_inodo = (uint32_t)inum;
    dir_escribir(f, &sb, (uint32_t)didx, &e);
    sb_escribir(f, &sb);

    printf("Copiado '%s' -> '%s' (nodo-i %d, %ld bytes, %u bloques de datos + %u de indices).\n",
           origen, nombre, inum, tam, d, num_bloques_indices(d));
    rc = 0;
fin:
    fclose(src);
    fclose(f);
    return rc;
}

/* ================= COPIAR  virtual -> real ================= */
int cmd_copiar_vr(const char *disco, const char *nombre, const char *destino) {
    FILE *f; Superbloque sb;
    if (abrir_disco(disco, &f, &sb) != 0) return 1;

    int didx = dir_buscar(f, &sb, nombre);
    if (didx < 0) { fprintf(stderr, "Error: '%s' no existe en el disco virtual.\n", nombre); fclose(f); return 1; }

    EntradaDir e; Inodo ino;
    dir_leer(f, &sb, (uint32_t)didx, &e);
    if (inodo_leer(f, &sb, e.num_inodo, &ino) != 0 || !ino.estado) {
        fprintf(stderr, "Error: nodo-i corrupto.\n"); fclose(f); return 1;
    }

    FILE *dst = fopen(destino, "wb");
    if (!dst) { fprintf(stderr, "Error: no se pudo crear '%s': ", destino); perror(""); fclose(f); return 1; }

    uint8_t buf[B];
    uint32_t restante = ino.tam_bytes;
    int rc = 0;
    for (uint32_t k = 0; k < ino.num_bloques && restante > 0; k++) {
        uint32_t blk = bloque_fisico(f, &ino, k);
        if (!blk || leer_bloque(f, blk, buf) != 0) { fprintf(stderr, "Error leyendo el bloque logico %u.\n", k); rc = 1; break; }
        uint32_t n = restante < B ? restante : B;      /* ultimo bloque: solo los bytes validos */
        if (fwrite(buf, 1, n, dst) != n) { perror("Error escribiendo destino"); rc = 1; break; }
        restante -= n;
    }
    fclose(dst);
    fclose(f);
    if (rc == 0) printf("Copiado '%s' (virtual) -> '%s' (%u bytes).\n", nombre, destino, ino.tam_bytes);
    return rc;
}

/* ================= BORRAR ================= */
int cmd_borrar(const char *disco, const char *nombre) {
    FILE *f; Superbloque sb;
    if (abrir_disco(disco, &f, &sb) != 0) return 1;

    int didx = dir_buscar(f, &sb, nombre);
    if (didx < 0) { fprintf(stderr, "Error: '%s' no existe en el disco virtual.\n", nombre); fclose(f); return 1; }

    EntradaDir e; Inodo ino;
    dir_leer(f, &sb, (uint32_t)didx, &e);
    inodo_leer(f, &sb, e.num_inodo, &ino);

    liberar_archivo(f, &sb, &ino, e.num_inodo);      /* datos + indices + nodo-i */

    memset(&e, 0, sizeof(e));                        /* limpiar entrada del directorio */
    dir_escribir(f, &sb, (uint32_t)didx, &e);
    sb_escribir(f, &sb);                             /* contadores */
    fclose(f);
    printf("Archivo '%s' borrado.\n", nombre);
    return 0;
}

/* ================= LISTAR ================= */
int cmd_listar(const char *disco) {
    FILE *f; Superbloque sb;
    if (abrir_disco(disco, &f, &sb) != 0) return 1;

    printf("%-28s %7s %12s %8s %8s  %s\n", "Nombre", "Nodo-i", "Tamano(B)", "B.datos", "B.indice", "Fecha de creacion");
    printf("---------------------------------------------------------------------------------------------\n");
    int n = 0;
    EntradaDir e; Inodo ino;
    for (uint32_t i = 0; i < sb.total_inodos; i++) {
        if (dir_leer(f, &sb, i, &e) != 0 || e.nombre[0] == '\0') continue;
        if (inodo_leer(f, &sb, e.num_inodo, &ino) != 0) continue;
        char fecha[32];
        time_t t = (time_t)ino.fecha_creacion;
        strftime(fecha, sizeof(fecha), "%Y-%m-%d %H:%M:%S", localtime(&t));
        printf("%-28s %7u %12u %8u %8u  %s\n", e.nombre, e.num_inodo, ino.tam_bytes,
               ino.num_bloques, num_bloques_indices(ino.num_bloques), fecha);
        n++;
    }
    if (n == 0) printf("(disco vacio)\n");
    printf("---------------------------------------------------------------------------------------------\n");
    printf("Archivos        : %d\n", n);
    printf("Nodos-i libres  : %u / %u\n", sb.inodos_libres, sb.total_inodos);
    printf("Bloques libres  : %u / %u (area de datos)\n", sb.bloques_libres, sb.bloques_datos);
    printf("Espacio libre   : %u bytes (%.2f KB)\n", sb.bloques_libres * B, sb.bloques_libres * B / 1024.0);
    fclose(f);
    return 0;
}
