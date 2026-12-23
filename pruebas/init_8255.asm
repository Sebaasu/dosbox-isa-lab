pila segment stack
    db      64 dup(0)
pila ends

datos segment

datos ends

codigo segment
    assume ss:pila, ds:datos, cs:codigo
    ;proceso principalkk
    main PROC far
        push    ds
        xor     ax, ax
        push    ax

        mov     ax, datos
        mov     ds, ax
        mov     es, ax
    ; inicializar el 8255@300 (pa output, pb input)
        mov     al, 10000011b
        mov     dx, 303h
        out     dx, al
    ; inicializar el 8255@310 (pa input)
        mov     al, 10011011b
        mov     dx, 313h
        out     dx, al
    bucle:
    ; leer PB 8255@300 y escribir en pantalla
        mov     dx, 301h
        in      al, dx

        mov     dl, al
        mov     ah, 02h
        int     21h
    ; leer PA 8255@310 y escribir en pantallaquieor quiero
        mov     dx, 310h
        in      al, dx

        mov     dl, al
        mov     ah, 02h
        int     21h
    ; esperar tecla
        mov     ah, 00h
        int     16h
    ; mostrar tecla en PA 8255@300
        mov     dx, 300h
        out     dx, al
        cmp     al, 1bh
        jz      fin
        jmp     bucle
    fin:

        retf
    main ENDP
codigo ends

end main