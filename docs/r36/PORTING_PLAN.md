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

## Resultados de SDL3 en la R36 Ultra

- SDL3 3.4.20 está instalada.
- Los controladores de vídeo compilados incluyen `kmsdrm`, `offscreen`, `dummy` y `evdev`.
- SDL3 creó una ventana virtual de 720 × 720 usando `offscreen` sin solicitar OpenGL.
- La creación de una ventana OpenGL con `offscreen` falló porque el EGL de Mali no expone `EGL_EXT_device_enumeration` (`eglQueryDevicesEXT`). Esto no invalida la prueba independiente EGL/GBM/Mali que sí funcionó.
- SDL3 inicializó el controlador `kmsdrm` con `SDL_KMSDRM_REQUIRE_DRM_MASTER=0`, sin crear una ventana ni un contexto gráfico. Esta prueba solo valida la inicialización del controlador; no valida creación de ventana ni presentación.
- El mando principal aparece como `GO-Super Gamepad` en `/dev/input/event3`; los botones integrados aparecen como `rg351-keys` en `event1`. El mapeo completo de botones aún debe verificarse.

## Capacidades aún no verificadas

- Creación de una ventana SDL3 mediante KMSDRM en este kernel y dispositivo.
- Validez y ciclo de vida de las propiedades KMSDRM/GBM obtenidas de una ventana SDL real.
- Transferencia segura y exclusiva del control de pantalla desde EmulationStation.
- Compatibilidad del backend ANGLE con la ruta EGL/GBM de Mali.
- Correspondencia entre los nodos de entrada y las asignaciones de controles que necesita Roblox.
- Funcionamiento del cargador Vulkan y del ICD Vulkan de Mali.
- Inicio de Mocktail; inicio de Roblox, inicio de sesión o partidas.
- Frecuencia de cuadros, latencia de entrada, audio, comportamiento térmico y estabilidad prolongada.

La presencia de `libvulkan.so.1` no demuestra por sí sola que exista un controlador Vulkan funcional.

## Etapas de trabajo

### 1. Diagnóstico reproducible del dispositivo

Ejecutar `bash scripts/r36_preflight.sh`. Es un script de solo lectura: no instala paquetes, no cambia permisos, no detiene EmulationStation, no abre dispositivos DRM ni modifica el estado de la pantalla.

### 2. Identificar las capacidades de SDL3 sin abrir la pantalla

Ejecutar `python3 scripts/r36_sdl_probe.py`. Consulta los metadatos de versión de SDL y la lista de controladores de vídeo compilados. Deliberadamente no llama a `SDL_Init`, no inicializa vídeo ni entrada y no accede a dispositivos DRM, framebuffer o entrada.

### 3. Reconocer KMSDRM como ventana nativa

La plataforma ahora modela `NativeWindowSystem::kKmsDrm` y extrae de las propiedades de ventana SDL3 el descriptor DRM, el índice del dispositivo y el puntero GBM. Estos valores son préstamos no propietarios: SDL conserva su propiedad y su validez depende de la vida de la ventana y del subsistema de vídeo. El consumidor no debe cerrar el FD ni destruir el dispositivo GBM.

Esta modificación solo elimina el rechazo genérico de la ventana KMSDRM en la capa de plataforma. No crea una superficie EGL, no conecta todavía ANGLE al GBM de SDL y no presenta fotogramas.

### 4. Verificar el contrato de ventana nativa

Se añadió `tests/r36_native_window_descriptor_test.cc` y su registro en CMake/CTest. Las pruebas cubren:
- Descriptor KMSDRM completo con FD y GBM no nulos.
- Rechazo de FD o GBM ausentes.
- Conservación de los contratos X11 y Wayland.
- Rechazo de sistemas de ventana desconocidos.

El código también valida que el FD DRM devuelto por SDL quepa en un `int` antes de convertirlo. Esto evita aceptar un descriptor truncado.

Estas son pruebas unitarias del contrato de datos. No crean una ventana KMSDRM, no abren DRM, no hacen modeset y no validan presentación.

### 5. Integrar EGL/GBM mediante el propietario de SDL3

La inspección de `src/window/window.cc` confirma que Mocktail ya crea el contexto GLES mediante `SDL_GL_CreateContext`, obtiene los handles EGL mediante `SDL_EGL_GetCurrentDisplay`, `SDL_EGL_GetWindowSurface` y `SDL_EGL_GetCurrentConfig`, y presenta mediante `SDL_GL_SwapWindow`.

En el backend KMSDRM, SDL3 administra internamente el dispositivo GBM, la superficie GBM y la superficie EGL. Mocktail no debe crear otro GBM device ni otra EGLSurface para la misma ventana. Las propiedades públicas de SDL permiten consultar el DRM FD y el puntero GBM; ambos son préstamos no propietarios.

Se añadió la selección explícita `MOCKTAIL_FORCE_KMSDRM=1`. Solo se elige KMSDRM si la biblioteca SDL enlazada anuncia ese controlador. Una variable `SDL_VIDEODRIVER`/ `SDL_VIDEO_DRIVER` explícita sigue teniendo prioridad. KMSDRM no se selecciona automáticamente porque requiere control exclusivo de la pantalla.

Cuando el backend activo es KMSDRM, Mocktail usa el puntero `SDL_Window*` únicamente como identificador opaco y estable del ciclo de vida de la superficie Android simulada. No es un `EGLNativeWindowType` y no se pasa a `eglCreateWindowSurface`. SDL conserva la propiedad de la superficie de presentación.

Después de crear el contexto, Mocktail registra el DRM FD, el GBM device y las cadenas GL_VENDOR, GL_RENDERER y GL_VERSION. Si faltan las propiedades DRM/GBM requeridas, la inicialización KMSDRM falla de forma cerrada.

### 6. Habilitar KMSDRM en hardware con transferencia controlada

Antes de ejecutar Mocktail con `MOCKTAIL_FORCE_KMSDRM=1`, EmulationStation debe haber cedido el control DRM mediante un procedimiento de apagado/transferencia validado para ArkOS y con una ruta de recuperación probada. No basta con haber inicializado KMSDRM con `SDL_KMSDRM_REQUIRE_DRM_MASTER=0`: ese modo de diagnóstico no permite presentar fotogramas. No se debe ejecutar una ventana KMSDRM de producción mientras EmulationStation conserva DRM master.

### 7. Elegir la ruta gráfica según las pruebas

El punto de partida confirmado es EGL/OpenGL ES 3.2 del sistema mediante GBM en el render node. La ruta SDL3/KMSDRM todavía debe validarse con una ventana real en la R36 Ultra. Vulkan debe probarse de forma independiente antes de habilitar la ruta Vulkan/ANGLE. La selección del backend debe fallar de forma segura: no recurrir silenciosamente al renderizado por software ni afirmar que existe aceleración sin validarla en el dispositivo.

### 7. Añadir configuración específica para el dispositivo

Introducir un perfil R36 opcional solo después de comprobar cómo se utilizan los perfiles de dispositivo y la configuración gráfica dentro del entorno Android. No cambiar el perfil predeterminado ni suplantar otro dispositivo como solución alternativa.

### 8. Validar controles, audio y recursos

Identificar los dispositivos de entrada y sus asignaciones SDL para mandos sin consumir los eventos del frontend activo. Comprobar el audio, la memoria disponible y la carga de CPU/GPU. Medir el uso máximo de memoria antes de ajustar los límites de texturas o caché.

### 9. Ejecutar el cliente y medir el rendimiento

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
