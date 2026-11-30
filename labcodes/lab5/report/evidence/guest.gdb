set pagination off
set confirm off
set architecture riscv:rv64
target remote :12457
hbreak *0xffffffffc0200e5c if $sepc == 0x800020
continue
printf "GUEST before: pc=%#lx sepc=%#lx sstatus=%#lx sp=%#lx sscratch=%#lx satp=%#lx\n", $pc, $sepc, $sstatus, $sp, $sscratch, $satp
x/i $pc
disable 1
hbreak *0x800020
continue
printf "GUEST after: pc=%#lx sstatus=%#lx sp=%#lx\n", $pc, $sstatus, $sp
x/i $pc
detach
