# OBS Soundboard

*A soundboard dock for OBS: per-sound volume, overlap, triggers and audio controls.*

Dock para **OBS Studio 33** con tus efectos de sonido: haz clic en uno, o usa su atajo, y suena en la transmisión.

> **Sobre este fork.** Parte de [cg2121/obs-soundboard](https://github.com/cg2121/obs-soundboard) 2.0.0, y el crédito del plugin original es de cg2121. Esta versión no es la oficial: si algo falla aquí, repórtalo en [este repositorio](https://github.com/hjmeneses/obs-soundboard/issues).

*[English below](#english)*

## Qué agrega este fork

- **Volumen por sonido**, además del volumen general.
- **Sonar encima de otros:** hasta 4 sonidos a la vez sobre el principal, sin cortarlo.
- **Detener todo** con un botón del menú o un atajo, con desvanecido de 0 a 2 segundos.
- **Reproducción automática:** un sonido puede empezar con una transición o al entrar a una escena.
- **Controles de audio en el dock:** volumen, silencio, monitoreo, pistas y balance. El reproductor ya no aparece en el mezclador ni entre tus fuentes.
- **Español.**
- **Sin retrasos al repetir un sonido corto.** Rodea un error de OBS ([obs-studio#14288](https://github.com/obsproject/obs-studio/issues/14288)) que atrasaba el audio y subía el búfer de todo OBS.
- El dock conserva su lugar al abrir OBS.

Tus sonidos, atajos y ajustes de la versión original se conservan: se guardan en la colección de escenas.

## Instalación

Descarga el archivo de tu sistema en [Releases](https://github.com/hjmeneses/obs-soundboard/releases/latest). Quita antes el Soundboard original, para que OBS no encuentre dos copias.

- **Windows:** con OBS cerrado, descomprime el `.zip` en `C:\ProgramData\obs-studio\plugins`. Si usaste el instalador original, desinstálalo desde Configuración de Windows; si lo copiaste a mano, borra `obs-soundboard.dll` de `C:\Program Files\obs-studio\obs-plugins\64bit`.
- **Ubuntu 26.04:** `sudo apt install ./obs-soundboard-<versión>-x86_64-linux-gnu.deb`
- **macOS:** instala el `.pkg`. Se compila para Apple Silicon e Intel, pero no se ha probado.

Luego activa **Paneles → Soundboard**.

## Uso

- **Agregar:** el botón **+**, o arrastra archivos mp3, aac, ogg, wav o flac al dock.
- **Editar un sonido:** selecciónalo y pulsa el engrane. Ahí están el volumen, la repetición, *Sonar encima de otros* y *Reproducir automáticamente*.
- **Atajos:** en Configuración → Atajos de teclado, uno por sonido, más los generales que empiezan con «Soundboard».
- **Clic derecho en el dock:** filtros, detener todo, desvanecido y vista de lista o cuadrícula.

## Transparencia sobre el uso de IA

Los cambios de este fork se hicieron con ayuda de herramientas de IA, bajo la dirección, revisión y pruebas en OBS de quien lo mantiene.

---

# English

A dock for **OBS Studio 33** with your sound effects: click one, or use its hotkey, and it plays on stream.

> **About this fork.** It starts from [cg2121/obs-soundboard](https://github.com/cg2121/obs-soundboard) 2.0.0, and credit for the original plugin goes to cg2121. This is not the official version: if something fails here, report it in [this repository](https://github.com/hjmeneses/obs-soundboard/issues).

## What this fork adds

- **Per-sound volume**, on top of the overall volume.
- **Play over other sounds:** up to 4 sounds at once over the main one, without cutting it.
- **Stop all** from the menu or a hotkey, with a fade of 0 to 2 seconds.
- **Automatic playback:** a sound can start with a transition or when a scene goes live.
- **Audio controls in the dock:** volume, mute, monitoring, tracks and balance. The player no longer shows up in the mixer or among your sources.
- **Spanish.**
- **No delay when repeating a short sound.** It works around an OBS bug ([obs-studio#14288](https://github.com/obsproject/obs-studio/issues/14288)) that delayed the audio and raised the buffering of all of OBS.
- The dock keeps its place when OBS starts.

Your sounds, hotkeys and settings from the original version are kept: they are stored in the scene collection.

## Install

Download the file for your system from [Releases](https://github.com/hjmeneses/obs-soundboard/releases/latest). Remove the original Soundboard first, so OBS does not find two copies.

- **Windows:** with OBS closed, unzip the `.zip` into `C:\ProgramData\obs-studio\plugins`. If you used the original installer, uninstall it from Windows Settings; if you copied it by hand, delete `obs-soundboard.dll` from `C:\Program Files\obs-studio\obs-plugins\64bit`.
- **Ubuntu 26.04:** `sudo apt install ./obs-soundboard-<version>-x86_64-linux-gnu.deb`
- **macOS:** install the `.pkg`. It is built for Apple Silicon and Intel, but untested.

Then turn on **Docks → Soundboard**.

## Usage

- **Add:** the **+** button, or drag mp3, aac, ogg, wav or flac files onto the dock.
- **Edit a sound:** select it and press the gear. Volume, looping, *Play over other sounds* and *Play automatically* are there.
- **Hotkeys:** in Settings → Hotkeys, one per sound, plus the general ones that start with "Soundboard".
- **Right-click the dock:** filters, stop all, fade and list or grid view.

## AI disclosure

The changes in this fork were made with the help of AI tools, under the maintainer's direction, review and testing in OBS.
