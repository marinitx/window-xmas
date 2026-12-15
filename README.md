# Window Xmas 🎄

Una app pequeñita para macOS que viste tus ventanas de Navidad.
Elige un disfraz desde la barra de menús y todas tus ventanas lo llevan puesto.

![Cuatro ventanas, cada una con un disfraz: hielo, guirnalda con luces, galleta de jengibre y bastón de caramelo](docs/preview.png)

## Los disfraces

- **🧊 Ice**: borde de hielo translúcido como un cristal, una capa fina de nieve encima y carámbanos colgando por debajo.
- **💡 Garland**: guirnalda de pino con lucecitas que brillan en la ventana que estás usando.
- **🍪 Gingerbread**: galleta de jengibre con glaseado, gominolas… y un mordisco.
- **🍬 Candy Cane**: rayas rojas, blancas y un poco de verde.

## Instalarla

### Descargándola

1. Descarga `Window-Xmas.zip` de la última [release](https://github.com/marinitx/window-xmas/releases/latest).
2. Descomprímelo y arrastra **Window Xmas.app** a Aplicaciones.
3. Ábrela. Como la app no está firmada por Apple, la primera vez macOS la
   bloqueará: ve a **Ajustes del Sistema → Privacidad y seguridad**, pulsa
   **Abrir igualmente** y vuelve a abrirla.

Busca el arbolito en la barra de menús.

### Compilándola tú

Necesitas las Command Line Tools de Apple (`xcode-select --install`) y Python 3.

```sh
git clone https://github.com/marinitx/window-xmas.git
cd window-xmas
./scripts/build-app.sh
python3 scripts/install-local.py
```

Se instala en `~/Applications/Window Xmas.app` y se abre sola.

### Permisos

Si macOS te pide permiso de Accesibilidad, actívalo en
**Ajustes del Sistema → Privacidad y seguridad → Accesibilidad** para que la app
sepa qué ventana estás usando.

> Si al compilar ves `tapi error: malformed file … unknown architecture`, tus
> Command Line Tools no casan con el SDK más nuevo. Indícale otro SDK:
> `SDKROOT=/Library/Developer/CommandLineTools/SDKs/MacOSX26.5.sdk ./scripts/build-app.sh`

## Usarla

En el menú del arbolito puedes:

- encender o apagar los disfraces (**Show Christmas Outfits**),
- elegir el disfraz,
- darle a cada app su propio disfraz, o ninguno (**Apps** → elige la app),
- cambiar el grosor del borde (**Border Width**),
- elegir cómo se ven las ventanas de fondo (**Inactive Windows**).

Si te gusta la terminal, también puedes poner ajustes en
`~/.config/window-xmas/xmasrc`, por ejemplo `xmas=garland` o `width=18`.

## Para desarrollar

```sh
make test      # tests automáticos
make preview   # outputs/xmas-preview.png con los cuatro disfraces y tiempos de dibujo
```

Funciona en macOS 13 o posterior. Usa APIs privadas de macOS para dibujar
alrededor de las ventanas, así que una actualización del sistema podría
afectarla.

## Créditos

Inspirada en y basada en [Window Sweaters](https://github.com/saragordic/window-sweaters)
de Sara Gordic, que a su vez parte de [JankyBorders](https://github.com/FelixKratz/JankyBorders)
de Felix Kratz. Gracias a las dos 💛

Publicada bajo [GPL-3.0](LICENSE). Más detalles en [NOTICE.md](NOTICE.md).

## Quitarla

Sal desde el menú del arbolito, borra `~/Applications/Window Xmas.app` y, si
quieres eliminar también los ajustes:

```sh
defaults delete local.windowxmas.app
```
