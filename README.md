<div align="center">
  <img src="assets/icons/safe-exam-browser.png" alt="Safe Exam Browser for Linux logo" width="120" />
</div>

# Safe Exam Browser para Linux — LliureX 23 / Ubuntu 22.04 (Jammy)

Adaptación y empaquetado `.deb` autocontenido de **Safe Exam Browser for Linux** para **LliureX 23** y **Ubuntu 22.04 LTS (Jammy Jellyfish)** (`amd64`), basado en la rama `v1` de [Jvr2022/seb-linux](https://github.com/Jvr2022/seb-linux).

Incluye **Qt 6.5.3 + QtWebEngine** empaquetados de forma autocontenida en `/opt/safe-exam-browser`, por lo que no requiere repositorios externos de Qt 6 ni modifica librerías del sistema.

## Descarga e instalación

1. Descarga el último paquete `.deb` desde la página de Releases:
   👉 **[Última versión (Releases)](https://github.com/Canx/seb-linux/releases/latest)**

2. Instálalo con `apt` (resuelve automáticamente las dependencias base del sistema y registra `.seb`, `seb://` y `sebs://`):

```bash
sudo apt install ./safe-exam-browser_*_amd64.deb
```

## Características para LliureX 23 / Moodle y Aules

- **Enlace directo desde Aules / Moodle**: soporta el botón **«Ejecuta Safe Exam Browser»** (`sebs://` / `seb://`) y la apertura directa de archivos `.seb`.
- **Validación de claves SEB**: compatible con *Config Key* y *Browser Exam Key* de Moodle (`quizaccess_seb`) y configuración manual.
- **Modo kiosko en X11 / KDE Plasma**: bloqueo de atajos del escritorio y recuperación de foco durante el examen, con restauración limpia al finalizar.
- **Salida limpia del examen**: al terminar el cuestionario en Moodle/Aules y pulsar **«Salir / Eixir de Safe Exam Browser»** (`quitURL`), SEB se cierra limpiamente sin pedir la contraseña de salida del docente. También se puede cerrar desde el botón de apagado de la barra inferior (pidiendo contraseña de salida si el examen la tiene configurada).

## Uso

- **Desde el navegador (Aules / Moodle)**: pulsa directamente en **«Ejecuta Safe Exam Browser»** o abre el archivo `.seb` descargado.
- **Desde terminal**:

```bash
safe-exam-browser /ruta/al/examen.seb
```

```bash
safe-exam-browser "sebs://aules.edu.gva.es/..."
```

## Compilar el `.deb`

El paquete se compila automáticamente mediante GitHub Actions en [build-deb-lliurex.yml](.github/workflows/build-deb-lliurex.yml) sobre Ubuntu 22.04 con Qt 6.5.3 (`qtwebengine`, `qtwebchannel`, `qtpositioning`, `qtserialport`).

Para compilarlo localmente (con Qt 6.5.3 instalado y `Qt6_DIR` apuntando a tu instalación de Qt):

```bash
./scripts/build-deb.sh
```

El paquete generado quedará en `dist/safe-exam-browser_<versión>_amd64.deb`.

## Solución de problemas

- **Aviso `This configuration was found in unfinished session history`**: ocurre si una sesión anterior del mismo examen con contraseña de salida no se cerró de forma limpia (mecanismo de integridad de SEB). En entornos de prueba puedes reiniciar ese estado borrando el archivo de caché de sesión:
  ```bash
  rm -f "$HOME/.local/share/Safe Exam Browser/Temp/cache.bin" "$HOME/.local/share/Safe Exam Browser/Temp/cache.bin.lock"
  ```
- Si encuentras algún fallo en LliureX 23 o Ubuntu 22.04, puedes abrir una [issue en este repositorio](https://github.com/Canx/seb-linux/issues) indicando los pasos para reproducirlo y la salida de consola.

## Proyecto original y licencia

Este repositorio es un fork de [Jvr2022/seb-linux](https://github.com/Jvr2022/seb-linux) (rama `v1`).  
Licenciado bajo **Mozilla Public License 2.0 (`MPL-2.0`)** — consulta el archivo [LICENSE](LICENSE).
