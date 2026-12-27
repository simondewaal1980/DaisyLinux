> **Rust-versie:** sinds de omzetting naar Rust bouwt het project met
> `cargo build --release --bin daisyplayer` (uitvoer: `target/release/daisyplayer`).
> De onderstaande scripts gebruiken Cargo in plaats van CMake en bundelen Qt QML-modules.
> De draagbare runtime en Flatpak vereisen daarnaast een Rust-toolchain en de
> hulpprogramma's `ffmpeg`, `ffprobe` en `curl`.

# Flatpak-verpakking

`nl.daisylinux.DaisyLinux.yml` bouwt DaisyLinux tegen de KDE Qt6-runtime
(`org.kde.Platform//6.10`) en bouwt libarchive en FFmpeg (8.0.1) als modules mee, zodat
de benodigde bibliotheken en `pkg-config`-bestanden in de SDK-buildomgeving aanwezig zijn.

## Bouwen (op een machine met Flatpak en flathub)

```bash
flatpak remote-add --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
flatpak install flathub org.kde.Sdk//6.10 org.kde.Platform//6.10
flatpak-builder --user --install --force-clean build-flatpak \
  packaging/flatpak/nl.daisylinux.DaisyLinux.yml
flatpak run nl.daisylinux.DaisyLinux
# optioneel paden meegeven om te importeren:
flatpak run nl.daisylinux.DaisyLinux /pad/naar/boek.zip
```

Toestemmingen in het manifest:

- netwerk (`--share=network`) voor de interne browser en downloads;
- Wayland/X11 en IPC voor de GUI;
- PulseAudio-socket voor audio (werkt ook met PipeWire-pulse);
- DRM-apparaat voor WebEngine;
- schrijftoegang tot `~/Downloads` en leestoegang tot `/media` en `/run/media`
  voor gemounte media; losse bestanden kiezen verloopt via de bestandsdialoog/portal.

## Status

Dit manifest is opgesteld als reproduceerbare verpakking, maar is in de ontwikkelomgeving
**niet gebouwd of getest** (geen Flatpak-runtime/remote geïnstalleerd en geen
netwerktoegang tot flathub gecontroleerd). Zie `docs/status.md`. Als de KDE-runtime in
de toekomst een andere Qt-versie gebruikt, pas dan `runtime-version` en de
FFmpeg/libarchive-versies aan en controleer de SHA-256-sommen.
