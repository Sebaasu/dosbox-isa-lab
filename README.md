# DOSBox ISA Lab

Laboratorio basado en **DOSBox SVN** para el aprendizaje de **diseño de interfaces para computadores Intel (MASM 5.0)**. Añade un bus de expansión ISA virtual (**ExtBus**) que expone integrados clásicos en puertos de E/S reales de DOS y comunica sus pines y señales hacia herramientas externas (Python, Proteus VSM, analizadores lógicos) mediante **TCP local (`JSON Lines`)**.

## Características principales

- **Bus de expansión virtual (`ExtBus`)**: [src/hardware/extbus.h](src/hardware/extbus.h) y [src/hardware/extbus.cpp](src/hardware/extbus.cpp)
  - Servidor TCP único no bloqueante (`127.0.0.1:4242` por defecto, `TCP_NODELAY`, multi-cliente).
  - Protocolo **JSON Lines** con *timestamp* virtual (`t_us`).
  - Configuración declarativa por ranuras (`slot1..slot8`) en `[extbus]` dentro de [dosbox-isa-lab.conf](dosbox-isa-lab.conf), con detección automática de solapamiento de puertos I/O y nombres duplicados.
- **Intel 8255A (PPI) completo**: [src/hardware/i8255.h](src/hardware/i8255.h) y [src/hardware/i8255.cpp](src/hardware/i8255.cpp)
  - **Modo 0**, **BSR**, **Modo 1** (*handshake* `STB#`/`IBF`/`OBF#`/`ACK#`/`INTR` + `IRQ` al PIC 8259) y **Modo 2** (bus bidireccional en Puerto A).
- **Modelo VSM nativo para Proteus 8**: [proteus-vsm/](proteus-vsm/)
  - `EXTBUS8255.DLL` (32-bit Win32 con Winsock2, compatible con Windows nativo y Wine) con comportamiento *tri-state* fiel al datasheet.
- **Herramientas y ejemplos MASM 5.0**: [tools/](tools/)
  - `run_demo.py` / `demo8255.asm`: Demo interactiva Modo 0 (teclas `0..7` → `PA`, terminal → `PB`).
  - `run_disp4.py` / `disp4_8255.asm`: Multiplexor de 4 displays 7-segmentos usando solo `PA`.
  - `run_2pc_chat.py` / `chat_m2.asm`: Comunicación entre dos instancias de DOSBox (`EXTBUS_PORT`) en Modo 1 o Modo 2.
  - `extbus_monitor.py`: Monitor/inyector TCP interactivo.
  - `test8255.asm`: Prueba completa para MASM 5.0 (Modo 0, BSR y Modo 1).

## Compilación rápida (Linux)

```bash
./autogen.sh
./configure
make -j$(nproc)
```

Ejecutar usando la configuración del laboratorio:

```bash
./src/dosbox -conf ./dosbox-isa-lab.conf
```

## Compilación cruzada de `EXTBUS8255.DLL` (Windows / Wine)

```bash
cd proteus-vsm
i686-w64-mingw32-g++ -shared -O2 -Wall -Wno-write-strings -Wno-delete-non-virtual-dtor \
  -o EXTBUS8255.DLL extbus8255.cpp -lws2_32 -static-libgcc -static-libstdc++ -Wl,--add-stdcall-alias
```

Copia `EXTBUS8255.DLL` en la carpeta `DATA/MODELS/` de tu instalación de Proteus.
