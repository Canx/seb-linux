#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PROJECT_VERSION="$(sed -n 's/^project(safe-exam-browser VERSION \([^ ]*\).*/\1/p' "${ROOT_DIR}/CMakeLists.txt")"
VERSION="${1:-${PROJECT_VERSION:-0.6.2}-2lliurex23}"
ARCH="$(dpkg --print-architecture)"
PACKAGE_NAME="safe-exam-browser"
BUILD_DIR="${ROOT_DIR}/build/deb"
CMAKE_BUILD_DIR="${BUILD_DIR}/cmake"
APP_DIR="${BUILD_DIR}/AppDir"
STAGE_DIR="${BUILD_DIR}/pkgroot"
TOOLS_DIR="${ROOT_DIR}/build-tools"
DIST_DIR="${ROOT_DIR}/dist"
DEB_OUTPUT="${DIST_DIR}/${PACKAGE_NAME}_${VERSION}_${ARCH}.deb"

LINUXDEPLOY_VERSION="1-alpha-20250213-2"
LINUXDEPLOY_PLUGIN_QT_VERSION="1-alpha-20250213-1"
LINUXDEPLOY_SHA256="4648f278ab3ef31f819e67c30d50f462640e5365a77637d7e6f2ad9fd0b4522a"
LINUXDEPLOY_PLUGIN_QT_SHA256="15106be885c1c48a021198e7e1e9a48ce9d02a86dd0a1848f00bdbf3c1c92724"
LINUXDEPLOY_URL="https://github.com/linuxdeploy/linuxdeploy/releases/download/${LINUXDEPLOY_VERSION}/linuxdeploy-x86_64.AppImage"
LINUXDEPLOY_PLUGIN_QT_URL="https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/${LINUXDEPLOY_PLUGIN_QT_VERSION}/linuxdeploy-plugin-qt-x86_64.AppImage"

verify_sha256() {
    local file_path="$1"
    local expected_sha256="$2"
    local actual_sha256
    actual_sha256="$(sha256sum "${file_path}" | awk '{print $1}')"
    [[ "${actual_sha256}" == "${expected_sha256}" ]]
}

download_verified_tool() {
    local url="$1"
    local output_path="$2"
    local expected_sha256="$3"
    local tmp_path

    if [[ -f "${output_path}" ]] && verify_sha256 "${output_path}" "${expected_sha256}"; then
        chmod +x "${output_path}"
        return
    fi

    tmp_path="$(mktemp "${output_path}.XXXXXX")"
    if ! wget -q "${url}" -O "${tmp_path}"; then
        rm -f "${tmp_path}"
        echo "Error: no se pudo descargar ${url}" >&2
        exit 1
    fi

    if ! verify_sha256 "${tmp_path}" "${expected_sha256}"; then
        rm -f "${tmp_path}"
        echo "Error: fallo de verificación SHA256 para ${url}" >&2
        exit 1
    fi

    mv "${tmp_path}" "${output_path}"
    chmod +x "${output_path}"
}

for tool in cmake dpkg-deb wget; do
    if ! command -v "${tool}" >/dev/null 2>&1; then
        echo "Error: falta la herramienta '${tool}'." >&2
        exit 1
    fi
done

QMAKE_BIN="${QMAKE:-}"
if [[ -z "${QMAKE_BIN}" ]]; then
    if [[ -n "${Qt6_DIR:-}" && -x "${Qt6_DIR}/bin/qmake" ]]; then
        QMAKE_BIN="${Qt6_DIR}/bin/qmake"
    elif command -v qmake6 >/dev/null 2>&1; then
        QMAKE_BIN="$(command -v qmake6)"
    elif command -v qmake >/dev/null 2>&1; then
        QMAKE_BIN="$(command -v qmake)"
    else
        echo "Error: no se encontró qmake / qmake6. Define QMAKE o Qt6_DIR." >&2
        exit 1
    fi
fi

GENERATOR_ARGS=()
if command -v ninja >/dev/null 2>&1; then
    GENERATOR_ARGS=(-G Ninja)
fi

mkdir -p "${BUILD_DIR}" "${TOOLS_DIR}" "${DIST_DIR}"

echo "==> Descargando linuxdeploy y linuxdeploy-plugin-qt..."
download_verified_tool \
    "${LINUXDEPLOY_URL}" \
    "${TOOLS_DIR}/linuxdeploy-x86_64.AppImage" \
    "${LINUXDEPLOY_SHA256}"
download_verified_tool \
    "${LINUXDEPLOY_PLUGIN_QT_URL}" \
    "${TOOLS_DIR}/linuxdeploy-plugin-qt-x86_64.AppImage" \
    "${LINUXDEPLOY_PLUGIN_QT_SHA256}"

echo "==> Configurando y compilando ${PACKAGE_NAME} ${VERSION} (${ARCH})..."
CMAKE_EXTRA_ARGS=()
if [[ -n "${Qt6_DIR:-}" ]]; then
    CMAKE_EXTRA_ARGS+=("-DCMAKE_PREFIX_PATH=${Qt6_DIR}")
fi

cmake -S "${ROOT_DIR}" -B "${CMAKE_BUILD_DIR}" \
    ${GENERATOR_ARGS[@]+"${GENERATOR_ARGS[@]}"} \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr \
    -DSEB_FORCE_QTWEBENGINE=ON \
    ${CMAKE_EXTRA_ARGS[@]+"${CMAKE_EXTRA_ARGS[@]}"}
cmake --build "${CMAKE_BUILD_DIR}" -j"$(nproc)"

echo "==> Preparando AppDir y empaquetando librerías Qt 6 / WebEngine..."
rm -rf "${APP_DIR}"
mkdir -p "${APP_DIR}"
DESTDIR="${APP_DIR}" cmake --install "${CMAKE_BUILD_DIR}"

APPIMAGE_EXTRACT_AND_RUN=1 \
PATH="${TOOLS_DIR}:${PATH}" \
QMAKE="${QMAKE_BIN}" \
QML_SOURCES_PATHS="${ROOT_DIR}/src" \
EXTRA_QT_PLUGINS="iconengines;imageformats;tls" \
"${TOOLS_DIR}/linuxdeploy-x86_64.AppImage" \
    --appdir "${APP_DIR}" \
    -i "${ROOT_DIR}/assets/icons/safe-exam-browser.png" \
    -d "${ROOT_DIR}/packaging/linux/safe-exam-browser.desktop" \
    --plugin qt

# Verificación de recursos críticos de QtWebEngine
QT_LIBEXEC_DIR="$("${QMAKE_BIN}" -query QT_INSTALL_LIBEXECS)"
QT_DATA_DIR="$("${QMAKE_BIN}" -query QT_INSTALL_DATA)"
QT_TRANS_DIR="$("${QMAKE_BIN}" -query QT_INSTALL_TRANSLATIONS)"

if [[ ! -f "${APP_DIR}/usr/libexec/QtWebEngineProcess" && -f "${QT_LIBEXEC_DIR}/QtWebEngineProcess" ]]; then
    mkdir -p "${APP_DIR}/usr/libexec"
    cp -a "${QT_LIBEXEC_DIR}/QtWebEngineProcess" "${APP_DIR}/usr/libexec/"
    if command -v patchelf >/dev/null 2>&1; then
        patchelf --set-rpath '$ORIGIN/../lib' "${APP_DIR}/usr/libexec/QtWebEngineProcess"
    fi
fi

if [[ ! -f "${APP_DIR}/usr/resources/icudtl.dat" && -d "${QT_DATA_DIR}/resources" ]]; then
    mkdir -p "${APP_DIR}/usr/resources"
    cp -a "${QT_DATA_DIR}/resources/." "${APP_DIR}/usr/resources/"
fi

if [[ ! -d "${APP_DIR}/usr/translations/qtwebengine_locales" && -d "${QT_TRANS_DIR}/qtwebengine_locales" ]]; then
    mkdir -p "${APP_DIR}/usr/translations"
    cp -a "${QT_TRANS_DIR}/qtwebengine_locales" "${APP_DIR}/usr/translations/"
fi

if [[ ! -f "${APP_DIR}/usr/libexec/QtWebEngineProcess" ]]; then
    echo "Error: falta QtWebEngineProcess en el bundle." >&2
    exit 1
fi
if [[ ! -f "${APP_DIR}/usr/resources/icudtl.dat" ]]; then
    echo "Error: falta resources/icudtl.dat en el bundle." >&2
    exit 1
fi

# Asegurar qt.conf apuntando a la raíz /opt/safe-exam-browser
cat > "${APP_DIR}/usr/bin/qt.conf" <<'EOF'
[Paths]
Prefix = ..
Plugins = plugins
Imports = qml
Qml2Imports = qml
Data = .
LibraryExecutables = libexec
Translations = translations
EOF

echo "==> Construyendo árbol del paquete .deb autocontenido..."
rm -rf "${STAGE_DIR}"
mkdir -p \
    "${STAGE_DIR}/DEBIAN" \
    "${STAGE_DIR}/opt/${PACKAGE_NAME}" \
    "${STAGE_DIR}/usr/bin" \
    "${STAGE_DIR}/usr/share/applications" \
    "${STAGE_DIR}/usr/share/mime/packages" \
    "${STAGE_DIR}/usr/share/metainfo" \
    "${STAGE_DIR}/usr/share/icons/hicolor/256x256/apps" \
    "${STAGE_DIR}/usr/share/icons/hicolor/64x64/apps" \
    "${STAGE_DIR}/usr/share/doc/${PACKAGE_NAME}/examples"

# Copiamos el bundle autocontenido en /opt/safe-exam-browser (sin duplicar share/applications, etc.)
cp -a "${APP_DIR}/usr/bin" "${STAGE_DIR}/opt/${PACKAGE_NAME}/"
cp -a "${APP_DIR}/usr/lib" "${STAGE_DIR}/opt/${PACKAGE_NAME}/"
# Usar libnss3 y libnspr4 del sistema para que Chromium cargue correctamente
# libsoftokn3.so / libfreeblpriv3.so / libnssckbi.so desde /usr/lib/*/nss/.
rm -f \
    "${STAGE_DIR}/opt/${PACKAGE_NAME}/lib/libnss3.so"* \
    "${STAGE_DIR}/opt/${PACKAGE_NAME}/lib/libnssutil3.so"* \
    "${STAGE_DIR}/opt/${PACKAGE_NAME}/lib/libsmime3.so"* \
    "${STAGE_DIR}/opt/${PACKAGE_NAME}/lib/libnspr4.so"* \
    "${STAGE_DIR}/opt/${PACKAGE_NAME}/lib/libplc4.so"* \
    "${STAGE_DIR}/opt/${PACKAGE_NAME}/lib/libplds4.so"*
[[ -d "${APP_DIR}/usr/plugins" ]] && cp -a "${APP_DIR}/usr/plugins" "${STAGE_DIR}/opt/${PACKAGE_NAME}/"
[[ -d "${APP_DIR}/usr/libexec" ]] && cp -a "${APP_DIR}/usr/libexec" "${STAGE_DIR}/opt/${PACKAGE_NAME}/"
[[ -d "${APP_DIR}/usr/resources" ]] && cp -a "${APP_DIR}/usr/resources" "${STAGE_DIR}/opt/${PACKAGE_NAME}/"
[[ -d "${APP_DIR}/usr/translations" ]] && cp -a "${APP_DIR}/usr/translations" "${STAGE_DIR}/opt/${PACKAGE_NAME}/"
[[ -d "${APP_DIR}/usr/qml" ]] && cp -a "${APP_DIR}/usr/qml" "${STAGE_DIR}/opt/${PACKAGE_NAME}/"

# Wrapper en /usr/bin
cat > "${STAGE_DIR}/usr/bin/${PACKAGE_NAME}" <<'EOF'
#!/bin/sh
exec /opt/safe-exam-browser/bin/safe-exam-browser "$@"
EOF
chmod 0755 "${STAGE_DIR}/usr/bin/${PACKAGE_NAME}"

# Integración de escritorio en /usr/share
cp -a "${ROOT_DIR}/packaging/linux/safe-exam-browser.desktop" "${STAGE_DIR}/usr/share/applications/"
cp -a "${ROOT_DIR}/packaging/linux/safe-exam-browser.xml" "${STAGE_DIR}/usr/share/mime/packages/"
cp -a "${ROOT_DIR}/packaging/linux/safe-exam-browser.metainfo.xml" "${STAGE_DIR}/usr/share/metainfo/"
cp -a "${ROOT_DIR}/assets/icons/safe-exam-browser.png" "${STAGE_DIR}/usr/share/icons/hicolor/256x256/apps/"
cp -a "${ROOT_DIR}/assets/icons/64x64/safe-exam-browser.png" "${STAGE_DIR}/usr/share/icons/hicolor/64x64/apps/"
cp -a "${ROOT_DIR}/examples/minimal-config.json" "${STAGE_DIR}/usr/share/doc/${PACKAGE_NAME}/examples/"

INSTALLED_SIZE="$(du -sk "${STAGE_DIR}/opt" "${STAGE_DIR}/usr" | awk '{sum += $1} END {print sum}')"

cat > "${STAGE_DIR}/DEBIAN/control" <<EOF
Package: ${PACKAGE_NAME}
Version: ${VERSION}
Section: education
Priority: optional
Architecture: ${ARCH}
Installed-Size: ${INSTALLED_SIZE}
Maintainer: Ruben Cancho <admin@localhost>
Homepage: https://github.com/Canx/seb-linux
Depends: libc6 (>= 2.35), libstdc++6, libgl1, libx11-6, libnss3, libnspr4, libasound2, libsecret-1-0, libxcb-cursor0, libxcb-xinerama0, shared-mime-info, desktop-file-utils, hicolor-icon-theme
Description: Safe Exam Browser for Linux (autocontenido para LliureX 23 / Ubuntu 22.04+)
 Cliente nativo de Safe Exam Browser (SEB) para Linux con Qt 6 y QtWebEngine
 empaquetados de forma autocontenida en /opt/safe-exam-browser.
 Compatible con archivos .seb y enlaces seb:// y sebs:// para exámenes en
 Moodle y Aules.
EOF

cat > "${STAGE_DIR}/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
if [ "$1" = "configure" ]; then
    if command -v update-desktop-database >/dev/null 2>&1; then
        update-desktop-database -q /usr/share/applications || true
    fi
    if command -v update-mime-database >/dev/null 2>&1; then
        update-mime-database /usr/share/mime || true
    fi
    if command -v gtk-update-icon-cache >/dev/null 2>&1; then
        gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor || true
    fi
fi
exit 0
EOF

cat > "${STAGE_DIR}/DEBIAN/postrm" <<'EOF'
#!/bin/sh
set -e
if [ "$1" = "remove" ] || [ "$1" = "purge" ]; then
    if command -v update-desktop-database >/dev/null 2>&1; then
        update-desktop-database -q /usr/share/applications || true
    fi
    if command -v update-mime-database >/dev/null 2>&1; then
        update-mime-database /usr/share/mime || true
    fi
    if command -v gtk-update-icon-cache >/dev/null 2>&1; then
        gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor || true
    fi
fi
exit 0
EOF

chmod 0755 "${STAGE_DIR}/DEBIAN/postinst" "${STAGE_DIR}/DEBIAN/postrm"

echo "==> Generando paquete .deb..."
rm -f "${DEB_OUTPUT}"
dpkg-deb --root-owner-group --build "${STAGE_DIR}" "${DEB_OUTPUT}"

echo ""
echo "==> Paquete creado correctamente: ${DEB_OUTPUT}"
ls -lh "${DEB_OUTPUT}"
echo ""
dpkg-deb -I "${DEB_OUTPUT}"
