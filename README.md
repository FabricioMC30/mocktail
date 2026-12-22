# Mocktail-R36

[![Proyecto original](https://img.shields.io/badge/proyecto%20original-komaruworld%2Fmocktail-blue)](https://github.com/komaruworld/mocktail)
[![Plataforma](https://img.shields.io/badge/objetivo-R36%20Ultra-orange)](#hardware-objetivo)
[![Arquitectura](https://img.shields.io/badge/arquitectura-ARM64-green)](#hardware-objetivo)
[![Estado](https://img.shields.io/badge/estado-experimental-yellow)](#estado-del-proyecto)
[![Licencia](https://img.shields.io/badge/licencia-Apache--2.0-blue.svg)](LICENSE)

**Mocktail-R36** es un proyecto experimental de adaptación de dispositivos basado en [Mocktail](https://github.com/komaruworld/mocktail). Su objetivo es investigar si el cliente de Roblox para Android ARM64 puede ejecutarse en la **consola portátil R36 Ultra con ArkOS**.

Este repositorio se centra en la compatibilidad específica del dispositivo, los gráficos, los controles y las pruebas de rendimiento. No es un producto oficial de Roblox ni está afiliado a Roblox Corporation.

> **Estado actual:** se ha logrado inicializar correctamente el sistema gráfico Mali de la R36 Ultra mediante GBM/EGL y crear un contexto OpenGL ES 3.2 utilizando el nodo de renderizado. Esto confirma que la aceleración gráfica puede inicializarse; **todavía no significa que Mocktail o Roblox se estén ejecutando en la consola**.

## Objetivos del proyecto

- Validar el entorno de ejecución ARM64 de Mocktail en la R36 Ultra.
- Adaptar la ruta gráfica al entorno Linux de ArkOS del dispositivo.
- Investigar la compatibilidad de SDL3 con la pantalla y los controles sin interrumpir ArkOS ni EmulationStation.
- Verificar el inicio y la compatibilidad del cliente de Roblox para Android ARM64.
- Medir el rendimiento de renderizado, el uso de memoria, la estabilidad y el comportamiento térmico.
- Mantener reversibles los cambios del dispositivo; evitar reemplazar las bibliotecas gráficas del sistema o modificar la configuración de arranque.

## Hardware objetivo

| Componente | Configuración detectada o conocida |
| --- | --- |
| Consola portátil | R36 Ultra |
| SoC | Rockchip RK3326 |
| Arquitectura de CPU | AArch64 (ARM64) |
| GPU | ARM Mali-G31 (Bifrost) |
| Controlador gráfico | Mali DDK g29p1-12eac0 |
| Pantalla | 720 × 720, DSI-1 |
| Memoria | Aproximadamente 1 GB |
| Sistema operativo | ArkOS4Clone |
| Entorno base de usuario | Ubuntu 19.10 (Eoan) |
| Kernel | Linux 5.10.252-arkos4clone |

Los detalles del hardware se basan en los diagnósticos recopilados directamente de la consola y podrán actualizarse a medida que avancen las pruebas.

## Capacidades gráficas verificadas

Se han completado las siguientes comprobaciones directamente en la R36 Ultra:

| Prueba | Resultado |
| --- | --- |
| Entorno de usuario ARM64 | Correcto |
| Detección del controlador del kernel Mali-G31 | Correcto |
| Carga de la biblioteca Mali del espacio de usuario | Correcto |
| Creación de un dispositivo GBM desde `/dev/dri/renderD128` | Correcto |
| Inicialización de EGL mediante GBM | Correcto |
| Creación de un contexto OpenGL ES 3 | Correcto |
| Identificación de Mali-G31 como renderizador OpenGL ES 3.2 | Correcto |
| Comprobación básica de errores GL | `0x0` |
| Renderizado mediante Vulkan | Pendiente de pruebas |
| Inicio de Mocktail en la consola | Pendiente de pruebas |
| Ejecución de Roblox y partidas | Pendiente de pruebas |

La prueba gráfica utiliza un búfer pbuffer de GBM/EGL en el nodo de renderizado. No toma el control maestro de DRM, no cambia el modo de pantalla ni reemplaza el búfer de imagen utilizado por EmulationStation.

## Enfoque de compatibilidad

Mocktail proporciona compatibilidad de ABI de Android y JNI para el cliente de Roblox para Android, y lo conecta con componentes gráficos y de entrada de Linux. El proyecto original Mocktail ofrece compilaciones experimentales AArch64 para el cliente Android `arm64-v8a`.

La R36 Ultra tiene más limitaciones que una computadora Linux de escritorio convencional. En esta configuración, ArkOS se ejecuta sin un entorno de escritorio tradicional. Por lo tanto, el trabajo de adaptación debe determinar:

1. Si la versión ARM64 puede iniciarse con las bibliotecas disponibles en ArkOS.
2. Si SDL3 puede utilizar la pantalla y el sistema de entrada de la consola.
3. Si es posible establecer una ruta de visualización segura que respete quién tiene el control de DRM.
4. Si el cliente de Roblox puede inicializarse y renderizar gráficos en la Mali-G31.
5. Si la memoria y el rendimiento de CPU/GPU del dispositivo son suficientes.

No se afirmará que existe compatibilidad ni se publicarán resultados de rendimiento hasta que se hayan reproducido en la consola real.

## Principios de desarrollo

- **Preservar ArkOS:** no reemplazar la imagen del sistema ni actualizar las bibliotecas esenciales como solución rápida.
- **Proteger la pantalla activa:** no tomar el control maestro de DRM ni cambiar los modos KMS mientras EmulationStation esté utilizando la pantalla.
- **Priorizar pruebas aisladas:** utilizar el nodo de renderizado DRM y el renderizado fuera de pantalla siempre que sea posible.
- **Mantener los cambios reversibles:** guardar los archivos experimentales por separado de la instalación del sistema y documentar los cambios de configuración.
- **Utilizar archivos legítimos del cliente:** Mocktail no incluye Roblox. Se debe utilizar el mecanismo de obtención del cliente compatible con el proyecto. No se utilizarán clientes modificados, ejecutores, inyectores ni métodos para eludir los sistemas antitrampas.

## Proyecto original

Este repositorio es una bifurcación enfocada en la adaptación al dispositivo de [komaruworld/mocktail](https://github.com/komaruworld/mocktail). La implementación original, su documentación, el historial de versiones y su licencia siguen siendo la referencia principal de la capa de compatibilidad.

- [Código fuente original](https://github.com/komaruworld/mocktail)
- [Versiones originales](https://github.com/komaruworld/mocktail/releases)
- [Documentación original](https://github.com/komaruworld/mocktail#readme)

La compatibilidad AArch64 de Mocktail todavía es experimental. La existencia de una versión ARM64 no garantiza que sea compatible con el RK3326, la Mali-G31 o el entorno de ArkOS.

## Licencia

Este proyecto conserva la [Licencia Apache 2.0](LICENSE) del proyecto original. Los componentes de terceros continúan sujetos a sus respectivas licencias.
