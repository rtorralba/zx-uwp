# Arquitectura Técnica — ZX-UWP

Este documento describe la arquitectura del lanzador UWP de ZX Spectrum y el sistema de inyección de juegos `.tap` / `.z80` sin necesidad de Visual Studio en el equipo local.

---

## 1. Elección del Núcleo Emulador

Existen dos candidatos principales en C/C++ portables a UWP x64 (MSVC):

| Criterio | `fuse-libretro` (Fuse) | `chips` (`zx.h` de Andre Weissflog) |
| :--- | :--- | :--- |
| **Modelos** | 48K, 128K, +2, +2A, +3 | 48K, 128K |
| **Audio** | Beeper + AY-3-8912 | Beeper + AY-3-8912 |
| **Formatos soportados** | `.tap`, `.tzx`, `.sna`, `.z80` (con carga rápida de cinta) | `.z80` snapshots (y `.tap` si se añade cargador simple) |
| **Complejidad de compilación** | Media (varios `.c`, Makefile/CMake sin glib) | Muy baja (single-header C, cero dependencias) |
| **Licencia** | **GPLv2** (copyleft) | **zlib / MIT** (permisiva, apta para Store cerrada) |
| **Kempston Joystick** | Sí, nativo | Sí, nativo (puerto `$1F`) |

### Decisión Adoptada
- **Núcleo elegido**: **`chips` (`zx.h`, licencia zlib/MIT)** compilado como unidad C11 aislada (`src/uwp/ChipsCore.c`), con arranque directo de **snapshots `.z80`** (v1/v2/v3, 48K y 128K, páginas comprimidas o sin comprimir `0xFFFF`).
- **ROM limpia sin derechos de Sinclair**: al arrancar snapshots `.z80` ya cargados en RAM (como los que exporta **ZX Game Maker**), se utiliza [MinimalRom.h](src/uwp/MinimalRom.h) —una ROM mínima 100 % original con handler `IM 1` (`$0038` actualizando `FRAMES`), `RETN` (`$0066`) y fuente 8×8 libre (`$3D00`)— con soporte opcional para ROMs externas en `Assets/`.
- **Motivo**: cero dependencias externas, arranque instantáneo, compilación limpia en MSVC/UWP x64 y licenciamiento apto para futura publicación en Microsoft Store.
- La interfaz [Emulator.h](src/uwp/Emulator.h) desacopla el núcleo del resto de la app UWP (DirectX 11, XAudio2 y `Windows.Gaming.Input`).

> [!NOTE]
> Los juegos 128K de **ZX Game Maker** cargan múltiples bloques de cinta (bancos de memoria, menú en Banco 7, pantallas y `main.bin`). Por tanto, el emulador debe soportar carga secuencial de múltiples bloques `.tap` o bien arrancar desde un snapshot `.z80` de 128K ya cargado en memoria.

---

## 2. Arquitectura de la App UWP (C++/WinRT)

```text
+-----------------------------------------------------------------+
|                     UWP App (C++/WinRT x64)                     |
|                                                                 |
|  +-----------------------+    +------------------------------+  |
|  |  CoreWindow / AppView |    |  Config & Asset Loader       |  |
|  |  (Ciclo de vida UWP)  |    |  Lee Assets/game.json + .tap |  |
|  +-----------+-----------+    +--------------+---------------+  |
|              |                               |                  |
|              v                               v                  |
|  +-----------------------------------------------------------+  |
|  |               Bucle Principal (50 Hz PAL)                 |  |
|  |  1. Lee Gamepad (Windows.Gaming.Input) -> Kempston/Teclas |  |
|  |  2. Ejecuta 1 frame del emulador (69888 / 70908 T-states) |  |
|  |  3. Sube framebuffer (256x192 + borde) a textura DX11     |  |
|  |  4. Envía muestras PCM (44.1/48 kHz) a buffer XAudio2     |  |
|  +-----------------------------------------------------------+  |
+-----------------------------------------------------------------+
```

### Componentes Clave
1. **Entrada (`Windows.Gaming.Input.Gamepad`)**:
   - Lectura en cada frame del primer mando conectado (`Gamepad::Gamepads()`).
   - Mapeo configurable desde `Assets/game.json` con valores por defecto para ZX Game Maker:
     - `DPadUp` / Stick Y > +0.3 → Kempston Up (bit 3)
     - `DPadDown` / Stick Y < -0.3 → Kempston Down (bit 2)
     - `DPadLeft` / Stick X < -0.3 → Kempston Left (bit 1)
     - `DPadRight` / Stick X > +0.3 → Kempston Right (bit 0)
     - `A` / `X` / `RightTrigger` → Kempston Fire (bit 4)
     - `B` → Tecla configurable (ej. `SPACE` o `DOWN` para espada si el juego usa botón secundario)
     - `Menu` → Overlay mínimo (Continuar / Reiniciar / CRT On-Off) o tecla configurable.
     - `View` → Tecla configurable (ej. `1`, `2`, `3`, `4` o `ENTER`).
2. **Vídeo (DirectX 11)**:
   - SwapChain en `CoreWindow` (1920x1080 en Xbox).
   - Textura dinámica `DXGI_FORMAT_R8G8B8A8_UNORM` actualizada a 50 fps con el framebuffer del Spectrum (320x240 con borde o 256x192 sin borde).
   - Pixel Shader simple: muestreo *nearest-neighbor* (escalado entero nítido) + efecto opcional de scanlines suaves.
3. **Audio (XAudio2)**:
   - `IXAudio2SourceVoice` en PCM 16-bit estéreo 48000 Hz (con anillo de 3-4 buffers de ~20 ms para evitar *underruns* y mantener sincronía suave entre los 50 Hz del Spectrum y los 60 Hz de salida HDMI de Xbox).

---

## 3. Archivo de Configuración Inyectable (`Assets/game.json`)

Cada juego inyectado incluirá un `Assets/game.json` junto a `Assets/game.tap` (o `game.z80`) para personalizar el comportamiento sin recompilar C++:

```json
{
  "title": "Mi Juego ZX",
  "model": "128k",
  "file": "Assets/game.tap",
  "fastLoad": true,
  "border": true,
  "scanlines": false,
  "autoStart": {
    "enabled": false,
    "delayFrames": 150,
    "pressKey": "2"
  },
  "controls": {
    "mode": "kempston",
    "a": "KEMPSTON_FIRE",
    "b": "KEY_DOWN",
    "x": "KEMPSTON_FIRE",
    "y": "KEY_SPACE",
    "view": "KEY_2",
    "menu": "OVERLAY"
  }
}
```

---

## 4. Estructura de Carpetas

```text
zx-uwp/
├── README.md
├── ARCHITECTURE.md
├── AGENTS.md
├── .gitignore
├── .github/
│   └── workflows/
│       ├── build-template.yml      # Compila el runner UWP x64 en windows-latest y sube .msix + plantilla AppX
│       └── package-game.yml        # Workflow manual (workflow_dispatch): inyecta un .z80 y genera .msix firmado
├── src/
│   ├── uwp/                        # Proyecto C++/WinRT UWP x64 (sin XAML, CoreWindow puro)
│   │   ├── ZxUwp.sln
│   │   ├── ZxUwp.vcxproj
│   │   ├── ZxUwp.vcxproj.filters
│   │   ├── Package.appxmanifest
│   │   ├── pch.h / pch.cpp
│   │   ├── App.cpp                 # Ciclo de vida CoreWindow + bucle principal 50 Hz + carga de Assets/game.z80
│   │   ├── Renderer.h / .cpp       # DirectX 11 + shader nearest-neighbor y scanlines opcionales
│   │   ├── Audio.h / .cpp          # XAudio2 48 kHz PCM 16-bit estéreo con ring buffer de 4 bloques
│   │   ├── Emulator.h / .cpp       # Interfaz desacoplada sobre chips/zx.h (48K/128K + AY-3-8912)
│   │   ├── ChipsCore.c             # Unidad C11 que compila chips/zx.h + cargador .z80 v1/v2/v3
│   │   ├── MinimalRom.h            # ROM mínima limpia 100 % original (IM 1 + fuente 8x8 en $3D00)
│   │   ├── Input.h / .cpp          # Gamepad Xbox (Windows.Gaming.Input) + teclado PC + autoStart
│   │   ├── Config.h / .cpp         # Parser nativo (Windows.Data.Json) de Assets/game.json
│   │   ├── Overlay.h / .cpp        # Overlay mínimo de pausa (Continuar / Reiniciar / Scanlines)
│   │   └── Assets/                 # Iconos base UWP (+ game.z80 y game.json inyectados por juego)
│   └── third_party/chips/          # Cabeceras single-header de floooh/chips (licencia zlib)
└── tools/
    └── inject_game.py              # Script Python (stdlib): toma plantilla + .z80 + iconos -> genera y firma .msix
```

---

## 5. Flujo de Trabajo Sin Visual Studio

### Paso A — Compilar la plantilla una sola vez (GitHub Actions)
1. El workflow `.github/workflows/build-template.yml` corre en `windows-latest` y detecta automáticamente el Windows 10 SDK instalado.
2. Restaura `Microsoft.Windows.CppWinRT` (`msbuild /t:Restore`) y compila `src/uwp/ZxUwp.sln` en `Release | x64` generando el `.msix` y el directorio *layout* desempaquetado (`src/uwp/bin/x64/Release/AppX`).
3. Publica dos artefactos descargables: `zx-uwp-msix-x64` (paquete `.msix` listo para probar/firmar) y `zx-uwp-template-x64` (layout `AppX` base para inyección).

### Paso B — Inyectar cualquier juego (local en Python o en GitHub Actions)
El script `tools/inject_game.py`:
1. Copia la carpeta plantilla a un directorio temporal de salida.
2. Copia el `.tap` (o `.z80`) en `Assets/game.tap` y escribe `Assets/game.json`.
3. Actualiza `AppxManifest.xml`:
   - `Identity Name`, `Publisher`, `Version`.
   - `Properties/DisplayName`, `VisualElements/DisplayName`.
   - Iconos/portadas en `Assets/` si el usuario los proporciona.
4. Empaqueta la carpeta en `.msix` usando `MakeAppx.exe pack /d <carpeta> /p <juego>.msix` (o `makemsix`).
5. Firma el `.msix` con un certificado autofirmado (`.pfx`) usando `SignTool.exe` para instalación en Xbox Dev Mode (o sin firmar / firmado con identidad de Store si va a Microsoft Partner Center).

---

## 6. Requisitos de Integración con ZX Game Maker

En el proyecto hermano `c:\Users\rault\dev\zx-game-maker`:
- El resultado compilado del juego está en `output/` (cinta `.tap` final unificada).
- El motor ya soporta **Kempston Joystick** en puerto `31` (`$1F`) y selecciona Kempston al pulsar disparo en el menú 128K (`menu128.bas`).
- Una vez que `tools/inject_game.py` funcione de forma independiente, se podrá invocar directamente desde `zx-game-maker` como un paso opcional de exportación a Xbox.
