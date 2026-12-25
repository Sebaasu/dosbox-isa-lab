# DOSBox ISA Lab

Laboratorio basado en **DOSBox SVN** para el aprendizaje de **diseño de interfaces para computadores Intel (MASM 5.0)**. Añade un bus de expansión ISA virtual (**ExtBus**) que expone integrados clásicos en puertos de E/S reales de DOS y comunica sus pines y señales hacia herramientas externas (Proteus 8, Python, analizadores lógicos) mediante **TCP local (`JSON Lines`)**.

---

## Instalación rápida para estudiantes (comando: `isalab`)

No necesitas compilar nada ni dibujar símbolos desde cero. Descarga la última versión desde **[Releases](../../releases)**:

### Windows (recomendado)
1. Descarga y ejecuta **`isalab-setup-windows.exe`**.
2. El asistente instala:
   - DOSBox ISA Lab + el comando **`isalab`** en tu `PATH`.
   - Acceso directo **`DOSBox ISA Lab Options`** en el menú Inicio (abre `%APPDATA%\isalab\isalab.conf` en texto, igual que el DOSBox clásico).
   - El componente **`DOSBOX_8255_DB25`** (`EXTBUS8255.DLL` + `DOSBOX_ISA_LAB.LIB`) en Proteus 8 (también queda disponible `proteus\instalar_proteus.bat` por si quieres instalarlo manualmente luego).
3. *(Respaldo portable)*: si un PC bloquea instaladores, usa `dosbox-isa-lab-windows.zip`.

### Linux (sin `sudo`)
1. Descarga y descomprime **`dosbox-isa-lab-linux.tar.gz`**.
2. Ejecuta `./instalar.sh`:
   - Instala el comando global **`isalab`** en `~/.local/bin/isalab` y la entrada de menú.
   - Crea tu configuración editable en **`~/.config/isalab/isalab.conf`**.
   - Incluye `./desinstalar.sh` para revertir todo limpiamente.

### Uso en Proteus 8
1. Abre **`isalab`** (arranca el Intel 8255A virtual en `300h..303h`, TCP `127.0.0.1:4242`).
2. En Proteus presiona `P` (*Pick Devices*), busca **`DOSBOX_8255_DB25`**, conéctalo y dale **Play**.

---

## Características técnicas

- **Bus de expansión virtual (`ExtBus`)**: [src/hardware/extbus.h](src/hardware/extbus.h) y [src/hardware/extbus.cpp](src/hardware/extbus.cpp)
  - Servidor TCP único no bloqueante (`127.0.0.1:4242` por defecto, `TCP_NODELAY`, multi-cliente).
  - Protocolo **JSON Lines** con *timestamp* virtual (`t_us`).
  - Configuración declarativa por ranuras (`slot1..slot8`) en `[extbus]` dentro de [dosbox-isa-lab.conf](dosbox-isa-lab.conf), con detección automática de solapamiento de puertos I/O y nombres duplicados.
- **Intel 8255A (PPI) completo**: [src/hardware/i8255.h](src/hardware/i8255.h) y [src/hardware/i8255.cpp](src/hardware/i8255.cpp)
  - **Modo 0**, **BSR**, **Modo 1** (*handshake* `STB#`/`IBF`/`OBF#`/`ACK#`/`INTR` + `IRQ` al PIC 8259) y **Modo 2** (bus bidireccional en Puerto A).
- **Modelo VSM nativo para Proteus 8**: [proteus-vsm/](proteus-vsm/)
  - `EXTBUS8255.DLL` (32-bit Win32 con Winsock2, compatible con Windows nativo y Wine) con comportamiento *tri-state* fiel al datasheet.
  - `DOSBOX_ISA_LAB.LIB`: símbolo `DOSBOX_8255_DB25` listo para usar en Proteus.
- **Herramientas y ejemplos MASM 5.0**: [tools/](tools/)
  - `run_demo.py` / `demo8255.asm`: Demo interactiva Modo 0 (teclas `0..7` → `PA`, terminal → `PB`).
  - `run_disp4.py` / `disp4_8255.asm`: Multiplexor de 4 displays 7-segmentos usando solo `PA`.
  - `run_2pc_chat.py` / `chat_m2.asm`: Comunicación entre dos instancias de DOSBox (`EXTBUS_PORT`) en Modo 1 o Modo 2.
  - `extbus_monitor.py`: Monitor/inyector TCP interactivo.
  - `test8255.asm`: Prueba completa para MASM 5.0 (Modo 0, BSR y Modo 1).

## Compilación manual desde código fuente

### Linux
```bash
./autogen.sh
./configure
make -j$(nproc)
./src/dosbox -conf ./dosbox-isa-lab.conf
```

### DLL de Proteus (`EXTBUS8255.DLL`)
```bash
cd proteus-vsm
i686-w64-mingw32-g++ -shared -O2 -Wall -Wno-write-strings -Wno-delete-non-virtual-dtor \
  -o EXTBUS8255.DLL extbus8255.cpp -lws2_32 -static-libgcc -static-libstdc++ -Wl,--add-stdcall-alias
```
