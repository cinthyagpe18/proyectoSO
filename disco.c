/* disco.c : todo el acceso de bajo nivel al archivo .vfs
 * Regla: NUNCA se carga el disco completo; siempre fseek + fread/fwrite. */
#include <stdlib.h>
#include <string.h>
#include "vfs.h"

/* ---------- lectura/escritura por posicion ---------- */
static int leer_en(FILE *f, long pos, void *buf, size_t n) {
    if (fseek(f, pos, SEEK_SET) != 0) return -1;
    return fread(buf, 1, n, f) == n ? 0 : -1;
}
static int escribir_en(FILE *f, long pos, const void *buf, size_t n) {
    if (fseek(f, pos, SEEK_SET) != 0) return -1;
    return fwrite(buf, 1, n, f) == n ? 0 : -1;
}

/* El bloque n empieza en el byte n*B */
int leer_bloque(FILE *f, uint32_t n, void *buf)           { return leer_en(f, (long)n * B, buf, B); }
int escribir_bloque(FILE *f, uint32_t n, const void *buf) { return escribir_en(f, (long)n * B, buf, B); }

/* ---------- superbloque (bloque 0) ---------- */
int sb_leer(FILE *f, Superbloque *sb)          { return leer_en(f, 0, sb, sizeof(*sb)); }
int sb_escribir(FILE *f, const Superbloque *sb){ return escribir_en(f, 0, sb, sizeof(*sb)); }

/* ---------- bitmaps: el bit i esta en el byte i/8, posicion i%8 ---------- */
int bitmap_get(FILE *f, uint32_t inicio, uint32_t i) {
    uint8_t byte;
    if (leer_en(f, (long)inicio * B + i / 8, &byte, 1) != 0) return 1; /* ante error, "ocupado" */
    return (byte >> (i % 8)) & 1;
}
int bitmap_set(FILE *f, uint32_t inicio, uint32_t i, int valor) {
    uint8_t byte;
    long pos = (long)inicio * B + i / 8;
    if (leer_en(f, pos, &byte, 1) != 0) return -1;
    if (valor) byte |=  (uint8_t)(1 << (i % 8));
    else       byte &= (uint8_t)~(1 << (i % 8));
    return escribir_en(f, pos, &byte, 1);
}

/* ---------- tabla de nodos-i ---------- */
int inodo_leer(FILE *f, const Superbloque *sb, uint32_t n, Inodo *ino) {
    return leer_en(f, (long)sb->inicio_tabla_inodos * B + (long)n * sizeof(Inodo), ino, sizeof(Inodo));
}
int inodo_escribir(FILE *f, const Superbloque *sb, uint32_t n, const Inodo *ino) {
    return escribir_en(f, (long)sb->inicio_tabla_inodos * B + (long)n * sizeof(Inodo), ino, sizeof(Inodo));
}
/* primer nodo-i libre segun su bitmap, o -1 */
int inodo_libre(FILE *f, const Superbloque *sb) {
    for (uint32_t i = 0; i < sb->total_inodos; i++)
        if (bitmap_get(f, sb->inicio_bitmap_inodos, i) == 0) return (int)i;
    return -1;
}

/* ---------- directorio raiz ---------- */
int dir_leer(FILE *f, const Superbloque *sb, uint32_t idx, EntradaDir *e) {
    return leer_en(f, (long)sb->inicio_directorio * B + (long)idx * sizeof(EntradaDir), e, sizeof(EntradaDir));
}
int dir_escribir(FILE *f, const Superbloque *sb, uint32_t idx, const EntradaDir *e) {
    return escribir_en(f, (long)sb->inicio_directorio * B + (long)idx * sizeof(EntradaDir), e, sizeof(EntradaDir));
}
/* indice de la entrada con ese nombre, o -1 */
int dir_buscar(FILE *f, const Superbloque *sb, const char *nombre) {
    EntradaDir e;
    for (uint32_t i = 0; i < sb->total_inodos; i++) {
        if (dir_leer(f, sb, i, &e) != 0) return -1;
        if (e.nombre[0] != '\0' && strncmp(e.nombre, nombre, MAX_NOMBRE) == 0) return (int)i;
    }
    return -1;
}
/* primera entrada vacia, o -1 */
int dir_libre(FILE *f, const Superbloque *sb) {
    EntradaDir e;
    for (uint32_t i = 0; i < sb->total_inodos; i++) {
        if (dir_leer(f, sb, i, &e) != 0) return -1;
        if (e.nombre[0] == '\0') return (int)i;
    }
    return -1;
}

/* ---------- asignacion de bloques de datos ----------
 * El bit i del bitmap de datos corresponde al bloque (inicio_datos + i).
 * Los apuntadores guardan el numero ABSOLUTO de bloque (0 = sin asignar). */
static uint32_t cursor = 0;   /* "siguiente ajuste": evita reescanear desde 0 cada vez */

uint32_t bloque_alloc(FILE *f, Superbloque *sb) {
    if (sb->bloques_libres == 0) return 0;
    for (uint32_t c = 0; c < sb->bloques_datos; c++) {
        uint32_t i = (cursor + c) % sb->bloques_datos;
        if (bitmap_get(f, sb->inicio_bitmap_datos, i) == 0) {
            if (bitmap_set(f, sb->inicio_bitmap_datos, i, 1) != 0) return 0;
            sb->bloques_libres--;
            cursor = i + 1;
            return sb->inicio_datos + i;
        }
    }
    return 0;
}

/* Un bloque de indices debe empezar en ceros: el area de datos puede tener basura
 * de archivos borrados antes, y esa basura se leeria como apuntadores falsos. */
uint32_t bloque_alloc_indice(FILE *f, Superbloque *sb) {
    uint8_t ceros[B];
    memset(ceros, 0, B);
    uint32_t blk = bloque_alloc(f, sb);
    if (blk == 0) return 0;
    if (escribir_bloque(f, blk, ceros) != 0) { bloque_liberar(f, sb, blk); return 0; }
    return blk;
}

void bloque_liberar(FILE *f, Superbloque *sb, uint32_t blk) {
    if (blk < sb->inicio_datos || blk >= sb->total_bloques) return;
    uint32_t i = blk - sb->inicio_datos;
    if (bitmap_get(f, sb->inicio_bitmap_datos, i) == 1) {
        bitmap_set(f, sb->inicio_bitmap_datos, i, 0);
        sb->bloques_libres++;
    }
}

/* ---------- direccionamiento multinivel ---------- */

/* Cuantos bloques de INDICES necesita un archivo de d bloques de datos */
uint32_t num_bloques_indices(uint32_t d) {
    uint32_t n = 0;
    if (d > NUM_DIRECTOS) n += 1;                                   /* indirecto simple */
    if (d > NUM_DIRECTOS + PTRS_POR_BLOQUE) {
        uint32_t resto = d - NUM_DIRECTOS - PTRS_POR_BLOQUE;
        n += 1 + (resto + PTRS_POR_BLOQUE - 1) / PTRS_POR_BLOQUE;   /* 1er nivel + 2os niveles */
    }
    return n;
}

static int leer_ptr(FILE *f, uint32_t bloque, uint32_t idx, uint32_t *val) {
    return leer_en(f, (long)bloque * B + (long)idx * 4, val, 4);
}
static int escribir_ptr(FILE *f, uint32_t bloque, uint32_t idx, uint32_t val) {
    return escribir_en(f, (long)bloque * B + (long)idx * 4, &val, 4);
}

/* Bloque logico k del archivo (0,1,2,...) -> bloque fisico en el disco (0 si falla) */
uint32_t bloque_fisico(FILE *f, const Inodo *ino, uint32_t k) {
    uint32_t v = 0;
    if (k < NUM_DIRECTOS) return ino->directos[k];
    k -= NUM_DIRECTOS;
    if (k < PTRS_POR_BLOQUE) {
        if (!ino->indirecto_simple) return 0;
        return leer_ptr(f, ino->indirecto_simple, k, &v) == 0 ? v : 0;
    }
    k -= PTRS_POR_BLOQUE;
    if (!ino->indirecto_doble) return 0;
    uint32_t seg = 0;
    if (leer_ptr(f, ino->indirecto_doble, k / PTRS_POR_BLOQUE, &seg) != 0 || !seg) return 0;
    return leer_ptr(f, seg, k % PTRS_POR_BLOQUE, &v) == 0 ? v : 0;
}

/* Registra que el bloque logico k vive en el bloque fisico blk.
 * Crea los bloques de indices que hagan falta. */
int bloque_asignar(FILE *f, Superbloque *sb, Inodo *ino, uint32_t k, uint32_t blk) {
    if (k < NUM_DIRECTOS) { ino->directos[k] = blk; return 0; }
    k -= NUM_DIRECTOS;
    if (k < PTRS_POR_BLOQUE) {
        if (!ino->indirecto_simple) {
            ino->indirecto_simple = bloque_alloc_indice(f, sb);
            if (!ino->indirecto_simple) return -1;
        }
        return escribir_ptr(f, ino->indirecto_simple, k, blk);
    }
    k -= PTRS_POR_BLOQUE;
    if (!ino->indirecto_doble) {
        ino->indirecto_doble = bloque_alloc_indice(f, sb);
        if (!ino->indirecto_doble) return -1;
    }
    uint32_t seg = 0, l1 = k / PTRS_POR_BLOQUE, l2 = k % PTRS_POR_BLOQUE;
    if (leer_ptr(f, ino->indirecto_doble, l1, &seg) != 0) return -1;
    if (!seg) {
        seg = bloque_alloc_indice(f, sb);
        if (!seg) return -1;
        if (escribir_ptr(f, ino->indirecto_doble, l1, seg) != 0) return -1;
    }
    return escribir_ptr(f, seg, l2, blk);
}

/* Libera TODO lo de un archivo: datos, indices, nodo-i. (No toca el directorio.) */
void liberar_archivo(FILE *f, Superbloque *sb, Inodo *ino, uint32_t num_inodo) {
    uint32_t d = ino->num_bloques;

    /* 1) bloques de datos (directos, simple y doble, recorridos en orden logico) */
    for (uint32_t k = 0; k < d; k++) {
        uint32_t blk = bloque_fisico(f, ino, k);
        if (blk) bloque_liberar(f, sb, blk);
    }
    /* 2) indirecto simple */
    if (ino->indirecto_simple) bloque_liberar(f, sb, ino->indirecto_simple);

    /* 3) indirecto doble: cada bloque de 2o nivel, y luego el de 1er nivel */
    if (ino->indirecto_doble) {
        uint32_t base = NUM_DIRECTOS + PTRS_POR_BLOQUE;
        uint32_t n2 = d > base ? (d - base + PTRS_POR_BLOQUE - 1) / PTRS_POR_BLOQUE : 0;
        for (uint32_t l1 = 0; l1 < n2; l1++) {
            uint32_t seg = 0;
            if (leer_ptr(f, ino->indirecto_doble, l1, &seg) == 0 && seg)
                bloque_liberar(f, sb, seg);
        }
        bloque_liberar(f, sb, ino->indirecto_doble);
    }

    /* 4) el nodo-i */
    bitmap_set(f, sb->inicio_bitmap_inodos, num_inodo, 0);
    sb->inodos_libres++;
    memset(ino, 0, sizeof(*ino));
    inodo_escribir(f, sb, num_inodo, ino);
}
