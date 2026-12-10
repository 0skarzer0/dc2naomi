# HANDOFF — dc2naomi (juegos de Dreamcast en NAOMI)

Documento de traspaso entre sesiones (personas o IAs): **lo vigente**. Arrancar juegos de Dreamcast en una NAOMI /
NAOMI 2 por netboot (NetDIMM), sustituyendo la BIOS de Dreamcast por un programa residente.

- El diario de sesiones (investigaciones, pruebas, lotes) está en [`docs/historial/`](#historial-dónde-está-cada-cosa): solo se
  lee cuando hace falta el detalle de un juego o de un problema. Cómo está hecho por dentro: [docs/arquitectura.md](docs/arquitectura.md).
- **Actualízalo en cada sesión:** lo que cambia el estado o las recetas, aquí; el relato de la sesión, en el archivo de
  `docs/historial/` que toque (o uno nuevo, enlazado en el índice del final).

## Recetas: lo que funciona, paso a paso

Cada receta se ha hecho de verdad (1-7 el 2026-11-10; 8-14 el 2026-11-11/12; 15-16 el 2026-11-13/19).

**0. Reglas.** Nada con copyright al repositorio (ni imágenes, ni IP.BIN, ni BIOS). **Los juegos del usuario y su
`info.txt` están en `C:\Users\Usuario\Documents\dc2naomi` y no se suben nunca** (ni se copian al repo). La contraseña
de la Raspberry no se escribe en ningún fichero del repo: va en la variable `PIPASS`. Un juego sólo cuenta como probado
si funciona en la placa real (Flycast no tiene caché, ni excepciones de dirección, ni comprueba SB_MDAPRO). No decir
"comprobado" sin haberlo visto. Cada prueba en placa le cuesta tiempo al usuario: antes de enviar, probar en Flycast.

**1. Reconstruir el loader tras tocar `resident/` o `loader/`:** `bash app/make_loader.sh` → `app/loader.bin` (si no,
el programa llevará el residente viejo). Direcciones de las variables del residente: `sh-elf-nm -n resident/resident.elf`
(cambian en cada compilación). Construir un perfil concreto de `tools/games.py`: `./build.sh PERFIL DISCO [SALIDA.bin]`.

**2. Probar en Flycast:** `cd tools/flycast; FCBIN=RUTA/flycast FC_SYSM_RAM=1 FC_PEDALS=1 STEP=10 DUMP=1 bash
run1.sh IMAGEN.bin 45 NOMBRE` → `NOMBRE.png` (capturas) y `/tmp/ram.bin` (los 32 MB de RAM: la dirección
`0x8dXXXXXX` está en el desplazamiento `0x01XXXXXX`). Sin `NAOMI2=1`. La imagen va descomprimida (`img_mkbin.py` la
descomprime e inyecta la `.vmu` como el netbooter). Sin `FC_PEDALS=1`, con los mapas `wheel`/`ct` START cuenta como
"usado" y no se envía. Otras: `img_setpad.py IMAGEN 2` (mando estándar para probar), `img_setflag.py`, `img_hdr.py`
(tabla de parches), `img_box.py` (caja negra de un volcado).

**3. Hablar con la placa** (scripts en `tools/board/`):

| Mueble | Raspberry (WiPi) | NetDIMM |
|---|---|---|
| Crazy Taxi | **192.168.68.251** (antes .60, cambiada el 2026-11-19) | 10.0.0.4 |
| Estándar (palancas) | **192.168.68.250** (antes .59, cambiada el 2026-11-11) | 10.0.0.3 |

- desde un PC de la red del usuario: `PIHOST=… PIPASS=… python3 pi.py 'ORDEN'` y `piput.py LOCAL REMOTO`
  (paramiko; sin él, `pissh.sh` y `piup.sh`: receta 11);
- en la Pi: `pk.py IP DIR[:N]` (leer memoria con el juego en marcha), `pp.py IP DIR=VALOR` (escribir) y
  `nohup python3 dcl.py BASE.bin.gz LOADER.bin IP FLAGS > /tmp/dcl.log 2>&1 &` (imagen de prueba = BASE con otro
  loader y flags añadidos; mirar `/tmp/dcl.log` hasta `netdimm_send rc 0`). Para cargar por SSH sin que muera al cerrar
  la sesión: `setsid nohup … &`.
- No usar `pkill -f X` en una orden cuyo propio texto contiene X (se mata a sí misma), ni `pgrep -f` sin el truco
  `[x]` (`pkill -f "[t]imehack.py"`).
- Lectura en directo de un homebrew de KallistiOS con `NAOMI_HOST`: `pi/live.py` de
  [naomi-pi-tools](https://github.com/0skarzer0/naomi-pi-tools). No leer durante el arranque ni con `timehack.py` a la vez.

**4. Un juego se queda en negro en la placa y en Flycast va:** caja negra. `dcl.py JUEGO LOADER IP 0x20200`
(BLACKBOX + PCSAMPLE), esperar al cuelgue, cargar OTRA imagen sin `0x20000` y con residente ≥ `d93afaf`
(p. ej. `dc-ikaruga` o `dc-spf2x`), y `pk.py IP 0x8dda0000:8 0x8dda0020:16 0x8dda0400:32 0x8dda0800:16`.
`[1]` > 0 = hubo excepción: EXPEVT, SPC, SSR, TEA. Desensamblar el SPC (`sh-elf-objdump -d resident/resident.elf` si es
`0x8dc0…`, o el 1ST_READ del juego con `-b binary -m sh4 -EL --adjust-vma=0x8c010000`). Sin excepción: mirar los últimos
PC y hasta dónde llegaron los contadores. No apagar el mueble entre las dos cargas. Ojo: si el juego usa el TMU2 como
contador libre (TD6), las muestras de PC no valen. Causas ya vistas: un segundo programa del juego sin parchear
(receta 9b), lecturas grandes con interrupciones cortadas (`read_chunk` 4, como SF3 Double Impact y TD6), un vídeo en
streaming que espera la interrupción de fin de DMA (`DIMM_DMAIRQ` 0x80000, MSR), o un residente viejo (`newloader.py`).

**5. Poner la VMU a un juego ya convertido:** `python3 tools/addvmu.py VIEJA.bin.gz NUEVA.bin.gz app/loader.bin`
(si dice "old header layout": antes `tools/convhdr.py VIEJA TMP "TITULO" PADMAP`). Copiar a `/boot/roms/` y dar al
usuario las dos filas de CSV (my y csv2) con el nombre nuevo. **Cambiar solo el cargador y residente** de una imagen
ya hecha, sin el disco: `tools/newloader.py VIEJA NUEVA` (variables `FLAGS=`, `READ_CHUNK=`, `PAD=`). Añadir el
parche de un segundo programa del juego: `tools/addprograms.py IMAGEN.bin.gz DISCO [SALIDA]`.

**6. VMU en ficheros en una Raspberry nueva:** `wipi/README.md` (dos scripts a `/sbin/piforce/` y un cambio en
`wipiloader.py`, con copia `.orig`). Comprobar: `tail /var/log/dc2naomi_vmu.log` debe decir `sending … with …`,
`watching …` y, cuando el juego guarda, `saved … blocks […]`. El vigilante nuevo (sale si el fichero de estado ya no
lleva su PID) está instalado en las dos Pi (2026-11-19).

**Tarjeta vacía como la de una VMU real (2026-11-26):** bloque raíz con color `01 ff ff ff 64` en +0x10, icono 5 en +0x4e y `0x80` en +0x56; sin eso Windows CE (Sega Rally 2) lee la tarjeta y no guarda (error). Lo hacen así `vmutool.py format`, `dc2naomi_vmu.py blank` y `vmu_format` del residente; las `.vmu` vacías anteriores se arreglan con esos tres bytes (las que ya tienen partidas de juegos Katana no lo necesitan). `vmutool.exe` sigue con el formato viejo hasta recompilarlo. Ojo: `pk.py` a la vez que el vigilante lo dejó colgado esperando la red (sin `saved`); se recupera con `dc2naomi_vmu.py stop IP`, que baja lo pendiente (una tarjeta casi llena tarda ~2 min).

**6b. Partidas en la VMU (`tools/vmutool.py`, también `vmutool.exe`):** `vmutool.py import JUEGO.vmu PARTIDA.vmi`
(el `.VMS` al lado), `export`, `list`, `format`. **Regla del usuario: al crear un juego nuevo, buscar en
[bucanero/dreamcast-saves](https://github.com/bucanero/dreamcast-saves) una partida con todo desbloqueado de la misma
región y meterla en su `.vmu`.** Con el juego cargado en el mueble: `dc2naomi_vmu.py stop IP` (baja lo último), importar,
y volver a enviar con `dc2naomi_send.py`. En la Pi del Crazy Taxi la herramienta y las partidas están en `/root/vmu/`
(con las tarjetas anteriores en `*.orig` / `*.bak`). Ojo: algunas partidas traen opciones raras (la de F355 trae la
música a volumen 0).

**7. Al terminar cualquier cambio:** HANDOFF (+ historial) + README (agradecer todo lo usado, en el mismo commit en que se
empiece a usar, también lo que sirvió de inspiración), commit, push, y decir al usuario con claridad qué se ha probado
en placa y qué sólo en Flycast. **Regla del usuario: toda operación queda en GitHub** (receta aquí, herramienta en
`tools/`), para otras sesiones, otras IAs u otros usuarios.

**Qué hay en cada Pi:** NAOMI de palancas (.250) en [docs/pi250-juegos.md](docs/pi250-juegos.md); mueble Crazy Taxi (.251)
en [naomi-wheel-games/docs/pi60-juegos.md](https://github.com/0skarzer0/naomi-wheel-games/blob/main/docs/pi60-juegos.md)
(el archivo conserva el nombre de la IP antigua). Actualizarlos al tocar una Pi. Rehacer la lista con
`PIHOST=192.168.68.250 PIPASS=... python3 tools/board/picatalog.py docs/pi250-estado.csv` (vale también para la .251).

**8. Trabajar en el PC del usuario (shell Linux de la app de escritorio, carpeta `~/mnt/dc2naomi` =
`C:\Users\Usuario\Documents\dc2naomi`).** Cada orden dura como mucho 3 min y **lo que se deje en segundo plano
muere al acabar la orden**: convertir en primer plano, uno o dos juegos por orden (2 núcleos; 30-160 s por juego;
`GZIP_LEVEL=1` / nivel 1 si no da tiempo). En la carpeta del usuario **no se puede borrar** (`rm` da "Operation not
permitted"): mover lo sobrante a `_to_delete/` y decírselo. Clonar el repo en `~/dc2naomi-src` (fuera de `mnt`).
El usuario renombra lo entregado con el prefijo `dc-` (`dc-buzz_es_dc2naomi.bin.gz`): entregar ya así. No comprimir
`.gz` grandes en la Pi .250 (subtensión).

**8b. Regla del usuario (2026-11-12): los juegos con la música en pistas de audio de CD no le interesan por ahora**
(suenan sin música): **antes de convertir**, mirar las pistas (`disc.tracks`: varias de audio en la zona de
alta densidad de un GD, o pistas de audio en un `.cdi`; criba en lote: `tools/cddascan.py`); si las hay, avisarle y
**no convertirlo**. El conversor lo avisa en sus notas. Desde el 2026-11-19 el residente sí sabe tocar CD-DA (receta 16,
probado en placa con RoboCop), pero el conversor automático no la activa: preguntar al usuario antes de hacer un perfil
con CD-DA para un juego comercial.

**9. Lote de juegos para un mueble:** `python3 app/dc2naomi.py --cab joy|ct --batch JUEGO.chd|.gdi|.cdi` → al lado
`JUEGO_dc2naomi.bin.gz` y `.vmu`. Nombres cortos y sin comas (una coma rompe la fila del CSV): `mv`. Partida
desbloqueada en cada `.vmu` (receta 10). Filas de CSV (receta 12).

**9b. Juegos con varios programas** (Wacky Races, Test Drive Le Mans, MSR: `1ST_READ.BIN` es un cargador y el juego otro
programa en 0x8c010000): `other_programs()` de `app/dc2naomi.py` ya añade sus parches en el perfil automático; para una
imagen vieja, `tools/addprograms.py`. `2_DP.BIN` y `DP_BEXP3.BIN` son el navegador DreamPassport, no el juego.

**10. Partida con todo desbloqueado:** clon parcial de bucanero/dreamcast-saves y `tools/findsave.py SAVES palabra`
(lista cada `.VMI` con el **nombre del archivo que escribe el juego, que dice la región**: Soulcalibur `_MBU` USA /
`_MBE` Europa, Dynamite Cop `D_COP_US` / `D_COP_PL`, títulos en japonés = Japón); luego
`tools/vmutool.py import JUEGO.vmu PARTIDA.vmi --batch` y `list` para comprobarlo. Sin partida publicada (Super
Puzzle Fighter II X, Millennium Racer) la tarjeta se queda vacía: decírselo al usuario.

**11. Subir a una Raspberry sin paramiko** (p. ej. desde el PC del usuario): `PIHOST=… PIPASS=…
tools/board/pissh.sh 'ORDEN'` y `tools/board/piup.sh ARCHIVO...` (a `/boot/roms/`, reanudable: repetir hasta
`TODO_SUBIDO`; comprueba md5). La Pi no tiene `rsync`. Si ya había una versión, sustituirla con el mismo nombre deja
válida su fila del CSV.

**12. CSV del WiPi** (`/boot/config/romsinfo.csv`, 18 columnas): copia `romsinfo.csv.bak_*` antes de tocarlo,
**el archivo no acaba en salto de línea** (añadir uno antes de la fila), sólo ASCII, y luego
`python3 /sbin/piforce/importcsv.py /boot/config/romsinfo.csv /var/www/html/csv/romsinfo.csv`. Fila tipo:
`"Sega Naomi",NOMBRE.bin.gz,,,"Título (Dreamcast)","Corto\n(Dreamcast)",Homebrew,AÑO,Fighter,"AAMA - Green (Suitable
For All Ages)",Horizontal,"Digital (Stick)",Yes,No,generic,none,,NOMBRE.bin.gz` (géneros que usa: Fighter, Driving,
Shooter, Puzzle, Action, Miscellaneous, `Beat-'Em-Up`…). Si el usuario lo sube él, dejarle `filas_romsinfo.csv`.

**13. CD de autoarranque (`.cdi`):** entra directo en `dc2naomi.py` (`tools/cdi.py`; detalle en
[historial/cdi-y-recortes.md](docs/historial/cdi-y-recortes.md)). Comprobar la imagen contra el disco:
`tools/cmpimage.py DISCO IMAGEN.bin.gz`.

**14. Un juego no cabe en los 512 MB** (el conversor no recorta solo: proponer opciones al usuario y que decida):
mirar qué ocupa (`walk()` agrupado por carpeta y extensión; o `tools/discfiles.py JUEGO.chd [ORIG .SFD .AFS]`, que
además saca los archivos) y, de menos a más trabajo:
- relleno de un solo byte en un CDI: ya lo quita el conversor; un ripeo con relleno `00 01 02… FF` no tiene vídeos;
- música con un archivo por canal (`*L.P16` / `*R.P16`): en mono con
  `tools/withfiles.py - --alias "*R.P16=*L.P16" --cab joy --batch JUEGO.chd` (Soulcalibur 683 → 469 MB);
- vídeos Sofdec (`.SFD`): **recodificarlos (probado en placa: Rainbow Cotton)**, `tools/sfdinfo.py` para verlos,
  `tools/sfdre.py ORIG NUEVO/RUTA/X.SFD KBPS` por cada uno (0,9 Mbit/s si hace falta mucho, 2,5 si basta un poco), o
  todos de una vez, comprobados: `tools/sfdbatch.py ORIG NUEVO`; luego
  `GZIP_LEVEL=1 tools/withfiles.py NUEVO --cab joy --batch JUEGO.cdi`;
- quitar vídeos (`--alias "X.SFD=EL_MAS_CORTO.SFD"`): sólo si el usuario lo prefiere (con Rainbow Cotton no lo quiso);
- música/voces ADX dentro de `.AFS`: `tools/afsmono.py ORIG.AFS NUEVO/X.AFS [--half-rate]` (MSR);
- PCM sin comprimir de Rush 2049: `tools/rushstr.py` (mono) o compartir canciones con `--alias`.
- WAV PCM que el juego lee con su cabecera: a la mitad de frecuencia con `tools/wavhalf.py` (Sega Rally 2 DX); con un
  perfil de `games.py` en vez del conversor: `WITHFILES=CARPETA ./build.sh PERFIL DISCO`.
Después, releer la imagen y comparar cada archivo (`tools/cmpimage.py`).

**15. Un homebrew de KallistiOS compilado por nosotros (Mario Kart 64, OutRun C2C, NesterDC):** compilarlo con la
KallistiOS parcheada de `homebrew/mk64/kos-680d1862-naomi_host.patch` y `-DNAOMI_HOST` en vez de parchear el binario
(también NesterDC SE, `homebrew/nesterse/`: un programa de KOS 1.3 llevado a la KOS actual)
como en `or2006`/`or37`. El parche arregla en el código fuente PCTRA, cima de memoria, maple, bus G1, FIFO G2 ×2, DMA
del AICA, SR perdido en caché y vídeo, y mete un contestador de peeks propio con log y excepción en RAM (bloque `LIVE`
de `pi/live.py`). Para usar los 28 MB: `-D__KOS_GCC_32MB__`. Para otra versión de KOS, los cambios están todos bajo
`#ifdef NAOMI_HOST`. Scripts: `homebrew/mk64/build_mk64.sh`, `homebrew/nesterdc/build_nesterdc.sh`,
`homebrew/orc2cdc/README.md`. Detalle en [historial/homebrew-kallistios.md](docs/historial/homebrew-kallistios.md).
**Para el siguiente port** (decompilación de N64 o cualquier homebrew de KOS, traducciones incluidas): lista de pasos y
trampas en [docs/guia-ports-kallistios.md](docs/guia-ports-kallistios.md).
**Un programa de KallistiOS cerrado:** `tools/kosexports.py 1ST_READ_descifrado.bin` lista su tabla de exportaciones
(nombre → dirección: `maple_dma_addr` → `HOOKST`, `cdrom_init`, `g2_lock`, `vid_check_cable`) sin desensamblar a ciegas.
La frecuencia de vídeo la decide el cable que devuelva el parche de `vid_check_cable` (0 VGA = 31 kHz, 2 RGB = 15 kHz).
Un `1ST_READ.BIN` cifrado (MIL-CD) se descifra con `scramble -d` (utils de KOS) antes de meterlo en el disco.

**16. Música en CD-DA (`DIMM_CDDA`, 2026-11-19):** en el perfil, `"cdda": True` (y opcionales `"cdda_channels": (62,
63)`, `"cdda_ring": 0x1F0000`). `build_image.py` mete entonces la TOC entera y las pistas de audio (2352 bytes/sector)
detrás de la ranura de la VMU, y el residente toca PLAY/PLAY2/PAUSE/RELEASE/STOP en dos canales del AICA. Antes de
elegir canales y anillo, mirar qué usa el juego ([historial/cdda-robocop.md](docs/historial/cdda-robocop.md)). CHD: el
audio `cdfl` aún se lee como silencio (`chd.py`), así que de momento solo `.cdi` y `.gdi`. Un programa que dibuja con
bfont necesita además `DIMM_BFONT` (0x200000).

**17. Un juego Katana desconocido:** `findpatch.analyze()` (lo usa el programa) da parches de IP.BIN, cable (PDTRA y
AICA), gancho de maple, tiempos G1 y sumas de comprobación de la BIOS en RAM (a `rts ; mov #0,r0`: con el residente
nunca dan lo esperado; Rush 2049 rehacía su menú en cada frame); coincide con todos los perfiles hechos a mano. Para
meter un parche en una imagen ya hecha: `tools/addpatch.py`. Método manual y detalles en
[docs/arquitectura.md](docs/arquitectura.md) ("Cómo encontrar los parches"). Juegos con Windows CE (`0WINCEOS.BIN`):
solo Sega Rally 2 ([historial/sega-rally-2-wince.md](docs/historial/sega-rally-2-wince.md)); el programa los rechaza.
Un parche VGA de la comunidad puede traer fallos propios (`lb2fe`: posición vertical del modo 320×240).

## Mandos y flags (chuleta)

`pad_map` (`resident/resident.h`, `"pads"` en el perfil): 0 `ct` (Crazy Taxi 2, doble toque = salto), 1 `menu`,
2 `joy` (mueble estándar), 3 `pole` (Namco Museum), 4 `wheel` (**por defecto del mueble Crazy Taxi**), 5 `ysgw`,
6 `plane` (Space Harrier), 7 `ab2` (After Burner II), 8 `mk64`, 9 `wheelud` (TD6: palanca = arriba/abajo), 10 `nes`, 11 `fzx` (F-Zero X), 12 `swr` (Star Wars Racer).

Flags más usados: `0x0004 NO_UBC` (**todos los perfiles**: el UBC cuelga la placa), `0x0008 DIAG`, `0x0200 PCSAMPLE`,
`0x0400 SYNCREAD` y `0x1000 NOIPBOOT` (KallistiOS), `0x0040 DMA` (lecturas por DMA G1: sirve en KallistiOS),
`0x8000 VMU`, `0x20000 BLACKBOX`, `0x40000 WINCE`, `0x80000 DMAIRQ`, `0x100000 CDDA`, `0x200000 BFONT`. Lista
completa y comentada: `resident/resident.h`. **No escribir nunca `PCTRA = 0x000a03f0`** (mata el TA de la NAOMI 2: era
la causa de los primeros cuelgues; [historial/placa-inicial.md](docs/historial/placa-inicial.md)).

## Estado de los juegos (2026-11-25)

✅ = funciona en la placa real. Lo que hay cargado en cada Pi, con más detalle: ver "Qué hay en cada Pi".

| Juego (perfil / imagen) | Estado | Mueble |
|---|---|---|
| Crazy Taxi 2 (US) `ct2h8` | ✅ terminado, con VMU en fichero | Crazy Taxi |
| Namco Museum (US) `nmus7` | ✅ terminado, con VMU (mandos `pole`) | Crazy Taxi |
| Yu Suzuki GW Vol. 1 `ysgw` y un juego por imagen (`outrun`, `hangon`, `powerdrift`, `afterburner2`, `spaceharrier`) | ✅ los cinco sueltos probados (Power Drift sin petardeo; After Burner II con mapa `ab2`) | Crazy Taxi |
| Daytona USA 2001 `daytona5` | ✅ con VMU (imagen hecha a mano; el programa aún no lo soporta) | Crazy Taxi |
| F355 `f355b`, 18 Wheeler `18wheeler2` | ✅ terminados, con VMU | Crazy Taxi |
| Sega Rally 2 (Windows CE) `sr2` | ✅ con VMU y modo de 30 FPS (sin música de carreras: CD-DA); el usuario lo volvió a probar el 2026-12-03: "funciona genial" | Crazy Taxi |
| Sega Rally 2 DX / DX European (trad. PITITO, disco JP) `sr2dx` / `sr2eu` | ✅ funcionan en placa (el usuario, 2026-12-03: "funcionan genial"), con VMU y mandos sin cortes. Músicas de menú a 22 kHz. `dc-sr2dx_dc2naomi` y `dc-sr2eu_dc2naomi` (.bin.gz + .vmu) en la .251 con su fila del CSV: son las únicas copias de las imágenes ([historial](docs/historial/sega-rally-2-wince.md)) | Crazy Taxi |
| Test Drive 6 | ✅ llega al menú (`read_chunk` 4, mandos `wheelud`) | Crazy Taxi |
| MSR v2, Test Drive Le Mans, Wacky Races (otros programas) | ✅ funcionan (confirmado por el usuario el 2026-11-25) | Crazy Taxi |
| SF Rush 2049 | ✅ funciona en placa (el usuario: "funciona perfectamente", 2026-12-03) tras parchear la suma de la BIOS; VMU con la partida desbloqueada `ACE` ([historial](docs/historial/juegos-katana.md#rush-2049-la-suma-de-la-bios-2026-12-03)) | Crazy Taxi |
| Star Wars Racer `dc-swracer_dc2naomict` | mapa `swr` (esquema del usuario, 2026-12-10), probado en Flycast; **imagen nueva sin subir** (Pi apagada): en `dreamcastisos/` del usuario, subir a la .251 con el mismo nombre ([historial](docs/historial/juegos-katana.md#star-wars-episode-i-racer-mapa-swr-para-el-mueble-crazy-taxi-2026-12-10)) | Crazy Taxi |
| Airline Pilots (NAOMI original) | CAUTION 51: ponerlo a 1 PLAYER(S) en el test; mandos pendientes | Crazy Taxi |
| Mario Kart 64 (homebrew) `mk64` | ✅ funciona; la última imagen (palanca = salto) está subida. Ritmo de imagen arreglado (tirones en carrera del 3,8 % al 0 %, el usuario: "funciona perfecta") y mandos nuevos (freno = B; START + freno = L; acelerador + START = stick abajo): ROM principal desde el 2026-11-26, la anterior en `/boot/roms/_test/`: [docs/juegos/mario-kart-64.md](docs/juegos/mario-kart-64.md) | Crazy Taxi |
| Mario Kart 64 en español (homebrew) `mk64es` | ✅ funciona en placa (el usuario: "funciona perfecto", 2026-11-26). Traducción de blade133bo: `ESPATCH=… build_mk64.sh` + `mk64_es.py`; misma base que `mk64`. ROM aparte `dc-mk64es_dc2naomict.bin.gz` (la única de Mario Kart en la .251 desde el 2026-12-02), con modo Extra desbloqueado y partidas en la VMU (`.vmu` al lado; probado en placa, el usuario: "funciona perfecto", 2026-12-03): [historial/homebrew-kallistios.md](docs/historial/homebrew-kallistios.md) | Crazy Taxi |
| Diddy Kong Racing (homebrew, repo `dkr-naomi`) `dkr` | en placa la demo se ve y suena bien (2026-11-26); falta jugarlo, VMU y ritmo de imagen. `dc-dkr_dc2naomict.bin.gz` en el menú de la .251 | Crazy Taxi |
| F-Zero X (homebrew, repo `fzerox-naomi`) `fzerox` | en placa (2026-11-27): suena (música bien), carga la partida de la VMU, demo de 1 jugador a 60 cuadros/s; arreglados el fondo a través de la carretera, la barra de energía, los efectos de choque y los efectos de sonido mudos (turbo, derrape, alarma, explosión: envolventes de las secuencias con los bytes al revés). Rendimiento (2026-11-28): Select Course 33 cuadros/s, Select Machine 23, carrera con 23 naves delante 39 (contador `-DFZX_FPS`) y salto de cuadros adaptativo (el juego va a su velocidad; probado en placa). Adornos blancos (combinador decal, `PVR_TXRENV_DECAL`) y niebla: probados en placa. Select Course a 60 (miniaturas de los circuitos con menos secciones) y Select Machine a 56-60 (solo se dibuja la fila de la nave elegida), todo desbloqueado, puntitos en las filas vacías y la sombra de la nave en el suelo sin parpadeo (2026-12-02). **Versión 1.0** = `fzerox-naomi` b98c13c. Pantalla partida (2 y 4 jugadores: tijera y fondo de cada vista), probada en placa. Imagen del menú de la .251 = `fzerox-naomi` e23726d (`fzerox/fzerox_contador.bin.gz`, la misma con contador; sin copias de las anteriores ni imágenes de prueba: borradas el 2026-12-02). Pendiente: ELAN descartado (con cabecera `Naomi2` la BIOS lo enciende, pero lo que manda no llega a la imagen; rama `elan`), la nave en pausa; detalle en `docs/plan.md` del repo | Crazy Taxi |
| Virtua Racing Deluxe 32X (repo `vr32x-naomi`) `vr32x` | en marcha (2026-11-28), **solo en Flycast**: núcleo de VirtuaRacingDeluxeEnhanced (PicoDrive + el 3D de la carrera en C) sobre KallistiOS; menús con los SH-2 interpretados (8-12 cuadros/s), carrera y demo sin SH-2 con el 3D en el PowerVR (38-50 cuadros/s). HUD hecho; imagen `dc-vr32x_dc2naomict.bin.gz` subida a la .251 el 2026-11-28, **sin probar en placa**; detalle en el HANDOFF del repo | Crazy Taxi |
| OutRun C2C (homebrew de ArkRetro) `h-orc2c8_dc2naomict` | ✅ versión final aprobada en el mueble | Crazy Taxi |
| NesterDC `nesterdc` | arranca y el menú responde; las correcciones (letra, sonido, carpetas) sin probar | Crazy Taxi |
| NesterDC SE `nesterse` | el binario original daba negro en placa; **recompilado** desde los fuentes (`homebrew/nesterse/build_nesterse.sh`, KOS 680d1862 + `NAOMI_HOST`, menús .js de la v1.1): ✅ **probado en placa** (2026-11-26): arranca, suena y START + volante derecha vuelve al explorador. `h-nesterse_naomi.bin.gz` en la .251 | Crazy Taxi |
| 240p Test Suite (Artemio Urbina) `240p` | **compilado** desde sus fuentes (`homebrew/240p/build_240p.sh`, KOS 680d1862 + `NAOMI_HOST`, `make nofftorde`): arranca en 480p con scanlines por software (cable VGA: el monitor del mueble solo admite 31 kHz; los modos de 15 kHz los esconde el propio programa). En Flycast llega al menú, entra en los submenús y dibuja PLUGE (2026-12-03). `dc-240p_dc2naomict.bin.gz` + `.vmu` vacía en la .251 con su fila del CSV (copia `romsinfo.csv.bak_240p`). ✅ **Funciona en placa** (el usuario: "funciona bien!", 2026-12-03) ([historial](docs/historial/homebrew-kallistios.md#240p-test-suite-2026-12-03--homebrew240p-perfil-240p)) | Crazy Taxi |
| Gens4All 4.3 (Mega Drive, repo `gens4all-naomi`) `gens4all` / `gens4all_ct` | ✅ en placa sonido y mandos (2026-11-26); fondos, cursor de la lista y juegos que arrancan en placa (2026-12-01). Sonic se tapaba bajo el lago (bins del PVR sin reserva): arreglado (✅ 2026-12-02); START 2 s = volver a la lista ✅; pedales acelerador B / freno A / los dos C ✅. **Versión 1.0** (tag `v1.0`, 2026-12-02); OutRun y
  demás juegos de carretera por raster salen mal también en Flycast: limitación de Gens4All, se deja así | Crazy Taxi |
| Ikaruga (JP) `dc-ikaruga` | ✅ con VMU desbloqueada (mandos `joy`) | estándar |
| SF3 Double Impact `dc-sf3di` | ✅ menú y los dos juegos, con VMU | estándar |
| SSF2X (inglés, ComradeSnarky) `dc-ssf2x_en` | ✅ con VMU | estándar |
| Rainbow Cotton (inglés), Buzz Lightyear (es) | ✅ con los vídeos recodificados | estándar |
| RoboCop (DreamNeo CD 4.0) `robocop_dncd` / `robocop_dncd15` | ✅ con música CD-DA (31 y 15 kHz) | estándar |
| Super Puzzle Fighter II X `dc-spf2x` | se colgaba tras los logos; rehecha con `newloader.py`, sin reprobar | estándar |
| Last Blade 2 Final Edition (parche VGA) `lb2fe` | experimental (intro, título y menú en Flycast) | estándar |
| Resto de la .250 (lotes del 2026-11-11/12) | ver [docs/pi250-juegos.md](docs/pi250-juegos.md) | estándar |
| Virtua Tennis | sin terminar: llegó a "No VMU found" (2026-11-08, perfil antiguo) | — |
| Midway's Greatest Arcade Hits | no funciona | — |

## Pendiente

- Confirmar en placa: SPF2X rehecha, NesterDC corregido.
- Star Wars Racer con el mapa `swr`: subir `dreamcastisos/dc-swracer_dc2naomict.bin.gz` a `/boot/roms/` de la .251
  (mismo nombre), probarlo en el mueble y apuntarlo en `pi60-juegos.md` de naomi-wheel-games.
- Mandos de Airline Pilots.
- Si otra imagen vieja de la .250 se cuelga como SPF2X: `newloader.py` (dcop_es, kof02, motw, rcotton_en, sf3ts,
  soulcal, ysgw, buzz_es, ikaruga, ssf2x_en, toystory2_es llevan cargadores anteriores).
- Restos en las Pi sin decidir: fila huérfana `h-daytona3_dc2naomi.bin.gz` en el CSV de la .251; `kof02_dc2naomi.vmu`
  y `dc-lastblade2_dc2naomi.bin.gz` (sin fila) en la .250.
- OutRun C2C, Rev 2.9-b de ArkRetro (GDI en la carpeta del usuario, `outrun2/`): sin fuentes publicadas y con datos
  que ya no casan con `a689a9a`; aprovechable el coche ligero `COCHEnnL.DAT` (mismo `ORD7`, 25 % menos vértices) y
  los commits `25f60d0`/`7dfe8a9` (nuestro parche entra salvo el trozo de `arranque_hold`). Pedidas las fuentes
  (`homebrew/orc2cdc/issue_arkretro_fuentes29b.md`, comentario en ArkRetro/ORC2CDC#2 publicado por el usuario):
  esperar respuesta antes de rebasar.
- Diddy Kong Racing (port DC de Bruceleeto, `c405d21d`): repo aparte [dkr-naomi](https://github.com/0skarzer0/dkr-naomi) (público desde 2026-11-26) (`build_dkr.sh`, perfiles
  `dkr`/`dkr_dbg`). Pide KOS master: el parche `NAOMI_HOST` está llevado a KOS 9926b70a en
  `dkr-naomi/kos/kos-9926b70a-naomi_host.patch` (+ sin streams de CD en `fs_iso9660`). En placa (2026-11-26) llega a
  la demo de presentación a 60 vblanks/s y, según el usuario, "se ve y suena bien" (AICAflow, su firmware de sonido
  propio, funciona). Pendiente: probarlo jugando (mapa de mandos `mk64` provisional), la VMU y medir el ritmo de
  imagen. En el menú de la .251 (`dc-dkr_dc2naomict.bin.gz`, copia del CSV en `romsinfo.csv.bak_dkr`). Plan: `dkr-naomi/docs/plan.md`.
- F-Zero X (decomp de N64, sin port previo a Dreamcast): repo aparte [fzerox-naomi](https://github.com/0skarzer0/fzerox-naomi)
  (`C:\GitHub\fzerox-naomi`, público desde 2026-11-26). Decomp inspectredc/fzerox (CC0) + capa propia (renderer F3DEX2 -> PVR,
  HLE de audio, libultra sobre KOS 9926b70a con el parche de dkr-naomi). `build_fzerox.sh ROM` (vale el `.zip`; ROM US
  rev0 en la carpeta del usuario, `fzerox/`) hace la imagen entera (perfiles `fzerox` / `fzerox_dbg`, mandos **`fzx`**:
  `DIMM_PAD_FZX`, el esquema del usuario). En el disco: `1ST_READ.BIN`, `ROM.BIN` (5,3 MB), `AUDIOTBL.BIN` (10,7 MB) y
  `BOOT.BIN` (los 4 KB de arranque del cartucho, de donde el juego lee la física de las naves).
  **Placa (2026-11-27, .251):** la primera imagen arrancó y se jugó, pero lenta (~14 cuadros/s en el título), sin
  sonido y con la nave que no pasaba de ~17 km/h (y desaparecía con un turbo). Arreglado esa noche, **solo en
  Flycast**: sonido (las órdenes de audio se perdían al arrancar: orden de los hilos), física (`ROM_READ` del
  arranque del cartucho), demo del título, menú de pausa (cadenas en EUC-JP), rendimiento del renderer (hash de
  texturas, combinador, copias: en Flycast la carrera queda con un 60 % libre) y partidas en la VMU (`FZEROX.SRM`).
  **La imagen nueva no se pudo subir** (el mueble estaba apagado): está en la carpeta del usuario,
  `fzerox/dc-fzerox_dc2naomict.bin.gz`; subirla a `/boot/roms/` con el
  mismo nombre (la fila del CSV ya existe). Luego: leer `naomi_live` y el perfil del log (`fzx: perfil`), y
  `tools/pcprof.py` para el muestreo de PC. Detalle y trampas: `fzerox-naomi/docs/plan.md`.
- Gens4All (Mega Drive, de TapamN): repo aparte [gens4all-naomi](https://github.com/0skarzer0/gens4all-naomi)
  (`C:\GitHub\gens4all-naomi`). `main` = una versión de TapamN por commit (2021-08 → **4.3, 2022-01-24, base del
  port**: su `1ST_READ.BIN` es idéntico al de Gens4Dreams RC3) y encima nuestros cambios; rama `megavolt85-hdd` = su
  4.3 con SD/disco duro. `build_gens4all.sh DISCO [SALIDA]` (KOS 680d1862 + `NAOMI_HOST`, SDL[DH] incluido, perfiles
  `gens4all`/`gens4all_dbg`, mandos `joy`). En Flycast (2026-11-26), con el disco de Gens4Dreams: título, lista de
  juegos, y 3 Ninjas Kick Back carga y se juega; sonido sin comprobar. **Sin probar en placa.** Pendiente: placa,
  mandos de 2 jugadores, volver a la lista, watchdog. Imagen para el usuario (2026-11-26): `megadrive/dc-gens4all_dc2naomi.bin.gz`
  (55 MB) desde su `roms.zip`: coches de la raíz en la lista principal y `top/` en otra, enlazadas
  (`tools/mklists.py` del repo, títulos sacados del nombre de fichero, 6 ROMs repetidas fuera). Versión para el mueble del Crazy Taxi (perfil `gens4all_ct`, mandos `nes`)
  `dc-gens4all_dc2naomict.bin.gz` en la .251 con su fila del CSV (copia `romsinfo.csv.bak_gens4all`), sin probar.
  START en la lista ya no hace nada (en el original salía con exit() y la NAOMI se reiniciaba; quitado con `#ifndef NAOMI_HOST`).
  En placa (2026-11-26): sonido y mandos bien, pero sin planos de fondo (solo sprites). Causa: el ensamblador de
  TapamN espera los float en orden (`-m4-single-only`) y la KOS 2.2 compila con `-m4-single` (los pasa cruzados):
  primero se compiló todo en `-m4-single-only` (fondos bien, pero en placa los juegos en negro y la lista sin cursor);
  ahora (2026-12-01) todo va en el ABI de KallistiOS y el ensamblador ordena los float al entrar
  (`float_args.S.h`). La lista perdía el cursor porque la `pvr_prim()` de la KOS 2.2 exige datos alineados a 8 y
  `loader.c` le pasa estructuras de la pila (alineadas a 4): Flycast no lo nota, el SH4 sí. Detalle en el
  `docs/plan.md` de gens4all-naomi. Imagen nueva subida a la .251 con el mismo nombre
  (2026-12-01): en placa ya salen fondos y cursor. Luego, sprites tapados bajo planos con muchas filas de raster (Sonic
  bajo el lago): la KOS 2.2 no deja bins de reserva en el PVR (`opb_overflow_count` = 0) y el PVR tira lo último; Flycast
  no lo emula. Gens4All pide 2: ✅ en placa (2026-12-02, Sonic se ve). START largo: el mapa `nes` solo manda
  START al soltarlo, así que el residente ahora lo manda mientras se mantiene, tras ~1 s solo (sin pulso al soltar), y
  Gens4All vuelve a la lista tras otro segundo (✅ en placa 2026-12-02; NesterDC no lo usa).
  Pedales (esquema del usuario, 2026-12-02): acelerador = B, freno = A, los dos a la vez = C (Gens4All, solo con `PROFILE=gens4all_ct`: `-DG4A_PEDALS`; el residente no cambia,
  NesterDC sigue igual): ✅ en placa 2026-12-02 (también B/A/C). Pulsar START deprisa juntaba los pulsos de 30 lecturas en un START
  largo y Gens4All volvía a la lista: el residente corta el pulso anterior al pulsar de nuevo (✅ 2026-12-02). Batman & Robin pasado de
  la lista de coches a la top (en la copia de ROMs de WSL, `userroms/roms/top`).
  Sonic no rueda con el volante girado: es del juego (Sonic 1 no rueda con izquierda/derecha pulsadas, igual en Mega Drive).
  **Ojo para otros ports de homebrew con ensamblador SH4 propio o mucha geometría (`opb_overflow_count`).** Los paquetes (del hilo "Gens4All with Z80 Emulation" de
  Dreamcast-Talk, que corta a los bots) y el disco de Gens4Dreams están en `megadrive/` de la carpeta del usuario.
- Ideas del usuario: un aviso visible de "guardado"; vibración → force feedback.
- **Ridge Racer (PS1, descompilación completa de kazuyette):** repo aparte [rr-naomi](https://github.com/0skarzer0/rr-naomi)
  (`C:\GitHub\rr-naomi`), empezado el 2026-12-03. Disco del usuario en `ridgeracer/` de su carpeta (SLPS-00001,
  `PSX.EXE` comprobado; música en 12 pistas `.ape`). **En Flycast (2026-12-03) se juega**: título, demo, menú y
  carrera con volante y pedales (neGcon hecho del mando que da el residente; el volante se escala a la sensibilidad
  del juego, que solo gira ±25), con el perfil `rr` (`tools/games.py`, mapa `wheel`; `rr_dbg` saca la pantalla de
  DIAG cada pocos segundos, no es un cuelgue). `D2N=… bash build_rr.sh DISCO` hace la imagen (con `FFMPEG=` para
  la música: las pistas a `MUSIC.BIN`, 54 MB, en la imagen y nunca en un repo). **En placa (2026-12-03,
  `dc-rr_dc2naomict` en la .251):** se juega (el usuario: "ya funciona"), con efectos y música (el usuario: "la
  música funciona perfectamente"). **30 cuadros/s fijos en carrera** (empezó a ~10): GTE por software afinado
  (`gte_fast.c`) y, sobre todo, las caras cercanas dibujadas enteras con la perspectiva de la PowerVR en lugar de la
  subdivisión del juego (`rr_subdiv`; todo en la lista translúcida en el orden de la OT, sin prueba de profundidad).
  Mapa `wheelud` (elección del usuario): palanca = arriba/abajo (marchas), START + palanca = B/A. Contador de fps
  arriba a la derecha. La imagen pesa 48 MB comprimida (28 s de envío). Lectura en directo: `live.py 10.0.0.4
  <_naomi_live de rr.elf>`. **Ojo al medir velocidad:** la caché de instrucciones (8 KB) mueve los tiempos hasta 6 ms
  según dónde caiga el código; el grupo caliente va ahora en un sitio fijo (`build_rr.sh`). Fallos de las fotos del
  usuario: salida, gradas, edificios y pantalla gigante arreglados (el usuario: "todo arreglado menos..."); el
  rectángulo del cielo (solo en placa: listas de tiles de la PowerVR llenas de polígonos fuera de pantalla) y las
  líneas azules (grietas a doble resolución) arreglados el 2026-12-04, sin ver aún. Los 12 coches y el negro
  desbloqueados desde el arranque, y récords/opciones en la VMU (`RIDGERCR.SAV`, `port/rr_save.c`; en la .251,
  `dc-rr_dc2naomict.vmu` con su vigilante).
  Plan y diario: `rr-naomi/docs/plan.md`.
- **Candidatos a port vigilados (2026-12-02, sin empezar).** Revisados a partir de la lista
  [SubmitGame/awesome-decomp-games](https://github.com/SubmitGame/awesome-decomp-games):
  - **Wave Race 64**, de [LLONSIT/Wave-Race-64](https://github.com/LLONSIT/Wave-Race-64) (proyecto principal), con el fork
    [aldotoa/Wave-Race-64](https://github.com/aldotoa/Wave-Race-64): 89 % de funciones pero **solo 55 % de bytes en C**
    (2026-11-24). Faltan física, IA y síntesis de audio, y su "port de macOS" son solo unos stubs de libultra, sin
    dibujado ni sonido. Retomarlo cuando llegue al 100 %: mueble del Crazy Taxi, reutilizando el renderer F3DEX2 → PVR,
    el sonido y libultra de `fzerox-naomi`.
  - **Beetle Adventure Racing**, de [synamaxmusic/bar-decomp](https://github.com/synamaxmusic/bar-decomp): mismo camino;
    falta medir cuánto tiene en C.
  - **Star Fox 64**, de [jnmartin84/sf64-dc](https://github.com/jnmartin84/sf64-dc), y **Ocarina of Time**, de
    [jnmartin84/oot-dc](https://github.com/jnmartin84/oot-dc): ya tienen versión de Dreamcast, del mismo autor que la
    de Mario Kart 64 (receta 15). Son los más fáciles; Star Fox 64 sería para el mueble de palancas.
  - **Super Hang-On Ultimate**, de [chaotix359/Super-Hang-On-Ultimate](https://github.com/chaotix359/Super-Hang-On-Ultimate):
    es una recompilación estática, no una descompilación. Traduce el 68000 a C con un handler de Musashi por
    instrucción y emula la placa de Out Run: dos 68000, Z80, YM2151 (Nuked-OPM, demasiado pesado para el SH-4) y
    SegaPCM. Usa el set `shangon` sin cifrar, que evita el bloqueo del FD1094 de `mame4all-naomi`. Plan: compilar
    su versión de Linux con el ROM (no está en la carpeta del usuario), quedarse solo con el núcleo arcade (sin el
    modo Mega Drive ni el lanzador), poner un YM2151 ligero, dibujar la imagen con el PVR como en Super Sprint y,
    si no llega, generar C directo sin Musashi. El usuario lo dejó para más adelante.
  - **Descartado:** Ridge Racer 64, de [jvicu2001/rr64-decomp](https://github.com/jvicu2001/rr64-decomp): no tiene ningún
    `.c`, solo la configuración de splat, y está parado desde 2025-07. Tampoco merece la pena portar las
    descompilaciones de juegos de Dreamcast (dc2naomi ya ejecuta sus discos).
- `app/loader.bin` tampoco lleva los arreglos del 2026-11-26 (MIE que se quedaba en fetch con una respuesta corta, y la
  tarjeta vacía como la de una VMU real): los juegos convertidos con el programa los tendrán al reconstruirlo (receta 1).
  Las imágenes de Sega Rally 2 DX / European ya los llevan (hechas con `build.sh`).
- Mario Kart 64: probar en el mueble los mandos nuevos (solo probados en Flycast; ver
  [docs/juegos/mario-kart-64.md](docs/juegos/mario-kart-64.md)). El parche de KallistiOS tiene `pvr_naomi_hold_flip`
  (lo comparten NesterDC y OutRun C2C, que no lo llaman). `app/loader.bin` sigue con el residente anterior
  (perfil `mk64`: freno = X): reconstruirlo (receta 1) con la KallistiOS de siempre; la de WSL (`master`
  9926b70a) da un loader 13 KB mayor, probado en placa solo con Mario Kart 64. Compilar en WSL (Ubuntu 22.04): desde un clon con
  saltos LF (el de Windows tiene CRLF), dc-chain con `toolchain_profile=15.1.1-dev`, y el loader con una KallistiOS
  `master` (la 680d1862 no tiene `dcache_wback_range`). Flycast con la BIOS NAOMI 1: `naomi.zip` en `~/.local/share/flycast/`.

## Historial: dónde está cada cosa

El antiguo HANDOFF (2285 líneas) se repartió el 2026-11-25 sin quitar nada. Si un comentario del código o un documento
cita "HANDOFF, sección X", está en:

| Sección antigua | Archivo |
|---|---|
| Objetivo, El programa `dc2naomi`, Cómo funciona, Cabecera, Caja negra y `DIMM_VMU`, Cómo encontrar los parches, Notas de hardware, Formato de la cabecera (`convhdr.py`) | [docs/arquitectura.md](docs/arquitectura.md) |
| Estado (2026-11-09), Sesión 2026-11-04, Yu Suzuki GW (análisis), Placa real, Pruebas en Flycast, Crazy Taxi DC frente a NAOMI, Ikaruga y Virtua Tennis (DMA G2, g2cpu, DreamShell), CAUSA ENCONTRADA (PCTRA), SB_G2APRO, Compilar (antiguo), Siguientes pasos (2026-11-08), Depuración por la red | [docs/historial/placa-inicial.md](docs/historial/placa-inicial.md) |
| Namco Museum, Crazy Taxi 2 (`ct2`…`ct2h8`), Daytona, lote de lucha, SF3 Double Impact, SB_MDAPRO, VMU en ficheros, 18 Wheeler, F355, Ikaruga con VMU, SSF2X, Last Blade 2 FE, Fallos del 2026-11-19 (TD6, MSR, SPF2X, Airline Pilots, Rush 2049) | [docs/historial/juegos-katana.md](docs/historial/juegos-katana.md) |
| Yu Suzuki `ysgw6` y Yu Suzuki GW separado (Power Drift, After Burner II, luces) | [docs/historial/ysgw.md](docs/historial/ysgw.md) |
| Sega Rally 2 (Windows CE) | [docs/historial/sega-rally-2-wince.md](docs/historial/sega-rally-2-wince.md) |
| Lista de juegos del mueble estándar, lotes para la .250, `isosdream`, Bangai-O, criba de CD-DA, coches para el Crazy Taxi, Descartados por los mandos | [docs/historial/lotes.md](docs/historial/lotes.md) |
| Soporte de `.cdi`, Soulcalibur, Rainbow Cotton, Toy Story 2, Last Blade 2 (ripeo), coches con vídeos recodificados, MSR y Rush 2049 adelgazados | [docs/historial/cdi-y-recortes.md](docs/historial/cdi-y-recortes.md) |
| Guía para el siguiente port de KallistiOS (pasos, trampas, traducciones) | [docs/guia-ports-kallistios.md](docs/guia-ports-kallistios.md) |
| Mario Kart 64: medidas de fps y cambios de ritmo | [docs/juegos/mario-kart-64.md](docs/juegos/mario-kart-64.md) |
| OutRun demo v37 y v24 (`or37`, `or2006`), Mario Kart 64, OutRun C2C (`orc2c3`…`orc2c8`), NesterDC y NesterDC SE | [docs/historial/homebrew-kallistios.md](docs/historial/homebrew-kallistios.md) |
| CD-DA en NAOMI y RoboCop (DreamNeo CD 4.0) | [docs/historial/cdda-robocop.md](docs/historial/cdda-robocop.md) |

En el historial la Pi del Crazy Taxi aparece como .60 (hoy .251) y la estándar a veces como .59 (hoy .250).
