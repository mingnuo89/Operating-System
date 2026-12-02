set pagination off
set confirm off
set startup-with-shell off
handle SIGPIPE nostop noprint pass
handle SIGUSR1 nostop noprint pass
break trans_ecall if ctx->base.pc_next == 0x800100
commands
silent
printf "[HOST translate ecall] guest_pc=%#lx\n", ctx->base.pc_next
bt 7
disable 1
continue
end
break helper_raise_exception if env->pc == 0x800100 && exception == 8 && env->gpr[10] == 2
commands
silent
printf "[HOST execute ecall] pc=%#lx priv=%lu syscall_a0=%lu exception=%u\n", env->pc, env->priv, env->gpr[10], exception
bt 5
disable 2
continue
end
break trans_sret if ctx->base.pc_next == 0xffffffffc0200e94
commands
silent
printf "[HOST translate sret] guest_pc=%#lx\n", ctx->base.pc_next
bt 7
disable 3
continue
end
break helper_sret if env->sepc == 0x800104 && (env->mstatus & 0x100) == 0 && env->gpr[10] > 0
commands
silent
printf "[HOST execute sret] sepc=%#lx priv=%lu mstatus=%#lx result_a0=%lu\n", env->sepc, env->priv, env->mstatus, env->gpr[10]
bt 5
disable 4
continue
end
run
