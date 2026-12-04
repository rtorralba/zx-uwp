# ZX-UWP — Lanzador UWP de ZX Spectrum para Xbox Series S/X

**ZX-UWP** es un emulador/lanzador minimalista **UWP (x64)** pensado para empaquetar un único juego de **ZX Spectrum (48K / 128K)** —especialmente juegos creados con **ZX Game Maker**— en un paquete `.msix` / `.appx` listo para ejecutar en **Xbox Series S/X** (y Windows 10/11) con soporte nativo para el mando de Xbox.

---

## Idea Principal (Sin Visual Studio en local)

El motor UWP (emulador + vídeo DirectX 11 + audio XAudio2 + entrada de mando Xbox) es **siempre el mismo** independientemente del juego.

1. **Compilación única en la nube (GitHub Actions)**:
   - Un workflow en `windows-latest` compila el binario UWP x64 una sola vez usando las herramientas de Visual Studio / Windows SDK ya incluidas en GitHub Actions.
   - Genera una **plantilla precompilada** (`template/`).
2. **Inyección de juego en local (sin Visual Studio)**:
   - Para cada juego nuevo, un script en Python inyecta el archivo `.tap` (o snapshot `.z80` / `.sna`), los iconos/portada y los metadatos (`AppxManifest.xml` y `Assets/game.json`).
   - Reempaqueta el `.msix` resultante en segundos usando herramientas ligeras de CLI (`MakeAppx` / `makemsix`) o mediante otro workflow de GitHub Actions.

---

## Características Objetivo

- **Modelos soportados**: ZX Spectrum **48K** y **128K** (incluyendo chip de sonido **AY-3-8912**).
- **Arranque directo del juego**:
  - Carga automática del archivo `Assets/game.tap` con **carga instantánea de cinta (flash load / tape traps)** o carga directa de snapshot `Assets/game.z80` / `Assets/game.sna`.
  - Sin selector de ROMs ni menús de emulador visibles para el usuario final: arranca la app y aparece directamente el juego.
- **Mando de Xbox preconfigurado (`Windows.Gaming.Input`)**:
  - Cruceta / Stick izquierdo → **Kempston Joystick** (Arriba, Abajo, Izquierda, Derecha).
  - Botón `A` (y opcionalmente `X` / `RT`) → **Disparo Kempston**.
  - Botón `Menu` (`Start`) → Menú rápido opcional (Reiniciar juego, relación de aspecto / filtro CRT, salir) o tecla configurable.
  - Compatible por defecto con el menú de **ZX Game Maker**, donde pulsar Disparo Kempston selecciona automáticamente el control Kempston e inicia la partida.
- **Vídeo y Audio**:
  - Renderizado DirectX 11 a 50 Hz (sincronizado con PAL) con escalado entero *pixel-perfect* y opción de scanlines suaves.
  - Audio de baja latencia con **XAudio2** (beeper 48K + AY-3-8912 128K).

---

## Instalación y Distribución: Dev Mode vs Microsoft Store

### 1. Xbox Developer Mode (Dev Mode) — Pruebas y uso inmediato
- Permite instalar cualquier `.msix` x64 autofirmado directamente desde el navegador del PC mediante el **Xbox Device Portal**.
- No requiere certificación de Microsoft.
- Ideal para desarrollo, pruebas y distribución en comunidad Dev Mode.

### 2. Publicación en Microsoft Store (Xbox Retail)
> [!IMPORTANT]
> Publicar en la tienda pública de Xbox es más estricto que instalar en Dev Mode. Ten en cuenta estas condiciones al diseñar la app:
- **Sin carga arbitraria de ROMs**: Microsoft rechaza emuladores genéricos en la Store. Al ser un paquete cerrado con **un único juego propio** embebido y sin selector de archivos externo, encaja como un juego autocontenido.
- **Programa Xbox Creators / ID@Xbox**: Para publicar en Xbox Retail se requiere cuenta de desarrollador en Microsoft Partner Center y cumplir los requisitos de certificación (WACK — *Windows App Certification Kit*, política de privacidad, clasificación por edades IARC, y en su caso integración requerida por el programa).
- **Licencia de ROMs de Sinclair**: Las ROMs originales del ZX Spectrum (48K/128K) tienen derechos de autor (Amstrad/Sky). Para publicación comercial en Store, conviene valorar usar **OpenSE BASIC** o una ROM libre/licenciada, o verificar si el juego de ZX Game Maker depende de rutinas de la ROM Sinclair (como el cargador de cinta o la fuente de caracteres).
- **Licencia del núcleo emulador**: Si se usa `fuse-libretro` (GPLv2), la distribución pública exige cumplir la licencia GPLv2; si se usa `chips` (`zx.h`, licencia zlib/MIT), permite distribución comercial sin restricciones copyleft.

---

## Estado Actual

- **Fase 1 completada (esqueleto UWP + CI)**:
  - Proyecto C++/WinRT UWP x64 (`src/uwp/ZxUwp.sln`, `CoreWindow` + DirectX 11 a 50 Hz con escalado 4:3 *nearest-neighbor*).
  - Workflow `.github/workflows/build-template.yml` verificado en `windows-latest`, generando `zx-uwp-msix-x64` y `zx-uwp-template-x64`.
- **Fase 2 implementada (núcleo `chips/zx.h` + XAudio2 + `.z80`)**:
  - Integrado `floooh/chips` (licencia zlib) en `src/third_party/chips/` compilado como unidad C11 (`src/uwp/ChipsCore.c`), con soporte completo 48K y 128K + AY-3-8912 + Kempston.
  - ROM mínima 100 % original (`src/uwp/MinimalRom.h`) libre de copyright Sinclair para arrancar snapshots `.z80` (v1/v2/v3, comprimidos y sin comprimir `0xFFFF`).
  - Audio **XAudio2** a 48 kHz (`src/uwp/Audio.h/.cpp`) con ring buffer de 4 bloques y carga automática de `Assets/game.z80`.
- **Fase 3 implementada (mando Xbox + `game.json` + overlay)**:
  - Lectura de mando Xbox (`Windows.Gaming.Input`) + teclado físico en PC + `autoStart` (`src/uwp/Input.h/.cpp`).
  - Configuración por juego en `Assets/game.json` (`src/uwp/Config.h/.cpp` con `Windows.Data.Json`).
  - Overlay mínimo de pausa al pulsar `Menu` / `Esc` (`src/uwp/Overlay.h/.cpp`: Continuar, Reiniciar snapshot, Scanlines On/Off).
- **Fase 4 implementada (inyección y empaquetado de juegos)**:
  - Script Python sin dependencias externas [`tools/inject_game.py`](tools/inject_game.py) para inyectar `.z80`, `game.json`, iconos y ROMs opcionales en la plantilla, actualizar `AppxManifest.xml`, empaquetar `.msix` y firmar con certificado Dev Mode.
  - Workflow manual [`.github/workflows/package-game.yml`](.github/workflows/package-game.yml) para generar el `.msix` firmado + `.cer` de cualquier juego directamente en GitHub Actions.

---

## Documentación del Proyecto

- [ARCHITECTURE.md](ARCHITECTURE.md): Diseño técnico detallado, elección del núcleo emulador, estructura de carpetas, formato de inyección y pipeline de GitHub Actions.
- [AGENTS.md](AGENTS.md): Contexto, reglas de desarrollo y hoja de ruta paso a paso para continuar el trabajo con agentes en VS Code.
- [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md): Licencias y avisos de librerías de terceros (`floooh/chips` y `Microsoft.Windows.CppWinRT`).
