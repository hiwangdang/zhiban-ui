.syntax unified
.text
.global _start
.type _start, %function
_start:
    mov fp, #0
    mov lr, #0
    pop {r1}        /* r1 = argc, sp -> argv[0] */
    mov r2, sp      /* r2 = argv */
    push {r2}       /* stack_end */
    push {r0}       /* rtld_fini from ld-uClibc */
    mov r3, #0      /* app_init = NULL */
    push {r3}       /* app_fini = NULL */
    ldr r0, =main
    bl __uClibc_main
    b .
