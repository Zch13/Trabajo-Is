# SGCICT – Catálogo, reservas y estado de instrumentos

Prototipo web del Sistema de Gestión de Instrumentación Científico-Técnica (CICT, Universidad de Córdoba). Implementa tres casos de uso:

1. **Catálogo:** crear instrumentos y guardarlos en la base de datos.
2. **Reservas:** reservar un instrumento en una franja horaria, con prioridad para los investigadores de la UCO.
3. **Estado del instrumento:** cambiar entre disponible, reservado, averiado y en mantenimiento.

**Tecnología:** servidor en C++ (Crow + ODPI-C), base de datos Oracle y página web en HTML/JavaScript.

---

## 1. Contenido de la carpeta

```
sgcict\
├── main.cpp            Servidor (lógica de reservas y API)
├── CMakeLists.txt      Configuración de la compilación
├── schema.sql          Tablas y datos de prueba de Oracle (instalación nueva)
├── actualizar_usuarios.sql   Solo si ya tenías la base creada antes del login
├── iniciar.bat         Arranque rápido (hay que editarlo, ver paso 6)
├── README.md
├── static\
│   └── index.html      Página web
└── odpi\               Librería ODPI-C (se descarga, ver paso 3)
```

Importante: `index.html` debe estar dentro de la carpeta `static`.

---

## 2. Requisitos (Windows 10/11, 64 bits)

| Programa | Para qué | Dónde |
|---|---|---|
| Oracle Database 21c Express Edition (XE) | Base de datos | oracle.com/database/technologies/xe-downloads.html |
| Oracle SQL Developer | Ejecutar `schema.sql` | oracle.com |
| Visual Studio Community | Compilador de C++ y CMake | visualstudio.microsoft.com |
| Git para Windows | Descargar librerías | git-scm.com |

Al instalar Visual Studio, marcar la carga de trabajo **"Desarrollo para el escritorio con C++"**.

Las librerías de cliente de Oracle (`oci.dll`) ya vienen con Oracle XE, normalmente en una carpeta `...\dbhomeXE\bin`. Si no se encuentran, descargar "Oracle Instant Client Basic" (64 bits).

---

## 3. Preparar el proyecto

### 3.1 Instalar Crow con vcpkg
En PowerShell:

```powershell
git clone https://github.com/microsoft/vcpkg C:\vcpkg
C:\vcpkg\bootstrap-vcpkg.bat
C:\vcpkg\vcpkg install crow:x64-windows
```

### 3.2 Descargar ODPI-C dentro del proyecto
```powershell
cd RUTA\A\sgcict
git clone https://github.com/oracle/odpi.git
```
Debe existir el archivo `odpi\include\dpi.h`.

---

## 4. Preparar la base de datos

1. Conectarse en SQL Developer como `SYSTEM` (contraseña elegida al instalar Oracle XE; host `localhost`, puerto `1521`, servicio `XEPDB1`).
2. Crear el usuario del proyecto:
   ```sql
   CREATE USER sgcict IDENTIFIED BY "ClaveSegura123";
   GRANT CONNECT, RESOURCE TO sgcict;
   ALTER USER sgcict QUOTA UNLIMITED ON USERS;
   ```
3. Crear una conexión nueva con el usuario `sgcict` y ejecutar el archivo `schema.sql` completo (tecla F5).
   - Si la base de datos ya estaba creada con una versión anterior (sin inicio de sesión), no repetir `schema.sql`: ejecutar solo `actualizar_usuarios.sql`.
4. Comprobar: `SELECT * FROM instrumento;` debe devolver 2 filas y `SELECT id, nombre, email, tipo FROM usuario;`, las cuentas de prueba.

---

## 5. Compilar

Abrir **"x64 Native Tools Command Prompt for VS 2022"** (menú Inicio). No sirve una consola normal. Después:

```bat
cd /d "RUTA\A\sgcict"
cmake -B build -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake
cmake --build build --config Release
```

El resultado es `build\Release\sgcict.exe`. El aviso sobre `_WIN32_WINNT` es normal y se puede ignorar.

---

## 6. Ejecutar

Desde la misma consola y desde la carpeta del proyecto (no desde `build`):

```bat
set PATH=C:\RUTA\A\LA\CARPETA\CON\oci.dll;%PATH%
set ORA_USER=sgcict
set ORA_PASS=ClaveSegura123
set ORA_CONNECT=localhost:1521/XEPDB1
build\Release\sgcict.exe
```

La consola queda ocupada mientras el servidor funciona; no cerrarla. Para parar el servidor, pulsar `Ctrl+C`.

Después, abrir en el navegador: **http://localhost:8080** (no usar `0.0.0.0`).

### Arranque rápido con `iniciar.bat`
Crear un archivo `iniciar.bat` en la carpeta del proyecto, cambiando la ruta de `oci.dll`:

```bat
@echo off
cd /d "%~dp0"
set PATH=C:\RUTA\A\LA\CARPETA\CON\oci.dll;%PATH%
set ORA_USER=sgcict
set ORA_PASS=ClaveSegura123
set ORA_CONNECT=localhost:1521/XEPDB1
start http://localhost:8080
build\Release\sgcict.exe
pause
```

Requisito: el servicio de Oracle debe estar en marcha (`OracleServiceXE` y el `TNSListener`, comprobable en `services.msc`).

---

## 7. Cuentas y permisos

Hay que iniciar sesión para usar la página. Cuentas de prueba:

| Rol | Correo | Contraseña | Qué puede hacer |
|---|---|---|---|
| Administrador | `admin@uco.es` | `admin123` | Añadir instrumentos, cambiar su estado, ver todas las reservas y reservar |
| Investigador UCO | `ana@uco.es` | `uco123` | Ver el catálogo y reservar (con prioridad UCO) |
| Empresa externa | `contacto@externa.com` | `externo123` | Ver el catálogo y reservar (sin prioridad) |

Las contraseñas se guardan en Oracle como hash SHA-256 con sal, nunca en claro. Un usuario que no es administrador no ve los formularios de alta ni el cambio de estado, y el servidor también rechaza esas peticiones (error 403). Un usuario normal solo ve los nombres de sus propias reservas; las de los demás aparecen como "Ocupado".

---

## 8. Cómo probar los casos de uso

**Catálogo (administrador).** Entrar como `admin@uco.es`. En "Añadir instrumento al catálogo" escribir un nombre, elegir categoría y pulsar "Guardar instrumento". Aparece en la tabla y queda guardado en Oracle.

**Estado (administrador).** En la columna "Estado" de la tabla, elegir otro valor. Con un instrumento en AVERIADO o MANTENIMIENTO, una reserva será rechazada. Si se entra como investigador, el estado se ve pero no se puede cambiar.

**Reservas y prioridad UCO.** Cerrar sesión y cambiar de cuenta entre cada paso.
1. Con `contacto@externa.com`, reservar un instrumento para dentro de 10 días, de 10:00 a 12:00. Se confirma.
2. Con `ana@uco.es`, reservar la misma franja. Como la reserva se hace con 7 días o más de antelación, se confirma y la reserva externa pasa a **DESPLAZADA**.
3. Repetir con una franja a 3 días vista: la reserva externa se respeta y la de la UCO es rechazada.
4. Entrar como `admin@uco.es` para ver todas las reservas con su estado.

Reglas aplicadas:
- Sin solape, la reserva se confirma.
- Un usuario de la UCO desplaza a una reserva externa solo si reserva con 7 días o más de antelación.
- Un usuario externo nunca desplaza a nadie.
- Entre usuarios del mismo tipo, gana quien reservó primero.
- No se puede reservar un instrumento averiado o en mantenimiento.

---

## 9. Problemas frecuentes

| Mensaje | Causa y solución |
|---|---|
| `cmake` no se reconoce | Se está usando una consola normal. Usar "x64 Native Tools Command Prompt". |
| `Could not find ... Crow` | Falta `vcpkg install crow:x64-windows` (paso 3.1). |
| `cannot open source file "dpi.h"` | Falta clonar `odpi` dentro del proyecto (paso 3.2). |
| `ERROR: DPI-1047` | El `PATH` no apunta a la carpeta que contiene `oci.dll`, o no es de 64 bits. |
| `ERROR: Falta variable de entorno ...` | Las líneas `set` se deben ejecutar en la misma consola que el programa. |
| `ORA-01017` | Usuario o contraseña incorrectos. |
| `ORA-12541`, `ORA-12514` o `ORA-12154` | Oracle no está arrancado o el servicio no es `XEPDB1` (probar `XE`). |
| `ORA-24496` | Pool de conexiones agotado. Usar la versión actual de `main.cpp`. |
| `ORA-00904: "PASSWORD_HASH"` al entrar | La base de datos no tiene las columnas de contraseña. Ejecutar `actualizar_usuarios.sql`. |
| "Correo o contraseña incorrectos" con las cuentas de prueba | Revisar que `actualizar_usuarios.sql` o el nuevo `schema.sql` se ejecutó entero. |
| `ERR_ADDRESS_INVALID` en el navegador | Entrar por `localhost:8080`, no por `0.0.0.0:8080`. |
| `404 Not Found` | `index.html` no está en `static\`, o el programa se lanzó desde otra carpeta. |

---

## 10. Limitaciones del prototipo

- El inicio de sesión es propio del prototipo (correo y contraseña). En una versión real se usaría la cuenta oficial de la UCO (SSO), con bloqueo tras intentos fallidos y recuperación de contraseña.
- Las sesiones se guardan en la memoria del servidor: al reiniciarlo hay que volver a entrar.
- Solo hay dos niveles de permiso en la práctica (administrador y resto). Los tipos técnico CICT y contable existen en la base de datos pero aún no tienen pantallas propias.
- Las comunicaciones no están cifradas (HTTP). Un despliegue real exigiría HTTPS y cumplir el Esquema Nacional de Seguridad y la protección de datos.
- No se envían correos a las empresas desplazadas.
- Quedan fuera de este prototipo las revisiones, las incidencias, la asignación de técnicos y la facturación.
