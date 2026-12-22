# Requisitos de instalación para R36 Ultra

> Estado: auditoría de port. Este documento no declara que exista todavía un paquete instalable ni que Roblox funcione en la consola.

## Plataforma objetivo verificada

| Elemento | Valor |
|---|---|
| Dispositivo | R36 Ultra |
| SoC | Rockchip RK3326 |
| Arquitectura | AArch64 / ARM64 |
| Sistema | ArkOS4Clone |
| Userspace | Ubuntu 19.10 Eoan |
| Kernel | 5.10.252-arkos4clone |
| glibc | 2.30 |
| RAM | ~992 MB |
| Swap | 1 GiB |
| GPU | Mali-G31 Bifrost, DDK g29p1-12eac0 |
| Pantalla | DSI-1, 720 × 720 |
| SDL3 runtime | 3.4.20 en /usr/lib/aarch64-linux-gnu |
| Espacio libre medido | ~1.9 GiB en / y ~100 GiB en /roms |

Los valores son los recogidos en los diagnósticos anteriores; deben volver a comprobarse antes de emitir un instalador final.

## Componentes que deben estar en el paquete

### 1. Runtime principal
- Ejecutable `mocktail` compilado para AArch64.
- Bibliotecas/stubs de compatibilidad Android que realmente carga el runtime.
- `mocktail_cookie_helper` si el flujo de autenticación elegido lo requiere.
- Manifiestos de compatibilidad, fuentes de descarga, referencia ABI y certificados de confianza.
- Recursos de configuración y archivos de licencia.
- Rutas relativas y RPATH que no dependan del directorio de compilación de WSL.

### 2. Gráficos y pantalla
- SDL3 3.4.20 con headers de la misma versión y ABI compatible con la biblioteca del dispositivo.
- EGL, GLES3, GBM y DRM headers para compilar; bibliotecas runtime Mali/EGL/GLES/GBM/DRM compatibles con ArkOS.
- Backend SDL KMSDRM probado con una ventana real, creación de contexto y presentación.
- La ruta de pantalla debe tener una transferencia controlada de DRM desde EmulationStation y una recuperación garantizada.
- No empaquetar ni reemplazar las bibliotecas Mali del sistema.
- No activar Vulkan/ANGLE por defecto: el ICD Vulkan de Mali y esa ruta todavía no están verificados.

### 3. Entrada
- SDL3 GameController/Input.
- Mapeo comprobado de `GO-Super Gamepad` y `rg351-keys`.
- Lectura de controles sin interferir con EmulationStation antes de la transferencia de sesión.
- Configuración para volver al frontend y recuperar el control al salir.

### 4. Audio
- SDL3 audio con el backend realmente disponible en ArkOS.
- Puente OpenSL ES que usa el cliente Android.
- Prueba de salida de audio, volumen, latencia y liberación del dispositivo.

### 5. Servicios y dependencias nativas
La configuración actual del proyecto solicita o utiliza:
- OpenSSL.
- libcurl.
- nlohmann-json.
- libyaml (`yaml-0.1`).
- minizip.
- Capstone.
- GLib/GIO.
- libutf8proc.
- SDL3 y SDL3_ttf.
- fontconfig.
- EGL y GLES3.
- Threads y bibliotecas estándar C/C++.

No se debe asumir que una dependencia está disponible solo porque el archivo compartido aparece en `ldconfig`: para compilar también hacen falta headers y metadatos pkg-config/CMake. El paquete final debe incluir únicamente bibliotecas redistribuibles que no estén garantizadas por ArkOS y respetar sus licencias.

## Componentes que no deben instalarse en ArkOS

Estos son componentes de escritorio o de otras plataformas, no requisitos del paquete R36:
- GTK4 y libadwaita.
- WebKitGTK 6 desktop helper.
- Flatpak, AppImage y los metadatos de integración de escritorio.
- Helper FreeBSD/Linuxulator.
- GoogleTest y herramientas de desarrollo.
- Headers de desarrollo, archivos `.pc`, toolchain y sysroot.

Excluirlos del instalador no significa borrar el código fuente de escritorio ni quitar funcionalidades que el runtime necesita.

## Bloqueos funcionales

### WebView y autenticación
El helper actual está implementado con GTK4/WebKitGTK 6, que no están disponibles en el dispositivo. El launcher IPC es independiente del motor, pero no es un navegador. Deshabilitar el helper sin implementar un backend alternativo deja incompleto el login web y los servicios WebView de Roblox.

Antes de declarar el port instalable debe elegirse e integrar un motor ARM64 que:
- Sea compatible con glibc 2.30 y el kernel disponible.
- Pueda ejecutarse dentro de los límites de memoria.
- Proporcione navegación, cookies seguras, JavaScript y los puentes Roblox usados por Mocktail.
- Tenga una ruta de presentación integrada con la pantalla de la consola.
- Pueda cerrarse limpiamente y no secuestre DRM.

No se debe reemplazarlo por un navegador ficticio ni eliminar los puentes de JavaScript.

### ABI y bibliotecas del cliente
Se debe verificar que el cliente Android ARM64 descargado por el flujo soportado sea compatible con el linker, JNI, símbolos Bionic, OpenSL, EGL/GLES y stubs del port. La compilación ARM64 por sí sola no demuestra compatibilidad del cliente.

### Recursos
Con aproximadamente 1 GB de RAM, hay que medir el pico de memoria del runtime y del cliente. El swap de 1 GiB no equivale a RAM y no garantiza que un juego sea utilizable. No establecer límites de memoria o calidad gráfica definitivos sin mediciones reales.

## Entorno de compilación requerido

La compilación debe hacerse en WSL/PC usando:
- Compilador cruzado AArch64.
- Sysroot ARM64 construido a partir de bibliotecas compatibles con el userspace ArkOS.
- glibc objetivo 2.30 o una ABI anterior compatible.
- Headers SDL3 3.4.20 y dependencias del sysroot.
- CMake, Ninja, pkg-config cruzado y binutils.
- Toolchain file CMake que defina `CMAKE_SYSROOT`, `CMAKE_FIND_ROOT_PATH` y rutas de pkg-config aisladas.

No enlazar directamente contra bibliotecas x86-64 de WSL. No compilar para la glibc 2.39 del host esperando que funcione en glibc 2.30.

## Diseño del instalador previsto

Ubicación propuesta:
- Lanzador: `/roms/ports/Mocktail-R36.sh`
- Aplicación y recursos: `/roms/ports/mocktail-r36/`
- Datos persistentes: directorio propio de Mocktail dentro de `/roms` o `/home/ark`, seleccionado después de medir espacio y permisos.
- Logs: directorio propio, sin escribir en el sistema base.

El instalador debe:
1. Comprobar ARM64, ArkOS, glibc, espacio y bibliotecas.
2. Instalar en un directorio aislado, nunca reemplazar bibliotecas del sistema.
3. Guardar configuración y datos de usuario fuera del directorio de binarios.
4. Crear un lanzador reversible para EmulationStation Ports.
5. Comprobar dependencias antes de abrir la pantalla.
6. Obtener el control de pantalla mediante un mecanismo probado y reversible.
7. Restaurar EmulationStation incluso después de errores o cierre inesperado.
8. Ofrecer desinstalación sin borrar datos personales salvo petición explícita.

## Criterios de aceptación para llamarlo «listo para instalar»

- [ ] Build reproducible ARM64 con sysroot glibc 2.30.
- [ ] Todos los ELF del paquete son AArch64.
- [ ] Auditoría de dependencias dinámicas sin bibliotecas ausentes.
- [ ] No depende de rutas de WSL ni del árbol de compilación.
- [ ] Instalación y desinstalación verificadas en ArkOS.
- [ ] Arranque y cierre del runtime verificados en consola.
- [ ] Transferencia y recuperación de DRM probadas sin dejar la pantalla negra.
- [ ] Ventana KMSDRM, EGL/GLES y presentación verificadas.
- [ ] Controles y audio probados.
- [ ] Login/WebView y puentes Roblox funcionales.
- [ ] Inicio del cliente ARM64 y una experiencia real comprobados.
- [ ] Memoria, FPS, temperatura y estabilidad medidos.
- [ ] Paquete y logs de diagnóstico reproducibles.

Hasta completar estos puntos, los artefactos deben etiquetarse como experimentales y no como release instalable.


## Versiones fijadas
- SDL3 3.4.20 exacto, coincidente con el runtime observado.
- SDL3_ttf 3.2.2 exacto; su CMake requiere SDL >= 3.2.6.
- WPE WebKit 2.54.5 es candidato de arquitectura, no una implementación integrada.
- GLib 2.62.4 del dispositivo es demasiado antiguo para WPE 2.48+; se requiere GLib privado >= 2.70 construido para glibc 2.30.
- El perfil R36 rechaza compilar sin la autorización experimental explícita de WebView incompleto.
