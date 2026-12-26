# Paquetes de assets MWPK

> **Proyecto:** Dulcelina 3d engine (c) copyright 2026 Colombian Developers  
> **Licencia:** GNU General Public License, version 2 (GPL-2.0) — ver [`LICENSE`](../LICENSE)

Formato binario para agrupar assets del motor en un solo archivo. El lector
vive en `src/core/mw_pack.c` y la herramienta de empaquetado en
`tools/mw_pack.py`.

## 1. Estructura

Todo es little-endian.

```text
cabecera (16 bytes)
  u32 magic        "MWPK" (0x4B50574D al leer como u32)
  u16 version      1
  u16 count        numero de entradas (1..4096)
  u32 data_offset  inicio de los datos
  u32 reserved     0

entradas (32 bytes cada una, tras la cabecera)
  char name[16]    nombre ASCII, NUL incluido
  u32  offset      inicio de los datos dentro del pack
  u32  size        bytes almacenados
  u32  raw_size    bytes tras descomprimir
  u8   type        0 datos, 1 modelo, 2 textura, 3 audio, 4 fuente
  u8   flags       bit 0 = RLE, bit 1 = LZSS (excluyentes)
  u16  reserved    0

datos (alineados a 4 bytes)
```

El lector valida que la tabla cabe en el archivo, que cada entrada no se sale
del buffer, que `raw_size` no es cero, que `size <= raw_size` y que una entrada
sin comprimir tiene `size == raw_size`. Devuelve punteros dentro del buffer
original: no reserva memoria.

## 2. Compresión

Solo se usa si reduce el tamaño, y una entrada usa RLE **o** LZSS, nunca ambos.

### RLE (flag 1)

```text
byte != 0        literal
00 00            un cero literal
00 n v           repite v n veces (n = 1..255)
```

### LZSS (flag 2)

Ventana de 4.095 bytes y longitud 3..18 contra la salida ya decodificada:

```text
bandera de 8 bits + 8 tokens
bit 1            literal: 1 byte
bit 0            pareja: 2 bytes
                 byte0 = offset bajo 8 bits
                 byte1 = (offset alto 4 bits << 4) | (longitud - 3)
```

Los bits de la bandera se consumen del más significativo al menos
significativo. Permite solapes (offset menor que la longitud), útil para
repeticiones.

Ambos decodificadores están acotados por la capacidad del destino y exigen
que el resultado mida exactamente `raw_size`; un flujo truncado, un offset
inválido o una capacidad insuficiente devuelven 0 y no escriben fuera del
buffer.

## 3. Uso

```powershell
# Empaquetar (nombre de entrada = basename en mayusculas)
python tools/mw_pack.py build/assets.mwpk --rle assets/models/demo.mdl
python tools/mw_pack.py build/assets.mwpk --lzss assets/models/demo.mdl

# Validar y listar
python tools/mw_pack.py build/assets.mwpk --list

# Cargar en el motor (escritorio o headless)
build/motor3d.exe --scene 3 --pack build/assets.mwpk
```

La plataforma posee el buffer del pack (`mw_pack_load_file`) y lo registra con
`mw_pack_set_global`. `mw_model_load_file` consulta primero el pack global por
ruta y basename sin distinguir mayúsculas; si no encuentra la entrada, cae al
sistema de archivos. Así un mismo juego puede ejecutarse con assets sueltos
durante el desarrollo o empaquetados en la distribución.

En DOS el pack no se carga por defecto: el ejecutable conserva `DEMO.MDL` como
archivo suelto y el lector compila sin reservar el buffer de 512 KB.

## 4. Pruebas

```powershell
build/mw3d_headless.exe --packtest
```

Comprueba apertura, búsqueda exacta y por basename, lectura cruda, RLE, LZSS
(roundtrip con un codificador de referencia), destino pequeño, magic corrupto,
flujos truncados, flags RLE+LZSS y pack sin entradas.
