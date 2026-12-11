#ifndef VFS_H
#define VFS_H

#include <stdio.h>
#include <stdint.h>

/* ---------- Constantes ---------- */
#define B                1024            /* tamano de bloque (bytes)        */
#define NUM_INODOS       128             /* total de nodos-i                */
#define NUM_DIRECTOS     10
#define PTRS_POR_BLOQUE  (B / 4)         /* 256 apuntadores de 4 bytes      */
#define MAX_NOMBRE       28              /* 27 caracteres + '\0'            */
#define MIN_BLOQUES_DATOS 16
#define MAX_BLOQUES_ARCHIVO (NUM_DIRECTOS + PTRS_POR_BLOQUE + PTRS_POR_BLOQUE * PTRS_POR_BLOQUE) /* 65,802 */
#define FIRMA            "VFS_INODE_ESCOM"

/* ---------- Estructuras en disco ---------- */
typedef struct {
    char     firma[16];
    uint32_t tam_bloque;
    uint32_t total_bloques;
    uint32_t total_inodos;
    uint32_t inodos_libres;
    uint32_t bloques_libres;        /* libres dentro del area de datos      */
    uint32_t inicio_bitmap_inodos;  /* numeros de bloque de cada region     */
    uint32_t inicio_bitmap_datos;
    uint32_t inicio_tabla_inodos;
    uint32_t inicio_directorio;
    uint32_t inicio_datos;
    uint32_t bloques_datos;         /* tamano del area de datos             */
} Superbloque;

typedef struct {
    int64_t  fecha_creacion;
    uint32_t tam_bytes;
    uint32_t num_bloques;           /* bloques de DATOS asignados           */
    uint32_t estado;                /* 0 libre, 1 ocupado                   */
    uint32_t directos[NUM_DIRECTOS];
    uint32_t indirecto_simple;      /* 0 = sin asignar                      */
    uint32_t indirecto_doble;       /* 0 = sin asignar                      */
} Inodo;

typedef struct {
    char     nombre[MAX_NOMBRE];    /* nombre[0] == '\0' => entrada libre   */
    uint32_t num_inodo;
} EntradaDir;

/* ---------- disco.c : acceso de bajo nivel ---------- */
int      leer_bloque(FILE *f, uint32_t n, void *buf);
int      escribir_bloque(FILE *f, uint32_t n, const void *buf);

int      sb_leer(FILE *f, Superbloque *sb);
int      sb_escribir(FILE *f, const Superbloque *sb);

int      bitmap_get(FILE *f, uint32_t inicio, uint32_t i);
int      bitmap_set(FILE *f, uint32_t inicio, uint32_t i, int valor);

int      inodo_leer(FILE *f, const Superbloque *sb, uint32_t n, Inodo *ino);
int      inodo_escribir(FILE *f, const Superbloque *sb, uint32_t n, const Inodo *ino);
int      inodo_libre(FILE *f, const Superbloque *sb);

int      dir_leer(FILE *f, const Superbloque *sb, uint32_t idx, EntradaDir *e);
int      dir_escribir(FILE *f, const Superbloque *sb, uint32_t idx, const EntradaDir *e);
int      dir_buscar(FILE *f, const Superbloque *sb, const char *nombre);
int      dir_libre(FILE *f, const Superbloque *sb);

uint32_t bloque_alloc(FILE *f, Superbloque *sb);          /* 0 si no hay */
uint32_t bloque_alloc_indice(FILE *f, Superbloque *sb);   /* igual, pero lo llena de ceros */
void     bloque_liberar(FILE *f, Superbloque *sb, uint32_t blk);

uint32_t num_bloques_indices(uint32_t bloques_datos);
uint32_t bloque_fisico(FILE *f, const Inodo *ino, uint32_t k);
int      bloque_asignar(FILE *f, Superbloque *sb, Inodo *ino, uint32_t k, uint32_t blk);
void     liberar_archivo(FILE *f, Superbloque *sb, Inodo *ino, uint32_t num_inodo);

/* ---------- comandos.c ---------- */
int cmd_formatear(const char *ruta, int tam_mb, int forzar);
int cmd_copiar_rv(const char *disco, const char *origen_real, const char *nombre_virtual);
int cmd_copiar_vr(const char *disco, const char *nombre_virtual, const char *destino_real);
int cmd_borrar(const char *disco, const char *nombre_virtual);
int cmd_listar(const char *disco);

#endif
