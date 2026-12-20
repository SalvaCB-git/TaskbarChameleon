<p align="center"><img src="docs/logo.png" width="160" alt="TaskbarChameleon"></p>

# TaskbarChameleon

*[Read in English](README.md)*

Una barra de tareas transparente para Windows 11 cuyos iconos se leen siempre: se ponen **negros** sobre un fondo claro y
**blancos** sobre uno oscuro, sin que hagas nada.

<p align="center"><img src="docs/demo.gif" width="640" alt="Los iconos de la barra se ponen negros sobre ventanas claras y blancos sobre oscuras"></p>

Es un programa nativo diminuto (C++ y Win32, sin dependencias) pensado para olvidarse de él: duerme hasta que algo cambia
en la pantalla y, con la barra oculta, no hace absolutamente nada.

| Barra | Memoria privada | CPU, de un solo núcleo |
|---|---|---|
| Oculta | 0,81 MB | 0,0003 % |
| A la vista | 0,81 MB | 0,011 % |
| A la vista, con el ratón en movimiento constante | 0,81 MB | 0,035 % |

<sub>Conjunto de trabajo privado (1,2 MB de memoria comprometida) y ciclos de CPU durante un minuto, en Windows 11 25H2 con dos monitores.</sub>

## Requisitos

- Windows 11 22H2 o posterior, de 64 bits (x64).
- **Solo se ha probado en 25H2 (compilación 26200).** Debería funcionar en las demás, pero nadie lo ha comprobado.

## Descarga

Está en [Releases](https://github.com/SalvaCB-git/TaskbarChameleon/releases):

- **`TaskbarChameleon-x.y.z-setup.exe`**: instalador. No pide permisos de administrador, arranca con Windows y se quita
  desde *Configuración > Aplicaciones > Aplicaciones instaladas*.
- **`TaskbarChameleon-x.y.z-portable.zip`**: descomprímelo donde quieras y abre `TaskbarChameleon.exe`. Solo arranca con
  Windows si marcas la casilla en sus ajustes.

Los archivos no llevan firma digital, así que SmartScreen mostrará *«Windows protegió su PC»* la primera vez. Si confías en
este proyecto, pulsa *Más información > Ejecutar de todas formas*. Si no, puedes [compilarlo tú](#compilar).

Antes, cierra TranslucentTB o cualquier herramienta parecida: hacen el mismo trabajo y se estorban.

## Ajustes

Haz clic en el icono del área de notificación. Si lo has ocultado, abre otra vez TaskbarChameleon. Todo se aplica al
momento.

| Ajuste | Qué hace |
|---|---|
| Arrancar con Windows | Se abre al iniciar sesión |
| Mostrar el icono | El del área de notificación, negro o blanco como los demás, con *Ajustes*, *Pausar* y *Salir y restaurar* |
| Adaptar también los iconos de otras aplicaciones | Avisa del cambio a todas las aplicaciones, para que las que siguen el tema de Windows (OneDrive, por ejemplo) adapten el suyo |
| Pausar | Devuelve a Windows su barra y su tema originales hasta que lo quites |
| Estilo de la barra | Transparente, un tinte de color con la opacidad que elijas, o sin tocar |
| Limitar la zona activa a los iconos | El resto de la barra no se ve, y ahí los clics llegan a la ventana de debajo. Si se oculta sola, sigue saliendo desde cualquier punto del borde. Sigue a los iconos al abrir y cerrar programas, con el margen que elijas. Viene desactivado |
| Color de los iconos | Claridad del fondo a partir de la que pasan a negro, y aquella por debajo de la que vuelven a blanco. Entre las dos no cambia nada, para que no parpadeen |
| Espera antes de cambiar | Cuánto tiempo debe estar quieta la pantalla antes de mirarla |
| Reglas según la aplicación activa | Siempre blancos, siempre negros o sin cambios mientras un programa concreto está activo |

La ventana y el menú salen en español o en inglés, según el idioma de Windows.

## Léelo antes: el riesgo del estilo transparente

Windows no ofrece una forma oficial de quitar el fondo de la barra. Los estilos transparente y con tinte cargan una
pequeña DLL en el Explorador de Windows mediante la API de diagnóstico de XAML. No modifica su código: solo hace
invisibles dos rectángulos, y los devuelve a su sitio cuando la aplicación se cierra o muere.

Localizar esos rectángulos tiene un pequeño riesgo: si el Explorador está en un mal momento, Windows puede cerrarlo. Se
vuelve a abrir solo en unos segundos, pero se pierden las ventanas de carpetas. Pasó una vez durante el desarrollo, con
una versión anterior que repetía ese paso. Ahora se hace **una sola vez cada vez que arranca el Explorador** y, si este se
reinicia varias veces seguidas, la aplicación deja de intentarlo.

Si no quieres ese riesgo, elige **Sin tocar**: no se carga nada y los iconos se siguen adaptando, a lo que haya justo
encima de la barra.

## Actualizar

Instala la versión nueva encima; se conservan tus ajustes. El Explorador no puede soltar la DLL que está usando, así que
sigue con la anterior, que funciona igual, **hasta que vuelvas a iniciar sesión**.

Con la versión portátil, elige *Salir y restaurar*, descomprime los archivos nuevos encima y ábrela. Los archivos
`TaskbarChameleon.Tap-*.dll` de otras versiones se pueden borrar después de volver a iniciar sesión.

## Desinstalar

Desde *Configuración > Aplicaciones > Aplicaciones instaladas*. La barra y el tema vuelven a estar como antes, aunque la
aplicación se hubiera cerrado mal. Si el Explorador aún usa la DLL, ese archivo de 16 KB se queda en tu carpeta temporal,
sin hacer nada. Con la versión portátil, desmarca *Arrancar con Windows*, elige *Salir y restaurar* y
borra la carpeta.

Si la aplicación muere y ya no la tienes, el tema original se elige en *Configuración > Personalización > Colores*.

## Límites conocidos

- El tema de Windows es el mismo para todos los monitores: con dos barras a la vista sobre fondos distintos, manda la
  última en aparecer. El menú Inicio y los ajustes rápidos usan ese mismo tema, así que cambian con él.
- Los iconos de aplicaciones que no siguen el tema de Windows no cambian.
- Un vídeo que cambia de brillo sin que toques nada no provoca una comprobación.
- Si eliges en la Configuración de Windows el mismo tema que la aplicación acaba de poner, no puede notarlo, y al cerrarse
  vuelve al anterior.
- La zona activa necesita los iconos centrados, como vienen en Windows 11; con los iconos a la izquierda, la barra entera
  sigue activa. Deja fuera el botón de Widgets y el clic derecho en la parte vacía de la barra. Con varios
  monitores y botones con etiqueta, o distintos en cada barra, una secundaria puede quedarse entera.
- Si la aplicación muere con la barra recortada y el estilo *Sin tocar*, ábrela otra vez para recuperar la barra entera.
- Con la barra siempre visible, sigue mirando la pantalla durante los juegos a pantalla completa. Páusala o crea una regla.
- Una actualización de Windows puede cambiar el nombre de las piezas de la barra que busca la DLL. Volvería el fondo y los
  iconos dejarían de adaptarse: elige *Sin tocar* hasta que haya una versión nueva.

## Privacidad

Nunca se conecta a Internet. Lee unas pocas filas de píxeles detrás de la barra, calcula su media y las olvida. Los ajustes
están en `HKCU\Software\TaskbarChameleon`.

## Compilar

Con MinGW-w64 de [MSYS2](https://www.msys2.org/) (`pacman -S mingw-w64-x86_64-gcc`):

```bat
build.bat
```

`build.bat package` genera además el ZIP y, con [Inno Setup 6](https://jrsoftware.org/isinfo.php), el instalador. Al subir
una etiqueta `v1.2.3`, GitHub Actions genera los dos y publica la versión; la etiqueta debe coincidir con `src/version.h`.

Los detalles para quien quiera tocar el código están en el [README en inglés](README.md#building).

## Licencia

[MIT](LICENSE)
