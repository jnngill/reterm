; Runs a program with nearly all of RETERM moved out of memory, to extended
; memory or to a file. This part stays: it must be linked first, so that it lies
; right behind the program segment prefix. RETERM's memory above it is saved and
; given back to DOS, the program runs, and everything is read back as it was.
        .8086
SWAP_TEXT segment para public 'CODE'
        assume cs:SWAP_TEXT, ds:SWAP_TEXT
        public swap_data_, swap_run_

block   label byte              ; swap_block in more.h
path    db 80 dup(0)
tail    db 130 dup(0)
sfile   db 80 dup(0)
method  dw 0
psp     dw 0
result  dw 0

lowseg  dw 0                    ; first segment that is swapped
paras   dw 0
keep    dw 0                    ; paragraphs that stay
oss     dw 0
osp     dw 0
handle  dw 0
xmm     dd 0
rc      dw 0
old1b   dd 0
old23   dd 0
old24   dd 0
params  dw 0                    ; environment: a copy of ours
        dw offset tail
pseg1   dw 0
        dw offset fcb
pseg2   dw 0
        dw offset fcb
pseg3   dw 0
fcb     db 0, 11 dup(' '), 8 dup(0)
move    dd 0                    ; XMS move: length, from handle and place, to handle and place
mfromh  dw 0
mfrom   dw 0, 0
mtoh    dw 0
mto     dw 0, 0
lost    db 13, 10, 'RETERM could not be read back into memory. Please start it again.', 13, 10, '$'

swap_data_ proc far
        mov dx, cs
        mov ax, offset block
        ret
swap_data_ endp

nothing: iret
fail24: mov al, 3
        iret

; writes (ah=40h) or reads (ah=3Fh) all that is swapped, carry when it fails
allio   proc near
        push ds
        mov cs:func, ah
        mov ax, cs:lowseg
        mov si, cs:paras
io1:    or si, si
        jz iook
        mov di, si
        cmp di, 0800h           ; 32 KB at a time
        jbe io2
        mov di, 0800h
io2:    mov ds, ax
        push ax
        mov cx, di
        push cx
        mov cl, 4
        pop dx
        shl dx, cl
        mov cx, dx
        push cx
        xor dx, dx
        mov bx, cs:handle
        mov ah, cs:func
        int 21h
        pop cx
        pop dx
        jc iobad
        cmp ax, cx
        jne iobad
        mov ax, dx
        add ax, di
        sub si, di
        jmp io1
iobad:  pop ds
        stc
        ret
iook:   pop ds
        clc
        ret
func    db 0
allio   endp

setvecs proc near               ; al = 0 take over, 1 give back
        push ds
        or al, al
        jnz give
        push es
        mov ax, 351Bh
        int 21h
        mov word ptr cs:old1b, bx
        mov word ptr cs:old1b+2, es
        mov ax, 3523h
        int 21h
        mov word ptr cs:old23, bx
        mov word ptr cs:old23+2, es
        mov ax, 3524h
        int 21h
        mov word ptr cs:old24, bx
        mov word ptr cs:old24+2, es
        pop es
        push cs
        pop ds
        mov dx, offset nothing
        mov ax, 251Bh
        int 21h
        mov ax, 2523h
        int 21h
        mov dx, offset fail24
        mov ax, 2524h
        int 21h
        pop ds
        ret
give:   lds dx, cs:old1b
        mov ax, 251Bh
        int 21h
        lds dx, cs:old23
        mov ax, 2523h
        int 21h
        lds dx, cs:old24
        mov ax, 2524h
        int 21h
        pop ds
        ret
setvecs endp

swap_run_ proc far
        pushf
        push bx
        push cx
        push dx
        push si
        push di
        push bp
        push ds
        push es
        mov ax, cs
        mov ds, ax
        mov oss, ss
        mov osp, sp
        cli
        mov ss, ax
        mov sp, offset stack_top
        sti
        cld
        mov rc, -1
        mov pseg1, ax
        mov pseg2, ax
        mov pseg3, ax

        ; how much there is to move: DOS notes the size in front of the PSP
        mov bx, offset stub_end + 15
        mov cl, 4
        shr bx, cl
        add bx, ax
        mov lowseg, bx
        sub bx, psp
        mov keep, bx
        mov ax, psp
        dec ax
        mov es, ax
        mov ax, es:[3]
        sub ax, bx
        mov paras, ax

        cmp method, 2
        je xms_out
        mov ah, 3Ch
        mov cx, 0
        mov dx, offset sfile
        int 21h
        jc quit1
        mov handle, ax
        mov ah, 40h
        call allio
        pushf
        mov bx, handle
        mov ah, 3Eh
        int 21h
        popf
        jc drop1
        jmp out_done
drop1:  jmp drop
quit1:  jmp quit

xms_out:
        mov ax, 4300h
        int 2Fh
        cmp al, 80h
        jne quit1
        mov ax, 4310h
        int 2Fh
        mov word ptr xmm, bx
        mov word ptr xmm+2, es
        mov dx, paras
        mov cl, 6
        shr dx, cl
        inc dx                  ; kilobytes
        mov ah, 9
        call dword ptr xmm
        or ax, ax
        jz quit1
        mov handle, dx
        call xlen
        mov mfromh, 0
        mov mfrom, 0
        mov ax, lowseg
        mov mfrom+2, ax
        mov ax, handle
        mov mtoh, ax
        mov mto, 0
        mov mto+2, 0
        mov si, offset move
        mov ah, 0Bh
        call dword ptr xmm
        or ax, ax
        jz drop1

out_done:
        mov al, 0
        call setvecs
        mov es, psp
        mov bx, keep
        mov ah, 4Ah
        int 21h
        push ds
        pop es
        mov dx, offset path
        mov bx, offset params
        mov ax, 4B00h
        int 21h
        mov bx, cs              ; DOS keeps nothing but CS and IP
        mov ds, bx
        cli
        mov ss, bx
        mov sp, offset stack_top
        sti
        cld
        mov rc, 1
        jc no_run
        mov rc, 0
        mov ah, 4Dh
        int 21h
        mov result, ax
no_run: mov es, psp
        mov bx, keep
        add bx, paras
        mov ah, 4Ah
        int 21h
        jc dead
        cmp method, 2
        je xms_in
        mov dx, offset sfile
        mov ax, 3D00h
        int 21h
        jc dead
        mov handle, ax
        mov ah, 3Fh
        call allio
        jc dead
        mov bx, handle
        mov ah, 3Eh
        int 21h
        jmp in_done
xms_in: call xlen
        mov ax, handle
        mov mfromh, ax
        mov mfrom, 0
        mov mfrom+2, 0
        mov mtoh, 0
        mov mto, 0
        mov ax, lowseg
        mov mto+2, ax
        mov si, offset move
        mov ah, 0Bh
        call dword ptr xmm
        or ax, ax
        jz dead
in_done:
        mov al, 1
        call setvecs
drop:   cmp method, 2
        je xfree
        mov dx, offset sfile
        mov ah, 41h
        int 21h
        jmp quit
xfree:  mov dx, handle
        mov ah, 0Ah
        call dword ptr xmm
quit:   mov ax, rc
        cli
        mov ss, oss
        mov sp, osp
        sti
        pop es
        pop ds
        pop bp
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        popf
        ret

dead:   push cs
        pop ds
        mov dx, offset lost
        mov ah, 9
        int 21h
        mov ax, 4C03h
        int 21h
swap_run_ endp

xlen    proc near               ; paragraphs to bytes
        mov ax, paras
        mov dx, ax
        mov cl, 4
        shl ax, cl
        mov cl, 12
        shr dx, cl
        mov word ptr move, ax
        mov word ptr move+2, dx
        ret
xlen    endp

        even
        db 512 dup(0)
stack_top label word
        dw 0
stub_end label byte
        db 16 dup(0)
SWAP_TEXT ends
        end
