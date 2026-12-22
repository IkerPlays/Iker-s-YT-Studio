# Iker's App

App homebrew para Nintendo 3DS con CFW (Luma3DS). De Iker's Studio.

Plantilla base: compila `IkersApp.3dsx` y `IkersApp.cia` con GitHub Actions y publica
cada versión como release.

## Instalar

Descarga del [último release](../../releases/latest):
- `IkersApp.cia`: instalar con FBI.
- `IkersApp.3dsx`: copiar a `sdmc:/3ds/`.

## Compilar en local

Necesitas devkitARM (devkitPro) y `DEVKITARM` apuntando a él:

```sh
make
```

## Publicar versiones

El archivo `VERSION` manda. Al hacer push a `main`:

| VERSION | Resultado |
|---|---|
| `0.2.0` | release **estable** |
| `0.1.1-dev.1` | **devbuild** (prerelease) |
| una versión ya publicada | solo compila |

Las notas de una versión pueden ir en `notes/<version>.md`; si no existen, se generan solas.

## Estructura

- `source/`: código C.
- `romfs/`: recursos empaquetados dentro de la app (`romfs:/`).
- `assets/`: icono (48x48), banner (256x128) y jingle. Los de ahora son placeholders.
- `app.rsf`: metadatos del CIA (título, ID único, permisos).
- `.github/workflows/build.yml`: compila, empaqueta y publica.

Antes del primer release, cambia en `app.rsf` el `UniqueId` y el `ProductCode`
para que no choquen con otras apps, y el nombre en `Makefile` y `build.yml`.
