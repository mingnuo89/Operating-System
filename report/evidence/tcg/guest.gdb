set pagination off
set confirm off
set tcp auto-retry on
set tcp connect-timeout 10
file bin/kernel
target remote :1236
add-symbol-file obj/__user_exit.out
hbreak *0x800100 if $a0 == 2
continue
printf "[GUEST before ecall]\n"
x/i $pc
info registers pc a0 a1 sp
delete 1
hbreak __alltraps
continue
printf "[GUEST after ecall]\n"
info registers pc sepc scause sstatus stvec
delete 2
hbreak *0xffffffffc0200e94 if $sepc == 0x800104 && ($sstatus & 0x100) == 0
continue
printf "[GUEST before sret]\n"
x/i $pc
info registers pc sepc scause sstatus a0
delete 3
hbreak *0x800104
continue
printf "[GUEST returned to user]\n"
x/i $pc
info registers pc a0 sp
detach
quit
