# Proyecto Final: Sistema de Archivos Virtual (VFS) con nodos-i

Sistemas Operativos, ESCOM-IPN

## Compilar
```
gcc -Wall -Wextra -O2 -o vfs main.c disco.c comandos.c
```

## Probar con los archivos incluidos
```
./vfs formatear sistema.vfs 8 -f

./vfs copiar rv sistema.vfs HOLA.pdf hola_virtual.pdf
./vfs copiar rv sistema.vfs Track_46.mp3 audio_virtual.mp3
./vfs listar sistema.vfs

./vfs copiar vr sistema.vfs hola_virtual.pdf HOLA_recuperado.pdf
./vfs copiar vr sistema.vfs audio_virtual.mp3 Track_46_recuperado.mp3
sha256sum HOLA.pdf HOLA_recuperado.pdf Track_46.mp3 Track_46_recuperado.mp3

./vfs borrar sistema.vfs hola_virtual.pdf
./vfs listar sistema.vfs
```

## sha256 esperados
- HOLA.pdf: `b569b63032ebcc39d5c4df0d28d5878914b6b03a8c5ea083bfacf9c83e07a5d1`
- Track_46.mp3: `1cb03488ce10f55afce35bc9e5e94f27794a568b347eeb510446050de066d5a9`

## Archivos
- vfs.h: constantes, estructuras y prototipos
- disco.c: bloques, bitmaps y direccionamiento directo, simple y doble
- comandos.c: formatear, copiar, borrar y listar
- main.c: lectura de argumentos
