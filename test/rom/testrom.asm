; SPDX-License-Identifier: MIT
; Copyright (c) 2026 Parrot Cart contributors
;
; testrom.asm -- a stand-in for the CPC's OS ROM, for the plugin's tests: it
; shows the four pens in bars, splits the screen between modes 1 and 0 by
; counting the interrupts, plays an A (440 Hz), then reads the first
; directory sector of the disk (&C1, track 0), checks it and writes a changed
; one to track 1. The box in the middle is yellow when that all worked, red
; when it didn't. Pressing the joystick or a key inverts the box's row.
;
;   sjasmplus --nologo testrom.asm      (makes testrom.bin; both are kept here)
        DEVICE NOSLOT64K
        ORG 0
        di
        jp start
        DS #38 - $, 0
int:    push af
        push bc
        push hl
        ld b, #F5                       ; the vertical sync: count from there
        in a, (c)
        rra
        ld hl, count
        jr nc, .no
        ld (hl), 0
.no:    ld a, (hl)
        inc (hl)
        ld b, #7F
        cp 3                            ; the lower half in mode 0
        ld a, #89                       ; mode 1, the upper ROM out
        jr c, .set
        ld a, #88
.set:   out (c), a
        pop hl
        pop bc
        pop af
        ei
        ret

count   EQU #8000
buf     EQU #8100

crtc:   DB 63, 40, 46, #8E, 38, 0, 25, 30, 0, 7, 0, 0, #30, 0
inks:   DB 0, #54, 1, #4A, 2, #52, 3, #4C, 4, #4B, 5, #53, 6, #55, 7, #58, 8, #47, 9, #5C, 10, #56, 11, #4E, 12, #5F, 13, #4D, 14, #42, 15, #43, 16, #44, #FF

start:  ld sp, #C000
        ld bc, #F782                    ; the ports: A and C out, B in
        out (c), c
        ld bc, #7F89
        out (c), c
        ld hl, crtc
        ld bc, #BC00
.crtc:  out (c), c
        inc b
        ld a, (hl)
        out (c), a
        dec b
        inc hl
        inc c
        ld a, c
        cp 14
        jr nz, .crtc
        ld hl, inks
        ld b, #7F
.inks:  ld a, (hl)
        cp #FF
        jr z, .clear
        out (c), a
        inc hl
        ld a, (hl)
        out (c), a
        inc hl
        jr .inks
.clear: ld hl, #C000                    ; bars, 10 bytes each: the four pens
.bar:   ld a, l
        and 63
        rrca
        rrca
        rrca
        rrca
        and 3
        ld de, pens
        add a, e
        ld e, a
        ld a, (de)
        ld (hl), a
        inc hl
        ld a, h
        or l
        jr nz, .bar
        ld (count), a
        ; an A: 1 MHz / 16 / 142 = 440 Hz
        ld de, #008E
        call ay
        ld de, #0100
        call ay
        ld de, #073E
        call ay
        ld de, #080D
        call ay
        im 1
        ei
        call disk
        ld a, #F0                       ; pen 1 (mode 1: bright yellow) is good
        jr z, .good
        ld a, #FF                       ; pen 3, red
.good:  ld (count + 1), a
loop:   ; the box: a row of characters in the middle of the upper half
        call keys
        ld c, a
        ld a, (count + 1)
        xor c
        ld hl, #C000 + 80 * 6 + 30
        ld c, 8
.row:   ld b, 20
        push hl
.byte:  ld (hl), a
        inc hl
        djnz .byte
        pop hl
        ld de, #800
        add hl, de
        dec c
        jr nz, .row
        halt
        jr loop

pens:   DB #00, #F0, #0F, #FF

; the AY's register D = E
ay:     ld b, #F4
        out (c), d
        ld bc, #F6C0
        out (c), c
        ld bc, #F600
        out (c), c
        ld b, #F4
        out (c), e
        ld bc, #F680
        out (c), c
        ld bc, #F600
        out (c), c
        ret

; A = #FF if any key or joystick 1 is held
keys:   di
        ld bc, #F40E
        out (c), c
        ld bc, #F6C0
        out (c), c
        ld bc, #F600
        out (c), c
        ld bc, #F792                    ; port A in
        out (c), c
        ld de, #0040                    ; the ten lines
.line:  ld b, #F6
        out (c), e
        ld b, #F4
        in a, (c)
        cpl
        or d
        ld d, a
        inc e
        ld a, e
        cp #4A
        jr nz, .line
        ld bc, #F782
        out (c), c
        ei
        ld a, d
        or a
        ret z
        ld a, #FF
        ret

; ---- the disk: Z if it all worked ----
disk:   ld bc, #FA7E
        ld a, 1
        out (c), a
        ld b, 60                        ; the motor: 60 interrupts' time
.wait:  halt
        djnz .wait
        ld hl, recal
        call send
        call sense
        ld hl, read
        call send
        ld hl, buf
        call getsec
        ret nz
        ld a, (buf + 1)                 ; the file's name begins with a T
        cp 'T'
        ret nz
        ld a, #5A
        ld (buf), a
        ld hl, seek
        call send
        call sense
        ld hl, write
        call send
        ld hl, buf
        call putsec
        ret nz
        ld hl, readb                    ; and back
        call send
        ld hl, buf + 512
        call getsec
        ret nz
        ld a, (buf + 512)
        cp #5A
        ret

recal:  DB 2, #07, 0
seek:   DB 3, #0F, 0, 1
read:   DB 9, #46, 0, 0, 0, #C1, 2, #C1, #2A, #FF
write:  DB 9, #45, 0, 1, 0, #C1, 2, #C1, #2A, #FF
readb:  DB 9, #46, 0, 1, 0, #C1, 2, #C1, #2A, #FF

send:   ld a, (hl)
        inc hl
        ld e, a
.next:  ld a, (hl)
        inc hl
        call put
        dec e
        jr nz, .next
        ret
put:    ld bc, #FB7E
        push af
.busy:  in a, (c)
        add a, a
        jr nc, .busy
        pop af
        inc c
        out (c), a
        ret
get:    ld bc, #FB7E
.busy:  in a, (c)
        cp #C0
        jr c, .busy
        inc c
        in a, (c)
        ret

sense:  ld a, 8                         ; until the seek has ended
        call put
        call get
        ld d, a
        cp #80
        jr z, sense
        call get
        bit 5, d
        jr z, sense
        ret

getsec: di
        ld bc, #FB7E
        jr .in
.byte:  inc c
        in a, (c)
        ld (hl), a
        dec c
        inc hl
.in:    in a, (c)
        jp p, .in
        and #20
        jr nz, .byte
        jr result
putsec: di
        ld bc, #FB7E
        jr .in
.byte:  inc c
        ld a, (hl)
        out (c), a
        dec c
        inc hl
.in:    in a, (c)
        jp p, .in
        and #20
        jr nz, .byte
result: ei                              ; seven bytes: Z if there's no error but the track's end
        ld hl, buf + #600
        ld e, 7
.next:  call get
        ld (hl), a
        inc hl
        dec e
        jr nz, .next
        ld a, (buf + #601)
        and #7F
        ret

        DS #4000 - $, #FF
        SAVEBIN "testrom.bin", 0, #4000
