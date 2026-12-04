# Guía de Desarrollo para Agentes — ZX-UWP

## 1. Contexto del Proyecto

**ZX-UWP** es un lanzador/emulador **UWP (x64)** de **ZX Spectrum (48K y 128K)** diseñado para ejecutar juegos creados con **ZX Game Maker** (`c:\Users\rault\dev\zx-game-maker`) en **Xbox Series S/X** (y Windows 10/11) con mando de Xbox preconfigurado.

### Restricción Clave del Entorno Local
- **El usuario NO tiene (ni quiere instalar) Visual Studio en su PC local.**
- Todo el código C++/WinRT del emulador UWP debe compilarse mediante **GitHub Actions** (`runs-on: windows-latest`).
- El empaquetado de juegos individuales (inyección de `.tap` / `.z80`, `game.json`, iconos y actualización de `AppxManifest.xml`) debe realizarse con scripts ligeros en **Python** sin requerir compilación C++ local.
- **Terminal del usuario**: Windows PowerShell 5.1. Todos los comandos proporcionados deben usar sintaxis válida de PowerShell (usar `;` en lugar de `&&`, evitar comandos POSIX).

---

## 2. Reglas de Desarrollo

1. **Documentar cada cambio**: Actualizar `README.md` y `ARCHITECTURE.md` cuando cambie el diseño, la estructura de archivos o el flujo de build.
2. **Desacoplar el núcleo emulador**: Mantener una interfaz limpia (`Emulator.h`) que permita cambiar o actualizar el núcleo (`fuse-libretro` o `chips/zx.h`) sin tocar DirectX 11, XAudio2 ni `Windows.Gaming.Input`.
3. **Priorizar compatibilidad con ZX Game Maker**:
   - Soporte completo de **ZX Spectrum 128K** (bancos de memoria + sonido **AY-3-8912**).
   - Soporte de **Kempston Joystick** (puerto `$1F`) mapeado al mando de Xbox por defecto.
   - Carga rápida de cintas `.tap` multicarga (o arranque directo mediante snapshot `.z80` de 128K).
4. **Cero interfaz de emulador intrusiva**: Al abrir la app en Xbox, debe arrancar el juego directamente sin explorador de archivos ni menús complejos.

---

## 3. Hoja de Ruta Sugerida (Paso a Paso)

1. **Fase 1 — Decisión de núcleo y esqueleto UWP**:
   - Elegir núcleo inicial (`fuse-libretro` para `.tap` directo vs `chips/zx.h` con licencia MIT/zlib).
   - Crear proyecto mínimo C++/WinRT UWP (`src/uwp/`) con `Package.appxmanifest`, `CoreWindow` y DirectX 11.
   - Crear `.github/workflows/build-template.yml` para verificar que compila en `windows-latest` y produce un `.msix` válido.
2. **Fase 2 — Integración del emulador + Audio + Vídeo**:
   - Conectar `Emulator.cpp` al renderizador DX11 (framebuffer 256x192 / 320x240) y al audio XAudio2 (48 kHz).
   - Verificar carga automática de un `Assets/game.tap` de prueba (o `.z80`).
3. **Fase 3 — Mando de Xbox y `Assets/game.json`**:
   - Implementar lectura de `Windows.Gaming.Input.Gamepad` y mapeo a Kempston + teclas configurables.
   - Añadir overlay mínimo en botón `Menu` (Continuar / Reiniciar / Scanlines).
4. **Fase 4 — Script de inyección (`tools/inject_game.py`)**:
   - Automatizar la sustitución de `Assets/game.tap`, `Assets/game.json`, iconos y metadatos de `AppxManifest.xml`.
   - Soportar empaquetado `.msix` tanto local (`MakeAppx`/`makemsix`) como vía workflow de GitHub Actions (`package-game.yml`).
5. **Fase 5 — Prueba real en Xbox Series S/X (Dev Mode)**:
   - Subir `.msix` vía Xbox Device Portal, validar rendimiento 50 Hz, latencia de audio y controles con un juego real de ZX Game Maker.
