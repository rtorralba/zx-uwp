# ZX-UWP — Lanzador UWP de Juegos de ZX Spectrum para Xbox Series S/X

**ZX-UWP** es un runtime/emulador mínimo de **Sinclair ZX Spectrum (48K y 128K + AY-3-8912)** compilado como aplicación **UWP (x64)** en **C++/WinRT + DirectX 11 + XAudio2** para **Xbox Series S/X** (y Windows 10/11).

Permite **empaquetar cualquier juego de ZX Spectrum** (especialmente juegos de **ZX Game Maker** en snapshot `.z80`) en un paquete `.msix` independiente sin instalar Visual Studio en tu PC:

1. **Arranque instantáneo** en el juego (sin selector de ROMs ni tiempos de carga).
2. **ROM mínima 100 % original** (`MinimalRom.h`) y núcleo **`floooh/chips`** (licencia zlib) — sin ROMs de Sinclair con copyright.
3. **Mando de Xbox nativo** (`Windows.Gaming.Input`): Cruceta/Stick → Kempston, `A` → Salto (`KEMPSTON_UP`), `X`/`RT` → Disparo (`KEMPSTON_FIRE`), `Y` → `2` (Kempston), `View`/`Select` → `ENTER`, `Start`/`Menu` → Pausa (**Continuar / Reiniciar / Scanlines / Marco**).
4. **Marco CRT 16:9 opcional** (`game/bezel.png`) y recorte opcional de borde (`"border": false`).

---

## Guía Rápida: Empaquetar un Juego en 100 % Local

### 1. Prepara la carpeta `game/` (ignorada por Git)
```text
game/
├── game.z80      # Snapshot 48K o 128K (v1/v2/v3, comprimido o sin comprimir)
├── game.json     # Opcional: título, versión, controles, scanlines, border
├── icon.png      # Opcional: 512x512 PNG (se reescala automáticamente a los 5 iconos UWP)
└── bezel.png     # Opcional: 1920x1080 PNG (marco 16:9 con centro transparente u opaco)
```

### 2. Genera el `.msix` firmado (descarga la plantilla precompilada automáticamente)
```powershell
# Primera vez (crea certificado autofirmado para Dev Mode):
python tools\inject_game.py --create-dev-cert

# Siguientes veces (reutilizando tu certificado .pfx):
python tools\inject_game.py --pfx dist\Chernobyl.pfx --pfx-password zxuwp-dev
```
*(Si acabas de actualizar el motor C++ en GitHub Actions, añade `--update-template`.)*

### 3. Instalar en Xbox Series S/X (Dev Mode)
1. Abre el **Xbox Device Portal** → **My games & apps → Add** y sube `dist\<TuJuego>.msix`.
2. En **Dev Home** de la consola, pulsa `View` sobre el juego → **View details → App type: Game**.

---

## Documentación del Proyecto

- [`ARCHITECTURE.md`](ARCHITECTURE.md): Diseño técnico detallado (DirectX 11, XAudio2, `chips/zx.h`, `MinimalRom.h`, `game.json`, WIC bezel y CI).
- [`AGENTS.md`](AGENTS.md): Hoja de ruta por fases y convenciones de desarrollo.
- [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md): Licencias y avisos de librerías de terceros (`floooh/chips` zlib y `Microsoft.Windows.CppWinRT` MIT).

---

## Requisitos

- **Compilar el motor UWP**: GitHub Actions (`windows-latest`), sin Visual Studio en local.
- **Empaquetar juegos en local**: Python 3 + Windows SDK (`winget install Microsoft.WindowsSDK.10.0.22621`, solo para `MakeAppx.exe` y `SignTool.exe`).
- **Probar en consola**: Xbox Series S/X con **Modo Desarrollador (Dev Mode)**.

---

## Licencia

Este proyecto se distribuye bajo la licencia **GNU Affero General Public License v3.0 (AGPL-3.0)** con requisito de preservación de atribución (Sección 7b):

- Consulta [`LICENSE`](LICENSE) para el texto completo de la AGPL-3.0.
- Consulta [`NOTICE`](NOTICE) para el aviso de autoría y atribución obligatoria.
- Consulta [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) para las licencias de componentes de terceros (`floooh/chips` zlib y `Microsoft.Windows.CppWinRT` MIT).
