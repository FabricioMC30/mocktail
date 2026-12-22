# Plan de adaptación para R36 Ultra

Este documento registra el trabajo específico para ejecutar el cliente Android ARM64 de Roblox mediante Mocktail en la R36 Ultra. Sigue siendo un objetivo experimental.

## Resumen del dispositivo (22 dic 2026)

| Elemento | Valor observado |
| --- | --- |
| Dispositivo / SoC | R36 Ultra / Rockchip RK3326 |
| Arquitectura | AArch64, 64 bits |
| Sistema operativo | ArkOS4Clone, espacio de usuario Ubuntu 19.10 (Eoan) |
| Kernel | Linux 5.10.252-arkos4clone |
| RAM | 992 080 kB totales; 653 232 kB disponibles en el último diagnóstico |
| Swap | 1 GiB total; 1 GiB libre |
| GPU | ARM Mali-G31 Bifrost |
| Mali DDK | g29p1-12eac0 |
| Pantalla | DSI-1, 720 × 720 (confirmado anteriormente) |
| Dispositivos gráficos | `/dev/dri/card0`, `/dev/dri/renderD128`, `/dev/mali0`, `/dev/fb0` |
| Biblioteca SDL3 | `/usr/lib/aarch64-linux-gnu/libSDL3.so.0.4.20` |
| Entradas | `/dev/input/event0` hasta `event3` |
| Sistema de archivos raíz | 11 GiB totales, 1.9 GiB disponibles |
| Sistema de archivos `/roms` | 221 GiB totales, 100 GiB disponibles |

El diagnóstico previo se ejecutó como el usuario `ark`. Los archivos debugfs de DRM no pudieron leerse sin permisos elevados; esto no significa que DRM esté ausente. EmulationStation estaba ejecutándose (PID 526 del lanzador y PID 544 del proceso principal). El usuario `ark` pertenece a los grupos `video` e `input`, pero no a `render`.

## Capacidades gráficas verificadas

- El controlador Mali del kernel está vinculado a la GPU Rockchip.
- La biblioteca Mali del espacio de usuario se carga correctamente.
- GBM crea un dispositivo utilizando `/dev/dri/renderD128`.
- EGL se inicializa mediante GBM.
- Se creó correctamente un contexto OpenGL ES 3.
- El contexto informa `GL_RENDERER = Mali-G31` y OpenGL ES 3.2.
- La prueba de búfer pbuffer fuera de pantalla devolvió `GL_ERROR = 0x0`.
- Estas pruebas no tomaron el control maestro de DRM ni cambiaron la pantalla activa.
- Anteriormente se observó que EmulationStation mantenía el control maestro de DRM en `/dev/dri/card0`.

## Resultados del último diagnóstico

- SDL3 está instalada, pero todavía no se había confirmado su versión exacta ni los controladores de vídeo compilados (incluido KMSDRM). La presencia de la biblioteca por sí sola no demuestra que KMSDRM esté disponible.
- Existen cuatro nodos de eventos de entrada. Todavía no se han identificado sus nombres, capacidades ni asignaciones en SDL.
- Existe `libvulkan.so.1`, pero no se ha verificado el funcionamiento del ICD de Vulkan ni el renderizado Vulkan real en Mali.
- El estado debugfs de DRM no estuvo disponible para el proceso de diagnóstico sin privilegios.
- Mantener las descargas grandes y los archivos de compilación en `/roms`; el sistema de archivos raíz solo tiene 1.9 GiB libres.
- En el momento del diagnóstico había aproximadamente 653 MiB de RAM disponibles. Es una limitación importante: medir el uso máximo de memoria antes de iniciar el cliente Android.

## Capacidades aún no verificadas

- Versión exacta de SDL3 y controladores de vídeo compilados.
- Creación de una ventana SDL3 mediante KMSDRM en este kernel y dispositivo.
- Transferencia segura y exclusiva del control de pantalla desde EmulationStation.
- Correspondencia entre los cuatro nodos de entrada y los controles de la consola.
- Funcionamiento del cargador Vulkan y del ICD Vulkan de Mali.
- Inicio de Mocktail; inicio de Roblox, inicio de sesión o partidas.
- Frecuencia de cuadros, latencia de entrada, audio, comportamiento térmico y estabilidad prolongada.

La presencia de `libvulkan.so.1` no demuestra por sí sola que exista un controlador Vulkan funcional.

## Etapas de trabajo

### 1. Diagnóstico reproducible del dispositivo

Ejecutar `bash scripts/r36_preflight.sh`. Es un script de solo lectura: no instala paquetes, no cambia permisos, no detiene EmulationStation, no abre dispositivos DRM ni modifica el estado de la pantalla.

### 2. Identificar las capacidades de SDL3 sin abrir la pantalla

Ejecutar `python3 scripts/r36_sdl_probe.py`. Consulta los metadatos de versión de SDL y la lista de controladores de vídeo compilados. Deliberadamente no llama a `SDL_Init`, no inicializa vídeo ni entrada y no accede a dispositivos DRM, framebuffer o entrada.

### 3. Establecer la ruta de pantalla de SDL3

Si KMSDRM está disponible, inspeccionar sus requisitos antes de realizar cualquier prueba de pantalla. El adaptador de plataforma actual de Mocktail solo extrae identificadores nativos de X11 y Wayland. KMSDRM necesita un adaptador explícito; no debe representarse como una superficie X11 o Wayland. Cualquier prueba de control de pantalla requiere planificar por separado la transferencia de control de EmulationStation y un procedimiento de recuperación.

### 4. Elegir la ruta gráfica según las pruebas

El punto de partida confirmado es EGL/OpenGL ES 3.2 del sistema mediante GBM. Vulkan debe probarse de forma independiente antes de habilitar la ruta Vulkan/ANGLE. La selección del backend debe fallar de forma segura: no recurrir silenciosamente al renderizado por software ni afirmar que existe aceleración sin validarla en el dispositivo.

### 5. Añadir configuración específica para el dispositivo

Introducir un perfil R36 opcional solo después de comprobar cómo se utilizan los perfiles de dispositivo y la configuración gráfica dentro del entorno Android. No cambiar el perfil predeterminado ni suplantar otro dispositivo como solución alternativa.

### 6. Validar controles, audio y recursos

Identificar los dispositivos de entrada y sus asignaciones SDL para mandos sin consumir los eventos del frontend activo. Comprobar el audio, la memoria disponible y la carga de CPU/GPU. Medir el uso máximo de memoria antes de ajustar los límites de texturas o caché.

### 7. Ejecutar el cliente y medir el rendimiento

Iniciar el cliente Roblox ARM64 únicamente después de que las rutas de pantalla, gráficos y entrada superen pruebas independientes. Registrar los logs de inicio, renderizador, frecuencia de cuadros, memoria y estabilidad. No deducir que el juego es viable solo porque se haya creado un contexto EGL.

## Restricciones de seguridad

- Nunca llamar a `drmSetMaster`, realizar un modeset KMS, un cambio de página o una actualización de planos mientras EmulationStation controle la pantalla.
- No detener EmulationStation durante los diagnósticos rutinarios.
- No cambiar los permisos de `/dev/dri` ni de `/dev/mali0` como atajo.
- No reemplazar las bibliotecas Mali de ArkOS, modificar `mali-select` ni actualizar glibc del sistema para satisfacer un paquete orientado a escritorio.
- Mantener los experimentos en `r36-port` y hacer reversibles los cambios en la consola.
- No incluir clientes Roblox modificados ni añadir ejecutores, inyectores o mecanismos para eludir el sistema antitrampas.

## Rama de desarrollo actual

El trabajo específico para el dispositivo se desarrolla en `r36-port`. La rama `main`, derivada del proyecto original, se conserva como referencia.
