# Iker's YT Studio

Gestiona tu canal de YouTube desde la 3DS (Nintendo 3DS con CFW, Luma3DS). De Iker's Studio.

Usa el mismo inicio de sesión de Studio que Iker's Tube: si ya lo tienes configurado allí, aquí no hace falta nada más.
Los archivos que lee están en `sdmc:/3ds/IkersTube/` (`studio_client.txt` y `studio_tokens.txt`).
Los errores se guardan en `sdmc:/3ds/IkersYTStudio/log.txt`.

## Qué hace

- **Vídeos**: estadísticas del canal, tus vídeos (25 por página, hasta 50) con privacidad y vistas, cambio de privacidad (pública, no listada, privada) y título.
- **Directos**: crear un directo (título con el teclado de la consola, privado por defecto), ver el servidor y la clave para OBS,
  pasarlo a EN DIRECTO y terminarlo.
- **Comentarios**: los últimos comentarios del vídeo seleccionado (SELECT en la pestaña de vídeos).
- **Chat en directo**: lee los mensajes del directo seleccionado (SELECT) y escribe con el teclado (Y).

La 3DS no puede enviar vídeo: el directo lo emite OBS desde el PC o el móvil con la clave que muestra la app.

## Pantalla

- Verde: estados correctos, vídeos públicos y datos de canal.
- Amarillo: vídeos no listados y directos en preparación.
- Rojo: errores y directos en vivo (con espectadores).
- El elemento seleccionado sale con el fondo invertido y la lista sigue el cursor.
- El panel inferior muestra el estado y los atajos de la pestaña activa.

## Controles

| Botón | Vídeos | Directos |
|---|---|---|
| Arriba/Abajo | elegir vídeo | elegir directo |
| A | cambiar privacidad | ver servidor y clave |
| X | recargar | pasar a EN DIRECTO |
| B | cargar más vídeos | terminar directo (pulsar dos veces en 5 s) |
| Y | editar título | crear directo nuevo |
| SELECT | ver comentarios (en ellos: volver) | abrir chat (en el chat: volver) |
| L / R | cambiar de pestaña | cambiar de pestaña |

Sin inicio de sesión, X vuelve a intentarlo.
| START | salir | salir |

## Compilar

Necesitas devkitARM (devkitPro) y `DEVKITARM` apuntando a él. El `romfs/cacert.pem` lo descarga el workflow
(`build.yml`); en local bájalo con `curl -fsSL https://curl.se/ca/cacert.pem -o romfs/cacert.pem`.

```sh
make
```

## Publicar versiones

El archivo `VERSION` manda. Al hacer push a `main`, el workflow compila, empaqueta `.cia` y `.3dsx` y publica la release:

| VERSION | Resultado |
|---|---|
| `1.1.0-dev.1` | **devbuild** (prerelease): interfaz con colores, estados y lista con desplazamiento |
| `1.0.0` | release **estable** |
| una versión ya publicada | solo compila |

## Estructura

- `source/main.c`: interfaz (dos pantallas, pestañas).
- `source/yt.c`, `source/yt.h`: llamadas a la API de YouTube (datos, privacidad y directos).
- `source/net.c`, `source/net.h`: red, TLS y libcurl.
- `vendor/cjson/`: lector JSON (de Iker's Hub).
- `assets/`: icono, banner y jingle (formato estéreo 16 bit 32 kHz, el que exige bannertool).
